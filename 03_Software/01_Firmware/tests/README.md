# 固件主机测试

在 01_Firmware 下使用本机 C11 编译器运行。下面以 PowerShell 和 Zig 0.13 的 C 前端为例。测试不用连接电路板。

    zig cc -std=c11 -Icommon -Iapps/rc_ch592x -Ibsp/board_rc_v2 tests/stick_calibration.c apps/rc_ch592x/input/stick_input.c common/math/fp_math.c common/protocol/rf_protocol.c common/protocol/msp_cli.c -o "$env:TEMP/c2-rc-test.exe"
    & "$env:TEMP/c2-rc-test.exe"

    zig cc -std=c11 -DC2_BOARD_FC_V2_H -DFC_MOTOR_PWM_PERIOD=2000 -Icommon -Iapps/fc_ch592f -Ibsp/board_fc_v2 tests/estop.c apps/fc_ch592f/state/fc_state.c -o "$env:TEMP/c2-stop-test.exe"
    & "$env:TEMP/c2-stop-test.exe"

第一个测试替换 ADC 与保存函数，验证采样、归位、写入失败恢复、分包校验及长行输出。第二个测试替换 IMU 状态和电机周期常量，验证显式急停后需重新收到低油门和上锁信号才能再次解锁。请另行使用实际硬件无桨验证。


## RV32 回归

编译两端固件并生成 compile_commands.json。将 riscv-none-embed 工具链目录加入 PATH，Python 环境需要 unicorn 2.1 或更新版本。在 build 目录运行以下命令。

    python ../tests/bench_rv32.py
    python ../tests/ahrs_rv32.py
    python ../tests/pwm_rf_rv32.py

第一项将 buttons.c、radio.c、estop.c、stick_calibration.c 分别编译后运行。按键测试检查开机组合键的长按、松开和后续正常按键。无线测试模拟射频 SDK 回调，覆盖接收忙、CRC 错误、遗漏 ACK 完成事件、重复序号、序号及计时器回绕、对频节奏、提示音事件消费和调度延迟。后两项使用本次编译的飞控固件测试姿态算法、混控及模拟寄存器输出。无线丢包率、板上时序和电机负载仍需实机验证。

    python ../tests/settings_rv32.py
    python ../tests/sleep_rv32.py

settings_rv32.py 模拟两页 DataFlash，检查旧版配置升级、损坏回退和功率档位。sleep_rv32.py 用遥控器实际二进制模拟 25 分钟界限、时钟回绕及解锁和校准状态。pwm_rf_rv32.py 另检查正桨、反桨模式下两个偏航方向的四路混控。以上均不会驱动实物电机。

SW4 回归覆盖短按、开机持续按住、按住期间触点短暂断开、唤醒有效采样和误触取消。sleep_rv32.py 还在实际链接的 50 Hz 任务中模拟三次长按，验证发出 ARM 请求时和飞控仍处于失控保护时都拒绝关机，双方锁定后允许关机。仿真到达关机函数入口即停，实际 PB12 唤醒需要在板上复核。

## 协议 v3 的时隙和避频

运行 bench_rv32.py 时，radio.c 还会验证首发与跨信道重发的序号、跳频表更新及确认丢失、过期控制帧拒收、30 ms 与 100 ms 保护边界、长任务阻塞后推进跳频时隙和时钟回绕。sleep_rv32.py 在仿真环境替代射频维护入口。实机另需跨过 SDK 的校准周期查看最长有效包间隔以及保护计数。

[双端整包写入、故障注入和正式版串口记录](../../../01_Docs/CH592_Studio_220/README.md)

## 2.0.21 弱信号恢复与 PWM 对照

`radio.c` 在 16 个首发位置遍历序号高四位，检查备用频率会轮换，不重复首发，也不选被排除的频率。`exercise_relock` 逐次丢弃 1 至 66 个连续时隙，模拟主频恢复与计时回绕，观察跟踪、扫描和失联阈值。该测试允许的最大重同步等待仅适用于仿真条件。RV32 指令预算专门为无线测试调高。

v2.0.22 配套固件的 `common/protocol/rf_protocol.h` 中 `C2_AIR_MBPS` 为 1。离线编译 2 Mbps 对照时将该常量设置为 2，成对重建飞控和遥控器，再执行测试。恢复 1 并重新构建两端后再打包。不能将两种速率的产物混合使用。

`pwm_rf_rv32.py` 检查 M1/M2 的最小下降沿间距、最大减量和硬关闭。TMR0 和 TMR2 时钟差需在板上查看，`airinfo` 只读输出当前速率和计数器读数，停用期间可能保留计数。需同时查看遥测的第三和第四路都在输出才能解释两路间隔。

[2.0.21 发布与实测记录](../../../01_Docs/CH592_Studio_221/README.md)
