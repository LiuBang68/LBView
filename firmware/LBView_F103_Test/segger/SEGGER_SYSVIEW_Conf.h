#ifndef SEGGER_SYSVIEW_CONF_H
#define SEGGER_SYSVIEW_CONF_H

/* SystemView uses RTT channel 1 (up and down buffers with the same index) */
#define SEGGER_SYSVIEW_RTT_CHANNEL                  (1)
#define SEGGER_SYSVIEW_RTT_BUFFER_SIZE              (1024)

#define SEGGER_SYSVIEW_APP_NAME                     "LBView F103 Test"
#define SEGGER_SYSVIEW_DEVICE_NAME                  "STM32F103C8T6"

#endif
