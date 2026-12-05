#include "exec_time.h"
#include "exec_pthread.h"
#include "exec_pthread_internal.h"
#include <devices/platform.rtc/rtc.h>
#include <reent.h>
#include <errno.h>
#include <stdint.h>
#include <exec/execbase.h>
#include <exec/wait_word.h>
#include <proto/exec.h>

/* QEMU virt's machine timebase is 10 MHz; do not scale the full counter. */

static uint64_t ReadTicks(void)
{
	uint64_t ticks;
	__asm__ volatile("rdtime %0":"=r"(ticks));
	return ticks;
}

static void TicksToTimespec(uint64_t ticks,struct timespec *out)
{
	out->tv_sec=ticks/10000000;
	out->tv_nsec=(ticks%10000000)*100;
}

static int Realtime(struct _reent *r,struct timespec *out)
{
	IORequest_t request = {0};
	uint64_t seconds = 0;

	if(OpenDevice("platform.rtc",0,&request,0))
	{
		r->_errno = ENODEV;
		return -1;
	}

	request.command = RTC_CMD_READ_NANOSECONDS;
	request.data    = &seconds;
	request.length  = sizeof(seconds);

	int result = DoIO(&request);
	CloseDevice(&request);

	if(result || request.actual != sizeof(seconds))
	{
		r->_errno = EIO;
		return -1;
	}

	if(seconds > INT64_MAX)
	{
		r->_errno = EOVERFLOW;
		return -1;
	}
	out->tv_sec  = seconds/1000000000ULL;
	out->tv_nsec = seconds%1000000000ULL;

	return 0;
}

int clock_gettime(clockid_t id,struct timespec *out)
{
	if(!out)
	{
		errno = EFAULT;
		return -1;
	}
	if(id == CLOCK_MONOTONIC)
	{
		TicksToTimespec(ReadTicks(),out);
		return 0;
	}
	if(id == CLOCK_REALTIME) return Realtime(__getreent(),out);
	if(id == CLOCK_THREAD_CPUTIME_ID)
	{
		if(GetSysBase()->library.version < EXEC_TASK_RUNTIME_LIBRARY_VERSION)
		{
			errno = ENOSYS;
			return -1;
		}
		TicksToTimespec(CurrentTaskRuntimeTicks(),out);
		return 0;
	}
	errno = EINVAL;
	return -1;
}

int clock_getres(clockid_t id,struct timespec *out)
{
	if(id == CLOCK_THREAD_CPUTIME_ID &&
	   GetSysBase()->library.version < EXEC_TASK_RUNTIME_LIBRARY_VERSION)
	{
		errno = ENOSYS;
		return -1;
	}
	if(id != CLOCK_MONOTONIC && id != CLOCK_REALTIME && id != CLOCK_THREAD_CPUTIME_ID)
	{
		errno = EINVAL;
		return -1;
	}
	if(out)
	{
		out->tv_sec  = 0;
		out->tv_nsec = id == CLOCK_REALTIME ? 1 : 100;
	}
	return 0;
}

int _gettimeofday_r(struct _reent *r,struct timeval *out,void *zone)
{
	if(!out)
	{
		r->_errno = EFAULT;
		return -1;
	}
	if(zone)
	{
		r->_errno = ENOTSUP;
		return -1;
	}

	struct timespec now;

	if(Realtime(r,&now)) return -1;

	out->tv_sec  = now.tv_sec;
	out->tv_usec = now.tv_nsec/1000;
	return 0;
}

int gettimeofday(struct timeval *out,void *zone)
{
	return _gettimeofday_r(__getreent(),out,zone);
}

clock_t clock(void)
{
	errno = ENOTSUP;
	return (clock_t)-1;
}

static uint64_t AddDuration(uint64_t ticks,uint64_t seconds,long nanoseconds)
{
	uint64_t fraction = (nanoseconds+99)/100;
	if(fraction <= UINT64_MAX-ticks && seconds <= (UINT64_MAX-ticks-fraction)/10000000)
		return ticks + seconds*10000000 + fraction;
	return UINT64_MAX;
}

/* Translate an absolute clock deadline to QEMU virt's 10 MHz timer.
 * Round up fractional ticks and saturate deadlines beyond the counter range. */
int SpiceOSNewlibDeadlineTicks(clockid_t clock,const struct timespec *absolute,uint64_t *deadline)
{
	uint64_t ticks = ReadTicks();
	struct timespec now = {0};
	if(clock == CLOCK_REALTIME)
	{
		int saved_errno = errno;
		int result = clock_gettime(clock,&now);
		int error = errno;
		errno = saved_errno;
		if(result)return error;
	}
	else
	{
		now.tv_sec = ticks/10000000;
		now.tv_nsec = (ticks%10000000)*100;
	}
	if(absolute->tv_sec < now.tv_sec ||
	   (absolute->tv_sec == now.tv_sec && absolute->tv_nsec <= now.tv_nsec))
		return ETIMEDOUT;
	uint64_t seconds = (uint64_t)absolute->tv_sec - now.tv_sec;
	long nanoseconds = absolute->tv_nsec - now.tv_nsec;
	if(nanoseconds < 0)
	{
		seconds--;
		nanoseconds += 1000000000;
	}
	*deadline = AddDuration(ticks,seconds,nanoseconds);
	return 0;
}

int clock_nanosleep(clockid_t clock,int flags,const struct timespec *request,
                    struct timespec *remaining)
{
	/* SPICEOS does not interrupt sleeps with POSIX signals. */
	(void)remaining;
	if(!request)return EFAULT;
	if((clock != CLOCK_REALTIME && clock != CLOCK_MONOTONIC) ||
	   (flags != 0 && flags != TIMER_ABSTIME) ||
	   request->tv_sec < 0 || request->tv_nsec < 0 || request->tv_nsec >= 1000000000)
		return EINVAL;
	if(GetSysBase()->library.version < EXEC_TIMED_WAIT_LIBRARY_VERSION)return ENOSYS;

	pthread_testcancel();
	int cancellable = SpiceOSNewlibCancellationEnabled();
	volatile uint32_t *interrupt = cancellable ? SpiceOSNewlibCancellationWord() : NULL;
	uint32_t word = 0;
	uint64_t deadline = 0;
	if(!flags)deadline = AddDuration(ReadTicks(),request->tv_sec,request->tv_nsec);

	for(;;)
	{
		if(flags)
		{
			int error = SpiceOSNewlibDeadlineTicks(clock,request,&deadline);
			if(error)return error == ETIMEDOUT ? 0 : error;
		}
		uint64_t until = cancellable && !interrupt ? SpiceOSNewlibCancellationDeadline(deadline) : deadline;
		int waited = interrupt ? WaitWordInterruptible(&word,0,interrupt,until)
		                        : WaitWordUntil(&word,0,until);
		if(cancellable)pthread_testcancel();
		if(waited == EXEC_WAIT_INVALID)return EINVAL;
		if(waited == EXEC_WAIT_TIMEOUT && until == deadline &&
		   (!flags || clock == CLOCK_MONOTONIC))return 0;
	}
}

int nanosleep(const struct timespec *request,struct timespec *remaining)
{
	int error = clock_nanosleep(CLOCK_MONOTONIC,0,request,remaining);
	if(!error)return 0;
	errno = error;
	return -1;
}
