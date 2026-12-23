#ifndef LOOKUP_TABLE_H
#define LOOKUP_TABLE_H

#include <stdint.h>

/* 从 TC1047 的 16 位 ADC 计数查温度。成功返回 1，并写入摄氏温度。
 * 超量程时返回 0，保留调用方提供的输出值。 */
int TC1047_Lookup(uint16_t adc, float *temperature);

/* 一圈为 16384 个相位计数，每 4096 个计数对应 90 度。相位按一圈回绕。
 * sine 和 cosine 分别指向用于接收正弦值和余弦值的浮点变量。 */
void Lookup_SinCos(uint16_t phase, float *sine, float *cosine);

#endif
