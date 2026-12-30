#pragma once
#include <stdint.h>
#include <stdlib.h>

// Deterministic main queue and two work queues for the C state-machine test.
// The production target uses the real Apple headers.
typedef void *dispatch_source_t;
typedef int64_t dispatch_time_t;
typedef void Work(void *);
typedef struct { Work *work; void *context; } Call;

static dispatch_time_t scheduled;
static Call timer,queue[32];
static unsigned count;
#define DISPATCH_TIME_NOW 0
#define DISPATCH_TIME_FOREVER (-1LL)
#define DISPATCH_SOURCE_TYPE_TIMER 1
#define DISPATCH_QUEUE_PRIORITY_DEFAULT 1
#define NSEC_PER_MSEC 1000000LL
static inline int dispatch_get_main_queue(void) { return 1; }
static inline int dispatch_get_global_queue(int a,int b) { return a+b+1; }
static inline dispatch_time_t dispatch_time(int a,int64_t b) { return a+b; }
static inline dispatch_source_t dispatch_source_create(int a,int b,int c,int d)
{
    return a+b+c+d ? &timer : nullptr;
}
static inline void dispatch_set_context(void *t,void *c) { (void)t; timer.context=c; }
static inline void dispatch_source_set_event_handler_f(void *t,Work *f) { (void)t; timer.work=f; }
static inline void dispatch_source_set_timer(void *t,int64_t ms,int64_t interval,int64_t leeway)
{
    (void)t; (void)interval; (void)leeway;
    scheduled=ms;
}
static inline void dispatch_resume(void *t) { (void)t; }
static inline void dispatch_async_f(int d,void *context,Work *run)
{
    (void)d;
    if (count>=32) abort();
    queue[count++]=(Call){run,context};
}
