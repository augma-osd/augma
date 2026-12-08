# Augma

[English](README.md) | [日本語](README.ja.md) | **中文**

Augma 是一个面向电视直播的透明 Wayland 屏幕显示（OSD）框架与合成器，提供频道浏览、EPG 节目信息、日本广播字幕（ARIB STD-B24 / STD-B62）、遥控器输入以及设备设置等功能。

- **合成器 (`augma-compositor`)**：基于 `wlroots` 的轻量级 Wayland 合成器，支持透明 `ARGB8888` 叠加层（`wlr-layer-shell-v1` 与 `xdg-shell`）。
- **OSD (`augma-osd`)**：基于 Cairo / Pango 的双缓冲 OSD 应用，支持可插拔的电视后端、播放器、数据广播及硬件设备模块。
- **内置配置预设（Profiles）**：`generic`（通用 Linux）、`desktop-dev`（桌面嵌套开发）、`preview`（无头预览渲染）以及 `sharp-4sc00as1`（Sharp 4S-C00AS1 / XCode6 平台）。

## 快速开始

构建依赖 Meson、Ninja、Cairo、Pango、JSON-C 和 `augma-protocol`。Linux 交互式构建还需 Wayland 与 `wlroots`（0.15/0.16 或 0.18）开发包；若检测到 `libaribtlv` 和 `libaribcaption`，将自动启用 ARIB 字幕支持。

```sh
# 无头 UI 预览渲染（支持 macOS 与 Linux，无需 Wayland）
nix-shell --run 'make preview'

# 通用 Linux Wayland 合成器与 OSD
make generic

# 在现有 Wayland/X11 桌面上以嵌套模式启动开发调试
make nested

# XCode6 / Sharp 4S-C00AS1 平台构建与安装
make board
sudo make install
```

配置文件默认读取 `/etc/augma/config.json`（或 `$AUGMA_CONFIG` / `~/.config/augma/config.json`），参考 [`config/config.example.json`](config/config.example.json)、[`profiles/`](profiles/) 与 [`keymaps/`](keymaps/)。字体文件需单独分发。

## 技术文档

- [架构说明 (英文)](docs/ARCHITECTURE.md) — 双进程模型、合成器、OSD 核心循环、ARIB 字幕管线及可插拔后端/平台注册机制。
- [运行模式与构建指南 (英文)](docs/RUNNING_MODES.md) — 无头预览、桌面嵌套开发、通用 Linux systemd 部署及 XCode6 机顶盒模式详解。

## 许可证

Augma 采用 MIT 许可证开源。第三方组件保留其各自许可证，详见 [`debian/copyright`](debian/copyright)。
