/*
 * net_task.c
 * W5500 网络任务：独占芯片和 Socket，管理 UDP 上报、TCP 服务端及断线恢复。
 */
#include "net_task.h"
#include "net_protocol.h"
#include "ota_task.h"
#include "storage_test.h"
#include "commutation_log.h"
#include "w5500_port.h"
#include "cmsis_os2.h"
#include "main.h"
#include "socket.h"
#include <string.h>

#define UDP_SOCKET 0
#define TCP_SOCKET 1
typedef struct {
  uint8_t ip[4];
  uint16_t port, length;
  uint8_t data[NET_FRAME_MAX];
} UdpPacket;
NetStats g_netStats = {0};
static osMessageQueueId_t txQueue;
static const uint8_t peerIp[4] = NET_UDP_PEER_IP;
/* 大缓冲放在静态 RAM，避免占用网络任务栈；TCP 接收缓冲可保存多帧。 */
static uint8_t udpRx[2048], tcpRx[NET_FRAME_MAX * 2], tcpTx[NET_FRAME_MAX];
static uint16_t tcpUsed, tcpLength, tcpOffset;
static uint32_t tcpActivity, udpStarted;
static uint8_t udpBusy;

/* 把毫秒换算为内核节拍并向上取整，让出 CPU，而不是忙等待。 */
static void SleepMs(uint32_t ms)
{
  osDelay((ms * osKernelGetTickFreq() + 999U) / 1000U);
}
/* 将完整 UDP 应答及目标地址复制入队；调用者可立即复用自己的发送缓冲。 */
static int QueueUdp(const uint8_t *frame, uint16_t length, const uint8_t *ip, uint16_t port)
{
  UdpPacket packet;
  if (!length || length > NET_FRAME_MAX || !txQueue) return 0;
  memcpy(packet.ip, ip, 4); packet.port = port; packet.length = length;
  memcpy(packet.data, frame, length);
  return osMessageQueuePut(txQueue, &packet, 0, 0) == osOK;
}

int Net_SendTelemetry(const void *data, uint16_t length)
{
  if (!NET_UDP_ENABLE || !g_netStats.linkUp || !data) return 0;
  return QueueUdp((const uint8_t *)data, length, peerIp, NET_UDP_TELEMETRY_PORT);
}
/* 供其他任务调用的 UDP 接口：按统一协议组帧后投递；离线、参数非法或队列满返回 0。 */
int Net_SendUdp(uint8_t type, uint16_t sequence, const void *payload, uint16_t length)
{
  UdpPacket packet = {0};
  if (!NET_UDP_ENABLE || !g_netStats.linkUp) return 0;
  packet.length = NetProtocol_Pack(packet.data, type, sequence, payload, length);
  if (!packet.length) return 0;
  memcpy(packet.ip, peerIp, sizeof(packet.ip)); packet.port = NET_UDP_PEER_PORT;
  return osMessageQueuePut(txQueue, &packet, 0, 0) == osOK;
}
/* 断线或重新初始化时清除半包、待发状态及旧队列，避免恢复后发送过期数据。 */
static void ResetStreams(void)
{
#if defined(OTA_APP)
  Ota_ResetSession();
#endif
  tcpUsed = tcpLength = tcpOffset = 0;
  udpBusy = 0;
  g_netStats.tcpConnected = 0;
  osMessageQueueReset(txQueue);
}
/* UDP 状态机：每轮最多处理一个接收包和一项发送进度，不在 ARP 应答期间阻塞。 */
static void PollUdp(uint32_t now)
{
  UdpPacket packet;
  uint8_t ip[4], ir;
  uint16_t port, remaining = 0;
  int32_t received;
  if (getSn_SR(UDP_SOCKET) != SOCK_UDP) {
    udpBusy = 0;
    socket(UDP_SOCKET, Sn_MR_UDP, NET_UDP_LOCAL_PORT, SF_IO_NONBLOCK);
    return;
  }
  /* UDP 一个数据报必须恰好包含一帧；超长残包通过关闭 Socket 丢弃。 */
  if (getSn_RX_RSR(UDP_SOCKET)) {
    received = recvfrom(UDP_SOCKET, udpRx, sizeof(udpRx), ip, &port);
    getsockopt(UDP_SOCKET, SO_REMAINSIZE, &remaining);
    if (remaining) { close(UDP_SOCKET); ++g_netStats.rxErrors; return; }
    if (received > 0 && NetProtocol_FrameSize(udpRx, (uint16_t)received) == received) {
      uint16_t length = NetProtocol_Reply(udpRx, packet.data);
      if (length && !QueueUdp(packet.data, length, ip, port)) ++g_netStats.txErrors;
    } else ++g_netStats.rxErrors;
  }
  /* 在后续轮询检查 SENDOK/超时，等待时不阻塞其他网络处理。 */
  if (udpBusy) {
    ir = getSn_IR(UDP_SOCKET);
    if (ir & Sn_IR_SENDOK) { setSn_IR(UDP_SOCKET, Sn_IR_SENDOK); udpBusy = 0; ++g_netStats.udpTx; }
    else if ((ir & Sn_IR_TIMEOUT) || (uint32_t)(now - udpStarted) >= NET_SEND_TIMEOUT_MS) {
      close(UDP_SOCKET); udpBusy = 0; ++g_netStats.txErrors;
      return;
    } else return;
  }
  if (osMessageQueueGet(txQueue, &packet, NULL, 0) == osOK) {
    if (getSn_TX_FSR(UDP_SOCKET) < packet.length) { ++g_netStats.txErrors; return; }
    /* 异步 UDP 发送：官方 sendto() 即使设为非阻塞，仍会等待 ARP 或发送完成，因此此处直接提交发送命令。 */
    setSn_DIPR(UDP_SOCKET, packet.ip); setSn_DPORT(UDP_SOCKET, packet.port);
    setSn_IR(UDP_SOCKET, Sn_IR_SENDOK | Sn_IR_TIMEOUT);
    wiz_send_data(UDP_SOCKET, packet.data, packet.length);
    setSn_CR(UDP_SOCKET, Sn_CR_SEND);
    udpStarted = now; udpBusy = 1;
  }
}
/* 关闭当前 TCP 连接并清空解析状态，后续轮询会重新打开监听 Socket。 */
static void DropTcp(void)
{
#if defined(OTA_APP)
  Ota_ResetSession();
#endif
  close(TCP_SOCKET);
  tcpUsed = tcpLength = tcpOffset = 0;
  g_netStats.tcpConnected = 0;
}
/* TCP 服务端状态机：处理监听、连接、部分发送及拆包粘包；每轮解析至多一帧。 */
static void PollTcp(uint32_t now)
{
  uint8_t state = getSn_SR(TCP_SOCKET);
  int32_t count, size;
  g_netStats.tcpConnected = state == SOCK_ESTABLISHED;
  if (state == SOCK_CLOSED) {
#if defined(OTA_APP)
    Ota_ResetSession();
#endif
    tcpUsed = tcpLength = tcpOffset = 0;
    socket(TCP_SOCKET, Sn_MR_TCP, NET_TCP_PORT, SF_IO_NONBLOCK);
    tcpActivity = now; return;
  }
  if (state == SOCK_INIT) { listen(TCP_SOCKET); return; }
  if (state != SOCK_ESTABLISHED && state != SOCK_CLOSE_WAIT) return;
  if (getSn_IR(TCP_SOCKET) & Sn_IR_CON) {
    setSn_IR(TCP_SOCKET, Sn_IR_CON); tcpActivity = now;
  }
  if ((uint32_t)(now - tcpActivity) >= NET_TCP_IDLE_MS) { DropTcp(); return; }
  /* 先发送待回复帧，记录已接受的字节数；send 返回 0 表示稍后重试。 */
  if (tcpLength) {
    count = send(TCP_SOCKET, tcpTx + tcpOffset, tcpLength - tcpOffset);
    if (count > 0) {
      tcpOffset += (uint16_t)count; tcpActivity = now;
      if (tcpOffset == tcpLength) { tcpOffset = tcpLength = 0; ++g_netStats.tcpTx; }
    } else if (count < 0) { ++g_netStats.txErrors; DropTcp(); }
    return;
  }
  if (getSn_RX_RSR(TCP_SOCKET) && tcpUsed < sizeof(tcpRx)) {
    count = recv(TCP_SOCKET, tcpRx + tcpUsed, sizeof(tcpRx) - tcpUsed);
    if (count > 0) { tcpUsed += (uint16_t)count; tcpActivity = now; }
    else if (count < 0) { DropTcp(); return; }
  }
  /* 半包继续累积；完整帧处理后移走已消费数据，留下粘连的下一帧。 */
  size = NetProtocol_FrameSize(tcpRx, tcpUsed);
  if (size < 0) { ++g_netStats.rxErrors; DropTcp(); return; }
  if (size > 0) {
#if defined(OTA_APP)
    if (tcpRx[3] >= 0x10U && tcpRx[3] <= 0x18U)
      tcpLength = Ota_TcpReply(tcpRx, tcpTx);
    else
#endif
    tcpLength = NetProtocol_Reply(tcpRx, tcpTx);
    tcpActivity = HAL_GetTick();
    tcpUsed -= (uint16_t)size;
    memmove(tcpRx, tcpRx + size, tcpUsed);
  } else if (state == SOCK_CLOSE_WAIT && !getSn_RX_RSR(TCP_SOCKET) &&
             getSn_TX_FSR(TCP_SOCKET) == getSn_TxMAX(TCP_SOCKET)) DropTcp();
}
/* 网络任务入口：初始化静态地址，检查链路，轮询两个 Socket，并按宏指定周期上报状态。 */
static void Net_Task(void *argument)
{
  wiz_NetInfo info = { .mac = NET_MAC, .ip = NET_IP, .sn = NET_MASK,
                      .gw = NET_GATEWAY, .dns = NET_DNS, .dhcp = NETINFO_STATIC };
  uint32_t lastStatus = 0;
  uint16_t sequence = 0;
  uint8_t frame[NET_FRAME_MAX], wasLink = 0;
  (void)argument;
#if defined(OTA_APP)
  StorageTest_Run(); /* OTA and the boot storage check share SPI1 in this task. */
  Ota_Init();
#endif
  for (;;) {
#if defined(OTA_APP)
    Ota_Poll(HAL_GetTick());
#endif
    CommutationLog_Poll();
    /* 芯片不存在或初始化失败时周期重试，不能使其他业务任务停机。 */
    if (!g_netStats.chipReady) {
      if (!W5500_PortInit()) { ++g_netStats.initFailures; SleepMs(NET_RETRY_MS); continue; }
      wizchip_setnetinfo(&info);
      g_netStats.chipReady = 1; ResetStreams(); wasLink = 0;
    }
    g_netStats.linkUp = W5500_LinkUp();
    if (g_netStats.linkUp) {
      uint32_t now = HAL_GetTick();
      if (NET_UDP_ENABLE) PollUdp(now);
      if (NET_TCP_ENABLE) PollTcp(now);
      if (NET_UDP_ENABLE && NET_STATUS_MS && (uint32_t)(now - lastStatus) >= NET_STATUS_MS) {
        uint16_t length = NetProtocol_Status(frame, sequence++);
        if (!QueueUdp(frame, length, peerIp, NET_UDP_PEER_PORT)) ++g_netStats.txErrors;
        lastStatus = now;
      }
    /* 链路由有变无时清理旧连接和队列，恢复后重新打开 Socket。 */
    } else if (wasLink) {
      close(UDP_SOCKET); close(TCP_SOCKET); ResetStreams();
    }
    wasLink = g_netStats.linkUp;
    if (W5500_PortFault()) {
      g_netStats.chipReady = g_netStats.linkUp = 0;
      ResetStreams(); SleepMs(NET_RETRY_MS);
    }
    SleepMs(NET_POLL_MS);
  }
}
/* 创建发送队列和网络任务；只有该任务可直接调用 W5500 与官方 Socket 接口。 */
void Net_CreateTask(void)
{
  static const osThreadAttr_t attributes = {
    .name = "netTask", .stack_size = 3072U, .priority = osPriorityBelowNormal
  };
  txQueue = osMessageQueueNew(NET_TX_QUEUE_DEPTH, sizeof(UdpPacket), NULL);
  if (!txQueue || !osThreadNew(Net_Task, NULL, &attributes)) Error_Handler();
}
