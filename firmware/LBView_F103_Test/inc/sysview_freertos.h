#ifndef SYSVIEW_FREERTOS_H
#define SYSVIEW_FREERTOS_H

#include "SEGGER_SYSVIEW.h"

#ifdef __cplusplus
extern "C" {
#endif

void lbv_trace_task_create(void *tcb, const char *name, unsigned prio, void *stackBase, unsigned stackBytes);
void lbv_trace_task_delete(void *tcb);
void lbv_trace_task_start(void *tcb);
void lbv_trace_task_stop(void);
void lbv_trace_idle(void);

#ifdef __cplusplus
}
#endif

#endif
