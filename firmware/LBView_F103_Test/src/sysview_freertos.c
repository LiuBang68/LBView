#include "FreeRTOS.h"
#include "task.h"
#include "SEGGER_SYSVIEW.h"
#include "sysview_freertos.h"
#include <string.h>

#define LBV_MAX_TASKS 12

typedef struct {
    void *handle;
    char name[20];
    unsigned prio;
    void *stackBase;
    unsigned stackBytes;
} LbvTaskReg;

static LbvTaskReg s_tasks[LBV_MAX_TASKS];
static volatile unsigned s_taskCount = 0;
static volatile unsigned s_inited = 0;

static void send_task_info(const LbvTaskReg *t)
{
    SEGGER_SYSVIEW_TASKINFO info;
    memset(&info, 0, sizeof(info));
    info.TaskID = (U32)t->handle;
    info.sName = t->name;
    info.Prio = t->prio;
    info.StackBase = (U32)t->stackBase;
    info.StackSize = t->stackBytes;

    const unsigned hwm = (unsigned)uxTaskGetStackHighWaterMark((TaskHandle_t)t->handle);
    const unsigned usedBytes = hwm * sizeof(StackType_t);
    info.StackUsage = usedBytes <= t->stackBytes ? t->stackBytes - usedBytes : 0;
    SEGGER_SYSVIEW_SendTaskInfo(&info);
}

void lbv_trace_task_create(void *tcb, const char *name, unsigned prio, void *stackBase, unsigned stackBytes)
{
    if (!s_inited)
        return;

    SEGGER_SYSVIEW_OnTaskCreate((U32)tcb);

    /* Idle task is reported through SEGGER_SYSVIEW_OnIdle() */
    if (name && strncmp(name, "IDLE", 5) == 0)
        return;

    const unsigned n = s_taskCount;
    if (n >= LBV_MAX_TASKS)
        return;

    s_tasks[n].handle = tcb;
    strncpy(s_tasks[n].name, name ? name : "task", sizeof(s_tasks[n].name) - 1);
    s_tasks[n].name[sizeof(s_tasks[n].name) - 1] = '\0';
    s_tasks[n].prio = prio;
    s_tasks[n].stackBase = stackBase;
    s_tasks[n].stackBytes = stackBytes;
    s_taskCount = n + 1;

    send_task_info(&s_tasks[n]);
}

void lbv_trace_task_delete(void *tcb)
{
    if (!s_inited)
        return;
    SEGGER_SYSVIEW_OnTaskTerminate((U32)tcb);
    for (unsigned i = 0; i < s_taskCount; ++i) {
        if (s_tasks[i].handle == tcb) {
            s_tasks[i] = s_tasks[s_taskCount - 1];
            s_taskCount--;
            break;
        }
    }
}

void lbv_trace_task_start(void *tcb)
{
    if (!s_inited)
        return;
    SEGGER_SYSVIEW_OnTaskStartExec((U32)tcb);
}

void lbv_trace_task_stop(void)
{
    if (!s_inited)
        return;
    SEGGER_SYSVIEW_OnTaskStopExec();
}

void lbv_trace_idle(void)
{
    if (!s_inited)
        return;
    SEGGER_SYSVIEW_OnIdle();
}

static U64 _cbGetTime(void)
{
    return (U64)xTaskGetTickCountFromISR() * 1000ULL;
}

static void _cbSendTaskList(void)
{
    for (unsigned i = 0; i < s_taskCount; ++i)
        send_task_info(&s_tasks[i]);
}

static const SEGGER_SYSVIEW_OS_API s_osApi = {
    _cbGetTime,
    _cbSendTaskList,
};

static void _cbSendSystemDesc(void)
{
    SEGGER_SYSVIEW_SendSysDesc("N=LBView F103 Test,D=STM32F103C8T6,O=FreeRTOS");
    SEGGER_SYSVIEW_SendSysDesc("I#15=SysTick");
}

void SEGGER_SYSVIEW_Conf(void)
{
    SEGGER_SYSVIEW_Init((U32)configCPU_CLOCK_HZ, (U32)configCPU_CLOCK_HZ, &s_osApi, _cbSendSystemDesc);
    SEGGER_SYSVIEW_SetRAMBase(0x20000000);
    s_inited = 1;
}
