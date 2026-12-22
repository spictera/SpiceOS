/*
 * "Chat" application sample for the SpiceOS hybrid legacy Linux personality.
 *
 * This is a small but real application, written in plain C against the RV32
 * Linux user ABI, to show that the Linux personality runs applications (not
 * just hello-worlds): it allocates a heap via brk(), keeps a list of chat
 * messages, formats them, reads a configuration file, prints a transcript to
 * stdout and writes a transcript log file.
 *
 * It is linked freestanding (no libc): the samples/linux_syscalls.h shim
 * provides the raw syscalls, and a tiny bump allocator on brk() provides
 * malloc-like behaviour. No dynamic linker, threads or floating point are
 * needed, which is what the RV32IM compartment interpreter supports today.
 *
 * Build (see the Makefile `test-linux-chat` target):
 *   clang --target=riscv32-unknown-elf -march=rv32im -mabi=ilp32 \
 *     -ffreestanding -nostdlib -O2 -c linux_chat_sample.c -o chat.o
 *   ld.lld -m elf32lriscv -T linux_sample.ld chat.o -o chat.elf
 *
 * A full Slack or LibreOffice is far out of reach for this first cut: they
 * need a dynamic linker, TLS, threads, floating point, a GUI toolkit and
 * hundreds of syscalls. This sample is the small, runnable proxy for that.
 */

#include <stdint.h>
#include "linux_syscalls.h"

/* --- tiny libc: string helpers ----------------------------------------- */

static unsigned str_length(const char *s)
{
	unsigned n = 0;
	while (s[n]) n++;
	return n;
}

static void *mem_copy(void *destination, const void *source, unsigned length)
{
	unsigned char *d = (unsigned char *)destination;
	const unsigned char *s = (const unsigned char *)source;
	for (unsigned i = 0; i < length; i++) d[i] = s[i];
	return destination;
}

static int str_compare(const char *a, const char *b)
{
	while (*a && *a == *b) { a++; b++; }
	return (unsigned char)*a - (unsigned char)*b;
}

/* --- heap: bump allocator on brk() ------------------------------------- */

static uint32_t heap_cursor;
static uint32_t heap_limit;

static void heap_init(void)
{
	heap_cursor = (uint32_t)linux_brk(0);
	heap_cursor = (heap_cursor + 15u) & ~15u;
	heap_limit = heap_cursor;
}

static void *heap_alloc(unsigned bytes)
{
	bytes = (bytes + 15u) & ~15u;
	uint32_t base = heap_cursor ? heap_cursor : (uint32_t)linux_brk(0);
	uint32_t next = base + bytes;
	if (next > heap_limit)
	{
		/* Grow the break; Linux brk returns the resulting break. */
		uint32_t grown = (uint32_t)linux_brk((void *)(uintptr_t)next);
		if (grown < next)
			return 0; /* Out of memory. */
		heap_limit = grown;
	}
	heap_cursor = next;
	return (void *)(uintptr_t)base;
}

/* --- string builder ---------------------------------------------------- */

typedef struct Buffer {
	char *data;
	unsigned length;
	unsigned capacity;
} Buffer_t;

static int buffer_append(Buffer_t *buffer, const char *text, unsigned length)
{
	if (buffer->length + length + 1 > buffer->capacity)
		return 0;
	mem_copy(buffer->data + buffer->length, text, length);
	buffer->length += length;
	buffer->data[buffer->length] = 0;
	return 1;
}

static int buffer_append_string(Buffer_t *buffer, const char *text)
{
	return buffer_append(buffer, text, str_length(text));
}

static int buffer_append_unsigned(Buffer_t *buffer, unsigned value)
{
	char digits[16];
	unsigned count = 0;
	if (value == 0) digits[count++] = '0';
	while (value) { digits[count++] = (char)('0' + value % 10); value /= 10; }
	char reversed[16];
	for (unsigned i = 0; i < count; i++) reversed[i] = digits[count - 1 - i];
	return buffer_append(buffer, reversed, count);
}

/* --- chat application -------------------------------------------------- */

typedef struct Message {
	char *author;
	char *text;
	unsigned timestamp;
} Message_t;

typedef struct Chat {
	Message_t *messages;
	unsigned count;
	unsigned capacity;
	char nickname[32];
} Chat_t;

static int chat_add(Chat_t *chat, const char *author, const char *text, unsigned timestamp)
{
	if (chat->count == chat->capacity)
		return 0;
	Message_t *message = &chat->messages[chat->count];
	message->author = (char *)heap_alloc(str_length(author) + 1);
	message->text = (char *)heap_alloc(str_length(text) + 1);
	if (!message->author || !message->text)
		return 0;
	mem_copy(message->author, author, str_length(author) + 1);
	mem_copy(message->text, text, str_length(text) + 1);
	message->timestamp = timestamp;
	chat->count++;
	return 1;
}

static int chat_read_config(Chat_t *chat, const char *path)
{
	long fd = linux_openat(path, LINUX_O_RDONLY);
	if (fd < 0)
		return 0;
	char buffer[64];
	long n = linux_read(fd, buffer, sizeof(buffer) - 1);
	linux_close(fd);
	if (n <= 0)
		return 0;
	buffer[n] = 0;
	/* Take the first line (or whole file) as the nickname. */
	unsigned length = 0;
	while (length < (unsigned)n && buffer[length] != '\n' && buffer[length] != '\r')
		length++;
	if (length >= sizeof(chat->nickname)) length = sizeof(chat->nickname) - 1;
	mem_copy(chat->nickname, buffer, length);
	chat->nickname[length] = 0;
	return length > 0;
}

static int chat_write_transcript(const Chat_t *chat, const char *path)
{
	long fd = linux_openat(path, LINUX_O_WRONLY | LINUX_O_CREAT | LINUX_O_TRUNC);
	if (fd < 0)
		return 0;
	char line[256];
	Buffer_t buffer = { line, 0, sizeof(line) };
	for (unsigned i = 0; i < chat->count; i++)
	{
		buffer.length = 0;
		buffer_append_string(&buffer, "[");
		buffer_append_unsigned(&buffer, chat->messages[i].timestamp);
		buffer_append_string(&buffer, "] ");
		buffer_append_string(&buffer, chat->messages[i].author);
		buffer_append_string(&buffer, ": ");
		buffer_append_string(&buffer, chat->messages[i].text);
		buffer_append_string(&buffer, "\n");
		if (linux_write(fd, buffer.data, buffer.length) < 0)
		{
			linux_close(fd);
			return 0;
		}
	}
	linux_close(fd);
	return 1;
}

int main(void)
{
	heap_init();
	Chat_t chat;
	chat.messages = (Message_t *)heap_alloc(8 * sizeof(Message_t));
	chat.count = 0;
	chat.capacity = chat.messages ? 8 : 0;
	chat.nickname[0] = 0;
	if (!chat.messages)
		linux_exit(1);

	if (!chat_read_config(&chat, "/chat-config.txt"))
	{
		static const char default_name[] = "guest";
		mem_copy(chat.nickname, default_name, sizeof(default_name));
	}

	chat_add(&chat, chat.nickname, "Hello, this is a Linux-personality chat app.", 1);
	chat_add(&chat, "alice", "Hi there! This runs inside a SpiceOS compartment.", 2);
	chat_add(&chat, chat.nickname, "Messages live on a heap allocated with brk().", 3);

	/* Print the transcript to stdout... */
	char output[256];
	Buffer_t buffer = { output, 0, sizeof(output) };
	buffer_append_string(&buffer, "chat: ");
	buffer_append_string(&buffer, chat.nickname);
	buffer_append_string(&buffer, " connected as pid ");
	buffer_append_unsigned(&buffer, (unsigned)linux_getpid());
	buffer_append_string(&buffer, "\n");
	linux_write(1, buffer.data, buffer.length);
	for (unsigned i = 0; i < chat.count; i++)
	{
		buffer.length = 0;
		buffer_append_string(&buffer, "  ");
		buffer_append_string(&buffer, chat.messages[i].author);
		buffer_append_string(&buffer, ": ");
		buffer_append_string(&buffer, chat.messages[i].text);
		buffer_append_string(&buffer, "\n");
		linux_write(1, buffer.data, buffer.length);
	}

	/* ... and save it to a file through the Linux syscall dispatcher. */
	if (chat_write_transcript(&chat, "/chat-outbox.log"))
		linux_write(1, "chat: transcript written to /chat-outbox.log\n", 45);
	else
		linux_write(2, "chat: could not write transcript\n", 33);

	/* Return the message count as the exit status. */
	linux_exit((int)chat.count);
}
