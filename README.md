# CH570Q 无线串口

一对基于 CH570Q 的 2.4 GHz 无线模块，可把两台设备的 UART 连成一条双向数据链路。两端使用同一份固件，接好串口后即可通过板载按键配对。

## 项目特点

- **按键配对**。两端各按住约 3 秒再松开即可发起配对，两灯常亮后就能收发。长按约 9 秒再松开可清除本机绑定。
- **掉电记忆与自动回连**。模块保存对端身份，重新上电或连接中断后会自动寻找原来的对端。
- **多信道配对与失联换频**。配对和回连在 39、19、0 三个公共信道间轮换，双方从另外 37 个候选信道中协商业务信道。正常传输使用协商好的信道，持续失联后会尝试下一候选并重新建立链路。
- **双向 UART 透传**。两端均可收发二进制数据，UART 为 115200、8N1。无线链路使用 1 Mbps PHY，提供包确认、重传和去重。
- **状态指示与看门狗**。LED 显示未配对、配对中、正在回连和已连接等状态。看门狗可在程序卡死时触发复位。

## 快速使用

1. 断电接线。每只模块接 3.3 V 电源，并与各自连接的设备共地。
2. 将设备 TX 接模块 RX（PA0），设备 RX 接模块 TX（PA1）。串口设为 **115200、8N1、无流控**。
3. 两只模块上电后，各按住 PA2 按键约 3 秒再松开。等待两灯常亮即可通信。使用多对模块时请逐对配对。

清除配对时，按住当前模块的 PA2 约 9 秒再松开。灯变为慢闪后即可重新配对。接线和完整灯态说明见[一页使用说明](firmware/docs/CH570Q无线串口简明使用教程.docx)。

## 硬件与固件

| 目录或文件 | 内容 |
| --- | --- |
| [固件 HEX](firmware/bin/ch570q_p3.hex) / [BIN](firmware/bin/ch570q_p3.bin) | 可烧录的固件文件，附 [SHA256 校验值](firmware/bin/SHA256SUMS) |
| [MRS 3 工程](firmware/CH570Q_UART_P3.wvproj) | 包含 `.project`、`.cproject`、`.template` 配套文件 |
| [固件源码](firmware/) / [WCH SDK](firmware/vendor/) | 应用、射频链路、板级驱动、配对存储和构建所需第三方文件 |
| [硬件工程](Hardware/CH570Q无线串口.epro2) | 嘉立创 EDA 专业版可编辑工程 |

硬件采用 32 MHz 外部晶振。PA2 按键按下接地并启用内部上拉，PA7 指示灯高电平亮。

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

## 实板验证

仓库中的固件已通过实板按键配对、断电后自动回连和 115200 双向各 64 KiB 的逐字节校验。共存测试使用两对模块，其中一对运行仓库固件，另一对运行不同的固件构建作为对照。每对各测试 120 秒，合计约 5.54 MB 数据逐字节一致。用仓库源码重新编译可得到与实测固件一致的 HEX/BIN。

重新建立链路时，串口数据可能丢失。多对共存的实测规模为两对，通信距离取决于实际天线和环境。

## 天线来源与第三方文件

板载 2.4 GHz PCB 天线参考 Fika's group 的《CH570无线串口工具，支持F103无线下载》。本板使用 `ANT-F-1-2.4G-0.8mmFR4-WCH` 封装，该封装适配 0.8 mm FR4。[参考项目](https://oshwhub.com/fikasgroup/ch570q-uart1)

参考项目页面标注为 Public Domain，页尾同时附有非商用的复刻声明。天线封装的再分发和商用授权仍需按具体封装来源确认。[平台项目许可说明](https://oshwhub.com/page/license-agreement)

固件依赖沁恒 WCH SDK 和 RF 静态库。配置保存使用的 Flash SPI 操作改编自 WCH 驱动。相关源码保留原版权及 WCH 芯片使用说明，见[供应商文件说明](firmware/vendor/README.md)及[配置 Flash 驱动](firmware/drivers/p3_flash.c)。
