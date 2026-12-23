/*
 * log_task.c
 * UART4 日志任务：通过队列集中发送业务日志，周期输出系统、CAN 和网络状态。
 */
#include "log_task.h"
#include "usart.h"
#include "usbd_cdc_if.h"
#include "cmsis_os2.h"
#include "FreeRTOS.h"
#include "task.h"
#include "can_task.h"
#include "net_task.h"
#include "key_scan.h"
#include "storage_test.h"
#include <stdarg.h>
#include <stdio.h>

typedef struct {
  /* 保留提交日志的时刻，而不是 UART 真正开始发送的时刻。 */
  uint32_t time;
  /* 定长存储确保队列持有数据副本，不引用调用任务的临时内存。 */
  char text[LOG_LINE_BYTES];
} LogMessage;
LogStats g_logStats = {0};
static osMessageQueueId_t logQueue;

/* 多个业务任务都可能提交日志，用短临界区保护丢弃计数的递增。 */
static void CountDrop(void)
{
  taskENTER_CRITICAL(); ++g_logStats.dropped; taskEXIT_CRITICAL();
}
/* 复制整条日志到队列，等待时间为零；队列满时丢弃，不等待 UART。 */
static int Enqueue(LogMessage *message)
{
  if (osMessageQueuePut(logQueue, message, 0, 0) != osOK) { CountDrop(); return 0; }
  taskENTER_CRITICAL(); ++g_logStats.queued; taskEXIT_CRITICAL();
  return 1;
}
/* 业务任务提交普通字符串：记录调用时刻，复制到定长缓冲并自动截断。 */
int Log_Write(const char *text)
{
  LogMessage message = {0};
  uint32_t i = 0;
  if (!text || !logQueue || __get_IPSR()) return 0;
  message.time = HAL_GetTick();
  while (i < sizeof(message.text) - 1U && text[i]) {
    message.text[i] = text[i]; ++i;
  }
  return Enqueue(&message);
}
/* 业务任务提交格式化日志：格式化在调用任务中完成，需要给调用者预留足够的栈。 */
int Log_Printf(const char *format, ...)
{
  LogMessage message = {0};
  va_list args;
  int result;
  if (!format || !logQueue || __get_IPSR()) return 0;
  message.time = HAL_GetTick();
  va_start(args, format);
  result = vsnprintf(message.text, sizeof(message.text), format, args);
  va_end(args);
  if (result < 0) { CountDrop(); return 0; }
  return Enqueue(&message);
}
/* 仅由日志任务调用：增加毫秒时间戳和换行，通过 UART4 限时发送。 */
/* Busy retries are bounded; disconnected USB fails immediately.
 * CDC_Transmit_FS owns a copy, so this task may reuse its stack buffer. */
static void SendUsb(uint8_t *line, uint16_t length)
{
#if LOG_USB_ENABLED
  uint32_t start = HAL_GetTick();
  uint8_t result;
  do {
    result = CDC_Transmit_FS(line, length);
    if (result != USBD_BUSY) break;
    if ((uint32_t)(HAL_GetTick() - start) >= LOG_USB_TIMEOUT_MS) break;
    osDelay(1U);
  } while (1);
  if (result == USBD_OK) ++g_logStats.usbQueued;
  else ++g_logStats.usbErrors;
#else
  (void)line; (void)length;
#endif
}
static void Send(uint32_t time, const char *text)
{
  char line[LOG_LINE_BYTES + 24U];
  int length = snprintf(line, sizeof(line), "[%lu ms] %s\r\n", (unsigned long)time, text);
  if (length < 0) { ++g_logStats.txErrors; return; }
  if ((unsigned)length >= sizeof(line)) length = sizeof(line) - 1U;
  if (HAL_UART_Transmit(&huart4, (uint8_t *)line, (uint16_t)length,
                        LOG_UART_TIMEOUT_MS) == HAL_OK) ++g_logStats.sent;
  else ++g_logStats.txErrors;
  SendUsb((uint8_t *)line, (uint16_t)length);
}
/* 读取各任务的诊断快照，不清除按键事件；不同字段不保证取自同一调度时刻。 */
static void Report(uint32_t now)
{
  char text[LOG_LINE_BYTES];
  uint8_t state = 0, events = 0;
  for (uint32_t i = 0; i < KEY_COUNT; ++i) {
    if (g_keys.state[i]) state |= (uint8_t)(1U << i);
    if (g_keys.flag[i]) events |= (uint8_t)(1U << i);
  }
  snprintf(text, sizeof(text), "SYS tasks=%lu heap=%lu key_state=0x%02X key_event=0x%02X log_drop=%lu uart_err=%lu usb_err=%lu",
           (unsigned long)uxTaskGetNumberOfTasks(), (unsigned long)xPortGetFreeHeapSize(),
           (unsigned)state, (unsigned)events, (unsigned long)g_logStats.dropped,
           (unsigned long)g_logStats.txErrors, (unsigned long)g_logStats.usbErrors);
  Send(now, text);
  snprintf(text, sizeof(text), "CAN queued=%lu/%lu drop=%lu/%lu busoff=%lu/%lu",
           (unsigned long)g_canHeartbeat.queued[0], (unsigned long)g_canHeartbeat.queued[1],
           (unsigned long)g_canHeartbeat.dropped[0], (unsigned long)g_canHeartbeat.dropped[1],
           (unsigned long)g_canHeartbeat.busOff[0], (unsigned long)g_canHeartbeat.busOff[1]);
  Send(now, text);
  snprintf(text, sizeof(text), "NET chip=%u link=%u tcp=%u udp_tx=%lu tcp_tx=%lu init_err=%lu tx_err=%lu rx_err=%lu",
           (unsigned)g_netStats.chipReady, (unsigned)g_netStats.linkUp,
           (unsigned)g_netStats.tcpConnected, (unsigned long)g_netStats.udpTx,
           (unsigned long)g_netStats.tcpTx, (unsigned long)g_netStats.initFailures,
           (unsigned long)g_netStats.txErrors, (unsigned long)g_netStats.rxErrors);
  Send(now, text);
}
/* 日志主循环：启动时输出一轮状态，随后处理队列并每秒报告；限时等待防止空转。 */
static void Log_Task(void *argument)
{
  LogMessage message;
  uint32_t lastStatus = HAL_GetTick();
  const uint32_t waitTicks = (osKernelGetTickFreq() + 99U) / 100U;
  (void)argument;
  Send(lastStatus, "BOOT USB CDC + UART4 logger ready, UART4 115200 8N1");
#if !defined(OTA_APP)
  StorageTest_Run();
#endif
  Report(lastStatus);
  for (;;) {
    if (osMessageQueueGet(logQueue, &message, NULL, waitTicks) == osOK)
      Send(message.time, message.text);
    uint32_t now = HAL_GetTick();
    if (LOG_STATUS_MS && (uint32_t)(now - lastStatus) >= LOG_STATUS_MS) {
      Report(now); lastStatus = now;
    }
  }
}
/* 先创建日志队列，再创建低优先级发送任务；应在业务任务提交日志之前调用。 */
void Log_CreateTask(void)
{
  static const osThreadAttr_t attributes = {
    .name = "logTask", .stack_size = 2048U, .priority = osPriorityLow
  };
  logQueue = osMessageQueueNew(LOG_QUEUE_DEPTH, sizeof(LogMessage), NULL);
  if (!logQueue || !osThreadNew(Log_Task, NULL, &attributes)) Error_Handler();
}
