**English** | [简体中文](README.zh-CN.md)

# `cb1-hdr` — CB1 Dynamic HDR Processing Plugin (`GPL-2.0-or-later`)

Self-contained C11 dynamic HDR reconstruction, RPU bitstream parsing, and ESSL 3.10 GLSL generation plugin for UniOHOS / OpenHarmony AArch64 platforms, built on [`CroqueMr/libreelec-CB1`](https://github.com/CroqueMr/libreelec-CB1) (`ea305d1`, CB1 1.1).

## Pluggable Sink Modes (`SINK=generic | xring-o1`)

- **`SINK=generic` (All SoCs / Platform-Agnostic)**:
  Compiles only `third_party/libreelec-cb1/`, `compat/`, and `src/core/` (ETSI GS CCM 001 V1.1.1 Poly/MMR/NLQ 12-bit FEL reconstruction, Profile 5/7/8.1/8.4, CMv2.9/CMv4.0, native `NAL_UNSPEC62` RPU parser & PTS synchronizer, and OpenGL ES 3.10 shader generator) with zero SoC-specific dependencies.
- **`SINK=xring-o1` (Default, includes XRING O1 Reference Sink)**:
  Adds `src/sinks/xring-o1/xring_hdr_sink.c` for DSI-1 Peak HDR (`P010`/`AB30`) and Type-C DP-1 Alt-Mode 12-bit tunnel + CTA-861 metadata packing. Deploy `libuniohos_cb1_hdr.so` as `/vendor/lib64/libdijun_cb1_dyn_hdr.so` when pairing with `UniOHOS-Devices/xiaomi-xring-o1-bsp`.

## Build & Test

```bash
# Generic SoC-agnostic build & test
make SINK=generic all test

# Full build & 3-mode verification (Normal + ASan/UBSan/LSan + TSan)
make SINK=xring-o1 all test test-sanitizers
```

## License & Provenance

Licensed under `GPL-2.0-or-later` ([LICENSE](LICENSE)), with `LGPL-2.1-or-later` ABI shims in `compat/` and full upstream notices in [NOTICE](NOTICE), [LICENSES/](LICENSES/), and [third_party/libreelec-cb1/PROVENANCE.md](third_party/libreelec-cb1/PROVENANCE.md).
