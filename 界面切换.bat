@echo off
chcp 65001 >nul
setlocal
cd /d "%~dp0"

if not exist "bin\score_system.exe" (
    echo 还没有编译，请先运行 build.bat。
    pause
    exit /b 1
)

:menu
cls
echo ============================================
echo   学生成绩管理系统 - 双界面切换入口
echo ============================================
echo.
echo   [1] Web 界面      推荐，浏览器操作，默认 8080 端口
echo   [2] 控制台界面    适合按菜单逐项录入
echo   [3] 退出
echo.
tasklist /FI "IMAGENAME eq score_system.exe" 2>nul | find /I "score_system.exe" >nul
if not errorlevel 1 (
    echo   提示：检测到成绩程序正在运行。两版共用同一份数据，
    echo   切换前请先正常退出控制台，或运行“停止Web.bat”停止 Web 服务。
    echo.
)
choice /C 123 /N /M "请选择 [1/2/3]: "
if errorlevel 3 exit /b 0
if errorlevel 2 goto console
if errorlevel 1 goto web

:web
echo.
echo 正在打开 Web 界面...
call "%~dp0运行Web.bat"
timeout /t 2 /nobreak >nul
goto menu

:console
echo.
echo 正在打开控制台界面...
start "" "%~dp0运行.bat"
timeout /t 1 /nobreak >nul
goto menu
