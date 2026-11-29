**English** | [简体中文](README.zh-CN.md)

# UniOHOS Official Plugin Repository (`UniOHOS/plugin`)

> **Early Development Notice (`v0.1.0`)**
> This repository is under active early development. Plugin manifests, C ABIs, directory structures, and documentation may undergo breaking changes and are not yet stable. Contributors and new plugin PRs are warmly welcome.
>
> **Multi-License & Compliance Boundary Notice**
> `UniOHOS/plugin` hosts optional, independently compiled feature plugins as a **multi-license collection (mere aggregation)**. Repository scaffolding and `registry/plugins.json` are `Apache-2.0`, while each plugin under `plugins/<id>/` is governed strictly by its own `LICENSE` and `plugin.json` without cross-infecting `UniOHOS/core` or other plugins. Zero proprietary binaries or closed-source SDKs are hosted here; portions of vendor-specific identifiers have been sanitized for public compliance and should be reviewed when adapting to personal hardware.

## Plugin Catalog

| Plugin ID | Path | SPDX License | Supported Sinks / Targets | Summary |
| --- | --- | --- | --- | --- |
| [`cb1-hdr`](plugins/cb1-hdr/README.md) | `plugins/cb1-hdr` | `GPL-2.0-or-later` | `generic` (all SoCs), `xring-o1` | C11 dynamic HDR FEL reconstruction, native RPU parser, and ESSL 3.10 GLSL plugin built on `libreelec-CB1` |

Machine-readable catalog: [`registry/plugins.json`](registry/plugins.json).

## Quick Start

Verify repository hygiene and build/test all plugins (including both `SINK=generic` and `SINK=xring-o1` plus `ASan/UBSan/LSan` and `TSan` suites):

```bash
make hygiene
make all
make test
make test-sanitizers
```

Build a single plugin in platform-agnostic generic mode (for any OpenHarmony SoC):

```bash
make -C plugins/cb1-hdr SINK=generic all test
```

## Contributing a New Plugin

1. Create `plugins/<plugin-id>/` with its own `plugin.json`, `LICENSE`, `README.md`, `README.zh-CN.md`, `Makefile`, and host-runnable `tests/`.
2. Register the plugin entry in [`registry/plugins.json`](registry/plugins.json) (for large out-of-tree plugins, `external_repo` metadata is also supported).
3. Ensure `make hygiene && make all && make test` passes cleanly with DCO 1.1 `Signed-off-by` commits.

## Non-Affiliation & Trademark Notice

UniOHOS is an independent, non-profit open-source engineering community and is **not** affiliated with, sponsored by, or endorsed by Huawei, OpenAtom Foundation, Xiaomi, Arm, or any third-party audiovisual/cinema standards holder. All product and company names remain the property of their respective owners and are referenced strictly for hardware/protocol interoperability identification (see [`NOTICE`](NOTICE)).

## Community

- Documentation: https://uniohos.github.io/docs/
- Core Organization: https://github.com/UniOHOS
- Devices Organization: https://github.com/UniOHOS-Devices
- Discussions: https://github.com/UniOHOS/.github/discussions
