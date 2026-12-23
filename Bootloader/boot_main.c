/* STM32H750 reset loader for the board's SPI1 W25Q128JV.
 * It uses HSI at reset and does not initialize the motor or network outputs. */
#include "boot_layout.h"
#include "main.h"
#include "spi.h"
#include "w25q128.h"
#include <stddef.h>
#include <string.h>

#define BOOT_CHUNK_SIZE 256U

extern const uint32_t __Vectors[];
volatile uint32_t g_bootState;
enum {
  BOOT_INIT = 1, BOOT_FLASH_READY, BOOT_PROVISIONING, BOOT_LOADING, BOOT_HANDOFF,
  BOOT_SPI_ERROR = 0x81, BOOT_HEADER_ERROR, BOOT_IMAGE_ERROR, BOOT_PROGRAM_ERROR
};

void SysTick_Handler(void)
{
  HAL_IncTick();
}

static void Boot_Fail(uint32_t state)
{
  g_bootState = state;
  __disable_irq();
  while (1) __WFI();
}

void Error_Handler(void)
{
  Boot_Fail(BOOT_SPI_ERROR);
}

static void Boot_InitFlash(void)
{
  GPIO_InitTypeDef gpio = {0};
  uint8_t id[3];

  SCB->VTOR = (uint32_t)__Vectors;
  __DSB();
  __ISB();
  if (HAL_Init() != HAL_OK) Error_Handler();
  __HAL_RCC_GPIOD_CLK_ENABLE();
  HAL_GPIO_WritePin(SPI1_CS_GPIO_Port, SPI1_CS_Pin, GPIO_PIN_SET);
  gpio.Pin = SPI1_CS_Pin;
  gpio.Mode = GPIO_MODE_OUTPUT_PP;
  gpio.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(SPI1_CS_GPIO_Port, &gpio);

  /* The application uses PLL2. The loader instead takes SPI1 from HSI/16. */
  __HAL_RCC_CLKP_CONFIG(RCC_CLKPSOURCE_HSI);
  __HAL_RCC_SPI123_CONFIG(RCC_SPI123CLKSOURCE_CLKP);
  MX_SPI1_Init();
  HAL_Delay(5U);
  if (W25Q128_WaitReady(500U) != HAL_OK ||
      W25Q128_ReadJedecId(id) != HAL_OK ||
      id[0] != 0xEFU || id[1] != 0x40U || id[2] != 0x18U) {
    Error_Handler();
  }
  g_bootState = BOOT_FLASH_READY;
}

static uint16_t Boot_ChunkLength(uint32_t remaining)
{
  return (uint16_t)((remaining > BOOT_CHUNK_SIZE) ? BOOT_CHUNK_SIZE : remaining);
}

#if defined(BOOT_PROVISION)
/* The debugger stages header + image in AXI SRAM, below the provisioner. */
static void Boot_CheckPage(uint32_t address, const uint8_t *data,
                           uint16_t size, int write)
{
  uint8_t readback[BOOT_CHUNK_SIZE];
  if (W25Q128_Read(address, readback, size) != HAL_OK) Boot_Fail(BOOT_PROGRAM_ERROR);
  if (memcmp(readback, data, size) == 0) return;
  for (unsigned i = 0; i < size; ++i) {
    if (readback[i] != 0xFFU) Boot_Fail(BOOT_PROGRAM_ERROR);
  }
  if (write && (W25Q128_ProgramPage(address, data, size) != HAL_OK ||
                W25Q128_Read(address, readback, size) != HAL_OK ||
                memcmp(readback, data, size) != 0)) {
    Boot_Fail(BOOT_PROGRAM_ERROR);
  }
}

static void Boot_Provision(void)
{
  const BootManifest *manifest = (const BootManifest *)BOOT_APP_BASE;
  const BootImageHeader *header = &manifest->image;
  const uint8_t *image = (const uint8_t *)(manifest + 1);
  uint32_t vectors[2];
  memcpy(vectors, image, sizeof(vectors));
  if (!Boot_ValidImageHeader(header) || !Boot_ValidVectors(vectors, header->length) ||
      header->crc32 != ~Boot_Crc32Update(UINT32_MAX, image, header->length) ||
      manifest->format != BOOT_MANIFEST_V2 ||
      manifest->checksum != ~Boot_Crc32Update(UINT32_MAX, manifest, offsetof(BootManifest, checksum))) {
    Boot_Fail(BOOT_IMAGE_ERROR);
  }

  g_bootState = BOOT_PROVISIONING;
  Boot_CheckPage(Boot_SlotHeader(0), (const uint8_t *)manifest, sizeof(*manifest), 0);
  for (int write = 0; write <= 1; ++write) {
    for (uint32_t offset = 0; offset < header->length; offset += BOOT_CHUNK_SIZE) {
      Boot_CheckPage(Boot_SlotData(0) + offset, image + offset,
                     Boot_ChunkLength(header->length - offset), write);
    }
  }
  Boot_CheckPage(Boot_SlotHeader(0), (const uint8_t *)manifest, sizeof(*manifest), 1);

  BootSelection selection;
  if (!Boot_ReadSelection(&selection)) Boot_Fail(BOOT_PROGRAM_ERROR);
  if (selection.magic != BOOT_META_MAGIC) {
    BootManifest legacy;
    selection.active = 0;
    selection.previous = Boot_ReadManifest(BOOT_FACTORY, &legacy) ? BOOT_FACTORY : BOOT_NONE;
    if (!Boot_WriteSelection(&selection)) Boot_Fail(BOOT_PROGRAM_ERROR);
  }
}
#endif

/* Change MSP and branch without using the old C stack after the change. */
static __asm void Boot_Branch(uint32_t stack, uint32_t reset)
{
  MSR MSP, r0
  CPSIE i
  BX r1
}

static void Boot_StartApplication(const uint32_t *vectors)
{
  uint32_t stack = vectors[0];
  uint32_t reset = vectors[1];
  g_bootState = BOOT_HANDOFF;
  HAL_SPI_DeInit(&hspi1);
  __disable_irq();
  SysTick->CTRL = 0;
  SysTick->VAL = 0;
  SCB->ICSR = SCB_ICSR_PENDSTCLR_Msk | SCB_ICSR_PENDSVCLR_Msk;
  for (unsigned i = 0; i < ((SCnSCB->ICTR & SCnSCB_ICTR_INTLINESNUM_Msk) + 1U); ++i) {
    NVIC->ICER[i] = UINT32_MAX;
    NVIC->ICPR[i] = UINT32_MAX;
  }
  SCB->VTOR = BOOT_APP_BASE;
  __DSB();
  __ISB();
  Boot_Branch(stack, reset);
}

static int Boot_Load(unsigned slot, uint8_t *image)
{
  BootManifest manifest;
  int format = Boot_ReadManifest(slot, &manifest);
  if (!format) return 0;
  uint32_t length = manifest.image.length;
  for (uint32_t offset = 0; offset < length; offset += BOOT_CHUNK_SIZE) {
    if (W25Q128_Read(Boot_SlotData(slot) + offset, image + offset,
                     Boot_ChunkLength(length - offset)) != HAL_OK) return 0;
  }
  return Boot_ValidVectors((const uint32_t *)image, length) &&
         ~Boot_Crc32Update(UINT32_MAX, image, length) == manifest.image.crc32 ? format : 0;
}

static void Boot_StartWatchdog(void)
{
  /* LSI nominally 32 kHz, prescaler 64, reload 3999: about eight seconds. */
  IWDG1->KR = 0xCCCCU;
  IWDG1->KR = 0x5555U;
  IWDG1->PR = 4U;
  IWDG1->RLR = 3999U;
  while (IWDG1->SR & (IWDG_SR_PVU | IWDG_SR_RVU)) {}
  IWDG1->KR = 0xAAAAU;
}

static void Boot_RecordRollback(BootSelection *selection, unsigned failed, uint32_t reason,
                                uint32_t resetFlags)
{
  selection->phase = BOOT_ROLLBACK;
  selection->reason = reason;
  selection->resetFlags = resetFlags;
  selection->candidate = BOOT_NONE;
  if (failed < BOOT_SLOT_COUNT) selection->failedMask |= 1UL << failed;
  if (!Boot_WriteSelection(selection)) Boot_Fail(BOOT_PROGRAM_ERROR);
}

int main(void)
{
  BootSelection selection;
  uint8_t *image = (uint8_t *)BOOT_APP_BASE;
  uint32_t resetFlags = RCC->RSR;
  RCC->RSR |= RCC_RSR_RMVF;
  g_bootState = BOOT_INIT;
  Boot_InitFlash();
#if defined(BOOT_PROVISION)
  Boot_Provision();
#endif
  if (!Boot_ReadSelection(&selection)) Boot_Fail(BOOT_HEADER_ERROR);
  g_bootState = BOOT_LOADING;
  unsigned slot = selection.active;
  if (selection.phase == BOOT_ARMED && selection.candidate < BOOT_SLOT_COUNT) {
    slot = selection.candidate;
    selection.phase = BOOT_TRIAL;
    selection.resetFlags = resetFlags;
    selection.reason = BOOT_REASON_NONE;
    if (!Boot_WriteSelection(&selection)) Boot_Fail(BOOT_PROGRAM_ERROR);
  } else if (selection.phase == BOOT_TRIAL) {
    Boot_RecordRollback(&selection, selection.candidate,
        (resetFlags & RCC_RSR_IWDG1RSTF) ? BOOT_REASON_WATCHDOG : BOOT_REASON_UNCONFIRMED, resetFlags);
  } else if ((resetFlags & RCC_RSR_IWDG1RSTF) && slot != BOOT_FACTORY) {
    unsigned failed = slot;
    slot = selection.active = selection.previous < BOOT_SLOT_COUNT && selection.previous != slot ?
                              selection.previous : BOOT_FACTORY;
    selection.previous = BOOT_NONE;
    Boot_RecordRollback(&selection, failed, BOOT_REASON_WATCHDOG, resetFlags);
  }

  int format = Boot_Load(slot, image);
  if (!format) {
    unsigned failed = slot;
    if (slot == selection.active) {
      slot = selection.previous < BOOT_SLOT_COUNT && selection.previous != slot ? selection.previous : BOOT_FACTORY;
      selection.active = (uint8_t)slot;
      selection.previous = BOOT_NONE;
    } else {
      slot = selection.active;
    }
    if (slot == failed) Boot_Fail(BOOT_IMAGE_ERROR);
    format = Boot_Load(slot, image);
    if (!format) Boot_Fail(BOOT_IMAGE_ERROR);
    Boot_RecordRollback(&selection, failed, BOOT_REASON_IMAGE, resetFlags);
  }
  /* The pre-OTA factory image cannot service IWDG. */
  if (format == 2) Boot_StartWatchdog();
  Boot_StartApplication((const uint32_t *)image);
  Boot_Fail(BOOT_IMAGE_ERROR);
  return 0;
}
