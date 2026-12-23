/*
 * net_task.h
 * 创建发送队列和网络任务；只有该任务可直接调用 W5500 与官方 Socket 接口。
 */
#ifndef NET_TASK_H
#define NET_TASK_H
#include <stdint.h>
typedef struct {
  /* 初始化失败、收发错误和发送计数；TCP 发送计数指已提交硬件，不代表应用应答。 */
  volatile uint32_t initFailures, txErrors, rxErrors, udpTx, tcpTx;
  /* 芯片就绪、物理链路连通、TCP 连接建立，三个条件分别独立判断。 */
  volatile uint8_t chipReady, linkUp, tcpConnected;
} NetStats;
extern NetStats g_netStats;
/* 创建 UDP 队列和独占 W5500 的网络任务，其他任务通过 Net_SendUdp 提交数据。 */
void Net_CreateTask(void);
/* 仅限任务调用，复制负载；成功入队返回 1，队列满、参数非法或离线返回 0。 */
int Net_SendUdp(uint8_t type, uint16_t sequence, const void *payload, uint16_t length);
/* Task-only: queue a raw FireWater line to NET_UDP_TELEMETRY_PORT.
 * Copies data; returns 0 if offline, invalid, or queue full. */
int Net_SendTelemetry(const void *data, uint16_t length);
#endif
