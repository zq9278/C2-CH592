# C2-CH592 (DIY Project)

## Project Overview / 项目简介
- **Goal / 功能目标**: 微型空心杯四轴飞控与遥控器系统（2× 飞控 `C2-FC20-CH592 V2.0 2S` + 1× 遥控器 `C2-Remoter-CH592 WCH-PIFA 2.4G V2.0 1S 18650` 拼板）
- **MCU / Core Hardware**: WCH `CH592F` / `CH592X` (RISC-V 2.4GHz + BLE 5.4) + `QMI8658C` 六轴 IMU + `SE2060` 电机驱动 MOS + `XL-1010RGBC-2812B` RGB LED + `TM-4175-B-A` 五向微调 + `J16` 双摇杆 + `MTS102` 拨动开关
- **PCB Specs**: `110.1 × 64.3 mm`, 2 层板, `1.2 mm FR4`, 3× 板载 2.4GHz 天线（2× 飞控蛇形天线 + 1× 遥控器 PIFA 天线）
- **Recovery Status / 工程还原状态**:
  - 已从嘉立创生产资料（KiCad 10.0.8 Gerber X2 + Drill + BOM + CPL）高保真还原 KiCad 10 工程
  - **DRC 验证**：`0` 短路 / `0` 间距违规 / `0` 未连接网络（131 网络、130 电气封装 / 627 焊盘含自定义多边形 MOS 焊盘、1239 过孔、1359 走线、620 圆弧、14 铺铜区含 8 个 B.Cu MOS 散热铺铜、3 个 RF 天线禁铺区、6 个旋转 MTS102 镀铜腰形槽孔全部完整还原）

## Directory Structure / 目录说明

| Folder | Purpose / 对应内容 |
| :--- | :--- |
| `01_Docs` | 还原报告、提取网表 CSV、还原原理图 PDF、3D 渲染预览图、方案笔记 |
| `02_Hardware/01_EDA` | **KiCad 10.0 还原工程** (`C2-CH592-Panel.kicad_pro/.kicad_pcb/.kicad_sch`) |
| `02_Hardware/02_Fab_BOM` | 找回的原始嘉立创生产包（Gerber ZIP、BOM XLSX、CPL XLSX） |
| `03_Software/01_Firmware` | CH592 飞控与遥控器固件源码 |
| `03_Software/02_Host_App` | 调参上位机/地面站工具 |
| `04_3D_Mechanical/01_CAD_Source` | 3D 机架与遥控器外壳源文件 |
| `04_3D_Mechanical/02_Print_CNC` | 3D 打印 STL / 3MF / 切片配置 |
| `05_Tools` | WCHISP / WCH-Link 烧录与调参工具 |
| `06_Datasheets` | CH592、QMI8658C、SE2060 等芯片手册 |
| `07_Releases` | 定版成品发布包 |
| `99_Archive` | 历史旧版归档 |
