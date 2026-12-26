**English** | [简体中文](README.zh-CN.md)

# Shared HiSilicon Kirin 9000C Userspace Adaptation (`common/`)

Place silicon-wide `Kirin 9000C` userspace adaptation code here so sibling `Kirin 9000C` PCs and devices can reuse it without duplicating implementations across device profiles:

- `display-vdi/` — DRM/KMS display composer, framebuffer/CPU rendering fallback, and buffer VDI adaptation
- `gpu-bridge/` — Userspace graphics rendering bridge (CPU bring-up to GPU acceleration)
- `debug-transport/` — Ethernet serial / network debug & `HDC` transport init configuration
- `input-pc/` — Built-in keyboard, touchpad, and USB/HID peripheral configuration
- `audio-media/` — Audio routing and media codec HAL/VDI bindings
- `connectivity/` — Ethernet, Wi-Fi, and Bluetooth userspace configuration
- `power-acpi/` — Battery, charging, thermal, and suspend/resume adaptation
- `recovery-platform/` — Platform implementation for [`PaeoniaOS/recovery`](https://github.com/PaeoniaOS/recovery)

Only pure UTF-8 source code, build recipes, and declarative configuration files are permitted. Never commit proprietary binaries (`.so`, `.bin`, `.fw`, `.ta`, `.img`).

## Current source drop

`display-vdi/` is populated with the Stage 1 DRM/KMS tools, CPU desktop and
display-buffer bridge. The current HDI VDI implementation is GPL-3.0-derived
and is intentionally not included in this Apache-2.0 repository. The other
directories are reserved for the next stages; they do not contain placeholder
binaries or fake implementations.
