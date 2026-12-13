@echo off
chcp 936 >nul
setlocal EnableDelayedExpansion
title ESP32 SD WebDAV 挂载工具

REM ---- 自动申请管理员权限（改注册表 / 启服务需要）----
net session >nul 2>&1
if %errorlevel% neq 0 (
    echo 正在申请管理员权限...
    powershell -NoProfile -Command "Start-Process -FilePath '%~f0' -Verb RunAs"
    exit /b
)

set "DEF_IP=192.168.5.1"
set /p "ESPIP=请输入 ESP32 地址（默认 %DEF_IP%）: "
if "%ESPIP%"=="" set "ESPIP=%DEF_IP%"

set "DEF_DRIVE=Z"
set /p "DRIVE=请输入盘符字母（默认 %DEF_DRIVE%）: "
if "%DRIVE%"=="" set "DRIVE=%DEF_DRIVE%"
set "DRIVE=%DRIVE:~0,1%"

echo.
echo [1/4] 检查 WebClient（WebDAV 重定向器）服务...
sc config WebClient start= auto >nul 2>&1
net start WebClient >nul 2>&1

echo [2/4] 允许 HTTP 连接 WebDAV，并放开大文件限制...
reg add "HKLM\SYSTEM\CurrentControlSet\Services\WebClient\Parameters" /v BasicAuthLevel /t REG_DWORD /d 2 /f >nul
reg add "HKLM\SYSTEM\CurrentControlSet\Services\WebClient\Parameters" /v FileSizeLimitInMB /t REG_DWORD /d 4294967295 /f >nul
net stop WebClient >nul 2>&1
timeout /t 1 /nobreak >nul
net start WebClient >nul 2>&1

echo [3/4] 清除 %DRIVE%: 上可能存在的旧连接...
net use %DRIVE%: /delete /y >nul 2>&1

echo [4/4] 把 http://%ESPIP%/webdav 挂载到 %DRIVE%: ...
set "UNC=\\%ESPIP%@80\DavWWWRoot\webdav"
net use %DRIVE%: "%UNC%" "" /guest /persistent:no

echo.
if exist %DRIVE%:\ (
    echo 成功！"此电脑"里已出现 %DRIVE%: 盘。
) else (
    echo 挂载未成功，可按下面排查：
    echo  1. 确认已连上 ESP32 热点，浏览器能打开 http://%ESPIP%
    echo  2. 重新运行本工具；若弹出登录框，用户名和密码都留空，选来宾身份
    echo  3. 改过注册表后建议重启一次电脑再连
)
echo.
net use %DRIVE%:
echo.
pause