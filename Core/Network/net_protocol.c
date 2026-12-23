/*
 * net_protocol.c
 * 网络应用协议：统一帧格式、长度校验、回显和状态应答；多字节整数采用大端序。
 */
#include "net_protocol.h"
#include "main.h"
#include "key_scan.h"
#include "can_task.h"
#include <string.h>

/* 读取网络字节序的 16 位整数，避免依赖 CPU 字节序或结构体内存布局。 */
static uint16_t Read16(const uint8_t *p) { return ((uint16_t)p[0] << 8) | p[1]; }
/* 将 32 位数值按最高字节在前写入报文。 */
static void Write32(uint8_t *p, uint32_t value)
{
  for (uint32_t i = 0; i < 4; ++i) p[i] = (uint8_t)(value >> (24U - i * 8U));
}
/* 组装一帧：调用者提供至少 NET_FRAME_MAX 字节缓冲；失败返回 0，成功返回总长度。 */
uint16_t NetProtocol_Pack(uint8_t *out, uint8_t type, uint16_t sequence,
                          const uint8_t *payload, uint16_t length)
{
  if (length > NET_MAX_PAYLOAD || (length && payload == NULL)) return 0;
  out[0] = 0xaa; out[1] = 0x55; out[2] = 1; out[3] = type;
  out[4] = (uint8_t)(sequence >> 8); out[5] = (uint8_t)sequence;
  out[6] = (uint8_t)(length >> 8); out[7] = (uint8_t)length;
  if (length) memcpy(out + NET_HEADER_SIZE, payload, length);
  return NET_HEADER_SIZE + length;
}
/* 校验帧头并判断是否收到完整帧；TCP 可保留后续多余字节继续解析。 */
int32_t NetProtocol_FrameSize(const uint8_t *data, uint16_t available)
{
  uint16_t length;
  if (available < NET_HEADER_SIZE) return 0;
  if (data[0] != 0xaa || data[1] != 0x55 || data[2] != 1) return -1;
  length = Read16(data + 6);
  if (length > NET_MAX_PAYLOAD) return -1;
  return available < NET_HEADER_SIZE + length ? 0 : NET_HEADER_SIZE + length;
}
/* 组装 30 字节状态快照：运行时间、按键位图及两路 CAN 统计；不消费按键事件。 */
uint16_t NetProtocol_Status(uint8_t *out, uint16_t sequence)
{
  /* 负载布局：时间 4 字节、按键状态/事件各 1 字节、CAN 统计共 24 字节。 */
  uint8_t payload[30] = {0};
  Write32(payload, HAL_GetTick());
  for (uint32_t i = 0; i < KEY_COUNT; ++i) {
    if (g_keys.state[i]) payload[4] |= (uint8_t)(1U << i);
    if (g_keys.flag[i]) payload[5] |= (uint8_t)(1U << i);
  }
  for (uint32_t i = 0; i < 2; ++i) {
    Write32(payload + 6 + i * 4, g_canHeartbeat.queued[i]);
    Write32(payload + 14 + i * 4, g_canHeartbeat.dropped[i]);
    Write32(payload + 22 + i * 4, g_canHeartbeat.busOff[i]);
  }
  return NetProtocol_Pack(out, NET_MSG_STATUS, sequence, payload, sizeof(payload));
}
/* 处理已校验的完整请求；回显保留数据，状态查询要求空负载，未知命令返回错误码。 */
uint16_t NetProtocol_Reply(const uint8_t *frame, uint8_t *out)
{
  uint16_t sequence = Read16(frame + 4);
  uint8_t error = 1; /* 命令不支持，或命令负载长度非法。 */
  if (frame[3] == NET_CMD_ECHO)
    return NetProtocol_Pack(out, 0x81, sequence, frame + NET_HEADER_SIZE, Read16(frame + 6));
  if (frame[3] == NET_CMD_STATUS && Read16(frame + 6) == 0)
    return NetProtocol_Status(out, sequence);
  if (frame[3] & 0x80U) return 0; /* 不再应答响应帧或状态广播，防止两个设备互相回复形成循环。 */
  return NetProtocol_Pack(out, 0xff, sequence, &error, 1);
}
