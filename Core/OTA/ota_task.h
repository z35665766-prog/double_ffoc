#ifndef OTA_TASK_H
#define OTA_TASK_H

#include <stdint.h>

#if defined(OTA_APP)
void Ota_Init(void);
void Ota_Poll(uint32_t now);
void Ota_ResetSession(void);
uint16_t Ota_TcpReply(const uint8_t *frame, uint8_t *out);
#endif

#endif
