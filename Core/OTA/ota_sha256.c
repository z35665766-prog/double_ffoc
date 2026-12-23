#include "ota_sha256.h"
#include <string.h>

/* FIPS 180-4 SHA-256. The OTA image length is bounded to 256 KiB. */
static const uint32_t constants[64] = {
  0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
  0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
  0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
  0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
  0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
  0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
  0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
  0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2
};

static uint32_t Rotate(uint32_t word, unsigned bits)
{
  return (word >> bits) | (word << (32U - bits));
}

static void Transform(OtaSha256 *sha)
{
  uint32_t w[64];
  for (unsigned i = 0; i < 16U; ++i) {
    const uint8_t *p = &sha->block[i * 4U];
    w[i] = ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
  }
  for (unsigned i = 16; i < 64U; ++i) {
    uint32_t x = w[i - 15], y = w[i - 2];
    w[i] = w[i - 16] + (Rotate(x, 7) ^ Rotate(x, 18) ^ (x >> 3)) + w[i - 7] +
           (Rotate(y, 17) ^ Rotate(y, 19) ^ (y >> 10));
  }
  uint32_t a = sha->state[0], b = sha->state[1], c = sha->state[2], d = sha->state[3];
  uint32_t e = sha->state[4], f = sha->state[5], g = sha->state[6], h = sha->state[7];
  for (unsigned i = 0; i < 64U; ++i) {
    uint32_t t1 = h + (Rotate(e, 6) ^ Rotate(e, 11) ^ Rotate(e, 25)) +
                  ((e & f) ^ (~e & g)) + constants[i] + w[i];
    uint32_t t2 = (Rotate(a, 2) ^ Rotate(a, 13) ^ Rotate(a, 22)) +
                  ((a & b) ^ (a & c) ^ (b & c));
    h = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
  }
  sha->state[0] += a; sha->state[1] += b; sha->state[2] += c; sha->state[3] += d;
  sha->state[4] += e; sha->state[5] += f; sha->state[6] += g; sha->state[7] += h;
}

void OtaSha256_Init(OtaSha256 *sha)
{
  static const uint32_t initial[] = {
    0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19
  };
  memcpy(sha->state, initial, sizeof(initial));
  sha->total = 0;
}

void OtaSha256_Update(OtaSha256 *sha, const uint8_t *data, size_t length)
{
  while (length) {
    size_t used = sha->total % sizeof(sha->block);
    size_t copy = sizeof(sha->block) - used;
    if (copy > length) copy = length;
    memcpy(sha->block + used, data, copy);
    sha->total += (uint32_t)copy;
    if (!(sha->total % sizeof(sha->block))) Transform(sha);
    data += copy;
    length -= copy;
  }
}

void OtaSha256_Final(OtaSha256 *sha, uint8_t digest[32])
{
  uint32_t bits = sha->total * 8U;
  uint8_t pad[64] = {0x80};
  uint8_t length[8] = {0};
  for (unsigned i = 0; i < 4U; ++i) length[7U - i] = (uint8_t)(bits >> (8U * i));
  uint32_t used = sha->total % 64U;
  OtaSha256_Update(sha, pad, used < 56U ? 56U - used : 120U - used);
  OtaSha256_Update(sha, length, sizeof(length));
  for (unsigned i = 0; i < 32U; ++i)
    digest[i] = (uint8_t)(sha->state[i / 4U] >> (24U - 8U * (i % 4U)));
}
