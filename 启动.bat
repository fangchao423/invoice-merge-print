@echo off
chcp 65001 >nul
cd /d "%~dp0"
set ELECTRON_RUN_AS_NODE=
echo 正在启动 发票合并打印工具...
start "" "node_modules\electron\dist\electron.exe" .
