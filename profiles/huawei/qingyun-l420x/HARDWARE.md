**English** | [简体中文](HARDWARE.zh-CN.md)

# Huawei Qingyun L420x Hardware & Subsystem Status

> Stage scale (`DEVICE-GUIDELINES.md`): `Stage 0` (Early Bring-up) -> `Stage 1` (Minimal Boot) -> `Stage 2` (Graphical Bring-up) -> `Stage 3` (Hardware Adaptation) -> `Stage 4` (Daily-Driver Ready).

| Subsystem | Hardware / Target | Status | Notes |
| :--- | :--- | :---: | :--- |
| SoC & Boot Chain | HiSilicon `Kirin 9000C` (Qingyun L420x PC) | `Working` | Stock UOS `5.10.97-arm64-desktop-full` kernel and DTB boot the OpenHarmony userland. |
| Debug & Shell | Ethernet SSH/SCP and `HDC` | `Working` | Ethernet SSH/SCP is the primary debug path. `HDC` has been exercised, but the host session can become stale and may need a reconnect. |
| Display & Rendering | Internal panel / DRM-KMS / CPU rendering | `In Progress` | DRM/KMS scanout, dumb buffers, PRIME and page flip work; the CPU software desktop renders live frames. Native OpenHarmony desktop is blocked at SA10 visibility. |
| Storage & Partitions | Internal SSD / UOS root and `/data` | `Working` | UOS root and `/data` are preserved. The OpenHarmony data image lives on the dedicated `/dev/sdd7` data area (factory UOS partition example); GPT, ESP and partition tables are unchanged. |
| Keyboard & Touchpad | Built-in laptop keyboard and touchpad | `Planned` | No input HAL or keymap source is included in this drop. |
| Audio | Speakers / microphone / 3.5 mm jack | `Planned` | No audio routing or codec source is included in this drop. |
| Connectivity | Ethernet / Wi-Fi / Bluetooth | `In Progress` | Ethernet debug transport works. Wi-Fi and Bluetooth are planned. |
| USB & External Video | USB-A / Type-C / DisplayPort / HDMI | `Planned` | Host controller and external display output are not adapted yet. |
| Power & Thermal | Battery / charging / ACPI / suspend | `Planned` | Power management and thermal tuning are not adapted yet. |
| Camera & Biometrics | Built-in webcam / fingerprint | `Planned` | Peripheral and authentication pipelines are not adapted yet. |
| GPU / HVGR | Mali GPU / HVGR | `Not started` | This stage is CPU rendering plus DRM/KMS only. No HVGR or GPU kernel work is included. |

## Verification notes

- **Display**: `drm-query`, the DRM splash presenter and the CPU software
  desktop were used to verify connector/CRTC modes, dumb-buffer allocation,
  PRIME and page flip on the internal panel.
- **Native OpenHarmony desktop**: RenderService starts and registers SA10; its
  own parameter write reports `SystemSetParameter bootevent.renderservice.ready
  ret:0`. Foundation still logs `GetSaWrap SA:10 not start`, `hidumper -s 10`
  returns `3`, and no native first frame is produced.
- **No fake success**: the profile does not mark the native desktop as working.
  The current verified display result is the CPU/DRM path, not the OpenHarmony
  RenderService composition path.
