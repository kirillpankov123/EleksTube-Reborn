#include "Parallel.h"

#ifdef PR1_SIMULATOR
namespace par
{
bool start() { return false; }
bool available() { return false; }
void run2(Fn wf, void *wc, Fn mf, void *mc) { wf(wc); mf(mc); }
void lock() {}
void unlock() {}
} // namespace par
#else
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/semphr.h>

namespace par
{
static const int PAR_STACK = 6144;
static TaskHandle_t worker = nullptr;
static SemaphoreHandle_t wakeSem = nullptr, doneSem = nullptr;
static SemaphoreHandle_t spiMutex = nullptr;
static volatile Fn jobFn = nullptr;
static volatile void *jobCtx = nullptr;

static void workerTask(void *)
{
  for (;;)
  {
    xSemaphoreTake(wakeSem, portMAX_DELAY);
    Fn f = jobFn;
    void *c = (void *)jobCtx;
    if (f)
      f(c);
    __sync_synchronize();
    xSemaphoreGive(doneSem);
  }
}

bool start()
{
  if (worker)
    return true;
  if (!spiMutex)
    spiMutex = xSemaphoreCreateMutex();
  if (!wakeSem)
  {
    wakeSem = xSemaphoreCreateBinary();
    doneSem = xSemaphoreCreateBinary();
  }
  if (!spiMutex || !wakeSem || !doneSem)
    return false;
  // priority 2: above the idle task, below WiFi / lwIP / MQTT (they preempt it); core 0 = the radio core
  BaseType_t ok = xTaskCreatePinnedToCore(workerTask, "par0", PAR_STACK, nullptr, 2, &worker, 0);
  if (ok != pdPASS)
    worker = nullptr;
  return worker != nullptr;
}

bool available() { return worker != nullptr; }

void run2(Fn wf, void *wc, Fn mf, void *mc)
{
  if (!worker)
  {
    wf(wc);
    mf(mc);
    return;
  }
  jobFn = wf;
  jobCtx = wc;
  __sync_synchronize();
  xSemaphoreGive(wakeSem);
  mf(mc);
  xSemaphoreTake(doneSem, portMAX_DELAY);
  __sync_synchronize();
}

void lock()
{
  if (spiMutex) xSemaphoreTake(spiMutex, portMAX_DELAY);
}
void unlock()
{
  if (spiMutex) xSemaphoreGive(spiMutex);
}
} // namespace par
#endif
