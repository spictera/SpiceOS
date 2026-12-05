#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <sched.h>
#define EXEC_TICKET_SPIN_WAIT() sched_yield()
#include "exec/ticket_lock.h"
static volatile uint32_t lock;
static unsigned count;
static void *Worker(void *unused)
{
    (void)unused;
    for(unsigned i=0;i<10000;i++){
        unsigned ticket=ExecTicketAcquire(&lock);
        assert(ticket==(count&65535));count++;
        ExecTicketRelease(&lock);
    }
    return NULL;
}
int main(void)
{
    pthread_t threads[8];
    for(unsigned i=0;i<8;i++)assert(!pthread_create(&threads[i],NULL,Worker,NULL));
    for(unsigned i=0;i<8;i++)assert(!pthread_join(threads[i],NULL));
    assert(count==80000);
    assert((lock&65535)==(lock>>16));
    puts("PASS: eight contending threads, FIFO order, 80000 acquisitions and ticket wraparound");
}
