@echo off
chcp 65001 >nul
cd /d "%~dp0"

if not exist bin\score_system.exe (
    echo 还没有编译，先运行 build.bat。
    pause
    exit /b 1
)

bin\score_system.exe
pause
