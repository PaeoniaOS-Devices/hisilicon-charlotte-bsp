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

## Quick Start

Build the source-only `common/display-vdi/` module (`drm-query`, `drm-composer`, `drm-splash`, `sw-desktop`, `libdisplay_buffer_bridge.so`, and `libdrm_buffer_alloc.a`). Commands below match [`.github/workflows/ci.yml`](.github/workflows/ci.yml).

### Host GCC Build

```bash
make -C common/display-vdi CC=gcc AR=ar \
  CFLAGS="-O2 -g -Wall -Wextra -Werror -Wno-unused-parameter"
make -C common/display-vdi clean
```

### ARM64 Cross-Compile

On Debian/Ubuntu, install the cross-compiler and sysroot headers first:

```bash
sudo apt-get update
sudo apt-get install -y --no-install-recommends \
  gcc-aarch64-linux-gnu libc6-dev-arm64-cross linux-libc-dev-arm64-cross
```

Then build and clean (`common/display-vdi/Makefile` defaults to `aarch64-linux-gnu-gcc` / `aarch64-linux-gnu-ar`):

```bash
make -C common/display-vdi CC=aarch64-linux-gnu-gcc AR=aarch64-linux-gnu-ar \
  CFLAGS="-O2 -g -Wall -Wextra -Werror -Wno-unused-parameter"
make -C common/display-vdi clean
```

### L420x Pre-Deployment CFI Check

Before deploying `libdisplay_buffer_bridge.so` on Huawei Qingyun L420x, check whether the caller library enables LLVM cross-DSO CFI (C-constructed wrapper vtables lack C++ CFI metadata and would be rejected under it); see [`common/display-vdi/README.md`](common/display-vdi/README.md) for full runtime and `objdump` checks:

```bash
readelf -Ws <caller>.z.so | grep -E '__cfi_(check|slowpath)'
```

> Build artifacts are ignored by Git; always keep compiled binaries out of commits.

---

## Related Repositories

- **Kernel, DeviceTree & ACPI (`GPL-2.0-only`)**: [`PaeoniaOS-Devices/hisilicon-charlotte-kernel`](https://github.com/PaeoniaOS-Devices/hisilicon-charlotte-kernel)
- **Porting Core & Build Tooling**: [`PaeoniaOS/core`](https://github.com/PaeoniaOS/core), [`PaeoniaOS/builder`](https://github.com/PaeoniaOS/builder), [`PaeoniaOS/recovery`](https://github.com/PaeoniaOS/recovery)
- **Device Registry**: [`PaeoniaOS/devices`](https://github.com/PaeoniaOS/devices) (register `devices/huawei/qingyun-l420x/` once the device manifest is ready)
- **Porting Guidelines**: [`DEVICE-GUIDELINES.md`](https://github.com/PaeoniaOS/.github/blob/main/DEVICE-GUIDELINES.md)

## License & Compliance

- Licensed under the [Apache License, Version 2.0](LICENSE); see [`NOTICE`](NOTICE).
- **Compliance & Contributing**: Source and configuration only (zero proprietary binaries); commits require DCO 1.1 sign-off (`git commit -s`). See [`LEGAL.md`](https://github.com/PaeoniaOS/.github/blob/main/LEGAL.md) and [`CONTRIBUTING.md`](https://github.com/PaeoniaOS/.github/blob/main/CONTRIBUTING.md).
- **Non-Affiliation**: PaeoniaOS is an independent open-source porting project, not a standalone operating system or distribution, and is not affiliated with any silicon or device vendor; brand names are used solely for hardware compatibility identification.
