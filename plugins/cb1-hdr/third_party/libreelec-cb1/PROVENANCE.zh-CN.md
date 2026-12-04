[English](PROVENANCE.md) | **简体中文**

# 上游开源溯源清单（`CroqueMr/libreelec-CB1`）

- **上游仓库**：https://github.com/CroqueMr/libreelec-CB1（上游后续将核心引擎拆分为独立仓库 https://github.com/CroqueMr/CB1）
- **锁定提交**：`ea305d1`（`CB1 1.1`）
- **上游核对说明**：已与 `CroqueMr/libreelec-CB1` `R1.4.1`（锁定 `CroqueMr/CB1` `5c8414969b`）比对，16 个核心文件中有 13 个逐字节一致，其余 3 个文件（`cb1_circuit.c`、`cb1_circuit.h`、`dvbridge_placebo.h`）仅新增未使用的版本字符串、SDR 枚举与桌面端声明，核心算法无改动。
- **收录范围**：仅保留 `cb1-hdr` 所需的 `CB1/src/` 下 16 个 `GPL-2.0-or-later` 核心源文件，不含任何 `GPL-3.0` 测试预言机或闭源二进制。

| 文件名 | SPDX 许可证 | SHA-256 前缀 | 状态 |
| --- | --- | --- | --- |
| `cb1_circuit.c` | `GPL-2.0-or-later` | `54fee5c20f16a20d...` | 原样保留 |
| `cb1_circuit.h` | `GPL-2.0-or-later` | `0257bdfe0ae6c096...` | 原样保留 |
| `cb1_cmv40.c` | `GPL-2.0-or-later` | `7616bbf348e55ae2...` | 原样保留 |
| `cb1_cmv40.h` | `GPL-2.0-or-later` | `2b29fa2bfde178cf...` | 原样保留 |
| `cb1_master_ipt.c` | `GPL-2.0-or-later` | `2793976a1a491876...` | 原样保留 |
| `cb1_master_ipt.h` | `GPL-2.0-or-later` | `3efb1f79bf2340c1...` | 原样保留 |
| `cb1_master_reference.c` | `GPL-2.0-or-later` | `94cc952070b5cef2...` | 原样保留 |
| `cb1_master_reference.h` | `GPL-2.0-or-later` | `d0c5e316f3beb506...` | 原样保留 |
| `dvbridge_core.c` | `GPL-2.0-or-later` | `37d4d9f79ac1baec...` | 原样保留 |
| `dvbridge_core.h` | `GPL-2.0-or-later` | `a20192013d7ae5d0...` | 原样保留 |
| `dvbridge_metadata.h` | `GPL-2.0-or-later` | `c5ea1baabb5adff8...` | 原样保留 |
| `dvbridge_metadata_bounds.h` | `GPL-2.0-or-later` | `9b21ca0e8c890900...` | 原样保留 |
| `dvbridge_placebo.h` | `GPL-2.0-or-later` | `1ae453d519231b70...` | 原样保留 |
| `dvbridge_policy.c` | `GPL-2.0-or-later` | `372986bc8bacd0cb...` | 原样保留 |
| `dvbridge_policy.h` | `GPL-2.0-or-later` | `560dbfb112f68746...` | 原样保留 |
| `mpv_dvbridge_cm4.h` | `GPL-2.0-or-later` | `96f349d4e95bd5ce...` | 原样保留 |
