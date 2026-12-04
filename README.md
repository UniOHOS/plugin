**English** | [简体中文](README.zh-CN.md)

# UniOHOS/plugin

**Optional Multi-License Plugin Collection for OpenHarmony / UniOHOS**

> **Early Development & Compliance**: UniOHOS is under active development and interfaces may change. Public repositories contain source code, recipes, and documentation only (no proprietary firmware or prebuilt commercial images); see [`LEGAL.md`](https://github.com/UniOHOS/.github/blob/main/LEGAL.md) for full compliance and non-affiliation terms.

## Licensing & Runtime Boundary

- **Repository-Level Mere Aggregation (`GPLv2 Section 2`)**: Top-level scaffolding, `Makefile`, `scripts/`, and `registry/plugins.json` are `Apache-2.0`. Each plugin under `plugins/<id>/` is built independently under its own `LICENSE` and `plugin.json` without changing the `Apache-2.0` license of `UniOHOS/core` or device BSP repositories in source form.
- **Runtime Combination**: If a `GPL-2.0-or-later` plugin (such as `cb1-hdr`) is dynamically loaded (`dlopen`) into an `Apache-2.0` host process, the combined runtime work must satisfy `GPL-3.0-or-later` (compatible with `Apache-2.0` via the "or later" clause). To keep a host process strictly `Apache-2.0`, run the plugin's standalone CLI over out-of-process IPC or omit the optional plugin.

## Plugin Catalog

| Plugin ID | Path | SPDX License | Supported Sinks / Targets | Summary |
| --- | --- | --- | --- | --- |
| [`cb1-hdr`](plugins/cb1-hdr/README.md) | `plugins/cb1-hdr` | `GPL-2.0-or-later` | `generic` (all SoCs), `xring-o1` | C11 dynamic HDR FEL reconstruction, native RPU parser, and ESSL 3.10 GLSL plugin built on `libreelec-CB1` |

Machine-readable catalog: [`registry/plugins.json`](registry/plugins.json).

## Quick Start

Verify repository hygiene and build/test all plugins (`SINK=generic` and `SINK=xring-o1`, plus `ASan/UBSan/LSan` and `TSan` suites):

```bash
make hygiene
make all
make test
make test-sanitizers
```

Build a single plugin in platform-agnostic generic mode:

```bash
make -C plugins/cb1-hdr SINK=generic all test
```

## Contributing a New Plugin

1. Create `plugins/<plugin-id>/` with its own `plugin.json`, `LICENSE`, `README.md`, `README.zh-CN.md`, `Makefile`, and host-runnable `tests/`.
2. Register the plugin entry in [`registry/plugins.json`](registry/plugins.json) (external repositories are supported via `external_repo`).
3. Ensure `make hygiene && make all && make test` passes cleanly with DCO 1.1 `Signed-off-by` commits.

## License & Compliance

- See [`LICENSE`](LICENSE) and [`NOTICE`](NOTICE) for repository-wide multi-license details and upstream attributions.
- **Compliance & Contributing**: Source and configuration only (zero proprietary binaries); commits require DCO 1.1 sign-off (`git commit -s`). See [`LEGAL.md`](https://github.com/UniOHOS/.github/blob/main/LEGAL.md) and [`CONTRIBUTING.md`](https://github.com/UniOHOS/.github/blob/main/CONTRIBUTING.md).
- **Non-Affiliation**: Independent open-source community, not affiliated with any silicon or device vendor; brand names are used solely for hardware compatibility identification.
