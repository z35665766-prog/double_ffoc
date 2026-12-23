/*
 * log_task.h
 * 先创建日志队列，再创建低优先级发送任务；应在业务任务提交日志之前调用。
 */
#ifndef LOG_TASK_H
#define LOG_TASK_H
#include <stdint.h>
/* USB reserved for VOFA; logs remain on UART4. */
#define LOG_USB_ENABLED 0U

#define LOG_LINE_BYTES 160U       /* 每条消息的缓冲大小，包含末尾字符串结束符 */
#define LOG_QUEUE_DEPTH 8U        /* 队列最多保存的业务日志条数 */
#define LOG_STATUS_MS 1000U       /* 系统状态打印间隔，单位毫秒；0 关闭周期打印 */
#define LOG_UART_TIMEOUT_MS 30U   /* 单条 UART4 发送超时，单位毫秒 */

#define LOG_USB_TIMEOUT_MS 30U    /* USB busy retry timeout in milliseconds. */

typedef struct {
  /* 业务日志入队数、全部成功发送行数、业务日志丢弃数、格式化/串口发送错误数。 */
  volatile uint32_t queued, sent, dropped, txErrors;
  /* Accepted USB submissions (not host receipts), and failed submissions. */
  volatile uint32_t usbQueued, usbErrors;
} LogStats;
extern LogStats g_logStats;
/* 在其他业务任务提交日志之前创建队列及日志任务，UART4 应已完成初始化。 */
void Log_CreateTask(void);
/* 仅限任务上下文，须先创建日志任务；入队不等待，调用者无需添加回车换行。
 * 成功入队返回 1，参数非法或队列满返回 0；格式化接口的调用者建议至少分配 1 KB 栈。
 * 超长日志会截断；小栈任务应避免浮点格式化。 */
int Log_Write(const char *text);
int Log_Printf(const char *format, ...);
#endif
