#include "stm32f10x.h"
#include "FreeRTOS.h"
#include "task.h"
#include "SEGGER_RTT.h"
#include "SEGGER_SYSVIEW.h"
#include "sysview_freertos.h"
#include <stdio.h>
#include <string.h>
#include <math.h>

/* ---------- DWT cycle counter (busy-wait timing + SystemView timestamp) ---------- */
#define DEMCR      (*(volatile uint32_t *)0xE000EDFC)
#define DWT_CTRL   (*(volatile uint32_t *)0xE0001000)
#define DWT_CYCCNT (*(volatile uint32_t *)0xE0001004)

static void dwt_init(void)
{
    DEMCR |= (1UL << 24);          /* TRCENA */
    DWT_CYCCNT = 0;
    DWT_CTRL |= 1UL;               /* CYCCNTENA */
}

static void busy_wait_ms(uint32_t ms)
{
    const uint32_t cycles = ms * 72000UL; /* 72 MHz */
    const uint32_t start = DWT_CYCCNT;
    while ((DWT_CYCCNT - start) < cycles) {
    }
}

static void busy_wait_us(uint32_t us)
{
    const uint32_t cycles = us * 72UL; /* 72 MHz */
    const uint32_t start = DWT_CYCCNT;
    while ((DWT_CYCCNT - start) < cycles) {
    }
}

/* ---------- 多路测试信号（供 LBView 逻辑分析仪/串口联调） ----------
 * 接线（逻辑分析仪 GND 与板子 GND 必须共地）：
 *   D0 -> PA9  USART1_TX（115200 8N1 周期日志）
 *   D1 -> PA4  SPI1_NSS / 片选（软件片选）
 *   D2 -> PA5  SPI1_SCK
 *   D3 -> PA7  SPI1_MOSI
 *   D4 -> PB6  I2C1_SCL
 *   D5 -> PB7  I2C1_SDA
 *   D6 -> PA0  TIM2_CH1 PWM 1 kHz / 30%
 *   D7 -> PB12 1-Wire（模拟 Reset/Presence + 0xCC 0x44）
 * USB-TTL：TXD -> PA10(USART1_RX)，RXD -> PA9(USART1_TX)，GND -> GND（不接 VCC）
 */

static void gpio_init(void)
{
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOC, ENABLE);
    GPIO_InitTypeDef g;
    g.GPIO_Pin = GPIO_Pin_13;
    g.GPIO_Speed = GPIO_Speed_2MHz;
    g.GPIO_Mode = GPIO_Mode_Out_PP;
    GPIO_Init(GPIOC, &g);
    GPIO_SetBits(GPIOC, GPIO_Pin_13); /* LED off (active low on Blue Pill) */
}

/* 测试信号输出引脚：PA4/PA5/PA7、PB6/PB7、PB12 */
static void pattern_gpio_init(void)
{
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA | RCC_APB2Periph_GPIOB | RCC_APB2Periph_AFIO, ENABLE);
    GPIO_InitTypeDef g;
    g.GPIO_Speed = GPIO_Speed_50MHz;
    g.GPIO_Mode = GPIO_Mode_Out_PP;

    g.GPIO_Pin = GPIO_Pin_4 | GPIO_Pin_5 | GPIO_Pin_7;
    GPIO_Init(GPIOA, &g);
    GPIO_SetBits(GPIOA, GPIO_Pin_4);        /* SPI CS 空闲高 */
    GPIO_ResetBits(GPIOA, GPIO_Pin_5);      /* SPI SCK 空闲低 */
    GPIO_ResetBits(GPIOA, GPIO_Pin_7);      /* SPI MOSI */

    g.GPIO_Pin = GPIO_Pin_6 | GPIO_Pin_7 | GPIO_Pin_12;
    GPIO_Init(GPIOB, &g);
    GPIO_SetBits(GPIOB, GPIO_Pin_6 | GPIO_Pin_7); /* I2C SCL/SDA 空闲高 */
    GPIO_SetBits(GPIOB, GPIO_Pin_12);              /* 1-Wire 空闲高 */
}

/* PA0 / TIM2_CH1：1 kHz、30% 占空比 PWM（寄存器直配，免 TIM 驱动库） */
static void pwm_init(void)
{
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA, ENABLE);
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_TIM2, ENABLE);
    GPIO_InitTypeDef g;
    g.GPIO_Pin = GPIO_Pin_0;
    g.GPIO_Speed = GPIO_Speed_50MHz;
    g.GPIO_Mode = GPIO_Mode_AF_PP;
    GPIO_Init(GPIOA, &g);

    TIM2->PSC = 71;                        /* 72 MHz / 72 = 1 MHz */
    TIM2->ARR = 999;                       /* 1 kHz */
    TIM2->CCR1 = 300;                      /* 30% */
    TIM2->CCMR1 = (6u << 4) | (1u << 3);   /* PWM 模式 1 + 预装载 */
    TIM2->CCER = 1u;                       /* CC1 输出使能 */
    TIM2->CR1 = (1u << 7) | 1u;            /* ARPE + 启动计数 */
}

/* ---------- I2C 合成测试波形：写地址 0xA0 + 0x12 0x34（带 ACK） ---------- */
static void i2c_delay_half(void) { busy_wait_us(5); }

static void i2c_start(void)
{
    GPIO_SetBits(GPIOB, GPIO_Pin_6 | GPIO_Pin_7);
    i2c_delay_half();
    GPIO_ResetBits(GPIOB, GPIO_Pin_7); /* SCL 高时 SDA 下降 = START */
    i2c_delay_half();
    GPIO_ResetBits(GPIOB, GPIO_Pin_6);
}

static void i2c_stop(void)
{
    GPIO_ResetBits(GPIOB, GPIO_Pin_7);
    i2c_delay_half();
    GPIO_SetBits(GPIOB, GPIO_Pin_6);
    i2c_delay_half();
    GPIO_SetBits(GPIOB, GPIO_Pin_7); /* SCL 高时 SDA 上升 = STOP */
    i2c_delay_half();
}

static void i2c_write_byte(uint8_t v)
{
    for (int b = 7; b >= 0; --b) {
        GPIO_ResetBits(GPIOB, GPIO_Pin_6);
        if ((v >> b) & 1u)
            GPIO_SetBits(GPIOB, GPIO_Pin_7);
        else
            GPIO_ResetBits(GPIOB, GPIO_Pin_7);
        i2c_delay_half();
        GPIO_SetBits(GPIOB, GPIO_Pin_6);
        i2c_delay_half();
    }
    /* 第 9 个时钟：SDA 拉低模拟 ACK */
    GPIO_ResetBits(GPIOB, GPIO_Pin_6);
    GPIO_ResetBits(GPIOB, GPIO_Pin_7);
    i2c_delay_half();
    GPIO_SetBits(GPIOB, GPIO_Pin_6);
    i2c_delay_half();
    GPIO_ResetBits(GPIOB, GPIO_Pin_6);
    GPIO_SetBits(GPIOB, GPIO_Pin_7);
}

static void i2c_demo_transaction(void)
{
    i2c_start();
    i2c_write_byte(0xA0);
    i2c_write_byte(0x12);
    i2c_write_byte(0x34);
    i2c_stop();
}

/* ---------- SPI 合成测试波形：CS + 3 字节（模式 0，约 100 kHz） ---------- */
static void spi_demo_transaction(void)
{
    const uint8_t bytes[3] = {0x9F, 0x12, 0x34};
    GPIO_SetBits(GPIOA, GPIO_Pin_5 | GPIO_Pin_4);
    GPIO_ResetBits(GPIOA, GPIO_Pin_5);
    GPIO_ResetBits(GPIOA, GPIO_Pin_4); /* CS 拉低 */
    busy_wait_us(5);
    for (int i = 0; i < 3; ++i) {
        for (int b = 7; b >= 0; --b) {
            if ((bytes[i] >> b) & 1u)
                GPIO_SetBits(GPIOA, GPIO_Pin_7);
            else
                GPIO_ResetBits(GPIOA, GPIO_Pin_7);
            busy_wait_us(4);
            GPIO_SetBits(GPIOA, GPIO_Pin_5); /* 上升沿采样 */
            busy_wait_us(6);
            GPIO_ResetBits(GPIOA, GPIO_Pin_5);
            busy_wait_us(4);
        }
    }
    busy_wait_us(5);
    GPIO_SetBits(GPIOA, GPIO_Pin_4); /* CS 拉高 */
    GPIO_SetBits(GPIOA, GPIO_Pin_5);
}

/* ---------- 1-Wire 合成测试波形：Reset / Presence + 0xCC 0x44 ---------- */
static void ow_level(int level, uint32_t us)
{
    if (level)
        GPIO_SetBits(GPIOB, GPIO_Pin_12);
    else
        GPIO_ResetBits(GPIOB, GPIO_Pin_12);
    busy_wait_us(us);
}

static void onewire_demo_transaction(void)
{
    static const uint8_t bytes[2] = {0xCC, 0x44};
    GPIO_SetBits(GPIOB, GPIO_Pin_12);
    busy_wait_us(20);
    ow_level(0, 500); /* Reset */
    ow_level(1, 30);
    ow_level(0, 120); /* Presence */
    ow_level(1, 30);
    for (int i = 0; i < 2; ++i) {
        for (int b = 0; b < 8; ++b) {
            const int bit = (bytes[i] >> b) & 1;
            ow_level(0, bit ? 6 : 65);  /* 写 0 拉低 65us，写 1 拉低 6us */
            ow_level(1, bit ? 64 : 5);  /* 时隙共 70us */
        }
    }
    ow_level(1, 20);
}

static void pattern_task(void *arg)
{
    (void)arg;
    for (;;) {
        i2c_demo_transaction();
        vTaskDelay(pdMS_TO_TICKS(10));
        spi_demo_transaction();
        vTaskDelay(pdMS_TO_TICKS(10));
        onewire_demo_transaction();
        vTaskDelay(pdMS_TO_TICKS(80));
    }
}

/* ---------- USART1: PA9 TX, PA10 RX（中断接收 + 环形缓冲，避免轮询丢字节） ---------- */
static volatile uint8_t g_rx_buf[256];
static volatile uint16_t g_rx_head = 0;
static volatile uint16_t g_rx_tail = 0;

void USART1_IRQHandler(void)
{
    if (USART_GetITStatus(USART1, USART_IT_RXNE) != RESET) {
        const uint8_t b = (uint8_t)USART_ReceiveData(USART1);
        const uint16_t next = (uint16_t)((g_rx_head + 1u) % sizeof(g_rx_buf));
        if (next != g_rx_tail) {
            g_rx_buf[g_rx_head] = b;
            g_rx_head = next;
        }
    }
}

static void uart_init(void)
{
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA | RCC_APB2Periph_USART1 | RCC_APB2Periph_AFIO, ENABLE);

    GPIO_InitTypeDef g;
    g.GPIO_Pin = GPIO_Pin_9;
    g.GPIO_Speed = GPIO_Speed_50MHz;
    g.GPIO_Mode = GPIO_Mode_AF_PP;
    GPIO_Init(GPIOA, &g);

    g.GPIO_Pin = GPIO_Pin_10;
    g.GPIO_Mode = GPIO_Mode_IN_FLOATING;
    GPIO_Init(GPIOA, &g);

    USART_InitTypeDef u;
    u.USART_BaudRate = 115200;
    u.USART_WordLength = USART_WordLength_8b;
    u.USART_StopBits = USART_StopBits_1;
    u.USART_Parity = USART_Parity_No;
    u.USART_HardwareFlowControl = USART_HardwareFlowControl_None;
    u.USART_Mode = USART_Mode_Rx | USART_Mode_Tx;
    USART_Init(USART1, &u);

    NVIC_InitTypeDef nv;
    nv.NVIC_IRQChannel = USART1_IRQn;
    nv.NVIC_IRQChannelPreemptionPriority = 5;
    nv.NVIC_IRQChannelSubPriority = 0;
    nv.NVIC_IRQChannelCmd = ENABLE;
    NVIC_Init(&nv);
    USART_ITConfig(USART1, USART_IT_RXNE, ENABLE);
    USART_Cmd(USART1, ENABLE);
}

static void uart_send_byte(uint8_t b)
{
    while (USART_GetFlagStatus(USART1, USART_FLAG_TXE) == RESET) {
    }
    USART_SendData(USART1, b);
}

static void uart_send_str(const char *s)
{
    while (*s)
        uart_send_byte((uint8_t)*s++);
}

/* ---------- XMODEM / YMODEM 测试对端（由串口文本命令触发） ----------
 *   yrx / xrx : 设备作为接收端，打印 "[XFER] YMODEM RX OK name=.. size=.. crc16=XXXX"
 *   ytx / xtx : 设备作为发送端，发送 700 字节固定测试数据（YMODEM 文件名 stm32_test.bin）
 * 传输期间暂停周期日志与回显，结束后恢复。收/发共用 g_xpkt 缓冲以节省 RAM。
 */
#define XFER_SEND_SIZE 700u
#define XFER_PKT_MAX  1029u

static uint8_t g_xpkt[XFER_PKT_MAX];

static uint16_t xfer_crc16_update(uint16_t crc, const uint8_t *d, uint32_t n)
{
    for (uint32_t i = 0; i < n; ++i) {
        crc ^= (uint16_t)((uint16_t)d[i] << 8);
        for (int b = 0; b < 8; ++b)
            crc = (crc & 0x8000u) ? (uint16_t)((uint16_t)(crc << 1) ^ 0x1021u) : (uint16_t)(crc << 1);
    }
    return crc;
}

static uint8_t xfer_pattern(uint32_t i)
{
    return (uint8_t)((i * 7u + 3u) & 0xFFu);
}

static int xfer_getc(uint8_t *out, uint32_t timeout_ms)
{
    const uint32_t cycles = timeout_ms * 72000UL;
    const uint32_t start = DWT_CYCCNT;
    for (;;) {
        if (g_rx_tail != g_rx_head) {
            *out = g_rx_buf[g_rx_tail];
            g_rx_tail = (uint16_t)((g_rx_tail + 1u) % sizeof(g_rx_buf));
            return 1;
        }
        if ((DWT_CYCCNT - start) >= cycles)
            return 0;
    }
}

/* 等待 ACK：1=ACK, 0=NAK/超时, -1=CAN；忽略其它字节（如 YMODEM 的 'C'） */
static int xfer_wait_ack(uint32_t timeout_ms)
{
    uint32_t waited = 0;
    while (waited < timeout_ms) {
        uint8_t c;
        if (xfer_getc(&c, 50u)) {
            if (c == 0x06u) return 1;
            if (c == 0x15u) return 0;
            if (c == 0x18u) return -1;
            continue;
        }
        waited += 50u;
    }
    return 0;
}

/* g_xpkt[0..2] 为帧头占位，数据已放在 g_xpkt[3..]，补齐帧头和 CRC 后发出 */
static void xfer_finalize_and_send(uint8_t blk, uint16_t len)
{
    const uint16_t crc = xfer_crc16_update(0, &g_xpkt[3], len);
    g_xpkt[0] = (len > 128u) ? 0x02u : 0x01u;
    g_xpkt[1] = blk;
    g_xpkt[2] = (uint8_t)(0xFFu - blk);
    g_xpkt[3 + len] = (uint8_t)(crc >> 8);
    g_xpkt[4 + len] = (uint8_t)(crc & 0xFFu);
    for (uint32_t i = 0; i < (uint32_t)len + 5u; ++i)
        uart_send_byte(g_xpkt[i]);
}

static void xfer_send_file(int ymodem)
{
    static const char kName[] = "stm32_test.bin";
    uint8_t c;
    int ok = 1;
    uint32_t waited = 0;
    int got = 0;
    while (waited < 10000u) {
        if (xfer_getc(&c, 100u) && c == 0x43u) { got = 1; break; }
        waited += 100u;
    }
    if (!got) {
        uart_send_str("[XFER] TX FAIL (no C)\r\n");
        return;
    }
    if (ymodem) {
        memset(&g_xpkt[3], 0, 128u);
        const uint32_t nl = (uint32_t)strlen(kName);
        memcpy(&g_xpkt[3], kName, nl + 1u);
        snprintf((char *)&g_xpkt[3 + nl + 1u], 128u - nl - 1u, "%u 0 0", (unsigned)XFER_SEND_SIZE);
        int tries = 0;
        for (;;) {
            xfer_finalize_and_send(0, 128u);
            const int a = xfer_wait_ack(1500u);
            if (a == 1) break;
            if (a < 0 || ++tries >= 10) { ok = 0; break; }
        }
    }
    const uint16_t chunk = ymodem ? 1024u : 128u;
    uint32_t pos = 0;
    uint8_t number = 1u;
    while (ok && pos < XFER_SEND_SIZE) {
        const uint32_t n = (XFER_SEND_SIZE - pos < chunk) ? (XFER_SEND_SIZE - pos) : chunk;
        for (uint32_t i = 0; i < chunk; ++i)
            g_xpkt[3 + i] = (i < n) ? xfer_pattern(pos + i) : 0x1Au;
        int tries = 0;
        for (;;) {
            xfer_finalize_and_send(number, chunk);
            const int a = xfer_wait_ack(1500u);
            if (a == 1) break;
            if (a < 0 || ++tries >= 10) { ok = 0; break; }
        }
        pos += n;
        number = (uint8_t)(number + 1u);
    }
    if (ok) {
        int tries = 0;
        for (;;) {
            uart_send_byte(0x04u);
            const int a = xfer_wait_ack(1500u);
            if (a == 1) break;
            if (a < 0 || ++tries >= 10) { ok = 0; break; }
        }
    }
    if (ok && ymodem) {
        memset(&g_xpkt[3], 0, 128u);
        xfer_finalize_and_send(0, 128u);
    }
    if (ok) {
        char line[96];
        snprintf(line, sizeof(line), "[XFER] %s TX OK size=%u\r\n",
                 ymodem ? "YMODEM" : "XMODEM", (unsigned)XFER_SEND_SIZE);
        uart_send_str(line);
    } else {
        uart_send_str("[XFER] TX FAIL\r\n");
    }
}

static void xfer_receive_file(int ymodem)
{
    char name[48];
    uint32_t announced = 0;
    uint32_t received = 0;
    uint32_t stored = 0;
    uint16_t crc = 0;
    int headerDone = !ymodem;
    uint8_t expected = 1u;
    int ok = 1;
    int idle = 0;
    name[0] = '\0';

    uart_send_byte(0x43u); /* 'C'：CRC 模式握手 */
    for (;;) {
        uint8_t c;
        if (!xfer_getc(&c, 1000u)) {
            if (++idle > 30) { ok = 0; break; }
            uart_send_byte(0x43u);
            continue;
        }
        idle = 0;
        if (c == 0x04u) { /* EOT */
            uart_send_byte(0x06u);
            break;
        }
        if (c == 0x18u) {
            uint8_t c2;
            if (xfer_getc(&c2, 100u) && c2 == 0x18u) { ok = 0; break; }
            continue;
        }
        if (c != 0x01u && c != 0x02u)
            continue;
        const uint16_t len = (c == 0x01u) ? 128u : 1024u;
        uint32_t got = 0;
        while (got < (uint32_t)len + 4u) { /* blk inv data[len] crc[2] */
            if (!xfer_getc(&g_xpkt[got], 1000u)) break;
            ++got;
        }
        if (got < (uint32_t)len + 4u) { ok = 0; break; }
        const uint8_t blk = g_xpkt[0];
        const uint8_t inv = g_xpkt[1];
        const uint8_t *data = &g_xpkt[2];
        const uint16_t rxcrc = (uint16_t)(((uint16_t)data[len] << 8) | data[len + 1u]);
        const uint16_t calc = xfer_crc16_update(0, data, len);
        if ((uint8_t)(blk + inv) != 0xFFu || calc != rxcrc) {
            uart_send_byte(0x15u);
            continue;
        }
        if (ymodem && !headerDone) {
            if (blk != 0u) { uart_send_byte(0x15u); continue; }
            if (data[0] == 0u) {
                uart_send_byte(0x06u);
                break;
            }
            uint32_t i = 0;
            while (i < 47u && data[i] != 0u) { name[i] = (char)data[i]; ++i; }
            name[i] = '\0';
            const char *sz = (const char *)&data[i + 1u];
            unsigned long v = 0;
            while (*sz >= '0' && *sz <= '9') { v = v * 10u + (unsigned long)(*sz - '0'); ++sz; }
            announced = (uint32_t)v;
            headerDone = 1;
            expected = 1u;
            uart_send_byte(0x06u);
            uart_send_byte(0x43u);
            continue;
        }
        if (blk == expected) {
            uint32_t take = len;
            if (ymodem && announced > 0u) {
                if (stored >= announced) take = 0u;
                else if (take > announced - stored) take = announced - stored;
            }
            crc = xfer_crc16_update(crc, data, take);
            stored += take;
            received += len;
            expected = (uint8_t)(expected + 1u);
            uart_send_byte(0x06u);
        } else if (blk == (uint8_t)(expected - 1u)) {
            uart_send_byte(0x06u);
        } else {
            uart_send_byte(0x15u);
        }
    }
    if (ok) {
        char line[128];
        snprintf(line, sizeof(line), "[XFER] %s RX OK name=%s size=%u crc16=%04X\r\n",
                 ymodem ? "YMODEM" : "XMODEM",
                 (ymodem && name[0]) ? name : "xmodem",
                 (unsigned)stored, (unsigned)crc);
        uart_send_str(line);
    } else {
        uart_send_str("[XFER] RX FAIL\r\n");
    }
    (void)received;
}

/* ---------- Tasks ---------- */
static void rtt_task(void *arg)
{
    (void)arg;
    uint32_t n = 0;
    for (;;) {
        char buf[32];
        const unsigned r = SEGGER_RTT_Read(0, buf, sizeof(buf) - 1);
        if (r > 0) {
            buf[r] = '\0';
            SEGGER_RTT_printf(0, "[RX %u] %s\r\n", r, buf);
        }

        ++n;
        if (n % 17 == 0)
            SEGGER_RTT_printf(0, "[%u] [ERROR] RTT demo error line\r\n", (unsigned)n);
        else if (n % 7 == 0)
            SEGGER_RTT_printf(0, "[%u] [WARN] RTT demo warning line\r\n", (unsigned)n);
        else if (n % 5 == 0)
            SEGGER_RTT_printf(0, "[%u] [DEBUG] heap free = %u bytes\r\n", (unsigned)n, (unsigned)xPortGetFreeHeapSize());
        else
            SEGGER_RTT_printf(0, "[%u] [INFO] RTT tick %u ms\r\n", (unsigned)n, (unsigned)xTaskGetTickCount());

        vTaskDelay(pdMS_TO_TICKS(250));
    }
}

/* ---------- 数据绘图测试流：JustFloat 帧（3 个小端 float + 帧尾 00 00 80 7F） ---------- */
static void send_justfloat3(float a, float b, float c)
{
    float f[3];
    f[0] = a;
    f[1] = b;
    f[2] = c;
    const uint8_t *p = (const uint8_t *)f;
    for (uint32_t i = 0; i < 12u; ++i)
        uart_send_byte(p[i]);
    uart_send_byte(0x00u);
    uart_send_byte(0x00u);
    uart_send_byte(0x80u);
    uart_send_byte(0x7Fu);
}

static void uart_task(void *arg)
{
    (void)arg;
    uint32_t n = 0;
    char cmd[16];
    int cmdLen = 0;
    int streamMode = 0; /* 0 普通日志；1 FireWater 3 通道；2 JustFloat 3 通道 */
    float phase = 0.0f;
    TickType_t streamTick = 0;
    TickType_t last = xTaskGetTickCount();
    for (;;) {
        /* 回显收到的字节（中断环形缓冲），并识别文件传输 / 绘图数据流命令 */
        while (g_rx_tail != g_rx_head) {
            const uint8_t b = g_rx_buf[g_rx_tail];
            g_rx_tail = (uint16_t)((g_rx_tail + 1u) % sizeof(g_rx_buf));
            if (streamMode == 0)
                uart_send_byte(b);
            if (b == '\n') {
                while (cmdLen > 0 && (cmd[cmdLen - 1] == '\r' || cmd[cmdLen - 1] == ' '))
                    cmdLen--;
                cmd[cmdLen] = '\0';
                if (strcmp(cmd, "yrx") == 0)
                    xfer_receive_file(1);
                else if (strcmp(cmd, "xrx") == 0)
                    xfer_receive_file(0);
                else if (strcmp(cmd, "ytx") == 0)
                    xfer_send_file(1);
                else if (strcmp(cmd, "xtx") == 0)
                    xfer_send_file(0);
                else if (strcmp(cmd, "fw") == 0) {
                    streamMode = 1;
                    phase = 0.0f;
                    streamTick = xTaskGetTickCount();
                } else if (strcmp(cmd, "jf") == 0) {
                    streamMode = 2;
                    phase = 0.0f;
                    streamTick = xTaskGetTickCount();
                } else if (strcmp(cmd, "stop") == 0) {
                    streamMode = 0;
                }
                cmdLen = 0;
            } else if (b >= 0x20u && b < 0x7Fu) {
                if (cmdLen < (int)sizeof(cmd) - 1)
                    cmd[cmdLen++] = (char)b;
                else
                    cmdLen = 0;
            } else if (b != '\r') {
                cmdLen = 0;
            }
        }

        const TickType_t now = xTaskGetTickCount();
        if (streamMode != 0 && (now - streamTick) >= pdMS_TO_TICKS(20)) {
            streamTick = now;
            phase += 0.18f;
            if (phase > 1000.0f)
                phase = 0.0f;
            const float v0 = 25.0f + 2.5f * sinf(phase);
            const float v1 = 52.0f + 8.0f * cosf(phase * 1.3f);
            const float v2 = 3.3f + 0.08f * sinf(phase * 2.1f);
            if (streamMode == 1) {
                char line[64];
                snprintf(line, sizeof(line), "wave:%.3f,%.3f,%.3f\n", (double)v0, (double)v1, (double)v2);
                uart_send_str(line);
            } else {
                send_justfloat3(v0, v1, v2);
            }
        }
        if (streamMode == 0 && (now - last) >= pdMS_TO_TICKS(200)) {
            last = now;
            ++n;
            if (n % 3 == 0) {
                uart_send_str("AT+GMR\r\n");
            } else {
                char line[64];
                snprintf(line, sizeof(line), "LBView UART #%lu 115200 8N1\r\n", (unsigned long)n);
                uart_send_str(line);
            }
        }
        vTaskDelay(pdMS_TO_TICKS(streamMode != 0 ? 2 : 5));
    }
}

static void sensor_task(void *arg)
{
    (void)arg;
    for (;;) {
        busy_wait_ms(5);
        vTaskDelay(pdMS_TO_TICKS(15));
    }
}

static void comm_task(void *arg)
{
    (void)arg;
    for (;;) {
        busy_wait_ms(6);
        vTaskDelay(pdMS_TO_TICKS(40));
    }
}

static void led_task(void *arg)
{
    (void)arg;
    uint32_t count = 0;
    for (;;) {
        busy_wait_ms(2);
        if (++count % 50 == 0) {
            if (GPIO_ReadOutputDataBit(GPIOC, GPIO_Pin_13))
                GPIO_ResetBits(GPIOC, GPIO_Pin_13);
            else
                GPIO_SetBits(GPIOC, GPIO_Pin_13);
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

int main(void)
{
    dwt_init();
    gpio_init();
    pattern_gpio_init();
    pwm_init();
    uart_init();

    SEGGER_RTT_Init();
    SEGGER_SYSVIEW_Conf();

    xTaskCreate(rtt_task, "RTT_Task", 256, NULL, 2, NULL);
    xTaskCreate(uart_task, "UART_Task", 384, NULL, 2, NULL);
    xTaskCreate(pattern_task, "Pattern_Task", 384, NULL, 3, NULL);
    xTaskCreate(sensor_task, "Sensor_Task", 128, NULL, 2, NULL);
    xTaskCreate(comm_task, "Comm_Task", 128, NULL, 2, NULL);
    xTaskCreate(led_task, "LED_Task", 128, NULL, 1, NULL);

    vTaskStartScheduler();

    for (;;) {
    }
}
