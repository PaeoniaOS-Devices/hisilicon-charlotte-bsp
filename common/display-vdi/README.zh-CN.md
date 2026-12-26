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
  建议优先放在只读分区，或设置为 `0644 root:root`（加载前会拒绝其他用户可写
  的文件）。
- 桥接层通过 `dlsym` 交叉校验基础虚表槽位，槽位不一致或缺少核心 V1.0 符号时
  默认 fail-closed 拒绝加载。若原厂库已被 strip 去掉符号，仅在显式设置
  `PAEONIA_BRIDGE_ALLOW_UNVERIFIED_VTABLE=1` 时才跳过缺失符号拦截（已知槽位
  错位仍会被拒绝，且不会盲读可选的 9..13 槽）。
- 部署前请检查调用方（例如 RenderService 或 allocator 宿主进程）是否启用了
  cross-DSO CFI（`-fsanitize=cfi`）；C 构造的包装虚表不含 C++ CFI 类型元数据，
  开启 cross-DSO CFI 时会被拦截。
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
