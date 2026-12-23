/*
 * can_task.h
 * 创建 CAN 任务；发送帧采用经典 CAN 格式，实际波特率由 fdcan.c 的时序决定。
 */
#ifndef CAN_TASK_H
#define CAN_TASK_H

#include <stdint.h>

typedef struct {
  volatile uint32_t queued[2]; /* 成功提交到发送 FIFO 的次数，不代表总线 ACK 或对端接收。 */
  volatile uint32_t dropped[2]; /* 各路 FIFO 满、提交失败或恢复失败时跳过心跳的次数。 */
  volatile uint32_t busOff[2];  /* 各路发现总线关闭并尝试恢复的次数，下标 0/1 对应 CAN1/2。 */
} CanHeartbeatStats;

extern CanHeartbeatStats g_canHeartbeat;
/* 创建双路心跳任务，必须先完成两路 FDCAN 及公共时钟初始化。 */
void Can_CreateTask(void);

#endif
