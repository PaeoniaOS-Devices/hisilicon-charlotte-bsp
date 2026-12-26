**English** | [简体中文](README.zh-CN.md)

# Huawei Qingyun L420x Board Profile

Board-specific configuration, boot parameters and hardware status for the
**Huawei Qingyun L420x** laptop (HiSilicon Kirin 9000C).

- **Current stage**: `Stage 1` (Minimal Boot). The stock UOS 5.10.97 kernel
  boots into the OpenHarmony userland, DRM/KMS scanout and a CPU-rendered
  software desktop are verified, and native OpenHarmony desktop bring-up is in
  progress.
- **Hardware matrix**: [`HARDWARE.md`](HARDWARE.md)
- **Userspace display sources**: [`../../../common/display-vdi/`](../../../common/display-vdi/)
- **Kernel, DeviceTree & ACPI**: [`PaeoniaOS-Devices/hisilicon-charlotte-kernel`](https://github.com/PaeoniaOS-Devices/hisilicon-charlotte-kernel) (`dts/huawei/qingyun-l420x/`)

## Verified at Stage 1

- The stock UOS `5.10.97-arm64-desktop-full` kernel and DTB boot the
  OpenHarmony userland.
- UOS root and `/data` remain intact. The OpenHarmony data image is kept on the
  dedicated `/dev/sdd7` data area (factory UOS partition example); GPT, ESP and
  partition tables are not modified.
- Ethernet SSH/SCP is the primary debug transport. HDC has been exercised, but
  the host session can become stale and may need a reconnect.
- DRM/KMS scanout, dumb-buffer allocation, PRIME import/export and page flip
  work on the internal panel.
- The CPU software desktop produces live, changing frames on the panel.
- RenderService starts, registers SA10 and sets
  `bootevent.renderservice.ready`.

## Current blocker

SA10 is registered by RenderService but is not visible to Foundation or direct
clients:

- Foundation logs `GetSaWrap SA:10 not start`;
- `hidumper -s 10` returns `3`;
- no native OpenHarmony first frame is produced yet.

The current source drop therefore stops at the native surface-producer
boundary. It does not claim a working native desktop.

## Board files

| File | Purpose |
| :--- | :--- |
| [`fstab`](fstab) | Reference mount layout for the UOS root, boot, recovery, data and swap partitions. Replace the placeholders with values from `blkid` on the target device. |
| [`cmdline.uos`](cmdline.uos) | Stock UOS 5.10.97 kernel command line, with root and resume placeholders. |
| [`cmdline.oh`](cmdline.oh) | One-shot OpenHarmony userland command line used during Stage 1. |
| [`boot/grub-one-shot.cfg`](boot/grub-one-shot.cfg) | GRUB one-shot menu entry template. Boot the entry once and return with `echo b > /proc/sysrq-trigger`; do not make it persistent. |
| [`HARDWARE.md`](HARDWARE.md) | Subsystem status and verification notes. |

All placeholders (`<root-uuid>`, `<boot-uuid>`, `<initramfs>`, and so on) must
be filled locally. Do not commit real device serial numbers, MAC addresses,
private keys or workstation paths.
