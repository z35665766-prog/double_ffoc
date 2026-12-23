#ifndef MT6816_H
#define MT6816_H

#include <stddef.h>
#include <stdint.h>
#include "cmsis_os2.h"

/* FireWater 子串的缓冲大小，含字符串结束符。 */
#define MT6816_TELEMETRY_BYTES 36U
#define MT6816_SAMPLE_HZ 10000U

/* SPI2 和日志任务初始化后，创建编码器采样任务。 */
void MT6816_CreateTask(void);
void MT6816_OnTimerTick(void);
/* Raw mechanical angle, or UINT16_MAX if the read is invalid. */
uint16_t MT6816_CaptureAngle(void);
uint16_t MT6816_LatestAngle(void);
void MT6816_SetAngleListener(osThreadId_t thread, uint32_t flag);
/* 在任务中调用，将最新样本写为 4 个逗号分隔字段，不含换行。
 * I36 原始角度，I37 机械角度（度），I38 弱磁标志，
 * I39 机械转速（RPM）。不可用字段输出 nan。 */
void MT6816_FormatTelemetry(char *text, size_t capacity);

#endif
