/*
 * net_protocol.h
 * 处理已校验的完整请求；回显保留数据，状态查询要求空负载，未知命令返回错误码。
 */
#ifndef NET_PROTOCOL_H
#define NET_PROTOCOL_H
#include <stdint.h>
#include "net_config.h"
#define NET_HEADER_SIZE 8U
#define NET_FRAME_MAX (NET_HEADER_SIZE + NET_MAX_PAYLOAD)
#define NET_CMD_ECHO 0x01U
#define NET_CMD_STATUS 0x02U
#define NET_MSG_STATUS 0x82U

/* 帧格式：AA 55、版本 1、类型、序号（大端 16 位）、负载长度（大端 16 位）、负载。 */
uint16_t NetProtocol_Pack(uint8_t *out, uint8_t type, uint16_t sequence,
                          const uint8_t *payload, uint16_t length);
/* 返回 0 表示数据不完整，-1 表示非法，正数表示第一帧的总长度。 */
int32_t NetProtocol_FrameSize(const uint8_t *data, uint16_t available);
/* 输入须先通过 FrameSize 校验；返回应答长度，为 0 时无需应答。 */
uint16_t NetProtocol_Reply(const uint8_t *frame, uint8_t *out);
/* 生成类型 0x82 的状态报文，输出缓冲至少容纳 NET_FRAME_MAX 字节。 */
uint16_t NetProtocol_Status(uint8_t *out, uint16_t sequence);
#endif
