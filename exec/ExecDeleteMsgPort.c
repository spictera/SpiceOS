#include <exec/ports.h>
#include <exec/internal.h>
#include <exec/execbase.h>

int ExecDeleteMsgPort(MessagePort_t *port)
{
	if (!IsMessagePort(port)) 
	{
		return 0;
	}

	uint64_t interrupts = DisableTimerInterrupts();
	Lock(&message_port_pool_lock);
	Lock(&port->lock);
	if (!port->active || port->message_head || port->waiter_head || port->io_request_count) 
	{
		Unlock(&port->lock);
		Unlock(&message_port_pool_lock);
		RestoreTimerInterrupts(interrupts);
		return 0;
	}
	port->active = 0;
	Unlock(&port->lock);
	Unlock(&message_port_pool_lock);
	RestoreTimerInterrupts(interrupts);
	return 1;
}

