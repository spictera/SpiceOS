#ifndef SPICEOS_INPUT_EVENT_QUEUE_H
#define SPICEOS_INPUT_EVENT_QUEUE_H
#include "input.h"
#define INPUT_EVENT_CAPACITY 2048u
/* Serialized by the driver's gate. On overflow discard the stale backlog and
 * report SYN_DROPPED before fresh events, so consumers cancel held input. */
typedef struct InputEventQueue {
	VirtioInputEvent_t events[INPUT_EVENT_CAPACITY];
	unsigned head,count;
} InputEventQueue;
static inline void InputEventPush(InputEventQueue *queue,VirtioInputEvent_t event)
{
	if(queue->count == INPUT_EVENT_CAPACITY)
	{
		queue->head      = 0;
		queue->count     = 1;
		queue->events[0] = (VirtioInputEvent_t){
			.type = 0,
			.code = 3
		};
	}
	queue->events[(queue->head+queue->count)%INPUT_EVENT_CAPACITY] = event;
	queue->count++;
}

static inline int InputEventPop(InputEventQueue *queue,VirtioInputEvent_t *event)
{
	if(!queue->count)return 0;
	*event = queue->events[queue->head];
	queue->head = (queue->head+1)%INPUT_EVENT_CAPACITY;queue->count--;return 1;
}
#endif
