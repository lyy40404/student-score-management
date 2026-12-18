@echo off
chcp 65001 >nul
setlocal
cd /d "%~dp0"

set "GCC="
where gcc >nul 2>nul && set "GCC=gcc"
if not defined GCC if exist "C:\msys64\mingw64\bin\gcc.exe" set "GCC=C:\msys64\mingw64\bin\gcc.exe"
if not defined GCC if exist "C:\msys64\ucrt64\bin\gcc.exe" set "GCC=C:\msys64\ucrt64\bin\gcc.exe"
if not defined GCC if exist "C:\MinGW\bin\gcc.exe" set "GCC=C:\MinGW\bin\gcc.exe"

if not defined GCC (
    echo 未找到 gcc。请安装 MSYS2，或把 gcc 所在目录加入 PATH。
    exit /b 1
)

if not exist bin mkdir bin

echo 正在编译...
"%GCC%" -std=c11 -Wall -Wextra -Wpedantic -O2 -Iinclude src\*.c -o bin\score_system.exe -lws2_32
if errorlevel 1 (
    echo.
    echo 编译失败。
    exit /b 1
)

echo 编译完成: bin\score_system.exe
