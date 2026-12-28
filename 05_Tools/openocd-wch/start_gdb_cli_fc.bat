@echo off
chcp 65001 >nul
setlocal
set "ROOT=%~dp0..\.."
set "GDB=%ROOT%\05_Tools\riscv-gdb\riscv-none-embed-gdb.exe"
set "ELF=%ROOT%\03_Software\01_Firmware\build\apps\fc_ch592f\c2_fc_ch592f.elf"

echo ============================================================================
echo   C2-CH592F 飞控源码级 GDB 命令行调试 (连接 localhost:3333)
echo   请先运行同目录下的 start_gdb_server.bat 启动 6MHz OpenOCD 服务
echo   常用命令：
echo     flash_fc            - 一键解锁擦除(CH592F 4KB对齐) + 高速烧录 + 切回 6MHz
echo     b main              - 在 main() 打断点
echo     c                   - 全速运行 (continue)
echo     Ctrl+C              - 暂停正在运行的飞控
echo     bt / info loc       - 查看调用栈与当前局部变量
echo     p g_fc_cfg          - 打印飞控配置结构体
echo ============================================================================
"%GDB%" "%ELF%" ^
  -ex "set mem inaccessible-by-default off" ^
  -ex "set arch riscv:rv32" ^
  -ex "define flash_fc" ^
  -ex "monitor c2_erase_fc" ^
  -ex "load" ^
  -ex "monitor adapter speed 6000" ^
  -ex "end" ^
  -ex "target extended-remote 127.0.0.1:3333"
pause
