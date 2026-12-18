@echo off
setlocal
cd /d "%~dp0"

rem 首次运行且还没编译时，自动编译一遍
if not exist bin\score_system.exe (
    echo 首次运行，正在编译，请稍候...
    call build.bat
    if errorlevel 1 (
        echo 编译失败，无法启动。
        pause
        exit /b 1
    )
)

rem 端口已经在监听：说明服务已开着，直接打开浏览器
netstat -ano | findstr /C:":8080 " | findstr /C:"LISTENING" >nul
if not errorlevel 1 (
    start "" http://127.0.0.1:8080
    exit /b 0
)

rem 后台最小化启动服务
start "成绩管理系统 — 关闭此窗口即停止服务" /min bin\score_system.exe --web --port 8080

rem 等服务就绪，最多约 10 秒
set /a n=0
:wait
netstat -ano | findstr /C:":8080 " | findstr /C:"LISTENING" >nul
if not errorlevel 1 goto ready
set /a n+=1
if %n% geq 20 goto fail
ping -n 1 -w 500 127.0.0.1 >nul
goto wait

:ready
start "" http://127.0.0.1:8080
exit /b 0

:fail
echo.
echo 服务没能启动：8080 端口可能被占用。
echo 可以改用其他端口，手动执行：
echo     bin\score_system.exe --web --port 9000
echo 然后访问 http://127.0.0.1:9000
echo.
pause
exit /b 1
