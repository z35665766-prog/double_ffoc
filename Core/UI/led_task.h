/*
 * led_task.h
 * 创建普通优先级 LED 任务，统一拥有这些灯的周期翻转操作。
 */
#ifndef LED_TASK_H
#define LED_TASK_H

/* GPIO 初始化后创建 LED 任务；所有灯的周期翻转集中在该任务内执行。 */
void Led_CreateTask(void);

#endif
