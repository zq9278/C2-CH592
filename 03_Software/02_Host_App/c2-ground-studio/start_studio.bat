@echo off
cd /d "%~dp0"
if not exist "node_modules\electron\dist\electron.exe" (
    echo [C2 Ground Studio] Installing dependencies...
    set ELECTRON_MIRROR=https://npmmirror.com/mirrors/electron/
    call npm install --registry=https://registry.npmmirror.com
    node node_modules\electron\install.js
)
start "" "node_modules\electron\dist\electron.exe" .
