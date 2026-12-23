#ifndef OTA_SHA256_H
#define OTA_SHA256_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
  uint32_t state[8];
  uint32_t total;
  uint8_t block[64];
} OtaSha256;

void OtaSha256_Init(OtaSha256 *sha);
void OtaSha256_Update(OtaSha256 *sha, const uint8_t *data, size_t length);
void OtaSha256_Final(OtaSha256 *sha, uint8_t digest[32]);

#endif
