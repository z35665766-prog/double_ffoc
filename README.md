# STM32H750 开发环境

`Core` 下的源码和头文件按功能放在同一目录。STM32CubeMX 仍按默认的 `Core/Src` 和 `Core/Inc` 布局生成代码。如需重新生成，请在临时副本中操作，再把变更合并到对应的功能目录。

## USB CDC / UART4 运行日志

`Core/Logging/log_task.c/.h` 创建独立低优先级 `logTask`，同一份日志同时输出到 USB CDC 虚拟串口和 UART4，保留原 UART4 输出。通过板载 USB 数据接口连接 PC，打开枚举出的虚拟串口即可查看。USB 未连接时跳过发送，忙时最多重试 30 ms；枚举前的日志不会补发，连接后可看到每秒状态日志。
串口设置：115200、8 数据位、1 停止位、无校验、无流控。PB9（TX）接 3.3V USB 串口模块 RX，GND 共地；PB8 为 UART4 RX，当前日志功能不需要连接。

上电输出 BOOT 日志，每约 1 秒输出 SYS（任务数、剩余堆、按键状态与事件）、CAN（入队、丢弃、bus-off）及 NET（芯片、链路、TCP 连接、收发计数）。读取按键标志不会清除事件。CAN 入队计数不代表对端已接收。

其他任务可包含 `log_task.h`，调用：

```c
Log_Write("application started");
Log_Printf("value=%lu", (unsigned long)value);
```

接口复制日志到队列，不等待队列空间，返回 1 表示入队，0 表示无效/未初始化/队列满；仅供任务上下文调用。无需自行添加换行。消息最多保留 159 个字符，超长截断；队列深度 8。`Log_Printf` 的调用任务建议至少分配 1 KB 栈，避免在小栈任务中格式化浮点数。不要从其他任务直接调用 UART4 发送接口。

`LOG_STATUS_MS`、`LOG_LINE_BYTES`、`LOG_QUEUE_DEPTH`、`LOG_UART_TIMEOUT_MS`、`LOG_USB_TIMEOUT_MS` 在头文件中配置。日志任务栈为 2048 字节；串口发送超时 30 ms，失败计入 `g_logStats.txErrors`，队列丢弃计入 `g_logStats.dropped`。

此前 UART4 验证：已编译、烧录，8 个任务启动，剩余 FreeRTOS 堆 3328 字节。通过调试器检查 UART4 的启动及两轮状态发送缓冲，HAL_UART_Transmit 均返回 HAL_OK；尚未在 PC 串口接收端验证。日志见 `build/verify-log.log`。

W5500 网络任务、宏配置、UDP/TCP 报文与 PC 测试方法见 [NETWORK.md](NETWORK.md)。

## CAN 心跳任务

`Core/CAN/can_task.c` 的独立 `canTask` 每 100 ms 向 FDCAN1 发送标准 ID `0x100`、向 FDCAN2 发送标准 ID `0x101`。两路均发送经典 CAN 数据帧、8 字节、无 BRS：字节 0～3 为递增计数器，4～7 为 HAL 毫秒时间戳，均为小端。首次发送在任务启动时执行。

两路名义波特率均为 1 Mbps（80 MHz 内核时钟，预分频 8，时间段 1+6+3，采样点 70%，SJW=1）。CAN2 保留 FD_BRS 控制器能力，但心跳仍使用经典帧、不启用 BRS。每路分配 3 个 8 字节发送 FIFO 元素，消息 RAM 偏移分别为 0 和 32 个 32 位字，已同步 `.ioc`。发送不等待 ACK；保留关闭自动重发的配置，接收报文丢弃。`g_canHeartbeat` 提供入队计数、跳过/失败计数和 bus-off 恢复尝试计数，入队成功不等于总线发送成功。

此前 888.889 kbps 固件已编译、烧录，调试在 tick 0/100/200 验证两路 ID、数据及 HAL 入队返回 HAL_OK，任务总数为 6。当前 1 Mbps 配置已修复 CAN2 SJW 及重新生成后丢失的 TX FIFO/RAM 配置，编译通过；本次未连接到 J-Link，尚未烧录。CAN 任务在启动前检查并补齐当前发送缓冲布局。尚未用 CAN 接收节点或分析仪确认线上接收。验证日志：`build/verify-can.log`。

## LED 任务

`Core/UI/led_task.c` 的独立 `ledTask` 统一控制指示灯。LED1～LED3（PE8/PE10/PE12）每 500 ms 同时翻转，完整亮灭周期为 1 秒。WORK（PC13）每 1 秒翻转，ERROR（PB5）每 2 秒翻转。早期版本的上板记录见 `build/verify-led.log`。

## 按键扫描

`Core/UI/key_scan.c` 实现独立 `keyScan` 任务，扫描 KEY1～KEY5（PD9～PD13），每 5 ms 采样，连续稳定 20 ms 后确认状态。默认低电平按下；有效电平由 `KEY_PRESSED_LEVEL` 指定，保留现有 GPIO 无上下拉配置，依赖板上电路提供稳定电平。

包含 `key_scan.h` 后，可读取 `g_keys.state[KEY_1]`（按下 1、松开 0）。`g_keys.flag[KEY_1]` 在新一次按下时置 1，松开不清除；消费任务应使用 `KeyScan_TakePress(KEY_1)` 原子读取并清除标志。长按不重复触发；未消费的多次按下合并为一个事件。

```c
if (KeyScan_TakePress(KEY_1)) {
  /* 执行 KEY1 触发的操作；事件标志已清除 */
}
```

已编译、下载并命中扫描任务入口，任务总数为 4；未按键时五个状态和事件均为 0。实际按键按下/松开及消抖效果尚需人工操作验证。

芯片：STM32H750VBT6；工具链：Keil ARM Compiler 5.06 update 7；编辑器：VS Code + Embedded IDE（cl.eide）+ Cortex-Debug。

## 使用

1. 用 VS Code 打开 `double_ffoc.code-workspace`，修改配置后执行“开发人员: 重新加载窗口”。
2. `Ctrl+Shift+B` 编译；也可通过 EIDE 工程面板构建。
3. 运行任务 `flash` 下载，或 `build and flash` 编译并下载。
4. `F5` 选择“STM32H750 J-Link 下载并调试”：先编译，再下载并停在 `main`。
5. “STM32H750 J-Link 附加调试”用于连接已有程序，使用与板上固件一致的 AXF 符号。

调试配置使用 AXF 读取符号、HEX 下载，避免 ARMCC AXF 段布局与 GNU GDB 的加载兼容性问题。输出位于 `build/double_ffoc/`。默认关闭优化并保留调试信息，便于断点与变量查看。

## 本机路径与接线

板上晶振为 **25 MHz**。PLL1 使用 M=5、N=192、P=2，SYSCLK=480 MHz、HCLK=240 MHz；PLL2 使用 M=25、N=160、P/Q/R=2，保持原代码的 80 MHz 外设内核时钟。`main.c`、`adc.c`、`stm32h7xx_hal_conf.h` 及 CubeMX `.ioc` 的相关时钟值已同步。

- ARMCC：`C:/Keil_v5/ARM/ARMCC`，由 `.vscode/settings.json` 配置。
- GNU GDB：`%USERPROFILE%/.eide/tools/gcc_arm/bin`。
- J-Link GDB Server：`%USERPROFILE%/.eide/tools/jlink/JLinkGDBServerCL.exe`。
- J-Link 下载器由 EIDE 的工具管理器管理，本机已安装。
- SWD：SWDIO→PA13、SWCLK→PA14、GND→GND、VTref→目标板 3.3V；建议同时连接 NRST。目标板需要供电。
- J-Link 型号参数为 `STM32H750VB`，接口 SWD，速度 4000 kHz；连接不稳定时降低速度。

保留了原 MDK 工程和 RVDS FreeRTOS 移植层；不能直接将编译器切换到 GCC，需同步迁移启动文件、链接脚本和 FreeRTOS 端口。

## 验证记录

2026-11-17：60 个源文件完整重编译成功，Flash 约 51.3 KB（128 KB 总容量），静态 RAM 约 28.4 KB。GNU GDB 可读取 `main` 符号。J-Link 经 SWD 成功识别 Cortex-M7，目标电压约 3.285 V。

已通过 J-Link GDB Server + GNU GDB 实际下载 HEX，断点停在 `main` 并验证单步；尚未验证 VS Code 完整 F5 会话。初次运行因原代码按 8 MHz 晶振配置导致 PLL1 锁定超时。用户确认实际晶振为 25 MHz 后已修正并重新编译、下载：断点成功命中 `StartDefaultTask`，SystemCoreClock=480000000、xSchedulerRunning=1、uxCurrentNumberOfTasks=3。后续再次附加时程序处于正常空闲任务，xTickCount 与 uwTick 均为 15091，未停在 Error_Handler 或 HardFault。该验证确认基本启动及任务调度，未覆盖 USB 枚举或其他外设功能测试。

验证日志：`build/verify-build.log`、`build/verify-debug.log`、`build/verify-runtime.log`、`build/verify-clock.log`、`build/verify-clock25.log`、`build/verify-runtime25.log`。

编译仍存在 CMSIS `cachel1_armv7.h:188` 的 ARMCC #1041-D 对齐警告；涉及缓存维护时需评估并验证，不应直接屏蔽。

配置参考：[Cortex-Debug 参数](https://github.com/Marus/cortex-debug/blob/master/debug_attributes.md)、[SEGGER J-Link Commander](https://kb.segger.com/J-Link_Commander)。

USB 双路日志修改已编译、链接通过，生成 build/double_ffoc/double_ffoc.hex；本次未烧录或验证 PC 接收。usbQueued 记录 USB 接受提交次数（不代表 PC 已接收），usbErrors 记录未连接、忙超时或提交失败次数，独立于 UART4 统计。

### 电机 B 三相电流校零与 16 路遥测

每次上电，ADC 任务以最初 100 次成功扫描的 IAB/IBB/ICB 原始计数分别求平均作为三相零点，超时扫描不计数；约 1 秒内须保持电机 B 三相无电流。平均值保留小数，本次运行不再更新，不写入 Flash。校零完成后开始遥测。

电流单位 A，公式为 `(ADC原始值 - 对应相零点平均值) * 3.3 / 65535 / (0.002 * 20)`，允许正负值，输出保留三位小数。`g_motorBCurrent` 可在调试器中查看采样次数、ready、三相零点及电流。

USB 与 UDP 同发 16 路 FireWater CSV：I0～I9 为原有 10 路 ADC 原始值；I10/I11/I12 为电机 B 的 A/B/C 相电流（A）；I13/I14/I15 为电机 A 的 A/B/C 霍尔。前 10 路没有换算。USB/UDP 均使用同一行快照。

### TC1047 温度与 17 路遥测

当前格式扩展为 17 路：I0～I9 原始 ADC；I10～I12 电机 B 三相电流（A）；I13 温度（℃）；I14～I16 电机 A 霍尔。USB/UDP 使用同一行数据。`lookup_table.c` 包含 -40～125 ℃共 331 个 0.5 ℃步进的 ADC 对照值，依据 TC1047 的 500 mV 零度偏置、10 mV/℃斜率及 3.3 V/16 位 ADC 生成。二分查表选择最近温度点，输出一位小数；超出表范围输出 `nan`，保持通道数和位置不变，不外推、不钳位到端点。0.5 ℃是显示步进，不代表测温精度。改变 ADC 参考电压时必须重新生成查表数据。

温度查表步进已更新为 0.1 ℃，共 1651 项，覆盖 -40～125 ℃；I13 仍输出一位小数，其余通道及超量程 nan 行为不变。0.1 ℃为输出步进，不代表传感器精度。

### W5500 SPI4 DMA

W5500 的 ReadBurst/WriteBurst 在长度 >=16 字节时使用 DMA，分块上限 512 字节；更短的地址头和寄存器访问保留轮询。SPI4 保持 15 MHz，TX 为 DMA1 Stream1，RX 为 DMA1 Stream2。网络任务通过 CMSIS 线程标志等待 SPI EOT 完成回调，等待期间释放 CPU，不进行忙等。WIZnet 回调返回前必须完成传输，片选由 ioLibrary 在返回后释放；整个 W5500 操作仍由 netTask 独占。

DMA 使用独立、32 字节对齐的 D2 SRAM1 中转缓冲区：TX 0x30000020～0x3000021F，RX 0x30000220～0x3000041F，避开 ADC 的 0x30000000～0x3000001F。支持普通数据位于 DTCM，执行必要的 D-cache 清理/失效。每块等待超时使用 NET_SPI_TIMEOUT_MS（10 ms），失败会中止 SPI、锁存故障并交由网络任务复位 W5500；故障清理中的 HAL Abort 使用有界轮询。正常 DMA 等待不会阻塞其他任务，少量寄存器轮询与数据复制仍有 CPU 开销。

调试器可查看 g_w5500DmaCompleted（完成的数据块数）、g_w5500DmaErrors（启动/传输/等待失败数）、g_w5500DmaTimeouts（等待超时数），计数跨网络重连保留。已编译、链接、生成 HEX，并核对链接映射中的缓冲地址及回调绑定；尚未烧录或验证真实网络收发、故障恢复和耗时。
