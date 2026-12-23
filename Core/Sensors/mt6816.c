/* MT6816 SPI2 magnetic encoder, sampled by the TIM5 timebase. */
#include "mt6816.h"
#include "cmsis_os2.h"
#include "FreeRTOS.h"
#include "log_task.h"
#include "spi.h"
#include "task.h"
#include <stdio.h>

#define MT6816_READ_BIT        0x80U
#define MT6816_ANGLE_HIGH_REG  0x03U
#define MT6816_ANGLE_LOW_REG   0x04U
#define MT6816_WEAK_MAG_BIT    0x02U
#define MT6816_SPI_TIMEOUT_MS  1U
#define MT6816_TIMER_HZ        20000U
#define MT6816_SAMPLE_FLAG     1U
#define MT6816_SPEED_WINDOW_US 1000U
#define MT6816_COUNTS_PER_REV  16384
#define MT6816_HALF_TURN       (MT6816_COUNTS_PER_REV / 2)
#define MT6816_SPEED_INVALID  INT32_MIN

typedef struct {
  uint16_t frame;      /* 位 15:2 为机械角度，位 1 为弱磁标志，位 0 为偶校验位。 */
  uint8_t valid;       /* 两个寄存器均读取成功且偶校验通过。 */
  int32_t speedTenths; /* 带符号的机械转速，单位为 0.1 RPM。 */
} MT6816_Sample;

static MT6816_Sample latestSample;
static volatile osThreadId_t samplingTask;
static osMutexId_t spiMutex;
static osThreadId_t angleListener;
static uint32_t angleListenerFlag;

void MT6816_SetAngleListener(osThreadId_t thread, uint32_t flag)
{
  taskENTER_CRITICAL();
  angleListener = thread;
  angleListenerFlag = flag;
  taskEXIT_CRITICAL();
}

uint16_t MT6816_LatestAngle(void)
{
  taskENTER_CRITICAL();
  const MT6816_Sample sample = latestSample;
  taskEXIT_CRITICAL();
  if (!sample.valid || (sample.frame & MT6816_WEAK_MAG_BIT)) return UINT16_MAX;
  return sample.frame >> 2;
}

/* TIM5 provides a 50 us tick. Only notify after the sampling task starts. */
void MT6816_OnTimerTick(void)
{
  static uint32_t ticks;
  osThreadId_t task = samplingTask;
  if (task && ++ticks >= MT6816_TIMER_HZ / MT6816_SAMPLE_HZ) {
    ticks = 0U;
    (void)osThreadFlagsSet(task, MT6816_SAMPLE_FLAG);
  }
}

static HAL_StatusTypeDef MT6816_ReadRegister(uint8_t address, uint8_t *value)
{
  /* 每个寄存器使用独立的 16 位 SPI 帧。首字节发读指令，次字节提供读出时钟。 */
  const uint8_t tx[2] = {MT6816_READ_BIT | address, 0U};
  uint8_t rx[2];

  /* PE15 低电平选中芯片。传输返回后释放片选，超时或失败时也一样。 */
  HAL_GPIO_WritePin(SPI2_CS_GPIO_Port, SPI2_CS_Pin, GPIO_PIN_RESET);
  const HAL_StatusTypeDef status = HAL_SPI_TransmitReceive(&hspi2, tx, rx,
                                                          sizeof(tx), MT6816_SPI_TIMEOUT_MS);
  HAL_GPIO_WritePin(SPI2_CS_GPIO_Port, SPI2_CS_Pin, GPIO_PIN_SET);

  if (status == HAL_OK) {
    *value = rx[1];
  }
  return status;
}

static uint8_t MT6816_ReadFrameRegisters(uint16_t *frame)
{
  uint8_t high, low;
  HAL_StatusTypeDef status = MT6816_ReadRegister(MT6816_ANGLE_HIGH_REG, &high);
  if (status == HAL_OK) {
    status = MT6816_ReadRegister(MT6816_ANGLE_LOW_REG, &low);
  }
  if (status != HAL_OK) {
    return 0U;
  }

  *frame = ((uint16_t)high << 8) | low;
  unsigned parity = 0U;
  /* 0x03 和 0x04 拼成一帧，含弱磁位和校验位在内，置 1 的位数应为偶数。 */
  for (uint16_t bits = *frame; bits != 0U; bits >>= 1) {
    parity ^= bits & 1U;
  }
  return parity == 0U;
}

static uint8_t MT6816_ReadFrame(uint16_t *frame)
{
  if (osMutexAcquire(spiMutex, 2U) != osOK) return 0U;
  const uint8_t valid = MT6816_ReadFrameRegisters(frame);
  (void)osMutexRelease(spiMutex);
  return valid;
}

uint16_t MT6816_CaptureAngle(void)
{
  uint16_t frame;
  if (!MT6816_ReadFrame(&frame) || (frame & MT6816_WEAK_MAG_BIT)) return UINT16_MAX;
  return frame >> 2;
}

static int32_t MT6816_SpeedTenths(uint16_t previous, uint16_t current,
                                uint32_t elapsed, uint32_t timerHz)
{
  /* 接受 0.5 ms 至不足 1.2 ms 的采样间隔。25000 RPM 时半圈耗时 1.2 ms。 */
  if (elapsed < timerHz / 2000U || elapsed >= timerHz / 1000U + timerHz / 5000U) {
    return MT6816_SPEED_INVALID;
  }

  /* 取跨零点的最短有符号位移。恰好相差半圈时无法判断方向。 */
  int32_t delta = (int32_t)current - previous;
  if (delta == MT6816_HALF_TURN || delta == -MT6816_HALF_TURN) {
    return MT6816_SPEED_INVALID;
  }
  if (delta > MT6816_HALF_TURN) {
    delta -= MT6816_COUNTS_PER_REV;
  } else if (delta < -MT6816_HALF_TURN) {
    delta += MT6816_COUNTS_PER_REV;
  }

  /* 计数差除以每圈计数和实测间隔，再乘 60 换算成 RPM。额外乘 10 保留一位小数。 */
  const float tenths = (float)delta * (600.0f / MT6816_COUNTS_PER_REV) *
                       ((float)timerHz / (float)elapsed);
  return (int32_t)(tenths + (tenths < 0.0f ? -0.5f : 0.5f));
}

void MT6816_FormatTelemetry(char *text, size_t capacity)
{
  /* 在临界区内复制完整样本，格式化在临界区外完成。 */
  taskENTER_CRITICAL();
  const MT6816_Sample sample = latestSample;
  taskEXIT_CRITICAL();
  if (!sample.valid) {
    (void)snprintf(text, capacity, "nan,nan,nan,nan");
    return;
  }

  const uint16_t frame = sample.frame;
  const unsigned raw = frame >> 2;
  const unsigned centidegrees = (raw * 36000U + MT6816_HALF_TURN) / MT6816_COUNTS_PER_REV;
  char speed[12] = "nan";
  if (sample.speedTenths != MT6816_SPEED_INVALID) {
    const int32_t value = sample.speedTenths;
    const unsigned magnitude = (unsigned)(value < 0 ? -value : value);
    (void)snprintf(speed, sizeof(speed), "%s%u.%u", value < 0 ? "-" : "",
                   magnitude / 10U, magnitude % 10U);
  }
  (void)snprintf(text, capacity, "%u,%u.%02u,%u,%s",
                 raw, centidegrees / 100U, centidegrees % 100U,
                 (unsigned)((frame & MT6816_WEAK_MAG_BIT) != 0U), speed);
}

static void MT6816_Task(void *argument)
{
  (void)argument;
  const uint32_t tickHz = osKernelGetTickFreq();
  const uint32_t timerHz = 1000000U; /* TIM5 free-running microsecond counter. */
  uint32_t lastError = osKernelGetTickCount() - tickHz;
  uint32_t previousTime = 0U;
  uint16_t previousAngle = 0U;
  uint8_t previousUsable = 0U;
  int32_t speedTenths = MT6816_SPEED_INVALID;
  samplingTask = osThreadGetId();

  for (;;) {
    (void)osThreadFlagsWait(MT6816_SAMPLE_FLAG, osFlagsWaitAny, osWaitForever);
    MT6816_Sample sample = {.speedTenths = MT6816_SPEED_INVALID};
    sample.valid = MT6816_ReadFrame(&sample.frame);
    /* 用高分辨率计时器测量实际间隔。无符号减法支持计数器回绕。 */
    const uint32_t time = TIM5->CNT;
    const uint16_t angle = sample.frame >> 2;
    /* 仅用连续两次通信和校验均正常且无弱磁告警的样本计算转速。 */
    const uint8_t usable = sample.valid && (sample.frame & MT6816_WEAK_MAG_BIT) == 0U;
    if (!usable) {
      previousUsable = 0U;
      speedTenths = MT6816_SPEED_INVALID;
    } else if (!previousUsable || time - previousTime >= MT6816_SPEED_WINDOW_US) {
      if (previousUsable) {
        speedTenths = MT6816_SpeedTenths(previousAngle, angle, time - previousTime, timerHz);
      }
      previousAngle = angle;
      previousTime = time;
      previousUsable = 1U;
    }
    sample.speedTenths = speedTenths;

    taskENTER_CRITICAL();
    latestSample = sample;
    if (angleListener) (void)osThreadFlagsSet(angleListener, angleListenerFlag);
    taskEXIT_CRITICAL();

    /* 持续出现读取或校验错误时，UART 日志最多每秒输出一次。 */
    const uint32_t now = osKernelGetTickCount();
    if (!sample.valid && (uint32_t)(now - lastError) >= tickHz) {
      lastError = now;
      Log_Write("MT6816 SPI2 read or parity error");
    }
    /* Yield on a failed read even if the next timer notification is pending. */
    if (!sample.valid) {
      (void)osDelay(1U);
    }

  }
}

void MT6816_CreateTask(void)
{
  static const osThreadAttr_t attributes = {
    .name = "mt6816Task", .stack_size = 1024U, .priority = osPriorityBelowNormal1
  };
  spiMutex = osMutexNew(NULL);
  if (spiMutex == NULL || osThreadNew(MT6816_Task, NULL, &attributes) == NULL) {
    Log_Write("MT6816 task creation failed");
    Error_Handler();
  }
}
