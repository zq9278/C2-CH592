# wlink — WCH-Link / WCH-LinkE 命令行烧录工具

本目录存放开源 WCH-Link 烧录工具 `wlink.exe`（来自 [`ch32-rs/wlink`](https://github.com/ch32-rs/wlink) `nightly` Windows x64 构建，v0.1.3+），供上位机 **C2 Ground Studio** 在「固件管理」页直接调用以烧录 **CH592F（飞控）** 与 **CH592X（遥控器）**。

## 为什么选用该版本
- 原生支持 **CH592 / CH591 (`--chip CH59X`)**，默认 CodeFlash 起始地址 `0x00000000`，支持 `.hex`、`.bin`、`.elf`。
- 同时支持 Windows 官方 **WCHLinkDrv (`WCHLinkW64.SYS`)** 与 **WinUSB (Zadig)** 两种驱动。
- 支持探针枚举 (`list`)、芯片状态读取 (`status`)、擦除 (`erase`)、烧录并复位运行 (`flash --erase`)、RV/DAP 模式切换 (`mode-switch --rv`) 及 3.3V/5V 供电控制 (`set-power`)。

## Windows 驱动配置（首次使用必看）
WCH-LinkE 插入电脑后会有两个接口：
- `Interface 0` (`USB\VID_1A86&PID_8010&MI_00`)：**WCH-Link 调试烧录接口**
- `Interface 1` (`USB\VID_1A86&PID_8010&MI_01`)：板载虚拟串口（例如 `COM4`）

若设备管理器中 `WCH-Link` 显示黄色感叹号（错误代码 28，驱动未安装），任选其一安装即可：
1. **方式 A（推荐，内置 WHQL 签名官方驱动）**：直接双击本目录下的 [`driver/install_driver.bat`](driver/install_driver.bat)（会弹出 Windows UAC 管理员确认框，点「是」自动通过 `pnputil` 安装微软 WHQL 签名的 `WCHLinkWDM.INF` / `WCHLinkW64.SYS`）。
2. **方式 B（开源免装 IDE）**：下载运行 [Zadig](https://zadig.akeo.ie/) → `Options` 勾选 `List All Devices` → 下拉选择 **`WCH-Link (Interface 0)`**（确认 USB ID 为 `1A86 8010`，切勿选成 Interface 1 串口）→ 目标驱动选 **`WinUSB`** → 点击 `Install Driver`。

## CH592 接线与首次调试注意事项
- 飞控与遥控器 `J2` 4P SWD 引脚：`3V3`、`GND`、`SWDIO (PB14)`、`SWDCK (PB15)`。
- **全新未解锁调试口的 CH592**：出厂默认关闭两线仿真调试接口，需先按住 `BOOT` 接 USB 用 `WCHISPTool` 开启一次「开启两线仿真调试接口」，之后即可永久通过 WCH-Link 反复烧录。
- 命令行手动示例：
  ```powershell
  .\wlink.exe list
  .\wlink.exe --chip CH59X status
  .\wlink.exe --chip CH59X flash --erase ..\..\03_Software\01_Firmware\build\c2_fc_ch592f.hex
  .\wlink.exe --chip CH59X flash --erase ..\..\03_Software\01_Firmware\build\c2_rc_ch592x.hex
  ```
