**English** | [简体中文](CONTRIBUTING.zh-CN.md)

# Contributing to `UniOHOS/plugin`

1. **Per-Plugin License Respect**: Contributions to top-level harness/registry are under `Apache-2.0`; contributions inside `plugins/<id>/` follow that plugin's declared `LICENSE` (`GPL-2.0-or-later` for `plugins/cb1-hdr/`).
2. **DCO 1.1 Sign-Off**: Every commit must carry `Signed-off-by: Name <email>` (`git commit -s`).
3. **Verification Gate**: Run `make hygiene && make all && make test && make test-sanitizers` before opening a PR.
