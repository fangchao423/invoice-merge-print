# DiskMonitor

极简 Win32 任务栏磁盘监控工具。实时显示 C 盘、D 盘容量、使用率与可用量，背景透明融入任务栏。TCC 原生编译，单文件约 17 KB，无 Python / .NET / 运行时依赖。

## 功能

- 任务栏单行显示 C/D 盘：盘符 + 使用率 + 可用量
- 进度条：使用率 <85% 青绿，≥85% 变红
- 固定 10 秒刷新，内存占用极低
- 背景完全透明，与任务栏颜色一致
- DPI 感知，字体清晰锐利
- 窗口高度自动匹配任务栏，仅可左右拖动
- 崩溃自动重启（Windows 官方 RegisterApplicationRestart + 异常过滤器，5 秒冷却防死循环）

## 操作

- 右键菜单：固定位置 / 开机自启 / 退出
- 默认固定；位置与固定状态存注册表 `HKCU\Software\DiskMonitorMini`
- 左右拖动：先取消「固定位置」，拖动后再右键固定

## 编译

使用 [TinyCC (TCC)](https://bellard.org/tcc/) 编译：

```bat
tcc.exe -o DiskMonitor.exe diskmon.c -luser32 -lgdi32 -lkernel32 -Wl,-subsystem=windows
```

## 文件

| 文件 | 说明 |
| --- | --- |
| `diskmon.c` | 完整源码 |
| `DiskMonitor.exe` | 编译好的可执行文件 |
| `使用说明.txt` | 使用说明 |

## 技术要点

- 分层窗口 `WS_EX_LAYERED` + `UpdateLayeredWindow` 实现逐像素 alpha 透明背景
- `AC_SRC_ALPHA` 预乘 alpha：背景像素 RGB 与 alpha 必须同时清零，否则显示白块
- DPI 感知后所有尺寸/字号按物理 DPI 原生缩放，避免位图拉伸发虚
- 注册表 API 经 `GetProcAddress` 动态加载（TCC 无 advapi32 导入库）
- 自写整数转字符串函数规避 TCC 下 `swprintf("%llu")` 段错误
- 检测式置顶：80ms 检查窗口是否被盖，被盖才置顶，避免打开软件时闪烁
