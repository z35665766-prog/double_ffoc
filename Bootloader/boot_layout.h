#ifndef BOOT_LAYOUT_H
#define BOOT_LAYOUT_H

#include <stdint.h>

#define BOOT_IMAGE_MAGIC   0x314D5242U /* Little-endian "BRM1". */
#define BOOT_LEGACY_HEADER 0x00100000U
#define BOOT_LEGACY_DATA   0x00101000U
#define BOOT_SLOT_HEADER   0x00180000U
#define BOOT_SLOT_DATA     0x00181000U
#define BOOT_SLOT_COUNT    10U
#define BOOT_SLOT_STRIDE   0x00080000U
#define BOOT_NONE          0xFFU
#define BOOT_FACTORY       0xFEU
#define BOOT_SECTOR_SIZE   4096U
#define BOOT_META_FIRST    0x000FE000U
#define BOOT_META_SECOND   0x000FF000U
#define BOOT_META_MAGIC    0x3141544FU
#define BOOT_MANIFEST_V2   0x32544F42U
#define BOOT_LABEL_SIZE    32U
#define BOOT_APP_BASE      0x24000000U
#define BOOT_APP_CODE_MAX  0x00040000U
#define BOOT_APP_STACK_MIN 0x24040000U
#define BOOT_APP_STACK_MAX 0x24060000U

/* The manifest is written last, after the payload has been read back. */
typedef struct {
  uint32_t magic;
  uint32_t loadAddress;
  uint32_t length;
  uint32_t crc32;
} BootImageHeader;

typedef struct {
  BootImageHeader image;
  uint32_t format;
  char version[BOOT_LABEL_SIZE];
  uint8_t digest[32];
  uint32_t checksum;
} BootManifest;

typedef enum {
  BOOT_STABLE = 0, BOOT_STAGED, BOOT_ARMED, BOOT_TRIAL, BOOT_ROLLBACK
} BootPhase;

typedef enum {
  BOOT_REASON_NONE = 0, BOOT_REASON_WATCHDOG, BOOT_REASON_UNCONFIRMED, BOOT_REASON_IMAGE
} BootReason;

typedef struct {
  uint32_t magic, generation;
  uint8_t active, previous, candidate, phase;
  uint32_t resetFlags, failedMask, reason;
  uint32_t checksum;
} BootSelection;

uint32_t Boot_SlotHeader(unsigned slot);
uint32_t Boot_SlotData(unsigned slot);
uint32_t Boot_Crc32Update(uint32_t crc, const void *data, uint32_t length);
int Boot_ValidImageHeader(const BootImageHeader *header);
int Boot_ValidVectors(const uint32_t vectors[2], uint32_t length);
int Boot_ReadManifest(unsigned slot, BootManifest *manifest);
int Boot_WriteManifest(unsigned slot, BootManifest *manifest);
int Boot_ReadSelection(BootSelection *selection);
int Boot_WriteSelection(BootSelection *selection);

#endif
