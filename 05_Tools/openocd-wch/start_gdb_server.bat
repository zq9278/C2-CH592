@echo off
chcp 65001 >nul
setlocal
set "OCD_DIR=%~dp0openocd-wch\bin"
set "DRV_DIR=%~dp0..\wlink\driver"
set "PATH=%OCD_DIR%;%DRV_DIR%;%PATH%"
set "SPEED=%~1"
if "%SPEED%"=="" set "SPEED=6000"

echo ============================================================================
echo   C2-CH592 WCH-LinkE OpenOCD GDB 调试服务 (速率: %SPEED% kHz, GDB 端口: 3333)
echo   建议硬件接法（满速 6MHz 稳定在线调试与秒级烧录）：
echo     1. 飞控通过 J9 (5V + GND) 或 2S 电池供电（务必先拆下螺旋桨！）
echo     2. WCH-LinkE 只接 3 根线到 J2：GND、SWDIO(PB14)、SWDCK(PB15)
echo        【切勿同时连接 WCH-LinkE 的 3V3 与板载 5V/电池，避免两路 3.3V LDO 对顶】
echo ============================================================================
"%OCD_DIR%\openocd.exe" -f "%~dp0ch592_debug_6m.cfg" -c "adapter speed %SPEED%"
pause
