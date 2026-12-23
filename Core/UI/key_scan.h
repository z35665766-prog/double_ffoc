/*
 * key_scan.h
 * 消费指定按键事件：临界区内完成读取和清零，避免与扫描任务同时修改造成事件丢失。
 */
#ifndef KEY_SCAN_H
#define KEY_SCAN_H

#include <stdint.h>

typedef enum {
  /* 数组下标与 KEY1～KEY5 对应，KEY_COUNT 仅表示数量，不是有效按键。 */
  KEY_1 = 0, KEY_2, KEY_3, KEY_4, KEY_5, KEY_COUNT
} KeyId;

typedef struct {
  volatile uint8_t flag[KEY_COUNT];  /* 按下事件锁存：松开不清零，由消费任务清除。 */
  volatile uint8_t state[KEY_COUNT]; /* 消抖后实时状态：按下为 1，松开为 0。 */
} KeyScanState;

extern KeyScanState g_keys;

/* 在 MX_FREERTOS_Init 中创建扫描任务；GPIO 应已完成初始化。 */
void KeyScan_CreateTask(void);
/* 仅限任务上下文调用；原子读取并清除一次待处理的按下事件。 */
uint8_t KeyScan_TakePress(KeyId key);

#endif
