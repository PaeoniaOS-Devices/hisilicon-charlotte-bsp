[English](README.md) | **简体中文**

# 海思麒麟 9000C 通用用户态适配层（`common/`）

本目录用于存放面向全部 `Kirin 9000C` 机型复用的芯片级用户态适配源码，避免在不同机型目录间重复维护相同实现：

- `display-vdi/` — DRM/KMS 显示合成、CPU 软渲染兜底与缓冲 VDI 适配
- `gpu-bridge/` — 用户态图形渲染桥接（从 CPU 渲染验证演进至 GPU 硬件加速）
- `debug-transport/` — 网口串口调试与 `HDC` 通道启动配置
- `input-pc/` — 笔记本内置键盘、触控板与 USB/HID 外设配置
- `audio-media/` — 音频路由与多媒体编解码 HAL/VDI 适配
- `connectivity/` — 有线网卡、Wi-Fi 与蓝牙用户态配置
- `power-acpi/` — 电池、充电、温控与休眠唤醒适配
- `recovery-platform/` — 对接 [`PaeoniaOS/recovery`](https://github.com/PaeoniaOS/recovery) 的芯片平台适配实现

本目录仅允许存放纯文本源码、构建脚本与声明式配置，严禁提交任何闭源二进制（`.so`、`.bin`、`.fw`、`.ta`、`.img`）。
