# CH570Q 无线串口

基于 CH570Q 的 2.4GHz 双向 UART 透传模块。本仓库保留普通 R10 固件、构建所需源码与 WCH SDK、MRS 工程、最终 HEX/BIN 和硬件工程。

## 使用

- 供电：3.3V；外部晶振：32MHz。
- UART：115200，8 位数据，1 位停止，无校验、无流控。
- PA0 为 RX，接设备 TX；PA1 为 TX，接设备 RX；每只模块与所连接设备共地。
- PA2 按键按下接地，内部上拉；PA7 LED 高电平点亮。
- 两端各长按按键约 3 秒后松开，两灯常亮即配对成功；多对模块逐对操作。
- 长按约 9 秒后松开清除当前模块配对；正常保存后重新上电自动回连。

[一页 Word 使用说明](firmware/docs/CH570Q无线串口简明使用教程.docx)

## 文件

| 目录或文件 | 内容 |
| --- | --- |
| `firmware/bin/ch570q_p3.hex` | MRS / WCHISPTool 下载文件，两端使用同一份 |
| `firmware/bin/ch570q_p3.bin` | 同版本原始二进制 |
| `firmware/bin/SHA256SUMS` | 发布文件 SHA256 |
| `firmware/CH570Q_UART_P3.wvproj` | MRS 3 工程，连同隐藏的 `.project`、`.cproject`、`.template` 一起保留 |
| `firmware/app` 至 `firmware/services` | 最终应用、驱动、协议与配置保存源码 |
| `firmware/vendor` | 构建所需 WCH SDK 和 RF 静态库 |
| `Hardware/CH570Q无线串口.epro2` | 嘉立创 EDA 专业版硬件工程 |

P2 命名的链路和射频驱动是 R10 正在使用的底层实现。源码中的内部诊断宏默认关闭。

## 编译

使用 MRS 配套 **WCH RISC-V GCC12 12.2.0**。在仓库根目录运行 PowerShell：

```powershell
.\firmware\tools\build_r10.ps1
```

脚本默认查找本机 `E:\MRS\MounRiver_Studio3` 的工具链；其他安装位置可通过 `-ToolchainBin` 或环境变量 `WCH_GCC_BIN` 指定 GCC12 的 `bin` 目录。输出为 `firmware/build/p3/ch570q_p3.hex` 和 `.bin`，发布目录 `firmware/bin` 不会自动覆盖。

## 下载

1. WCH-LinkE DIO 接 PA0、CLK 接 PA1、GND 共地，目标板供电；断开 UART TX/RX。
2. 已运行本程序的板，按住 PA2 上电约 1 秒后松开，LED 持续急闪即进入维护模式。
3. 在 MRS 3 打开 `firmware/CH570Q_UART_P3.wvproj`。下载配置为 CH570/2、1-wire serial、地址 `0x00000000`，目标文件为 `bin/ch570q_p3.hex`。
4. 勾选 Erase、Program、Verify，取消 Reset。若提示读保护开启，再勾选 Disable Code-Protect；解除保护会清除程序及配对数据。
5. 下载并校验成功后断电，改回 UART 接线，松开 PA2 重新上电。

也可通过串口 ISP 使用同一 HEX：先在 WCHISPTool 开始下载等待，再给目标板上电。下载完成后释放串口。

## 当前功能与验证范围

R10 使用 1M RF，支持按键配对、绑定保存、双向透传、失联后自动重新协商信道、自动回连及看门狗。公共信道为 39、19、0，业务候选信道为 1～18 和 20～38。自动换频发生在失联后，不保证切换期间的所有输入字节都保留。

此前实板验证覆盖单对配对、断电回连、115200 双向传输及两对设备各 120 秒通信。本次精简工程已重新构建，HEX/BIN 与已验证 R10 发布文件逐字节一致；未将两对实测扩展为 20 对或远距离通信保证。

## 第三方文件

WCH SDK 源文件与 RF 二进制库保留原版权声明及 WCH 芯片使用限制，见各文件头和 `firmware/vendor/README.md`。
