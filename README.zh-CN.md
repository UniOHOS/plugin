[English](README.md) | **简体中文**

# UniOHOS/plugin

**UniOHOS / OpenHarmony 官方可选多协议插件集合**

> **开发阶段与合规说明**：UniOHOS 处于早期迭代阶段，接口与目录结构仍可能调整。公开仓库仅存放开源代码、构建配方与文档，不托管任何闭源固件或商业预编译镜像；完整合规与非官方关联说明见 [`LEGAL.zh-CN.md`](https://github.com/UniOHOS/.github/blob/main/LEGAL.zh-CN.md)。

## 许可证与运行态边界

- **仓库级单纯聚合（`GPLv2 Section 2`）**：顶层脚手架、`Makefile`、`scripts/` 与 `registry/plugins.json` 采用 `Apache-2.0`；`plugins/<id>/` 下的每个插件均独立编译，源码形态遵循各插件目录自身的 `LICENSE` 与 `plugin.json`，不改变 `UniOHOS/core` 与设备 BSP 源码仓的 `Apache-2.0` 授权。
- **运行态组合边界**：若在运行期将 `GPL-2.0-or-later` 插件（如 `cb1-hdr`）动态加载（`dlopen`）进 `Apache-2.0` 宿主进程，组合后的运行态产物须遵循 `GPL-3.0-or-later`（借助 `GPL-2.0-or-later` 的向上升级条款兼容 `Apache-2.0`）；如需保持宿主进程纯 `Apache-2.0`，请改用独立 CLI 进程外通信或不安装该可选插件。

## 插件目录总览

| 插件 ID | 路径 | 开源协议 | 支持后端 / 平台 | 功能简介 |
| --- | --- | --- | --- | --- |
| [`cb1-hdr`](plugins/cb1-hdr/README.zh-CN.md) | `plugins/cb1-hdr` | `GPL-2.0-or-later` | `generic`（全平台通用）、`xring-o1` | 基于 `libreelec-CB1` 的 C11 动态 HDR 双层整数重建、零依赖 RPU 解析与 ESSL 3.10 着色器生成插件 |

机器可读注册表：[`registry/plugins.json`](registry/plugins.json)。

## 快速构建与验证

执行合规自检、双模式编译（`SINK=generic` + `SINK=xring-o1`）及消毒器测试（`Normal` / `ASan+UBSan+LSan` / `TSan`）：

```bash
make hygiene
make all
make test
make test-sanitizers
```

按跨芯片通用模式单独构建插件：

```bash
make -C plugins/cb1-hdr SINK=generic all test
```

## 如何贡献新插件

1. 在 `plugins/<plugin-id>/` 下创建独立目录，包含 `plugin.json`、`LICENSE`、`README.md`、`README.zh-CN.md`、`Makefile` 与宿主机可运行的 `tests/`；
2. 在 [`registry/plugins.json`](registry/plugins.json) 登记元数据（较大插件可通过 `external_repo` 字段指向独立仓库）；
3. 提交前确认 `make hygiene && make all && make test` 全绿，并使用 `git commit -s` 附带 DCO 1.1 签名。

## 开源许可证与合规

- 完整多协议说明与上游归属见 [`LICENSE`](LICENSE) 与 [`NOTICE`](NOTICE)。
- **开源合规与贡献**：仅接收纯文本源码与配置（不含任何闭源固件或编译二进制），提交须附带 DCO 1.1 签名（`git commit -s`），详见 [`LEGAL.zh-CN.md`](https://github.com/UniOHOS/.github/blob/main/LEGAL.zh-CN.md) 与 [`CONTRIBUTING.zh-CN.md`](https://github.com/UniOHOS/.github/blob/main/CONTRIBUTING.zh-CN.md)。
- **非官方声明**：本项目为独立开源社区维护，与各芯片及终端厂商无隶属或背书关系，文中品牌名称仅用于硬件兼容说明。
