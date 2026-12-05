/* Only this task polls raw input. It never calls LVGL or touches framebuffer
 * pixels. The UI consumes ordered edges/absolute snapshots through an SPSC ring. */
#define WB_INPUT_RING_SIZE 2048u
typedef struct WB_InputPacket {VirtioInputEvent_t event;int32_t x,y;uint32_t timestamp;} WB_InputPacket;
static WB_InputPacket input_ring[WB_INPUT_RING_SIZE];
static _Alignas(64) uint32_t input_head;
static _Alignas(64) uint32_t input_tail;
static _Alignas(64) uint32_t input_overflow;
static uint32_t input_seen_overflow;
static uint64_t input_latest_position;
static uint64_t ui_busy_since;
static int asynchronous_input;
static Task_t pointer_task={.tc_Name="workbench.input"};
static _Alignas(16) uint8_t pointer_stack[16384];

/* UI loop count, collected packets, overflow resets, busy frames, cursor retries. */

volatile uint32_t wb_input_diagnostics[5];

static uint64_t InputTime(void)
{
	uint64_t t;
	__asm__ volatile("rdtime %0":"=r"(t));
	return t;
}

void WB_LVGLBusy(void)
{
	if(!__atomic_load_n(&ui_busy_since,__ATOMIC_RELAXED))
		__atomic_store_n(&ui_busy_since,InputTime(),__ATOMIC_RELEASE);
	WB_LVGLRequestFrame();
}

static void PushInput(WB_InputPacket packet)
{
	packet.timestamp = (uint32_t)(InputTime() / 10000);
	uint32_t head = __atomic_load_n(&input_head,__ATOMIC_RELAXED),tail = __atomic_load_n(&input_tail,__ATOMIC_ACQUIRE);
	__atomic_store_n(&input_latest_position,(uint64_t)(uint32_t)packet.x|((uint64_t)(uint32_t)packet.y<<32),__ATOMIC_RELEASE);

	if(head-tail == WB_INPUT_RING_SIZE)
	{
		__atomic_fetch_add(&input_overflow,1,__ATOMIC_RELEASE);
		return;
	}

	input_ring[head%WB_INPUT_RING_SIZE] = packet;
	__atomic_store_n(&input_head,head+1,__ATOMIC_RELEASE);
	wb_input_diagnostics[1]++;
}

static int PopInput(WB_InputPacket *packet)
{
	uint32_t overflow = __atomic_load_n(&input_overflow,__ATOMIC_ACQUIRE);
	if(overflow != input_seen_overflow)
	{
		uint32_t head = __atomic_load_n(&input_head,__ATOMIC_ACQUIRE);
		__atomic_store_n(&input_tail,head,__ATOMIC_RELEASE);
		input_seen_overflow = overflow;
		uint64_t position = __atomic_load_n(&input_latest_position,__ATOMIC_ACQUIRE);
		*packet = (WB_InputPacket) {
			.event = {
				.type = 0,
				.code = 3
			},
			.x = (int32_t) position,
			.y = (int32_t)(position>>32)
		};
		wb_input_diagnostics[2]++;

		return 1;
	}

	uint32_t tail = __atomic_load_n(&input_tail,__ATOMIC_RELAXED),head = __atomic_load_n(&input_head,__ATOMIC_ACQUIRE);

	if(tail == head)return 0;

	*packet = input_ring[tail%WB_INPUT_RING_SIZE];
	__atomic_store_n(&input_tail,tail + 1,__ATOMIC_RELEASE);

	return 1;
}

static void PointerWorker(void)
{
	int32_t x = width / 2,y = height / 2;
	PointerMotion motion[VIRTIO_INPUT_MAX_DEVICES] = {0};
	uint32_t sleep_word = 0;
	for(;;)
	{
		for(unsigned n=0;n<512;n++)
		{
			VirtioInputEvent_t event;

			if(transport->PollInput(&event) <= 0)break;

			unsigned d = event.device_index;

			if(d >= VIRTIO_INPUT_MAX_DEVICES)continue;
			if(AccumulateMotion(&motion[d],&event))continue;

			if((event.type == 0 && event.code == 0)||(event.type == 1 && (event.code == 272||event.code == 273)))
				CommitMotion(&motion[d],&x,&y);

			if(event.type == 0 && event.code == 3)
				for(unsigned i = 0;i < VIRTIO_INPUT_MAX_DEVICES;i++)
					motion[i] = (PointerMotion){0};

			PushInput((WB_InputPacket){event,x,y});
		}

		uint64_t since = __atomic_load_n(&ui_busy_since,__ATOMIC_ACQUIRE);
		uint64_t now = InputTime();
		/* Show the hourglass only for a view operation that is still pending
		 * after 250 ms. Scheduling and ordinary repaint delays keep the arrow. */
		int busy = since && now - since >= 2500000;
		unsigned shape=busy ? 1 + (unsigned)((now / 1000000)%8) : 0;
		if (__atomic_load_n(&cursor_hidden,__ATOMIC_ACQUIRE)) shape = DISPLAY_CURSOR_HIDDEN;
		int result = transport->CursorMove(x,y,shape);

		if(result == 1) wb_input_diagnostics[4]++;
		if(busy) wb_input_diagnostics[3]++;

		/* Four-millisecond bounded polling; strict-priority scheduling must
		 * see this task sleeping so UI/audio/decoder tasks can actually run. */

		WaitWordUntil(&sleep_word,0,now+40000);
	}
}

static int StartPointerWorker(void)
{
	if(transport->library.version < DISPLAY_CURSOR_LIBRARY_VERSION||transport->CursorInitialize())return 0;

	if(!AddTask(&pointer_task,PointerWorker,pointer_stack,sizeof(pointer_stack),8)) return 0;

	uart_puts("Workbench: independent input and hardware cursor ready\r\n");

	return 1;
}
