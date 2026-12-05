#include "rtc.h"
#include <exec/execbase.h>
#include <exec/internal.h>
static volatile uint32_t rtc_lock;
uint64_t PlatformRTCNanoseconds(void)
{
	/* LOW latches HIGH, so serialize the pair across both harts/readers. */
	uint64_t interrupts=DisableTimerInterrupts();Lock(&rtc_lock);
	volatile uint32_t *rtc=(volatile uint32_t *)__builtin_cheri_address_set( __builtin_cheri_global_data_get(),0x101000);
	rtc=__builtin_cheri_bounds_set_exact(rtc,8);
	uint64_t low=rtc[0],high=rtc[1];
	Unlock(&rtc_lock);RestoreTimerInterrupts(interrupts);
	return (high<<32)|low;
}

uint64_t PlatformRTCUnixTime(void)
{
    return PlatformRTCNanoseconds()/1000000000u;
}
