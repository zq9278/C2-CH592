# C2-CH592 (DIY Project)

## Project Overview / 项目简介
- **Goal / 功能目标**: 微型空心杯四轴飞控与遥控器系统（包含 **2 个独立子工程** + **1 个三合一拼板合并工程**）
  1. `01_FC_C2-FC20-CH592` — 独立飞控单板 `C2-FC20-CH592 V2.0 2S`（`30 × 30 mm`, R2.5 圆角, 无邮票孔连接筋, 独立无前缀位号与标准电源网）
  2. `02_Remote_C2-Remoter-CH592` — 独立遥控器单板 `C2-Remoter-CH592 V2.0`（`110 × 52 mm`, 完整人体工学双翼 + 顶部 PIFA 天线半岛外框, 去除邮票孔缺口）
  3. `03_Panel_2FC_1Remote` — 三合一合并拼板工程（2× 飞控 + 1× 遥控器, `110.1 × 64.3 mm`, 保留原始拼板坐标与 4× 邮票孔桥接）
- **MCU / Core Hardware**: WCH `CH592F` / `CH592X` (RISC-V 2.4GHz + BLE 5.4) + `QMI8658C` 六轴 IMU + `SE2060` 电机驱动 MOS + `XL-1010RGBC-2812B` RGB LED + `TM-4175-B-A` 五向微调 + `J16_B5K` 双摇杆 + `MTS102` 拨动开关 + `1207` 无源蜂鸣器
- **3D STEP 模型覆盖**: 全部物理器件（含 `J16_B5K` 双摇杆、`TM-4175-B-A` 五向微调、`MTS102` 30°/150° 肩部拨动开关、`1207` 蜂鸣器、`PH1.25-2P` 电机座、`GH1.25` 3P/4P 排座、`XL-1010RGBC-2812B`、`SE2060` DFN-8、`CH592F/X`、`QMI8658C` 及全部阻容/二极管/LED）均已通过刚体坐标拟合精确匹配 3D STEP 模型（公共 LCSC 模型统一存放于 `02_Hardware/01_EDA/_Shared_3DModels/`，通过 `${KIPRJMOD}/../_Shared_3DModels/` 共享）。
- **门禁验证 (`pcb-design-skill` + KiCad 10.0.9)**:
  - 全部 3 个工程：`ERC 0 Error`、`DRC 0 Error`（含 `--refill-zones --schematic-parity`）、`0` 短路、`0` 阻焊桥、`0` 未连接、`project_report.py` `STATUS: needs_review` / `BLOCKERS: []`（自动化初检通过，下单前需人工确认 DFM 与 SMT 贴片预览）。

## EDA Engineering Layout / 工程目录结构

| Path | Description / 说明 |
| :--- | :--- |
| `02_Hardware/01_EDA/01_FC_C2-FC20-CH592/` | 子工程 1：飞控单板 KiCad 10 工程 (`C2-FC20-CH592_V2.0.kicad_pro`) |
| `02_Hardware/01_EDA/02_Remote_C2-Remoter-CH592/` | 子工程 2：遥控器单板 KiCad 10 工程 (`C2-Remoter-CH592_V2.0.kicad_pro`) |
| `02_Hardware/01_EDA/03_Panel_2FC_1Remote/` | 合并工程：2飞控+1遥三合一拼板 KiCad 10 工程 (`C2-CH592-Panel.kicad_pro`) |
| `02_Hardware/01_EDA/_Shared_3DModels/` | 共享 LCSC 3D STEP 模型库（供 3 个工程共同引用，避免重复冗余） |
| `02_Hardware/02_Fab_BOM/` | 找回的原始嘉立创生产包（Gerber ZIP、BOM XLSX、CPL XLSX） |
| `01_Docs/` | 3 个工程的原理图 PDF、顶/底/斜视 3D 渲染预览图与 `*_report.json` 门禁证据报告 |
| `03_Software/` | CH592 飞控与遥控器固件源码 (`01_Firmware`) 与调参上位机 (`02_Host_App`) |
| `04_3D_Mechanical/` | 机架与遥控器外壳结构文件 (`01_CAD_Source`) 与 3D 打印文件 (`02_Print_CNC`) |
| `05_Tools/` / `06_Datasheets/` / `07_Releases/` | 烧录工具、芯片规格书与定版发布包 |
| `99_Archive/` | 历史旧版备份（含 `v1_raw_recovery/` 初版恢复快照） |
