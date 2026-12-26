**English** | [简体中文](README.zh-CN.md)

# DRM/KMS and CPU Display Adaptation (`common/display-vdi/`)

Source-only userspace display adaptation shared by HiSilicon Kirin 9000C PCs.
The current reference target is the Huawei Qingyun L420x running the stock UOS
5.10.97 arm64 kernel.

## Components

| Path | Purpose |
| :--- | :--- |
| `src/drm-present.c`, `src/drm-present.h` | Minimal DRM/KMS dumb-buffer, PRIME and page-flip helper used by the CPU rendering tools. |
| `src/drm-buffer-alloc.c`, `src/drm-buffer-alloc.h` | OpenHarmony `BufferHandle` allocation helper on top of DRM dumb buffers. |
| `src/drm-query.c` | Read-only connector, CRTC and mode inventory tool. |
| `src/drm-composer.c`, `src/drm-present-protocol.h` | Small userspace composer that owns `/dev/dri/card0` and serves frame requests over a Unix socket, plus its wire protocol header. |
| `src/drm-splash.c` | Raw XRGB splash presenter used for early display validation. |
| `src/sw-desktop.c` | CPU-rasterised layered desktop demo with page flips; no GPU, HVGR or HDF dependency. |
| `src/display-buffer-bridge.c` | Bounded wrapper around the stock vendor display-buffer VDI; replaces allocation, mmap and free slots with DRM dumb-buffer/PRIME operations. |
| `include/oh-buffer-handle.h` | OpenHarmony `BufferHandle` ABI prefix used by the buffer bridge. |

## Current status

- DRM/KMS scanout, dumb-buffer allocation, PRIME export/import and page flip
  have been validated on the L420x panel.
- The CPU software desktop produces live, changing frames on the panel.
- The display HDI VDI implementation is not part of this Apache-2.0 source
  drop. See [License boundary](#license-boundary).
- Native OpenHarmony desktop bring-up is **not complete**. RenderService
  registers SA10, but SA10 is not visible to Foundation yet
  (`GetSaWrap SA:10 not start`), so no native first frame is produced.
- GPU/HVGR acceleration is out of scope for this stage. The code paths here are
  CPU rendering and DRM/KMS only.

## Build

Requirements:

- an aarch64 Linux cross compiler (default: `aarch64-linux-gnu-gcc`);
- Linux DRM UAPI headers (`drm/drm.h`, `drm/drm_mode.h`,
  `drm/drm_fourcc.h`);
- a POSIX libc with `dlopen`, `pthread` and `mmap` support.

```bash
make
```

`make` builds the DRM tools, the display-buffer bridge and the static
buffer-alloc helper. The tools open `/dev/dri/card0` directly.

Build products are intentionally ignored by Git. Never commit `.so`, `.a`,
`.o` or deployment images.

To build for the host for syntax checking:

```bash
make CC=gcc AR=ar
```

## Runtime notes

- The DRM node is `/dev/dri/card0`.
- The L420x panel backlight is exposed at
  `/sys/devices/platform/amba/fa04d000.i2c/i2c-4/4-002c/backlight/mipi2edp-backlight/`.
- `src/display-buffer-bridge.c` expects a private copy of the stock vendor
  display-buffer VDI at `/data/libstock_display_buffer_vdi.z.so`. That library
  is **not** part of this repository and must be supplied locally from the
  device's own vendor partition. Place it on a read-only partition when
  possible, or set permissions to `0644 root:root` inside a directory that is
  not writable by non-root accounts. Before loading, the bridge opens the file
  with `O_NOFOLLOW`, validates it via `fstat()` (regular file, no group/other
  write bits, and `root` owner when running as root; non-root test runs also
  accept `geteuid()` unless `PAEONIA_BRIDGE_REQUIRE_ROOT_OWNER=1`), and loads
  `/proc/self/fd/N` (requires `/proc` to be mounted at runtime) to avoid
  `stat`-to-`dlopen` TOCTOU races.
- Base vtable slots (and optional extension slots 14..16) are cross-checked
  against exported symbols with `dlsym` and `stock_vtable[slot]`. Base slot
  mismatches or missing core V1.0 symbols fail-closed; mismatched extension
  slots remain unverified and safely return `-5` (`DISPLAY_NOT_SUPPORT`).
  `FreeMem`/`Mmap`/`Unmap` dispatch via a mutex-protected pointer registry of
  bridge-allocated handles (the emulated stock layout and magic are still
  written for downstream compatibility, but ownership is never guessed from
  them), so colliding or non-bridge handles allocated by the stock VDI are
  routed back to verified stock slots rather than passed to bridge `free()`.
  `ReAllocMem` returns `-5` (`DISPLAY_NOT_SUPPORT`) for registered bridge
  handles instead of forwarding them to the stock allocator. For stripped
  vendor libraries without
  exported symbols, `PAEONIA_BRIDGE_ALLOW_UNVERIFIED_VTABLE=1` explicitly opts
  out of the missing-symbol check (known slot mismatches are still rejected,
  and optional slots 9..16 are never read blindly).
- The wrapper vtable is expanded to 32 slots, filling reserved slots 18..31
  with a safe stub that ignores argument pointers and returns `-5`
  (`DISPLAY_NOT_SUPPORT`). Before deploying the bridge on hardware, inspect the
  caller binary with `objdump` to confirm its highest accessed vtable slot stays
  within this range, and check whether the caller (for example RenderService or
  the allocator host) is built with cross-DSO CFI (`-fsanitize=cfi`, via
  `readelf -Ws | grep __cfi_`); C-constructed wrapper vtables do not emit C++
  CFI type metadata and would be rejected under cross-DSO CFI.
- The bridge is loaded through a private mount namespace bind mount; do not
  modify the vendor partition or the system baseline.

## Boundaries

- No kernel changes, no HVGR/GPU work and no HDF reimplementation.
- No proprietary binaries, firmware, vendor libraries or prebuilt images are
  stored in this repository.
- The GPL-3.0-derived HDI VDI implementation is not included here.
- The code uses standard Linux UAPI system calls only.

## License boundary

The HDI VDI implementation is not included in this Apache-2.0 source drop.
The current implementation is derived from the GPL-3.0
[`L410-HarmonyOS-Adaptations`](https://github.com/flyqie/L410-HarmonyOS-Adaptations)
display composer and remains under GPL-3.0 in that project. It must not be
copied into this repository.

The DRM/KMS tools and the display-buffer bridge in this directory are provided
under Apache-2.0.

## License

Apache License 2.0. See the repository `LICENSE` and `NOTICE` files.
