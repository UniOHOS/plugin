[English](README.md) | **简体中文**

# UniOHOS 官方可选插件仓库（`UniOHOS/plugin`）

> **早期开发声明（`v0.1.0`）**
> 本仓库处于早期积极演进阶段，插件清单格式、C 接口、目录结构与文档均可能发生重大调整，暂不具备稳定性。欢迎各位开发者提交 PR 新增插件或扩展芯片后端。
>
> **多协议聚合与合规说明**
> `UniOHOS/plugin` 采用**多协议独立插件集合（Mere Aggregation / 单纯聚合）**管理可选插件：顶层脚手架与 `registry/plugins.json` 采用 `Apache-2.0`；`plugins/<id>/` 下的每个插件均独立编译为各自独立的二进制产物、互不静态链接，严格按各插件目录内的 `LICENSE` 与 `plugin.json` 独立授权，互不传染，也不影响 `UniOHOS/core` 与设备 BSP 的 `Apache-2.0` 纯净性。公开仓不包含任何闭源二进制或受限 SDK，部分标识已做合规脱敏处理，在自有设备上部署时请结合本机配置自行核对调整。

## 插件目录总览

| 插件 ID | 路径 | 开源协议 | 支持后端 / 平台 | 功能简介 |
| --- | --- | --- | --- | --- |
| [`cb1-hdr`](plugins/cb1-hdr/README.zh-CN.md) | `plugins/cb1-hdr` | `GPL-2.0-or-later` | `generic`（全平台通用）、`xring-o1` | 基于 `libreelec-CB1` 的 C11 动态 HDR 双层整数重建、零依赖 RPU 解析与 ESSL 3.10 着色器生成插件 |

机器可读注册表：[`registry/plugins.json`](registry/plugins.json)。

## 快速构建与验证

一键执行全仓合规门禁、双模式编译（`SINK=generic` + `SINK=xring-o1`）及三模消毒器测试（`Normal` / `ASan+UBSan+LSan` / `TSan`）：

```bash
make hygiene
make all
make test
make test-sanitizers
```

仅按跨芯片通用模式构建单个插件（不耦合任何特定芯片 Sink）：

```bash
make -C plugins/cb1-hdr SINK=generic all test
```

## 如何贡献新插件

1. 在 `plugins/<plugin-id>/` 下创建独立目录，包含 `plugin.json`、`LICENSE`、`README.md`、`README.zh-CN.md`、`Makefile` 与宿主机可运行的 `tests/`；
2. 在 [`registry/plugins.json`](registry/plugins.json) 登记元数据（若未来插件体积较大，也支持通过 `external_repo` 字段登记独立外链仓）；
3. 提交前确认 `make hygiene && make all && make test` 全绿，并使用 `git commit -s` 附带 DCO 1.1 签署行。

## 非官方关联与商标声明

UniOHOS 是独立、非营利的开源工程社区，与华为、开放原子开源基金会、小米、Arm 及任何第三方视听标准/商业机构**均无隶属、赞助或官方背书关系**。文中涉及的产品、芯片或标准名称归各自权利人所有，仅用于硬件与协议互操作性说明（详见 [`NOTICE`](NOTICE)）。

## 社区入口

- 文档站：https://uniohos.github.io/docs/zh/
- 核心组织：https://github.com/UniOHOS
- 设备组织：https://github.com/UniOHOS-Devices
- 讨论区：https://github.com/UniOHOS/.github/discussions
