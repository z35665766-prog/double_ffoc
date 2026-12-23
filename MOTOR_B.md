# B 电机六步驱动（TIM8）

电机 B 与电机 A 使用相同的六步驱动方式：上桥 PWM、下桥 IO 常导通，换相顺序以及步长/占空比时间表与电机 A 共用。

## 引脚

| 相 | 上桥 PWM | 下桥 IO |
|---|---|---|
| U | TIM8_CH1 / PC6 | PA5 |
| V | TIM8_CH2 / PC7 | PB14 |
| W | TIM8_CH3 / PC8 | PB15 |

PA5/PB14/PB15 是 TIM8_CH1N/2N/3N 引脚，按普通推挽输出使用；TIM8 只启用主输出 CH1～3，不启用互补输出。TIM8 参数与 TIM1 相同：PSC=24-1、ARR=1000-1、PWM1，约 10 kHz。`.ioc` 已同步。

## 实现文件

- `Core/Peripherals/tim8_output_task.c/.h`：电机 B 任务，`Tim8Output_CreateTask()`；调试变量 `g_tim8CommandStepUs` / `g_tim8ActualStepUs`。
- `Core/Peripherals/tim1_output_task.c/.h`：电机 A 任务（原实现，复用同一套换相表与斜坡）。
- `Core/Peripherals/motor_ramp.c/.h`：A/B 共用的开环斜坡时间表（`MotorRamp_StepUs`、`MotorRamp_DutyPermille`、`MotorRamp_RunMs`）。
- `Core/Peripherals/motor_select.c/.h`：电机选择变量 `g_motorSelect`。
- `Core/Peripherals/tim.c`：`MX_TIM8_Init()`（在 `main.c` 中调用）。
- `Core/Peripherals/gpio.c`：PA5/PB14/PB15 推挽输出，初始低电平。

## 电机选择

在电机任务启动前设置 `g_motorSelect`（`motor_select.h`）：

- `MOTOR_SELECT_A`（当前默认）：仅电机 A 转动
- `MOTOR_SELECT_B`：仅电机 B 转动
- `MOTOR_SELECT_BOTH`：两电机同时转动

两个任务都会先等待 `g_adcStats.currentZeroReady`（ADC 电流零点校准完成），再读取选择变量；未选中的电机保持桥臂关闭并退出任务。电机 B 没有编码器，固定使用与电机 A 默认相同的开环斜坡；`g_tim1CommutationMode == TIM1_COMMUTATION_ENCODER` 只影响电机 A。步进节拍：电机 A 使用 TIM5 CC2 中断，电机 B 使用 TIM5 CC3 中断，互不冲突。

## 待验证

仅完成编译链接，尚未烧录和实测电机 B。

