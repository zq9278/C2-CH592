# 固件主机测试

在 01_Firmware 下使用本机 C11 编译器运行。下面以 PowerShell 和 Zig 0.13 的 C 前端为例。测试不用连接电路板。

    zig cc -std=c11 -Icommon -Iapps/rc_ch592x -Ibsp/board_rc_v2 tests/stick_calibration.c apps/rc_ch592x/input/stick_input.c common/math/fp_math.c common/protocol/rf_protocol.c common/protocol/msp_cli.c -o "$env:TEMP/c2-rc-test.exe"
    & "$env:TEMP/c2-rc-test.exe"

    zig cc -std=c11 -DC2_BOARD_FC_V2_H -DFC_MOTOR_PWM_PERIOD=2000 -Icommon -Iapps/fc_ch592f -Ibsp/board_fc_v2 tests/estop.c apps/fc_ch592f/state/fc_state.c -o "$env:TEMP/c2-stop-test.exe"
    & "$env:TEMP/c2-stop-test.exe"

第一个测试替换 ADC 与保存函数，验证采样、归位、写入失败恢复、分包校验及长行输出。第二个测试替换 IMU 状态和电机周期常量，验证显式急停后需重新收到低油门和上锁信号才能再次解锁。请另行使用实际硬件无桨验证。
