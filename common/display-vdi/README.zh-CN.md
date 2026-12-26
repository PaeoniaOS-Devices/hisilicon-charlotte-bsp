[English](README.md) | **简体中文**

# DRM/KMS 与 CPU 显示适配（`common/display-vdi/`）

面向海思 Kirin 9000C PC 的纯源码用户态显示适配层。当前参考目标是运行
UOS 5.10.97 arm64 原厂内核的华为擎云 L420x。

## 组件

| 路径 | 用途 |
| :--- | :--- |
| `src/drm-present.c`、`src/drm-present.h` | 最小 DRM/KMS dumb-buffer、PRIME 与 page-flip 辅助层，供 CPU 渲染工具使用。 |
| `src/drm-buffer-alloc.c`、`src/drm-buffer-alloc.h` | 基于 DRM dumb-buffer 的 OpenHarmony `BufferHandle` 分配辅助。 |
| `src/drm-query.c` | 只读的连接器、CRTC 与显示模式清点工具。 |
| `src/drm-composer.c`、`src/drm-present-protocol.h` | 占用 `/dev/dri/card0` 的小型用户态合成器，通过 Unix socket 提供帧请求，及其协议头文件。 |
| `src/drm-splash.c` | 用于早期显示验证的原始 XRGB 启动画面呈现工具。 |
| `src/sw-desktop.c` | CPU 光栅化的分层桌面演示，使用 page flip；不依赖 GPU、HVGR 或 HDF。 |
| `src/display-buffer-bridge.c` | 对原厂 display-buffer VDI 的有界包装，仅替换分配、mmap 与释放槽位为 DRM dumb-buffer/PRIME 操作。 |
| `include/oh-buffer-handle.h` | 缓冲区桥使用的 OpenHarmony `BufferHandle` ABI 前缀。 |

## 当前状态

- 已在 L420x 屏幕上验证 DRM/KMS scanout、dumb-buffer 分配、PRIME
  导入/导出与 page flip。
- CPU 软件桌面能够在屏幕上产生连续变化的实时帧。
- 显示 HDI VDI 实现不在本 Apache-2.0 源码批次中。参见
  [许可证边界](#许可证边界)。
- 原生 OpenHarmony 桌面启动**尚未完成**。RenderService 已注册 SA10，但
  Foundation 仍看不到 SA10（`GetSaWrap SA:10 not start`），因此还没有原生首帧。
- 本阶段不包含 GPU/HVGR 加速；这里的代码路径只有 CPU 渲染和 DRM/KMS。

## 构建

依赖：

- aarch64 Linux 交叉编译器（默认 `aarch64-linux-gnu-gcc`）；
- Linux DRM UAPI 头文件（`drm/drm.h`、`drm/drm_mode.h`、
  `drm/drm_fourcc.h`）；
- 支持 `dlopen`、`pthread` 与 `mmap` 的 POSIX libc。

```bash
make
```

`make` 构建 DRM 工具、display-buffer 桥与静态 buffer-alloc 辅助库。工具直接
打开 `/dev/dri/card0`。

构建产物已被 Git 忽略。不要提交 `.so`、`.a`、`.o` 或部署镜像。

仅做主机端语法检查时：

```bash
make CC=gcc AR=ar
```

## 运行说明

- DRM 节点为 `/dev/dri/card0`。
- L420x 屏幕背光位于
  `/sys/devices/platform/amba/fa04d000.i2c/i2c-4/4-002c/backlight/mipi2edp-backlight/`。
- `src/display-buffer-bridge.c` 期望在
  `/data/libstock_display_buffer_vdi.z.so` 放置一份原厂 display-buffer VDI
  的私有副本。该库**不**属于本仓库，必须从设备自身 vendor 分区在本机提供。
  建议优先放在只读分区，或置于非 root 不可写的目录中并设置为
  `0644 root:root`。加载前会以 `O_NOFOLLOW` 打开文件，通过 `fstat()` 校验其
  为常规文件、无组/其他用户写权限且属主可信（root 进程强制要求 `uid=0`；非
  root 测试进程默认同时接受 `geteuid()`，设
  `PAEONIA_BRIDGE_REQUIRE_ROOT_OWNER=1` 可强制要求 `uid=0`），再通过
  `dlopen("/proc/self/fd/N")` 加载以消除 TOCTOU 竞态（需要运行环境已挂载
  `/proc`）。
- 桥接层通过 `dlsym` 与 `stock_vtable[slot]` 交叉校验基础虚表槽位及可选扩展
  槽位 14..16：基础槽位不一致或缺少核心 V1.0 符号时默认 fail-closed 拒绝
  加载；扩展槽位不一致时保持未校验并安全返回 `-5`（`DISPLAY_NOT_SUPPORT`）。
  `FreeMem`/`Mmap`/`Unmap` 按加锁句柄指针登记表分发（保留仿制原厂布局与
  magic 仅作下游兼容，不以其判定归属），确保原厂 `AllocMem` 分配的非 bridge
  句柄或同 magic 碰撞句柄均回到已校验的原厂槽位处理，不会误用 bridge 的
  `free()`；`ReAllocMem` 收到已登记 bridge 句柄时直接返回 `-5`
  （`DISPLAY_NOT_SUPPORT`）。若原厂
  库已被 strip 去掉符号，仅在显式设置
  `PAEONIA_BRIDGE_ALLOW_UNVERIFIED_VTABLE=1` 时才跳过缺失符号拦截（已知槽位
  错位仍会被拒绝，且不会盲读可选的 9..16 槽）。
- 包装虚表已扩展至 32 槽，保留槽位 18..31 全部填充不触碰参数指针、仅返回
  `-5`（`DISPLAY_NOT_SUPPORT`）的安全 stub。上机部署前建议通过 `objdump`
  核查调用方访问的最大虚表槽位未越出该范围，并通过
  `readelf -Ws | grep __cfi_` 核查调用方（如 RenderService 或 allocator 宿主
  进程）是否启用 cross-DSO CFI（`-fsanitize=cfi`）；C 构造的包装虚表不含 C++
  CFI 类型元数据，开启 cross-DSO CFI 时会被拦截。
- 桥接库通过私有 mount namespace 的 bind mount 加载；不要修改 vendor 分区
  或系统基线。

## 边界

- 不修改内核，不做 HVGR/GPU，不重实现 HDF。
- 本仓库不保存专有二进制、固件、vendor 库或预构建镜像。
- 来自 GPL-3.0 的 HDI VDI 实现不包含在此处。
- 代码只使用标准 Linux UAPI 系统调用。

## 许可证边界

显示 HDI VDI 实现不在本 Apache-2.0 源码批次中。当前实现来自 GPL-3.0 的
[`L410-HarmonyOS-Adaptations`](https://github.com/flyqie/L410-HarmonyOS-Adaptations)
显示合成器，并在该项目中继续按 GPL-3.0 发布。不得将其复制进本仓库。

本目录中的 DRM/KMS 工具与 display-buffer 桥按 Apache-2.0 提供。

## 许可证

Apache License 2.0。参见仓库 `LICENSE` 与 `NOTICE`。
