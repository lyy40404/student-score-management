@echo off
cd /d "%~dp0"

tasklist /FI "IMAGENAME eq score_system.exe" | findstr /C:"score_system.exe" >nul
if errorlevel 1 (
    echo 当前没有正在运行的服务。
    ping -n 2 127.0.0.1 >nul
    exit /b 0
)

taskkill /F /IM score_system.exe >nul 2>nul
echo 已停止成绩管理系统 Web 服务。
ping -n 2 127.0.0.1 >nul
exit /b 0
