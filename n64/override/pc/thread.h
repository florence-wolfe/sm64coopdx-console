/* The console version of src/pc/thread.h: coopdx's PC audio locks its data with a mutex; on the console
 * the audio runs in libultra's audio thread as in vanilla, so the locks do nothing. */
#pragma once
#include "types.h"
#define MUTEX_LOCK(handle) ((void)0)
#define MUTEX_UNLOCK(handle) ((void)0)
enum ThreadState { INVALID = 0, STOPPED = 1, RUNNING = 2 };
struct ThreadHandle { enum ThreadState state; };
