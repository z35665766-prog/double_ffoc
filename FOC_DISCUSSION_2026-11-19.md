# FOC 控制讨论记录

日期：2026-11-19

本文整理本次会话中的方案、代码改动和未完成验证。讨论方案不等同于已实现功能。

## 1. B 电机霍尔六步换相

三路霍尔通过双边沿 EXTI 采集，编码为 `(A << 2) | (B << 1) | C`。

| 信号 | 引脚 |
|---|---|
| HAL_A_B | PE3 |
| HAL_B_B | PE4 |
| HAL_C_B | PE0 |

TIM8 CH1/2/3 对应 U/V/W，主输出控制上桥，互补输出控制下桥。采用上桥 PWM、另一相下桥常导通、第三相悬空的六步方式。

| 霍尔 ABC | 上桥 PWM | 下桥导通 | 悬空相 |
|---|---|---|---|
| 001 | U | V | W |
| 101 | U | W | V |
| 100 | V | W | U |
| 110 | V | U | W |
| 010 | W | U | V |
| 011 | W | V | U |

该表假定 120° 霍尔，实际必须根据霍尔与相线的对应关系校准。六对极电机每机械圈有六个电周期，共 36 次换相。

驱动已移到 `Core/Src/motor_b.c` 和 `Core/Inc/motor_b.h`，并加入 EIDE、Keil 工程。

```c
#include "motor_b.h"

MotorB_Drive(100);  // 正向，10%占空比
MotorB_Drive(300);  // 正向，30%占空比
MotorB_Stop();      // 六管关闭，自由滑行
// 等待实际停稳后
MotorB_Drive(-100); // 反向，10%占空比
```

上电默认不启动。驱动保留硬件 Break 配置；无效霍尔 000/111 会关闭输出。本实现不是完整的 FOC 控制器，未接入电流限幅和堵转保护。代码已编译、链接，未在本次工作中烧录或验证电机运行。

## 2. 确认霍尔相序

断开电机功率电源，保留 MCU 和霍尔供电，向固定方向缓慢手转电机，用逻辑分析仪或软件记录状态。

当前表假定正序为：

```text
001 → 101 → 100 → 110 → 010 → 011 → 001
 1     5     4     6     2     3     1
```

起始状态可以不同；反转时顺序相反。对于该 120° 霍尔假设，相邻状态应只改变一位，不应稳定出现 000/111。若出现这些状态，需要检查电平、上拉、供电及霍尔类型。

记录到变化顺序只能确认霍尔状态序列，不能单独证明换相表正确。还需根据厂商换相表、霍尔校准或反电动势测量确认它与 U/V/W 相线的对应关系。

## 3. USB / UDP 十三通道输出

USB 使用 FireWater 文本格式，每行十三个数字，以逗号分隔、换行结束。默认每 10 ms 输出一次。

| VOFA 通道 | 信号 | 含义 |
|---|---|---|
| 0 | IAA | A 电机 U 相电流采样 |
| 1 | IBA | A 电机 V 相电流采样 |
| 2 | ICA | A 电机 W 相电流采样 |
| 3 | IBUSA | A 电机母线电流采样 |
| 4 | IAB | B 电机 U 相电流采样 |
| 5 | IBB | B 电机 V 相电流采样 |
| 6 | ICB | B 电机 W 相电流采样 |
| 7 | IBUSB | B 电机母线电流采样 |
| 8 | TEM | 温度采样 |
| 9 | VBUS | 母线电压采样 |
| 10 | HAL_A_B | B 电机霍尔 A，PE3 |
| 11 | HAL_B_B | B 电机霍尔 B，PE4 |
| 12 | HAL_C_B | B 电机霍尔 C，PE0 |

前十路为 0～65535 的原始 ADC 值，尚未换算为电流、电压或温度；后三路为 0/1。霍尔每帧使用同一次 GPIO 快照。

UDP 已增加相同的数据输出，通过网络任务队列发送，默认目标为 `192.168.1.100:5002`，源端口为 5000。原有目标端口 5000 的二进制状态协议保留。VOFA 应监听 UDP 5002 并选择 FireWater。

网络参数位于 `Core/Network/net_config.h`。USB 忙、UDP 离线或队列满时可以丢帧，两种输出独立提交。100 Hz 显示适合缓慢观察，不能完整记录高速霍尔边沿或相电流细节。

上述输出代码已编译、链接并生成 HEX，未在本次工作中烧录或实测 USB/UDP/VOFA。

## 4. ADC 数值不变化的排查

用户截图显示接收时间持续推进，但十路 ADC 多帧逐项相同，不能仅凭这一现象认定输入饱和或确定采样停止。

源码中发现明确配置错误：任务调用 `HAL_ADC_Start_DMA()`，ADC 却配置成 `ADC_CONVERSIONDATA_DR`，没有启用 ADC 的 DMA 数据传输。已修正为与周期软件采样匹配的配置：

```c
hadc1.Init.ContinuousConvMode = DISABLE;
hadc1.Init.ConversionDataManagement = ADC_CONVERSIONDATA_DMA_ONESHOT;
hdma_adc1.Init.Mode = DMA_NORMAL;
```

增加调试变量 `g_adcStats`：

| 字段 | 含义 |
|---|---|
| completedScans | 任务确认完成的扫描次数，正常约每秒增加 100 |
| timeouts | 等待 DMA 完成超时次数 |
| lastAdcError | 最近一轮记录的 ADC HAL 错误码 |
| lastDmaError | 最近一轮记录的 DMA HAL 错误码 |

生成的机器码显示，任务在每轮完成后会重新读取 DMA 缓冲区，未发现读数被移到循环外。修正已编译、链接，但尚未确认用户截图对应的运行固件是否包含修正，因此实际故障原因和修正效果仍待实机验证。

下一步应确认下载版本、观察计数及错误码，并在改变模拟输入时对照 `0x30000000` DMA 缓冲区和输入引脚电压。

## 5. 定时器触发 ADC 与 FOC 频率

用户要求先讨论，暂不实现定时器触发，当前仍保留软件启动 ADC 的方式。

定时器硬件触发可以稳定采样周期，也可使电流采样与 PWM 同步。对于 A 电机，讨论的起始方案为：

| 项目 | 建议初始频率 |
|---|---:|
| TIM1 中心对齐互补 PWM | 20 kHz |
| ADC 电流采样 | 每个 PWM 周期一次，即 20 kHz |
| FOC 电流环 | 20 kHz |
| 速度环 | 约 1 kHz |
| USB / UDP 显示 | 100 Hz |

这些是初始设计建议，需要结合电感、转速、采样电路、计算时间及功率级发热确认。

```text
TIM1 PWM → 同步触发 ADC → 电流采样完成
        → 取得编码器角度 → FOC → 更新 PWM
```

若 TIM1 时钟为 240 MHz，中心对齐、PSC=0、ARR 约 6000，可得到约 20 kHz PWM。具体触发可考虑 TIM1 CH4 配合 TRGO/TRGO2，需确认事件路由并避免一个完整 PWM 周期触发两次。

采样点必须位于电流检测电路有效且已稳定的窗口内。下桥臂电阻采样和相线电流采样的窗口要求不同，尚未确认本板具体拓扑。

A 电机相电流应进入快速采样路径，温度、母线电压及 B 电机数据另行安排。不能直接把现有十通道低频扫描流程当作完整的 FOC 电流反馈方案。

## 6. 硬件 SPI 读取磁编码器

### MT6816

- 四线 SPI Mode 3，MSB 优先。
- 读取 0x03/0x04 获得 14 位机械角度，检查偶校验及弱磁报警。
- 两次 16 位传输共 32 个时钟，5 MHz 下纯传输约 6.4 μs，不包含软件及片选间隔。

### MT6835

- 四线 SPI Mode 3，MSB 优先，最高 SPI 时钟 16 MHz。
- 21 位角度分辨率，不等于 21 位绝对精度。
- 建议使用连续读角度命令 `0xA003`，读取 0x003～0x006。
- 两字节命令加四字节返回数据，共六字节、48 个时钟。
- 返回内容包含 21 位角度、3 位状态和 CRC。
- 第一组角度在 CS 下降沿锁存；整组读取期间保持 CS 为低。

| SPI 时钟 | MT6835 六字节纯传输时间 |
|---|---:|
| 5 MHz | 9.6 μs |
| 10 MHz | 4.8 μs |

接收数组若前两字节为命令期间返回的数据，可按如下方式解析后续数据；使用前仍须完成 CRC 和状态校验：

```c
uint32_t angle_raw = ((uint32_t)rx[2] << 13)
                   | ((uint32_t)rx[3] << 5)
                   | ((uint32_t)rx[4] >> 3);
uint8_t status = rx[4] & 0x07;
uint8_t crc = rx[5];
```

20 kHz 控制周期为 50 μs，需要把编码器传输、校验、FOC 计算和 PWM 更新的最坏执行时间全部纳入预算。中断内不能依赖毫秒 Tick 实现长时间阻塞超时；通信失败需要有明确处理。

当前 SPI1/2/3 仍为 4 位数据、Mode 0；SPI4 用于 W5500。编码器实际接入哪一路 SPI 尚未确定，读取驱动和 20 kHz 调用尚未实现。

## 7. 机械角度换算电角度

FOC 的 Park 和反 Park 变换使用转子电角度：

```text
电角度 = 方向 × 极对数 × 机械角度 − 电角度零点偏置
```

结果归一化到一圈。方向和零点必须校准；若 A 电机也是六对极，机械转一圈对应六个电角度周期。不能仅依据 B 电机参数认定 A 电机极对数。

MT6835 一机械圈对应 2^21 个计数，可在整数域换算。若机械角度已按选定方向归一化：

```c
uint32_t electrical =
    (mechanical_raw * pole_pairs - electrical_zero) & 0x1FFFFFU;
```

`electrical_zero` 同样采用一电角度圈对应 2^21 的计数单位。反向处理应在换算中明确加入。

## 8. FOC 中的 sin/cos

采用以下坐标约定时，Park 变换为：

```c
id =  i_alpha * cos_e + i_beta * sin_e;
iq = -i_alpha * sin_e + i_beta * cos_e;
```

反 Park 变换为：

```c
v_alpha = vd * cos_e - vq * sin_e;
v_beta  = vd * sin_e + vq * cos_e;
```

同一控制轮可以复用 sin/cos。后续若补偿采样到电压实际施加之间的延时，反 Park 可使用预测角度。

讨论过的函数单位区别：

| 函数 | 角度单位 |
|---|---|
| sinf / cosf | 弧度 |
| arm_sin_f32 / arm_cos_f32 | 弧度 |
| arm_sin_cos_f32 | 度 |

## 9. sin/cos 查表方案

将一个电角度周期等分，预存每个位置的 sin 值：

```text
sin_table[i] = sin(2π × i / N)，i=0～N−1
```

利用 `cos(θ)=sin(θ+π/2)`，只需一张 sin 表。

| 表长度 | 电角度步距 | 单张 float 表占用 |
|---|---:|---:|
| 1024 | 0.3516° | 4 KB |
| 2048 | 0.1758° | 8 KB |
| 4096 | 0.0879° | 16 KB |
| 8192 | 0.0439° | 32 KB |

直接截取下标会造成阶梯误差。线性插值使用角度低位，在相邻两点间计算结果，因此不再直接受表格步距限制。讨论最终聚焦于 4096 点 sin 表加线性插值；这不是唯一可行选择，1024/2048 点加插值也可满足许多应用。

对 21 位电角度和 4096 点表：

```text
高 12 位：表格下标
低 9 位：插值比例
cos 下标：sin 下标偏移 1024，并按 4096 取模
```

```c
static float sin_table[4096];

void FOC_SinCos(uint32_t electrical, float *sin_e, float *cos_e)
{
    electrical &= 0x1FFFFFU;
    uint32_t index = electrical >> 9;
    float fraction = (electrical & 511U) * (1.0f / 512.0f);
    uint32_t next = (index + 1U) & 4095U;

    float a = sin_table[index];
    float b = sin_table[next];
    *sin_e = a + fraction * (b - a);

    index = (index + 1024U) & 4095U;
    next = (index + 1U) & 4095U;
    a = sin_table[index];
    b = sin_table[next];
    *cos_e = a + fraction * (b - a);
}
```

以上为讨论示例，尚未加入工程。

## 10. 查表数据的生成方式

### 方式一：电脑离线生成

用 Python 等工具提前计算 sin 值，输出 `const float` C 数组。编译后表存放于 Flash，启动时无需计算。4096 点表占 16 KB Flash，需结合本工程 128 KB 的链接范围评估容量。

### 方式二：初始化时生成

用户提出初始化时执行一遍 sin 运算建立表，该方式可行。使用全局或 static 数组存入 RAM，禁止放在函数栈上。

```c
#include <math.h>
#include <stdint.h>

#define SIN_TABLE_SIZE 4096U
static float sin_table[SIN_TABLE_SIZE];

void FOC_SinTableInit(void)
{
    const float step = 6.28318530718f / SIN_TABLE_SIZE;
    for (uint32_t i = 0; i < SIN_TABLE_SIZE; ++i)
        sin_table[i] = sinf(step * (float)i);
}
```

该声明与上一节的 `sin_table` 是同一张表，合并代码时只保留一处定义。

初始化顺序：

```text
系统及外设初始化
    ↓
FOC_SinTableInit：生成4096点表
    ↓
完成必要的采样、编码器与电角度零点校准
    ↓
启动控制中断及电机控制
```

初始化计算 4096 次 sinf，占用 16 KB RAM；生成完成后，20 kHz 控制循环仅做查表和插值，不再执行三角函数。

此方案尚处于讨论阶段，未添加查表代码、磁编码器驱动或 FOC 控制功能。

## 11. 后续需要确认

- 当前板卡是否下载了 ADC DMA 配置修正后的固件，以及实际采样是否恢复更新。
- A 电机的极对数、电流检测拓扑、额定参数及最高转速。
- 最终使用 MT6816 还是 MT6835，以及实际 SPI 接口与引脚。
- 编码器方向、机械角与电角度零点的校准方法。
- PWM、采样窗口及电流环时序，完整控制链路的最坏执行时间。
- 查表最终点数、RAM 放置方式及初始化耗时。

## 12. 参考资料

- [ST 六步霍尔控制说明](https://wiki.st.com/stm32mcu/wiki/STM32MotorControl%3A6-step_Firmware_Examples_User_Manual)
- [霍尔相序校准示例](https://www.mathworks.com/help/mcb/gs/hall-sensor-sequence-calibration-bldc-motor.html)
- [STM32H7 HAL 与 LL 驱动手册](https://www.st.com/resource/en/user_manual/dm00392525-description-of-stm32h7-hal-and-lowlayer-drivers-stmicroelectronics.pdf)
- [ST 电机控制资料：PWM 与电流采样同步](https://www.st.com/resource/en/magazine/stmicroelectronics-stspin-motor-control-2018.pdf)
- [MT6816 数据手册](https://uploadcdn.oneyac.com/attachments/files/brand_pdf/magntek/4E/F4/MT6816CT-AKD.pdf)
- [MT6835 官方中文数据手册](https://www.magntek.com.cn/upload/pdf/202312/MT6835_Rev.1.3_%E4%B8%AD%E6%96%87%E7%89%88.pdf)
