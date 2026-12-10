#ifndef PARALLEL_H
#define PARALLEL_H

/*
 * Two-core "fork / join" for the effects: a persistent worker task pinned to core 0 (low priority, WiFi/MQTT preempt
 * it) is woken with a semaphore, the caller (core 1) does its half meanwhile, then waits for the worker.
 *
 *   par::run2(fnWorker, ctxWorker, fnMine, ctxMine)   both halves return before run2 returns.
 *
 * Each half needs its own scratch memory (nothing is shared between the halves except read only data). The worker
 * stack is small (PAR_STACK bytes): keep big arrays out of the stack. Without a worker (simulator, or the task could
 * not be created) both halves run one after the other on the caller: same result, no speed up.
 * The SPI bus / chip select are not thread safe: guard them with par::Lock (see LavaEffect).
 */

#include <Arduino.h>

namespace par
{
typedef void (*Fn)(void *ctx);

bool start();      // create the worker task (once); true if it is running
bool available();  // worker running
void run2(Fn worker, void *workerCtx, Fn mine, void *mineCtx);

// Mutex for the shared SPI bus (no-ops in the simulator).
void lock();
void unlock();
struct Lock
{
  Lock() { lock(); }
  ~Lock() { unlock(); }
};
} // namespace par

#endif
