@echo off
chcp 936 >nul
setlocal
title 断开 ESP32 WebDAV 网络驱动器
set "DEF_DRIVE=Z"
set /p "DRIVE=要断开的盘符(默认 %DEF_DRIVE%): "
if "%DRIVE%"=="" set "DRIVE=%DEF_DRIVE%"
set "DRIVE=%DRIVE:~0,1%"
net use %DRIVE%: /delete /y
echo 已断开 %DRIVE%: 网络驱动器
pause
