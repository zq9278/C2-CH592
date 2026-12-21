# C2-CH592 (DIY Project)

## Project Overview / 项目简介
- **Goal / 功能目标**: 微型空心杯四轴飞控与遥控器系统（2× 飞控 `C2-FC20-CH592 V2.0 2S` + 1× 遥控器 `C2-Remoter-CH592 WCH-PIFA 2.4G V2.0 1S 18650` 拼板）
- **MCU / Core Hardware**: WCH `CH592F` / `CH592X` (RISC-V 2.4GHz + BLE 5.4) + `QMI8658C` 六轴 IMU + `SE2060` 电机驱动 MOS + `XL-1010RGBC-2812B` RGB LED + `TM-4175-B-A` 五向微调 + `J16` 双摇杆 + `MTS102` 拨动开关
- **PCB Specs**: `110.1 × 64.3 mm`, 2 层板, `1.2 mm FR4`, 3× 板载 2.4GHz 天线（2× 飞控蛇形天线 + 1× 遥控器 PIFA 天线）
- **KiCad 10 Engineering Status (`pcb-design-skill` 规范重建 & 门禁通过)**:
  - **4 页层次化原理图**：`Root` + `FC1.kicad_sch` + `FC2.kicad_sch` + `Remote.kicad_sch`（采用 KiCad 10 官方标准符号 + 本地 `C2_CH592_Lib.kicad_sym` 芯片/电源符号、规范化网络名、正交连线、电源树、`PWR_FLAG`、`no_connect`，**ERC `0` error**）
  - **原生 KiCad 10 PCB + 3D 模型**：146 个项目本地封装（`libs/C2_CH592_FP.pretty`，已配置 `fp-lib-table` & `sym-lib-table`）并绑定 3D STEP 模型 + `C2-CH592-Panel.kicad_dru` 嘉立创 2 层板约束规则
  - **门禁校验**：`pcb-design-skill` `run_drc.py`（含 `--refill-zones --schematic-parity`）与 `project_report.py` 均通过（`STATUS: needs_review`, `BLOCKERS: []`, **ERC `0` error**, **DRC `0` error**, **`0` 短路**, **`0` 阻焊桥**, **`0` 未连接**）

## Directory Structure / 目录说明

| Folder | Purpose / 对应内容 |
| :--- | :--- |
| `01_Docs` | 4 页原理图 PDF、3D 顶底层渲染预览、提取网表 CSV、`pcb_design_skill_report.json` 门禁证据报告 |
| `02_Hardware/01_EDA` | **KiCad 10.0 完整工程**（`.kicad_pro/.kicad_pcb/.kicad_dru` + 4 页 `.kicad_sch` + `libs/` 符号/封装/3D 库 + 库表） |
| `02_Hardware/02_Fab_BOM` | 找回的原始嘉立创生产包（Gerber ZIP、BOM XLSX、CPL XLSX） |
| `03_Software/01_Firmware` | CH592 飞控与遥控器固件源码 |
| `03_Software/02_Host_App` | 调参上位机/地面站工具 |
| `04_3D_Mechanical/01_CAD_Source` | 3D 机架与遥控器外壳源文件 |
| `04_3D_Mechanical/02_Print_CNC` | 3D 打印 STL / 3MF / 切片配置 |
| `05_Tools` | WCHISP / WCH-Link 烧录与调参工具 |
| `06_Datasheets` | CH592、QMI8658C、SE2060 等芯片手册 |
| `07_Releases` | 定版成品发布包 |
| `99_Archive` | 历史旧版备份（含 `v1_raw_recovery/` 初版备份） |
