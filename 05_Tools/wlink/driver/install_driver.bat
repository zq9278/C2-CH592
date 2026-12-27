@echo off
chcp 65001 >nul
echo Installing Microsoft WHQL-signed WCH-LinkRV / CMSIS-DAP Windows Driver...
powershell -NoProfile -Command "Start-Process pnputil.exe -ArgumentList '/add-driver','\"%~dp0WCHLinkWDM.INF\"','/install' -Verb RunAs -Wait"
echo Done. Please click "检测探针" in C2 Ground Studio.
pause
