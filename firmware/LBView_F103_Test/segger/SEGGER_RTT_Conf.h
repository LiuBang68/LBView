#ifndef SEGGER_RTT_CONF_H
#define SEGGER_RTT_CONF_H

/* RTT channel 0: terminal (up 1024 / down 32), channel 1: SystemView */
#define BUFFER_SIZE_UP                              (1024)
#define BUFFER_SIZE_DOWN                            (32)
#define SEGGER_RTT_PRINTF_BUFFER_SIZE               (128u)
#define SEGGER_RTT_MAX_NUM_UP_BUFFERS               (3)
#define SEGGER_RTT_MAX_NUM_DOWN_BUFFERS             (3)

#endif
