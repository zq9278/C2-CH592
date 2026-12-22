# C2-CH592 双端固件工程（飞控 CH592F + 遥控器 CH592X）

本工程采用 **CMake + Ninja + `riscv-none-embed-gcc`** 单仓多目标架构，一键生成飞控（`c2_fc_ch592f.hex/.bin`）与遥控器（`c2_rc_ch592x.hex/.bin`）固件，并配套离线单页 WebSerial 调参上位机 [c2_studio.html](../02_Host_App/c2_studio.html)。

## 1. 硬件关键规格锁定
- **电源与时钟安全红线**：两块板载无 DCDC 电感、无 32.768 kHz 晶振，已在 `CMakeLists.txt` 与 `bsp/ch592_core/ch592_core.h` 强制锁定 `DCDC_ENABLE=0`（LDO 模式）与 `CLK_OSC32K=1`（内部 32K LSI）。
- **飞控机头与电机布局（`WS2812 D5` 侧为机头 `+X`）**：
  - `M1 (J5, PB4 / PWM7)` = **前左 FL**（CW）
  - `M2 (J6, PB7 / PWM9)` = **后左 RL**（CCW）
  - `M3 (J7, PA9 / TMR0)` = **前右 FR**（CCW）
  - `M4 (J8, PA11 / TMR2)` = **后右 RR**（CW）
  - 四路统一 30 kHz PWM（`Period = 2000`），`duty = 0` 硬拉低零毛刺。
- **主控 IMU**：默认 **BMI270**（SPI0 7.5 MHz + Bosch 官方 328B Max-FIFO 配置 + `PA5 / INT2` 800 Hz 硬件 DRDY 触发），`align` 默认 `7 (CW270_FLIP)`，可在 WebSerial 上位机实时改方向验证。

## 2. 编译环境与一键构建

### 安装工具链
需要 `CMake >= 3.20`、`Ninja` 与 **`riscv-none-embed-gcc`**（推荐使用 WCH MounRiver 自带版本或 xPack `riscv-none-embed-gcc`，CMake 会自动探测是否支持 `WCH-Interrupt-fast`，若使用上游标准 GCC 则自动启用 `INT_SOFT` 软压栈）。

### 编译命令（PowerShell）
```powershell
cd 03_Software\01_Firmware

# 若 riscv-none-embed-gcc 已加入 PATH：
cmake -B build -G Ninja "-DCMAKE_TOOLCHAIN_FILE=cmake/ch592_riscv.cmake"
cmake --build build

# 若指定自定义工具链目录：
cmake -B build -G Ninja "-DCMAKE_TOOLCHAIN_FILE=cmake/ch592_riscv.cmake" `
  "-DRISCV_TOOLCHAIN_DIR=C:/MounRiver/MounRiver_Studio/toolchain/RISC-V Embedded GCC/bin"
cmake --build build
```

编译产物位于 `build/`：
- 飞控固件：`build/c2_fc_ch592f.hex` / `build/c2_fc_ch592f.bin`
- 遥控固件：`build/c2_rc_ch592x.hex` / `build/c2_rc_ch592x.bin`

## 3. 烧录与 WebSerial 首次联调步骤
1. **烧录**：通过 `J2` 4P SWD（WCH-LinkE）或 `TP_ISP`（按住 `BOOT` 接 USB 用 `WCHISPTool`）分别烧录飞控与遥控器 `.hex`。
2. **遥控器首次摇杆校准**：拆桨，SW2 上锁，油门最低，其他三轴居中。关机按住五向键中心 **TRIM_OK**，长按 **SW4** 开机，红蓝灯交替闪烁后松开两键。静置 1 秒，左右杆沿边缘缓慢绕满四角，三轴回中、油门最低，静置后短按 TRIM_OK 保存。未对频时可离线校准。若要查看实时进度，先完成下一步对频，再按 [桌面端说明](../02_Host_App/c2-ground-studio/README.md) 操作。
3. **双端 2.4G 对频**：飞控首次上电自动进入对频（机头紫红快闪）；遥控关机按住 **`SW5 (LED)`** + 长按 **`SW4 (PWR)`** 开机，听到四升音即完成配对并写入 DataFlash。
4. **无桨 WebSerial 台架验收**：
   - 将 USB-TTL 接入飞控 `J9`（`RX↔TX`, `TX↔RX`, `GND↔GND`，无需接 5V 若已接电池）。
   - 用 Chrome / Edge 直接打开 `03_Software/02_Host_App/c2_studio.html`，点击 **连接串口 (115200)**。
   - 验证：① 晃动飞控，界面 3D 姿态（`WS2812` 机头）与手转方向完全一致（不对则调 `align` 并点 `save`）；② **拆掉螺旋桨**后逐个轻推 `M1(FL)/M2(RL)/M3(FR)/M4(RR)` 确认电机序号与转向无误；③ 拨动遥控器 `SW2/SW3/SW4/SW5` 观察通道与模式切换正常。
