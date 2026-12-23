# ADC DMA / VOFA

`ADC_Values_t` 定义在 `Core/Peripherals/adc.h`，`g_adcValues` 保存最近一次完整扫描的原始 16 位 ADC 值（0～65535）。IBUSA、IBUSB 分别为两台电机的母线电流。TEM 对应板上的 TEMP 引脚。

默认每 10 ms 软件触发一次十路扫描，DMA 完成后更新结构体，通过 `ADC_OutputPrintf`（使用 vsnprintf 格式化）生成一整行数据，同时提交 USB CDC 和 UDP。USB 忙或未连接时跳过 USB 帧；UDP 独立排队，离线或队列满时跳过，不影响 USB。这适合观察低频变化，不适合观测高速电机相电流细节。

ADC 使用 `ContinuousConvMode=DISABLE`、`ADC_CONVERSIONDATA_DMA_ONESHOT` 和 `DMA_NORMAL`，每次软件启动恰好扫描十路。此前源码错误配置为 `ADC_CONVERSIONDATA_DR`，与任务中的 DMA 采样方式不匹配，已修正。此修正已编译、链接，尚未烧录实测。

调试器可观察 `g_adcStats`：`completedScans` 应持续增加，`timeouts` 正常应保持 0；`lastAdcError` 和 `lastDmaError` 保存最近一轮的 HAL 错误码。DMA 未完成时不发送本轮数据。若仍在不断收到新行而数值稳定在 65535，应继续检查输入是否饱和，不能仅凭显示值恒定判断采样停止。

UDP 使用与 USB 完全相同的十三通道 FireWater 文本，一个数据报一行，不带二进制协议头。开发板源端口为 5000，目标默认 `192.168.1.100:5002`；通过 `Core/Network/net_config.h` 中的 `NET_UDP_PEER_IP` 和 `NET_UDP_TELEMETRY_PORT` 修改。电脑网卡需使用对应 IP，VOFA 用 UDP 接收模式监听 5002 端口，解析协议选择 FireWater。原 5000 目标端口的二进制状态上报保留，请勿将遥测目标端口改为该端口混用。

输出顺序固定为：

```text
IAA,IBA,ICA,IBUSA,IAB,IBB,ICB,IBUSB,TEM,VBUS,HAL_A_B,HAL_B_B,HAL_C_B\n
```

实际行中仅包含十三个数字、逗号和末尾换行符，没有字段名。VOFA 选择 USB 虚拟串口和 FireWater 协议，原 ADC 通道 0～9 保持不变，新增通道如下：

| VOFA 通道 | 信号 | 引脚 | 数值 |
|---|---|---|---|
| 10 | HAL_A_B | PE3 | 0 或 1 |
| 11 | HAL_B_B | PE4 | 0 或 1 |
| 12 | HAL_C_B | PE0 | 0 或 1 |

三个霍尔状态来自 `MotorB_ReadHall()` 的同一次 GPIO 快照，每帧读取一次。周期仍为 10 ms，通过 `ADC_PRINT_PERIOD_MS` 调整，实际时间受 RTOS 调度及 USB 吞吐影响。观察霍尔时单独显示通道 10～12，把纵轴设为约 -0.2～1.2，避免被 ADC 数值量级掩盖。手动缓慢转动电机可观察相序；此周期输出可能漏掉快速变化，不能作为高速霍尔边沿记录。

| DMA 索引 | ADC 通道 | 信号 |
|---|---|---|
| 0 | IN3 | IBUSB |
| 1 | IN4 | VBUS |
| 2 | IN8 | TEM |
| 3 | IN10 | IAA |
| 4 | IN11 | IBA |
| 5 | IN14 | IAB |
| 6 | IN15 | IBB |
| 7 | IN16 | ICA |
| 8 | IN17 | IBUSA |
| 9 | IN18 | ICB |

DMA 缓冲区独占 D2 SRAM 的 `0x30000000`～`0x3000001F`，不要复用此区域；开启 D-cache 时执行缓存维护。普通系统日志只保留 UART4 输出，`LOG_USB_ENABLED` 默认关闭，以免干扰 FireWater。

此前十通道版本已完成全部 C 源文件重编译、链接及 J-Link SWD 烧录校验。实机任务正常运行，ADC/DMA 错误码为 0，USB 已枚举；通过 COM8 实际读取五行数据，均为十个数字、逗号分隔并以换行符结束。多路输入出现 65535 满量程，需要进一步结合模拟输入、电源和参考电压检查。尚未验证 VOFA 界面中的波形。

新增三路霍尔及 UDP 输出的十三通道版本已编译、链接通过并生成 HEX，尚未烧录或实测 USB/UDP/VOFA 输出。

验证记录：`build/verify-adc-flash.log`、`build/verify-adc-runtime.log`、`build/verify-adc-usb.txt`。EIDE 工程已补入 `Core/Peripherals/dma.c`。
