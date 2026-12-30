#pragma once
#include "options.h"
#include <pthread.h>
#include <stdatomic.h>

typedef struct {
    pthread_t thread;
    unsigned count;
    const char *path[WD_STEPS];
    atomic_uint durations[WD_STEPS];
    atomic_bool cancel;
    bool started;
} WdLengths;

void wd_lengths_start(WdLengths *lengths,const WdOptions *options,int current);
void wd_lengths_stop(WdLengths *lengths);
uint64_t wd_file_duration(const char *file);
