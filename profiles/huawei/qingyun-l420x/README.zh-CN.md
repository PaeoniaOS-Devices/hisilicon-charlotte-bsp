[English](README.md) | **简体中文**

# 华为擎云 L420x 板级配置

面向 **华为擎云 L420x** 笔记本（海思 Kirin 9000C）的板级配置、启动参数与
硬件适配状态。

- **当前阶段**：`Stage 1`（基础可启动）。UOS 5.10.97 原厂内核可引导进入
  OpenHarmony 用户态，DRM/KMS scanout 与 CPU 软渲染桌面已验证，原生
  OpenHarmony 桌面仍在推进。
- **硬件适配状态表**：[`HARDWARE.zh-CN.md`](HARDWARE.zh-CN.md)
- **用户态显示源码**：[`../../../common/display-vdi/README.zh-CN.md`](../../../common/display-vdi/README.zh-CN.md)
- **配套内核与设备树/ACPI**：[`PaeoniaOS-Devices/hisilicon-charlotte-kernel`](https://github.com/PaeoniaOS-Devices/hisilicon-charlotte-kernel)（`dts/huawei/qingyun-l420x/`）

## Stage 1 已验证

- UOS `5.10.97-arm64-desktop-full` 原厂内核与 DTB 可以引导 OpenHarmony 用户态。
- UOS 根文件系统与 `/data` 保持完整；OpenHarmony 数据镜像放在专用
  `/dev/sdd7`（出厂 UOS 分区示例）数据区，不改 GPT、ESP 或分区表。
- 以太网 SSH/SCP 是主要调试通道。HDC 已实际使用过，但主机侧会话可能失效，
  需要重新连接。
- 内置屏幕上的 DRM/KMS scanout、dumb-buffer 分配、PRIME 导入/导出与
  page flip 可用。
- CPU 软件桌面可以在屏幕上产生连续变化的实时帧。
- RenderService 能启动、注册 SA10，并写入
  `bootevent.renderservice.ready`。

## 当前阻塞点

SA10 已由 RenderService 注册，但 Foundation 与直接客户端仍看不到：

- Foundation 日志为 `GetSaWrap SA:10 not start`；
- `hidumper -s 10` 返回 `3`；
- 还没有原生 OpenHarmony 首帧。

因此当前源码批次停在原生 surface producer 边界，不宣称原生桌面已经可用。

## 板级文件

| 文件 | 用途 |
| :--- | :--- |
| [`fstab`](fstab) | UOS 根、boot、recovery、data 与 swap 的参考挂载布局。请用目标设备 `blkid` 的输出替换占位符。 |
| [`cmdline.uos`](cmdline.uos) | UOS 5.10.97 原厂内核命令行，root 与 resume 使用占位符。 |
| [`cmdline.oh`](cmdline.oh) | Stage 1 一次性 OpenHarmony 用户态启动命令行。 |
| [`boot/grub-one-shot.cfg`](boot/grub-one-shot.cfg) | GRUB 一次性菜单项模板。只启动一次，验证后用 `echo b > /proc/sysrq-trigger` 返回；不要持久化。 |
| [`HARDWARE.zh-CN.md`](HARDWARE.zh-CN.md) | 子系统状态与验证记录。 |

所有占位符（`<root-uuid>`、`<boot-uuid>`、`<initramfs>` 等）都必须在本地
填写。不要提交真实设备序列号、MAC 地址、私钥或开发机路径。
