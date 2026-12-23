/*
 * w5500_port.h
 * 给官方驱动的寄存器等待增加 20 ms 上限；等待期间让出 CPU，失败时锁存故障。
 */
#ifndef W5500_PORT_H
#define W5500_PORT_H
#include <stdint.h>
int W5500_PortInit(void);       /* 复位并检测芯片；返回 1 成功、0 失败，仅限网络任务调用 */
uint8_t W5500_LinkUp(void);     /* 物理链路状态：1 连接，0 断开 */
uint8_t W5500_PortFault(void);  /* SPI 或版本检测异常时返回非零 */
/* 官方驱动轮询保护：模式 0 等待命令清零，1 等待状态相等，2 等待状态不等。 */
int W5500_WaitSocket(uint8_t socket, uint8_t expected, uint8_t mode);
#endif
