[English](README.md) | **简体中文**

# PaeoniaOS-Devices / hisilicon-charlotte-bsp

**海思 Charlotte（`Kirin 9000S / 9000C / T90`）芯片家族 OpenHarmony / HarmonyOS 用户态硬件适配层（BSP）**

> **开发阶段与合规说明**：**把鸿蒙带到更多设备。** PaeoniaOS（并非独立操作系统或发行版，而是面向非原生硬件的 HarmonyOS 与 OpenHarmony 移植项目）处于早期迭代阶段，接口与目录结构仍可能调整。公开仓库仅存放开源代码、构建配方与文档，不托管任何闭源固件或商业预编译镜像；完整合规与非官方关联说明见 [`LEGAL.zh-CN.md`](https://github.com/PaeoniaOS/.github/blob/main/LEGAL.zh-CN.md)。

> **仓库状态**：华为擎云 L420x 的 Stage 1 DRM/KMS、CPU 显示源码与板级配置已发布。源自 GPL-3.0 的 HDI VDI 实现按许可边界不放入本仓库。原生 OpenHarmony 桌面仍在推进；RenderService 已注册 SA10，但 Foundation 仍看不到 SA10，因此还没有原生首帧。

---

## 仓库职责与目录结构

本仓库承载 **PaeoniaOS** 面向海思 Charlotte（`Kirin 9000S / 9000C / T90`）芯片家族的 HarmonyOS 与 OpenHarmony 移植适配用户态代码（`Apache-2.0`）。同芯片设备统一在 `main` 分支共享 `common/` 芯片通用适配层，通过二级目录 `profiles/<厂商>/<机型>/` 隔离板级配置与硬件状态表。

| 目录 | 职责说明 |
| :--- | :--- |
| [`common/`](common/README.zh-CN.md) | `Kirin 9000C` 芯片通用用户态适配模块（DRM/KMS 显示合成、CPU/GPU 渲染桥接、调试与 HDC、输入、音频、网络、电源管理及 `PaeoniaOS/recovery` 平台适配）。 |
| [`profiles/huawei/qingyun-l420x/`](profiles/huawei/qingyun-l420x/README.zh-CN.md) | **华为擎云 L420x**（笔记本）的板级配置、启动参数与硬件适配状态总表。 |

---

## 适配推进中设备

- [`profiles/huawei/qingyun-l420x/`](profiles/huawei/qingyun-l420x/README.zh-CN.md)：**华为擎云 L420x**，[硬件与子系统状态表](profiles/huawei/qingyun-l420x/HARDWARE.zh-CN.md)（**Stage 1：基础可启动**）

---

## 快速开始

构建纯源码模块 `common/display-vdi/`（产出 `drm-query`、`drm-composer`、`drm-splash`、`sw-desktop`、`libdisplay_buffer_bridge.so` 与 `libdrm_buffer_alloc.a`）。以下命令与 [`.github/workflows/ci.yml`](.github/workflows/ci.yml) 保持一致。

### 宿主 GCC 构建

```bash
make -C common/display-vdi CC=gcc AR=ar \
  CFLAGS="-O2 -g -Wall -Wextra -Werror -Wno-unused-parameter"
make -C common/display-vdi clean
```

### ARM64 交叉编译

在 Debian/Ubuntu 上先安装交叉编译器与 sysroot 头文件依赖：

```bash
sudo apt-get update
sudo apt-get install -y --no-install-recommends \
  gcc-aarch64-linux-gnu libc6-dev-arm64-cross linux-libc-dev-arm64-cross
```

随后执行编译与清理（`common/display-vdi/Makefile` 默认使用 `aarch64-linux-gnu-gcc` / `aarch64-linux-gnu-ar`）：

```bash
make -C common/display-vdi CC=aarch64-linux-gnu-gcc AR=aarch64-linux-gnu-ar \
  CFLAGS="-O2 -g -Wall -Wextra -Werror -Wno-unused-parameter"
make -C common/display-vdi clean
```

### L420x 部署前 CFI 核查

在华为擎云 L420x 实机部署 `libdisplay_buffer_bridge.so` 前，须核查调用方库是否启用 LLVM cross-DSO CFI（C 构造的包装虚表不含 C++ CFI 元数据，启用后会被拦截）；完整运行说明与 `objdump` 检查步骤见 [`common/display-vdi/README.zh-CN.md`](common/display-vdi/README.zh-CN.md)：

```bash
readelf -Ws <caller>.z.so | grep -E '__cfi_(check|slowpath)'
```

> 构建产物已被 Git 忽略，请勿将任何编译二进制提交进仓库。

---

## 关联仓库

- **配套内核与设备树/ACPI 仓（`GPL-2.0-only`）**：[`PaeoniaOS-Devices/hisilicon-charlotte-kernel`](https://github.com/PaeoniaOS-Devices/hisilicon-charlotte-kernel)
- **核心适配与构建工具**：[`PaeoniaOS/core`](https://github.com/PaeoniaOS/core)、[`PaeoniaOS/builder`](https://github.com/PaeoniaOS/builder)、[`PaeoniaOS/recovery`](https://github.com/PaeoniaOS/recovery)
- **设备总索引仓**：[`PaeoniaOS/devices`](https://github.com/PaeoniaOS/devices)（待设备清单就绪后，通过 PR 将 `devices/huawei/qingyun-l420x/` 登记至 `PaeoniaOS/devices`）
- **移植指南**：[`DEVICE-GUIDELINES.zh-CN.md`](https://github.com/PaeoniaOS/.github/blob/main/DEVICE-GUIDELINES.zh-CN.md)

## 开源许可与合规

- 采用 [Apache License, Version 2.0](LICENSE) 开源发布，详见 [`NOTICE`](NOTICE)。
- **开源合规与贡献**：仅接收纯文本源码与配置（不含任何闭源固件或编译二进制），提交须附带 DCO 1.1 签名（`git commit -s`），详见 [`LEGAL.zh-CN.md`](https://github.com/PaeoniaOS/.github/blob/main/LEGAL.zh-CN.md) 与 [`CONTRIBUTING.zh-CN.md`](https://github.com/PaeoniaOS/.github/blob/main/CONTRIBUTING.zh-CN.md)。
- **非官方声明**：PaeoniaOS 为独立开源移植项目，并非独立操作系统或发行版，与各芯片及终端厂商无隶属或背书关系，文中品牌名称仅用于硬件兼容说明。
