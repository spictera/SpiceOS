#include "devices/virtio.input/event_queue.h"
#include <assert.h>
#include <stdio.h>
static InputEventQueue queue;
int main(void)
{
    VirtioInputEvent_t out;
    assert(!InputEventPop(&queue,&out));
    for(unsigned round=0;round<20;round++){
        for(unsigned i=0;i<1000;i++)InputEventPush(&queue,(VirtioInputEvent_t){.type=2,.code=0,.value=(int)i,.device_index=2});
        for(unsigned i=0;i<1000;i++){assert(InputEventPop(&queue,&out));assert(out.type==2&&out.value==(int)i&&out.device_index==2);}
        assert(!InputEventPop(&queue,&out));
    }
    InputEventPush(&queue,(VirtioInputEvent_t){.type=1,.code=272,.value=1});
    for(unsigned i=0;i<300;i++)InputEventPush(&queue,(VirtioInputEvent_t){.type=2,.value=1});
    InputEventPush(&queue,(VirtioInputEvent_t){.type=1,.code=272,.value=0});
    assert(InputEventPop(&queue,&out)&&out.type==1&&out.value==1);
    for(unsigned i=0;i<300;i++)assert(InputEventPop(&queue,&out)&&out.type==2);
    assert(InputEventPop(&queue,&out)&&out.type==1&&out.code==272&&out.value==0);
    for(unsigned i=0;i<INPUT_EVENT_CAPACITY+100;i++)InputEventPush(&queue,(VirtioInputEvent_t){.type=2,.value=(int)i});
    InputEventPush(&queue,(VirtioInputEvent_t){.type=1,.code=272,.value=0});
    assert(InputEventPop(&queue,&out)&&out.type==0&&out.code==3);
    unsigned count=0;while(InputEventPop(&queue,&out))count++;
    assert(count==101&&out.type==1&&out.code==272&&out.value==0);
    puts("PASS: input burst edges, FIFO wraparound and explicit overflow cancellation");
}
