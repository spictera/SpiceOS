#ifndef BROWSER_ALLOCATOR_STATS_H
#define BROWSER_ALLOCATOR_STATS_H

/* Workbench libc counters shared with the resource worker. */
typedef struct {
	unsigned calls, moves, copied;
} BrowserReallocStats;

BrowserReallocStats BrowserReallocSnapshot(void);

#endif
