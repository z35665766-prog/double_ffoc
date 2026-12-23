/*
 * can_task.c
 * 双路 CAN 心跳任务：每 100 ms 发送 0x100/0x101，记录入队、丢弃和总线恢复计数。
 */
#include "can_task.h"
#include "fdcan.h"
#include "cmsis_os2.h"

CanHeartbeatStats g_canHeartbeat = {0};

/* 由任务检查发送 RAM 分配，防止 CubeMX 重新生成后丢失发送资源。 */
/* 检查发送 FIFO、消息 RAM 偏移和 SJW；必要时重新初始化，补齐 CubeMX 生成后可能丢失的设置。 */
static HAL_StatusTypeDef Can_PrepareTx(FDCAN_HandleTypeDef *can, uint32_t offset)
{
  if (can->Init.TxFifoQueueElmtsNbr == 3U &&
      can->Init.MessageRAMOffset == offset &&
      can->Init.NominalSyncJumpWidth <= can->Init.NominalTimeSeg2) {
    return HAL_OK;
  }
  can->Init.TxFifoQueueElmtsNbr = 3U;
  can->Init.MessageRAMOffset = offset;
  if (can->Init.NominalSyncJumpWidth > can->Init.NominalTimeSeg2) {
    can->Init.NominalSyncJumpWidth = 1U;
  }
  return HAL_FDCAN_Init(can);
}

/* 单路非阻塞发送尝试：FIFO 满则计数并返回，防止一路异常阻塞另一路心跳。 */
static void Can_SendHeartbeat(FDCAN_HandleTypeDef *can, uint32_t channel,
                              uint32_t sequence)
{
  FDCAN_TxHeaderTypeDef header = {0};
  FDCAN_ProtocolStatusTypeDef status = {0};
  uint8_t data[8];
  uint32_t timeMs = HAL_GetTick();

  if (HAL_FDCAN_GetProtocolStatus(can, &status) == HAL_OK && status.BusOff) {
    ++g_canHeartbeat.busOff[channel];
    /* 重新启动控制器以退出总线关闭初始化模式，硬件随后等待总线恢复条件。 */
    if (HAL_FDCAN_Stop(can) != HAL_OK || HAL_FDCAN_Start(can) != HAL_OK) {
      ++g_canHeartbeat.dropped[channel];
      return;
    }
  }
  if (HAL_FDCAN_GetTxFifoFreeLevel(can) == 0U) {
    ++g_canHeartbeat.dropped[channel];
    return;
  }
  /* 通道下标 0/1 对应 FDCAN1/FDCAN2，标准帧 ID 分别为 0x100/0x101。 */
  header.Identifier = 0x100U + channel;
  header.IdType = FDCAN_STANDARD_ID;
  header.TxFrameType = FDCAN_DATA_FRAME;
  header.DataLength = FDCAN_DLC_BYTES_8;
  header.ErrorStateIndicator = FDCAN_ESI_ACTIVE;
  header.BitRateSwitch = FDCAN_BRS_OFF;
  header.FDFormat = FDCAN_CLASSIC_CAN;
  header.TxEventFifoControl = FDCAN_NO_TX_EVENTS;
  /* 字节 0～3 为序号，4～7 为毫秒时间戳；CAN 心跳数据采用小端序。 */
  for (uint32_t i = 0; i < 4U; ++i) {
    data[i] = (uint8_t)(sequence >> (8U * i));
    data[i + 4U] = (uint8_t)(timeMs >> (8U * i));
  }
  if (HAL_FDCAN_AddMessageToTxFifoQ(can, &header, data) == HAL_OK) {
    ++g_canHeartbeat.queued[channel];
  } else {
    ++g_canHeartbeat.dropped[channel];
  }
}

/* 先配置并启动两路控制器，再按绝对节拍每 100 ms 分别提交一帧心跳。 */
static void Can_Task(void *argument)
{
  uint32_t nextWake = osKernelGetTickCount();
  const uint32_t period = (osKernelGetTickFreq() + 9U) / 10U;
  uint32_t sequence = 0U;
  (void)argument;

  /* 当前任务只负责发送，未分配接收缓冲，统一丢弃接收流量。 */
  /* 偏移单位为 32 位字；第一路的 3 个八字节发送元素共占 12 个字。 */
  if (Can_PrepareTx(&hfdcan1, 0U) != HAL_OK ||
      Can_PrepareTx(&hfdcan2, 32U) != HAL_OK ||
      HAL_FDCAN_ConfigGlobalFilter(&hfdcan1, FDCAN_REJECT, FDCAN_REJECT,
                                  FDCAN_REJECT_REMOTE, FDCAN_REJECT_REMOTE) != HAL_OK ||
      HAL_FDCAN_ConfigGlobalFilter(&hfdcan2, FDCAN_REJECT, FDCAN_REJECT,
                                  FDCAN_REJECT_REMOTE, FDCAN_REJECT_REMOTE) != HAL_OK ||
      HAL_FDCAN_Start(&hfdcan1) != HAL_OK ||
      HAL_FDCAN_Start(&hfdcan2) != HAL_OK) {
    Error_Handler();
  }
  for (;;) {
    Can_SendHeartbeat(&hfdcan1, 0U, sequence);
    Can_SendHeartbeat(&hfdcan2, 1U, sequence);
    ++sequence;
    nextWake += period;
    osDelayUntil(nextWake);
  }
}

/* 创建 CAN 任务；发送帧采用经典 CAN 格式，实际波特率由 fdcan.c 的时序决定。 */
void Can_CreateTask(void)
{
  static const osThreadAttr_t attributes = {
    .name = "canTask", .stack_size = 1024U, .priority = osPriorityNormal
  };
  if (osThreadNew(Can_Task, NULL, &attributes) == NULL) {
    Error_Handler();
  }
}
