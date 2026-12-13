@echo off
chcp 936 >nul
setlocal EnableDelayedExpansion
title ESP32 中继+SD WebDAV 挂盘

REM ---- 自动请求管理员权限 ----
net session >nul 2>&1
if %errorlevel% neq 0 (
    echo 正在请求管理员权限...
    powershell -NoProfile -Command "Start-Process -FilePath '%~f0' -Verb RunAs"
    exit /b
)

set "DEF_IP=192.168.3.1"
set /p "ESPIP=输入 ESP32 地址(默认 %DEF_IP%): "
if "%ESPIP%"=="" set "ESPIP=%DEF_IP%"

set "DEF_DRIVE=Z"
set /p "DRIVE=输入盘符(默认 %DEF_DRIVE%): "
if "%DRIVE%"=="" set "DRIVE=%DEF_DRIVE%"
set "DRIVE=%DRIVE:~0,1%"

echo.
echo [1/4] 启动 WebClient(WebDAV) 挂载服务...
sc config WebClient start= auto >nul 2>&1
net start WebClient >nul 2>&1

echo [2/4] 放开 HTTP WebDAV 认证和大文件限制...
reg add "HKLM\SYSTEM\CurrentControlSet\Services\WebClient\Parameters" /v BasicAuthLevel /t REG_DWORD /d 2 /f >nul
reg add "HKLM\SYSTEM\CurrentControlSet\Services\WebClient\Parameters" /v FileSizeLimitInMB /t REG_DWORD /d 4294967295 /f >nul
net stop WebClient >nul 2>&1
timeout /t 1 /nobreak >nul
net start WebClient >nul 2>&1

echo [3/4] 先把 %DRIVE%: 已有的映射清掉...
net use %DRIVE%: /delete /y >nul 2>&1

echo [4/4] 将 http://%ESPIP%/webdav 映射到 %DRIVE%: ...
set "UNC=\\%ESPIP%@80\DavWWWRoot\webdav"
net use %DRIVE%: "%UNC%" "" /guest /persistent:no

echo.
if exist %DRIVE%:\ (
    echo 成功! 此电脑里可看到 %DRIVE%: 盘
) else (
    echo 挂载未成功，按下面排查:
    echo  1. 确认已连上 ESP32 热点，浏览器能打开 http://%ESPIP%
    echo  2. 若弹出登录框，用户名密码都留空，选来宾身份
    echo  3. 改过注册表后建议重启一次电脑，再试
)
echo.
net use %DRIVE%:
echo.
pause
