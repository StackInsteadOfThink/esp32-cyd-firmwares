@echo off
chcp 936 >nul
setlocal EnableDelayedExpansion

rem ============================================================
rem  ESP32 二合一固件刷写脚本 (esptool)：WiFi 中继 + SD 读卡器
rem  串口号在下方 PORT 处按设备管理器识别修改
rem ============================================================

rem  默认 COM3，请改成你设备管理器里看到的串口号
set PORT=COM3
set CHIP=esp32
set BAUD=921600
set BINDIR=%~dp0..\固件bin

rem 优先用 esptool 命令；没有则用 python -m esptool
set ESPTOOL=esptool
where esptool >nul 2>nul
if errorlevel 1 (
  set ESPTOOL=python -m esptool
)

:menu
cls
echo ============================================
echo   ESP32 中继+SD读卡器 刷写   端口=%PORT% 芯片=%CHIP%
echo ============================================
echo   1. 整片擦除 Flash
echo   2. 烧录固件 (bootloader / partitions / boot_app0 / firmware)
echo   3. 退出
echo.
set /p choice=请输入选项:

if "%choice%"=="1" goto erase
if "%choice%"=="2" goto flash
if "%choice%"=="3" exit /b 0
goto menu

:erase
echo.
%ESPTOOL% --chip %CHIP% --port %PORT% erase_flash
echo.
pause
goto menu

:flash
if not exist "%BINDIR%\firmware.bin" (
  echo [错误] 找不到 %BINDIR%\firmware.bin
  pause
  goto menu
)
echo.
%ESPTOOL% --chip %CHIP% --port %PORT% --baud %BAUD% write_flash ^
  0x1000 "%BINDIR%\bootloader.bin" ^
  0x8000 "%BINDIR%\partitions.bin" ^
  0xe000 "%BINDIR%\boot_app0.bin" ^
  0x10000 "%BINDIR%\firmware.bin"
echo.
echo 烧录完成，按板子复位键重启
pause
goto menu
