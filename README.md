**English** | [简体中文](README.zh-CN.md)

# PaeoniaOS-Devices / hisilicon-charlotte-bsp

**OpenHarmony / HarmonyOS Hardware Adaptation Layer (BSP) for HiSilicon Charlotte (`Kirin 9000S / 9000C / T90`) Silicon**

> **Early Development & Compliance**: **Bringing HarmonyOS to more devices.** PaeoniaOS (an open-source project porting HarmonyOS & OpenHarmony to non-native hardware, not a standalone operating system) is under active development and interfaces may change. Public repositories contain source code, recipes, and documentation only (no proprietary firmware or prebuilt commercial images); see [`LEGAL.md`](https://github.com/PaeoniaOS/.github/blob/main/LEGAL.md) for full compliance and non-affiliation terms.

> **Repository Status**: Stage 1 DRM/KMS and CPU display sources plus the board profile for Huawei Qingyun L420x are published. The GPL-3.0-derived HDI VDI implementation is intentionally not included. Native OpenHarmony desktop bring-up is in progress; RenderService registers SA10 but SA10 is not visible to Foundation yet, so there is no native first frame.

---

## Scope & Architecture

This repository hosts the open-source userspace hardware adaptation layer (`Apache-2.0`) shared across HiSilicon Charlotte (`Kirin 9000S / 9000C / T90`) platforms for HarmonyOS & OpenHarmony porting under **PaeoniaOS**. Devices sharing the `hisilicon,charlotte` silicon family reuse `common/` userspace modules and isolate board-specific PC/device configuration under `profiles/<vendor>/<model>/` on `main`.

| Directory | Purpose |
| :--- | :--- |
| [`common/`](common/) | Shared `Kirin 9000C` userspace adaptation modules (DRM/KMS display, CPU/GPU rendering bridge, debug/HDC, input, audio, connectivity, power, and `PaeoniaOS/recovery` platform bindings). |
| [`profiles/huawei/qingyun-l420x/`](profiles/huawei/qingyun-l420x/) | Board profile, init/mount configuration, and hardware adaptation status matrix for **Huawei Qingyun L420x** (PC). |

---

## In-Progress Devices

- [`profiles/huawei/qingyun-l420x/`](profiles/huawei/qingyun-l420x/): **Huawei Qingyun L420x** — [Hardware & Subsystem Status](profiles/huawei/qingyun-l420x/HARDWARE.md) (**Stage 1: Minimal Boot**)

---

## Related Repositories

- **Kernel, DeviceTree & ACPI (`GPL-2.0-only`)**: [`PaeoniaOS-Devices/hisilicon-charlotte-kernel`](https://github.com/PaeoniaOS-Devices/hisilicon-charlotte-kernel)
- **Porting Core & Build Tooling**: [`PaeoniaOS/core`](https://github.com/PaeoniaOS/core), [`PaeoniaOS/builder`](https://github.com/PaeoniaOS/builder), [`PaeoniaOS/recovery`](https://github.com/PaeoniaOS/recovery)
- **Device Registry**: [`PaeoniaOS/devices`](https://github.com/PaeoniaOS/devices) (register `devices/huawei/qingyun-l420x/` once the bring-up sources and manifest are ready)
- **Porting Guidelines**: [`DEVICE-GUIDELINES.md`](https://github.com/PaeoniaOS/.github/blob/main/DEVICE-GUIDELINES.md)

## License & Compliance

- Licensed under the [Apache License, Version 2.0](LICENSE); see [`NOTICE`](NOTICE).
- **Compliance & Contributing**: Source and configuration only (zero proprietary binaries); commits require DCO 1.1 sign-off (`git commit -s`). See [`LEGAL.md`](https://github.com/PaeoniaOS/.github/blob/main/LEGAL.md) and [`CONTRIBUTING.md`](https://github.com/PaeoniaOS/.github/blob/main/CONTRIBUTING.md).
- **Non-Affiliation**: PaeoniaOS is an independent open-source porting project, not a standalone operating system or distribution, and is not affiliated with any silicon or device vendor; brand names are used solely for hardware compatibility identification.
