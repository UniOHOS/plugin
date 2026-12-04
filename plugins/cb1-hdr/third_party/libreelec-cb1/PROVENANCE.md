**English** | [简体中文](PROVENANCE.zh-CN.md)

# Upstream Provenance (`CroqueMr/libreelec-CB1`)

- **Upstream Repository**: https://github.com/CroqueMr/libreelec-CB1 (upstream subsequently split the core engine into https://github.com/CroqueMr/CB1)
- **Pinned Revision**: `ea305d1` (`CB1 1.1`)
- **Upstream Audit Note**: Checked against `CroqueMr/libreelec-CB1` `R1.4.1` (pinned `CroqueMr/CB1` `5c8414969b`); 13 of 16 core files remain byte-for-byte identical, and the remaining 3 files (`cb1_circuit.c`, `cb1_circuit.h`, `dvbridge_placebo.h`) add only unused version labels, SDR enum entries, and desktop declarations.
- **Scope**: Exact 16 `GPL-2.0-or-later` core files from `CB1/src/` required by `cb1-hdr`. Zero `GPL-3.0` test oracles or proprietary blobs are included.

| File | SPDX License | SHA-256 Prefix | Status |
| --- | --- | --- | --- |
| `cb1_circuit.c` | `GPL-2.0-or-later` | `54fee5c20f16a20d...` | Verbatim copy |
| `cb1_circuit.h` | `GPL-2.0-or-later` | `0257bdfe0ae6c096...` | Verbatim copy |
| `cb1_cmv40.c` | `GPL-2.0-or-later` | `7616bbf348e55ae2...` | Verbatim copy |
| `cb1_cmv40.h` | `GPL-2.0-or-later` | `2b29fa2bfde178cf...` | Verbatim copy |
| `cb1_master_ipt.c` | `GPL-2.0-or-later` | `2793976a1a491876...` | Verbatim copy |
| `cb1_master_ipt.h` | `GPL-2.0-or-later` | `3efb1f79bf2340c1...` | Verbatim copy |
| `cb1_master_reference.c` | `GPL-2.0-or-later` | `94cc952070b5cef2...` | Verbatim copy |
| `cb1_master_reference.h` | `GPL-2.0-or-later` | `d0c5e316f3beb506...` | Verbatim copy |
| `dvbridge_core.c` | `GPL-2.0-or-later` | `37d4d9f79ac1baec...` | Verbatim copy |
| `dvbridge_core.h` | `GPL-2.0-or-later` | `a20192013d7ae5d0...` | Verbatim copy |
| `dvbridge_metadata.h` | `GPL-2.0-or-later` | `c5ea1baabb5adff8...` | Verbatim copy |
| `dvbridge_metadata_bounds.h` | `GPL-2.0-or-later` | `9b21ca0e8c890900...` | Verbatim copy |
| `dvbridge_placebo.h` | `GPL-2.0-or-later` | `1ae453d519231b70...` | Verbatim copy |
| `dvbridge_policy.c` | `GPL-2.0-or-later` | `372986bc8bacd0cb...` | Verbatim copy |
| `dvbridge_policy.h` | `GPL-2.0-or-later` | `560dbfb112f68746...` | Verbatim copy |
| `mpv_dvbridge_cm4.h` | `GPL-2.0-or-later` | `96f349d4e95bd5ce...` | Verbatim copy |
