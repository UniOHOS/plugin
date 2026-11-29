[English](README.md) | **简体中文**

# `cb1-hdr` — CB1 动态 HDR 处理插件（`GPL-2.0-or-later`）

面向 UniOHOS / OpenHarmony AArch64 平台的独立 C11 动态 HDR 重建、零依赖 RPU 码流解析与 ESSL 3.10 着色器生成插件，核心基于开源项目 [`CroqueMr/libreelec-CB1`](https://github.com/CroqueMr/libreelec-CB1)（`ea305d1`, CB1 1.1）。

## 可插拔后端模式（`SINK=generic | xring-o1`）

- **`SINK=generic`（跨平台全芯片通用模式）**：
  仅编译 `third_party/libreelec-cb1/`、`compat/` 与 `src/core/`（ETSI GS CCM 001 V1.1.1 整数双层重建、Profile 5/7/8.1/8.4、CMv2.9/CMv4.0、原生 `NAL_UNSPEC62` RPU 解析同步及 OpenGL ES 3.10 着色器生成），不耦合任何特定芯片头文件或后端。
- **`SINK=xring-o1`（默认，附加玄戒 XRING O1 双路输出后端）**：
  额外编入 `src/sinks/xring-o1/xring_hdr_sink.c`，支持 DSI-1 峰值 HDR（`P010`/`AB30`）与 DP-1 Alt-Mode 12-bit 隧道及 CTA-861 元数据打包；配合 `UniOHOS-Devices/xiaomi-xring-o1-bsp` 使用时部署为 `/vendor/lib64/libdijun_cb1_dyn_hdr.so` 即可。

## 构建与验证

```bash
# 平台无关通用模式构建与测试
make SINK=generic all test

# 完整构建与三模消毒器验证（Normal + ASan/UBSan/LSan + TSan）
make SINK=xring-o1 all test test-sanitizers
```

## 开源协议与溯源

本插件采用 `GPL-2.0-or-later`（见 [LICENSE](LICENSE)），`compat/` 保留 `LGPL-2.1-or-later` 声明，完整上游归属见 [NOTICE](NOTICE)、[LICENSES/](LICENSES/) 与 [third_party/libreelec-cb1/PROVENANCE.md](third_party/libreelec-cb1/PROVENANCE.md)。
