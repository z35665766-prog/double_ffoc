/*
 * w5500_port.c
 * W5500 硬件适配：SPI4 收发、片选、复位、版本检测和有界寄存器轮询。
 */
#include "w5500_port.h"
#include "net_config.h"
#include "spi.h"
#include "cmsis_os2.h"
#include "wizchip_conf.h"
#include <string.h>

/* DMA1 cannot access DTCM. Reserve two private, whole-cache-line buffers in
 * D2 SRAM1, after the ADC buffer at 0x30000000..0x3000001F.
 * W5500 access is exclusively owned by netTask; callbacks must not be called
 * from an ISR or inside an interrupt-masking critical section.
 */
#define SPI_DMA_CHUNK 512U
#define SPI_DMA_MIN_LENGTH 16U
#define SPI_DMA_DONE  (1UL << 0)
#define SPI_DMA_ERROR (1UL << 1)
#define SPI_DMA_FLAGS (SPI_DMA_DONE | SPI_DMA_ERROR)
static uint8_t spiDmaTx[SPI_DMA_CHUNK] __attribute__((at(0x30000020), aligned(32)));
static uint8_t spiDmaRx[SPI_DMA_CHUNK] __attribute__((at(0x30000220), aligned(32)));
static osThreadId_t spiOwner;
static volatile uint8_t spiDmaActive;
/* Debugger counters, cumulative across W5500 recovery attempts. */
volatile uint32_t g_w5500DmaCompleted, g_w5500DmaErrors, g_w5500DmaTimeouts;

static void SignalDma(SPI_HandleTypeDef *hspi, uint32_t flag)
{
  if (hspi == &hspi4 && spiDmaActive && spiOwner != NULL)
    (void)osThreadFlagsSet(spiOwner, flag);
}

/* H7 HAL invokes completion after SPI EOT, not merely the final DMA write.
 * The ioLibrary caller retains CS until our burst callback returns. */
void HAL_SPI_TxCpltCallback(SPI_HandleTypeDef *hspi) { SignalDma(hspi, SPI_DMA_DONE); }
void HAL_SPI_TxRxCpltCallback(SPI_HandleTypeDef *hspi) { SignalDma(hspi, SPI_DMA_DONE); }
void HAL_SPI_ErrorCallback(SPI_HandleTypeDef *hspi) { SignalDma(hspi, SPI_DMA_ERROR); }

static uint8_t spiFault;
/* 在任务上下文中执行复位所需延时；必须在 RTOS 调度启动后调用。 */
static void SleepMs(uint32_t ms)
{
  osDelay((ms * osKernelGetTickFreq() + 999U) / 1000U);
}
/* 拉低 PE1，开始一次 SPI 事务；地址、控制字和数据传完之前保持选中。 */
static void Select(void) { HAL_GPIO_WritePin(SPI4_CS_GPIO_Port, SPI4_CS_Pin, GPIO_PIN_RESET); }
/* 拉高 PE1，结束 SPI 事务。 */
static void Deselect(void) { HAL_GPIO_WritePin(SPI4_CS_GPIO_Port, SPI4_CS_Pin, GPIO_PIN_SET); }
/* 发送 0xFF 提供接收时钟；HAL 超时后锁存故障，交由网络任务复位恢复。 */
static uint8_t ReadByte(void)
{
  uint8_t tx = 0xff, rx = 0;
  if (spiFault) return 0;
  if (HAL_SPI_TransmitReceive(&hspi4, &tx, &rx, 1, NET_SPI_TIMEOUT_MS) != HAL_OK) spiFault = 1;
  return rx;
}
/* 向 W5500 写入一个字节；已有故障时立即返回，避免连续超时。 */
static void WriteByte(uint8_t value)
{
  if (spiFault) return;
  if (HAL_SPI_Transmit(&hspi4, &value, 1, NET_SPI_TIMEOUT_MS) != HAL_OK) spiFault = 1;
}
/* Wait with the network task blocked, allowing other tasks to run. DMA
 * completion may precede FlagsWait: thread flags preserve that notification.
 * Abort before returning on any error, so CS/buffers cannot be reused early. */
static int TransferDma(uint16_t length, uint8_t receive)
{
  uint32_t flags;
  uint32_t ticks = (osKernelGetTickFreq() * NET_SPI_TIMEOUT_MS + 999U) / 1000U;
  HAL_StatusTypeDef status;
  (void)osThreadFlagsClear(SPI_DMA_FLAGS);
  if (SCB->CCR & SCB_CCR_DC_Msk) {
    SCB_CleanDCache_by_Addr((uint32_t *)spiDmaTx, SPI_DMA_CHUNK);
    if (receive)
      SCB_CleanInvalidateDCache_by_Addr((uint32_t *)spiDmaRx, SPI_DMA_CHUNK);
  }
  __DSB();
  spiDmaActive = 1U;
  if (receive)
    status = HAL_SPI_TransmitReceive_DMA(&hspi4, spiDmaTx, spiDmaRx, length);
  else
    status = HAL_SPI_Transmit_DMA(&hspi4, spiDmaTx, length);
  if (status == HAL_OK) {
    flags = osThreadFlagsWait(SPI_DMA_FLAGS, osFlagsWaitAny, ticks ? ticks : 1U);
    if ((flags & osFlagsError) == 0U && (flags & SPI_DMA_ERROR) == 0U &&
        (flags & SPI_DMA_DONE) != 0U) {
      spiDmaActive = 0U;
      if (receive && (SCB->CCR & SCB_CCR_DC_Msk))
        SCB_InvalidateDCache_by_Addr((uint32_t *)spiDmaRx, SPI_DMA_CHUNK);
      ++g_w5500DmaCompleted;
      return 1;
    }
    if (flags == osFlagsErrorTimeout) ++g_w5500DmaTimeouts;
  }
  spiDmaActive = 0U;
  (void)HAL_SPI_Abort(&hspi4);
  (void)osThreadFlagsClear(SPI_DMA_FLAGS);
  spiFault = 1U;
  ++g_w5500DmaErrors;
  return 0;
}

/* Small register accesses avoid DMA setup/context-switch overhead. Larger
 * transfers use staging buffers, since ioLibrary buffers may live in DTCM.
 * Keeping these callbacks synchronous preserves the ioLibrary CS contract. */
static void ReadBurst(uint8_t *data, uint16_t length)
{
  if (spiFault) { memset(data, 0, length); return; }
  if (length < SPI_DMA_MIN_LENGTH) {
    while (length--) *data++ = ReadByte();
    return;
  }
  while (length) {
    uint16_t chunk = length > SPI_DMA_CHUNK ? SPI_DMA_CHUNK : length;
    memset(spiDmaTx, 0xff, chunk);
    if (!TransferDma(chunk, 1U)) { memset(data, 0, length); return; }
    memcpy(data, spiDmaRx, chunk);
    data += chunk;
    length -= chunk;
  }
}

static void WriteBurst(uint8_t *data, uint16_t length)
{
  if (spiFault || !length) return;
  if (length < SPI_DMA_MIN_LENGTH) {
    if (HAL_SPI_Transmit(&hspi4, data, length, NET_SPI_TIMEOUT_MS) != HAL_OK) spiFault = 1U;
    return;
  }
  while (length) {
    uint16_t chunk = length > SPI_DMA_CHUNK ? SPI_DMA_CHUNK : length;
    memcpy(spiDmaTx, data, chunk);
    if (!TransferDma(chunk, 0U)) return;
    data += chunk;
    length -= chunk;
  }
}

/* Called only by netTask after the scheduler starts. */
int W5500_PortInit(void)
{
  uint8_t sizes[8] = {2, 2, 2, 2, 2, 2, 2, 2};
  __HAL_RCC_D2SRAM1_CLK_ENABLE();
  spiOwner = osThreadGetId();
  if (spiOwner == NULL || hspi4.hdmatx == NULL || hspi4.hdmarx == NULL) return 0;
  spiDmaActive = 0U;
  (void)osThreadFlagsClear(SPI_DMA_FLAGS);
  spiFault = 0;
  Deselect();
  HAL_GPIO_WritePin(W5500NRST_GPIO_Port, W5500NRST_Pin, GPIO_PIN_RESET);
  SleepMs(2);
  HAL_GPIO_WritePin(W5500NRST_GPIO_Port, W5500NRST_Pin, GPIO_PIN_SET);
  SleepMs(100);
  reg_wizchip_cs_cbfunc(Select, Deselect);
  reg_wizchip_spi_cbfunc(ReadByte, WriteByte);
  reg_wizchip_spiburst_cbfunc(ReadBurst, WriteBurst);
  if (getVERSIONR() != 0x04U || spiFault) return 0;
  if (wizchip_init(sizes, sizes) != 0) return 0;
  /* 硬件重试定时为 100 ms，重传次数为 1；RTR 的单位为 100 微秒。 */
  setRTR(1000U);
  setRCR(1U);
  return !spiFault;
}
/* 读取 PHY 链路位；链路连通并不等同于对端网络应用可达。 */
uint8_t W5500_LinkUp(void) { return (getPHYCFGR() & 1U) != 0U; }
/* 检查锁存的 SPI 故障及芯片版本异常，触发网络任务重新初始化。 */
uint8_t W5500_PortFault(void) { return spiFault || getVERSIONR() != 0x04U; }

/* 给官方驱动的寄存器等待增加 20 ms 上限；等待期间让出 CPU，失败时锁存故障。 */
int W5500_WaitSocket(uint8_t socket, uint8_t expected, uint8_t mode)
{
  uint32_t start = HAL_GetTick();
  for (;;) {
    uint8_t value = mode ? getSn_SR(socket) : getSn_CR(socket);
    if (spiFault) return 0;
    if (mode == 2U ? value != expected : value == expected) return 1;
    if ((uint32_t)(HAL_GetTick() - start) >= 20U) { spiFault = 1; return 0; }
    SleepMs(1);
  }
}
