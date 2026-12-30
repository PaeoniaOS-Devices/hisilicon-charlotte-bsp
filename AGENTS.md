# AGENTS.md (PaeoniaOS-Devices/hisilicon-charlotte-bsp)

## 1. Identity & Real Status
- **Repository**: `PaeoniaOS-Devices/hisilicon-charlotte-bsp` - Userspace hardware adaptation layer (BSP) for HiSilicon Charlotte (`Kirin 9000S / 9000C`) devices.
- **Real Status**: `Host-Tested-Only` (CI compiles `common/display-vdi` on host GCC and ARM64 cross-GCC; Huawei Qingyun L420x is Stage 1 minimal boot with no native OHOS first frame yet).
- **Scope**: Porting source and board configs; **not** a standalone operating system, with **zero** vendor firmware, proprietary binaries, or GPL-3.0-derived HDI VDI committed.

## 2. Directory Ownership & Key Symbols
- `common/display-vdi/`: `Makefile`, `include/oh-buffer-handle.h`, `src/` (`drm-query.c`, `drm-composer.c`, `drm-splash.c`, `sw-desktop.c`, `drm-present.{c,h}`, `drm-buffer-alloc.{c,h}`, `display-buffer-bridge.c`).
- `profiles/huawei/qingyun-l420x/`: `HARDWARE.md`, `HARDWARE.zh-CN.md`, `boot/grub-one-shot.cfg`, `cmdline.oh`, `cmdline.uos`, `fstab`.
- `.github/workflows/`: `ci.yml`, `pr-assistant.yml`, `stale.yml`; `.github/CODEOWNERS`.

## 3. Clean-Container Verified Commands & CI Boundary
```bash
make -C common/display-vdi CC=gcc AR=ar CFLAGS="-O2 -g -Wall -Wextra -Werror -Wno-unused-parameter" && make -C common/display-vdi clean
make -C common/display-vdi CC=aarch64-linux-gnu-gcc AR=aarch64-linux-gnu-ar CFLAGS="-O2 -g -Wall -Wextra -Werror -Wno-unused-parameter" && make -C common/display-vdi clean
```
- **CI Verifies**: hygiene/DCO gate, Python/shell/GitHub YAML syntax, and host GCC + ARM64 cross-GCC (`-Werror`) builds and clean checks of `common/display-vdi`.
- **CI Does NOT Verify**: runtime DRM/KMS execution, caller LLVM cross-DSO CFI compatibility, RenderService/SA10 desktop bring-up, or on-device Huawei Qingyun L420x validation.

## 4. Hard Invariants
- **DCO 1.1**: Every commit requires `Signed-off-by: Name <email>` (`git commit -s`); preserve single-branch `main`.
- **License Boundary**: `Apache-2.0` (`LICENSE`, `NOTICE`). Never mix `GPL-2.0-only` kernel code or `GPL-3.0` HDI VDI code into this repository.
- **Zero Blobs & Zero Private URLs**: No compiled binaries, vendor firmware, workstation paths, or private/404 repository URLs.
- **No Middot Punctuation**: Keep docs, comments, and templates free of middot characters (`U+00B7` and `U+30FB`).
- **Cross-Repo Doc Sync**: On push/PR changes affecting layout, CLI, or status, sync `README.md`/`README.zh-CN.md`, `PaeoniaOS/docs`, `PaeoniaOS/PaeoniaOS`, `PaeoniaOS/devices`, and org profile READMEs.

## 5. Anti-Hallucination & Known Limits
- ARM64 cross-compile requires `gcc-aarch64-linux-gnu`, `libc6-dev-arm64-cross`, and `linux-libc-dev-arm64-cross`.
- Before deploying `libdisplay_buffer_bridge.so`, verify caller libraries for `__cfi_check` / `__cfi_slowpath` via `readelf -Ws`.
- Do not claim native OpenHarmony desktop or HVGR/GPU acceleration on `huawei/qingyun-l420x`, and never invent unverified scripts or device results.

## 6. PR Discipline
- Keep PRs in **Draft** until local builds, clean checks, DCO sign-off, and cross-repo doc updates are complete.
- Do not insert bare username or team mentions in PR text, templates, or code comments.
- Preserve Scheme 1 single-user `.github/CODEOWNERS` routing (no team entries).
