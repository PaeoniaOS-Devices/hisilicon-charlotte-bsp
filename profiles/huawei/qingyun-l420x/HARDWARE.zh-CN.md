[English](HARDWARE.md) | **简体中文**

# 华为擎云 L420x 硬件与子系统适配状态

> 阶段分级（与 `DEVICE-GUIDELINES.zh-CN.md` 对齐）：`Stage 0`（早期调试）-> `Stage 1`（基础可启动）-> `Stage 2`（图形启动）-> `Stage 3`（硬件适配中）-> `Stage 4`（日常可用）。

| 子系统 | 硬件组件 | 当前状态 | 备注 |
| :--- | :--- | :---: | :--- |
| 芯片与引导链 | 海思 `Kirin 9000C`（擎云 L420x 笔记本） | `正常` | UOS `5.10.97-arm64-desktop-full` 原厂内核与 DTB 可引导 OpenHarmony 用户态。 |
| 调试与交互通道 | 网口 SSH/SCP 与 `HDC` | `正常` | 以网口 SSH/SCP 为主要调试通道。`HDC` 已实际使用，但主机侧会话可能失效，需要重新连接。 |
| 显示与渲染 | 内置屏幕 / DRM-KMS / CPU 渲染 | `适配中` | DRM/KMS scanout、dumb buffer、PRIME 与 page flip 可用；CPU 软件桌面可输出实时帧。原生 OpenHarmony 桌面仍卡在 SA10 可见性。 |
| 存储与分区挂载 | 内置硬盘 / UOS 根与 `/data` | `正常` | UOS 根与 `/data` 保持完整。OpenHarmony 数据镜像放在专用 `/dev/sdd7`（出厂 UOS 分区示例）数据区；GPT、ESP 与分区表未改。 |
| 键盘与触控板 | 笔记本内置键盘与触控板 | `计划中` | 当前源码批次没有输入 HAL 或键位映射源码。 |
| 音频子系统 | 扬声器 / 麦克风 / 3.5mm 音频口 | `计划中` | 当前源码批次没有音频路由或编解码源码。 |
| 网络与无线连接 | 有线网口 / Wi-Fi / 蓝牙 | `适配中` | 有线调试链路可用；Wi-Fi 与蓝牙待适配。 |
| USB 与外接显示 | USB-A / Type-C / DisplayPort / HDMI | `计划中` | 主机控制器与外接显示输出尚未适配。 |
| 电源与温控 | 电池 / 充电 / ACPI / 休眠唤醒 | `计划中` | 电源管理与温控策略尚未适配。 |
| 摄像头与生物识别 | 内置摄像头 / 指纹 | `计划中` | 外设与认证链路尚未适配。 |
| GPU / HVGR | Mali GPU / HVGR | `未开始` | 本阶段仅 CPU 渲染与 DRM/KMS；不包含 HVGR 或 GPU 内核工作。 |

## 验证记录

- **显示**：使用 `drm-query`、DRM 启动画面工具与 CPU 软件桌面验证了内置屏幕的
  连接器/CRTC 模式、dumb-buffer 分配、PRIME 与 page flip。
- **原生 OpenHarmony 桌面**：RenderService 能启动并注册 SA10，其自身参数写入
  返回 `SystemSetParameter bootevent.renderservice.ready ret:0`。Foundation 仍
  记录 `GetSaWrap SA:10 not start`，`hidumper -s 10` 返回 `3`，没有原生首帧。
- **不虚报成功**：本档案不把原生桌面标为可用。当前已验证的显示结果是
  CPU/DRM 路径，不是 OpenHarmony RenderService 合成路径。
