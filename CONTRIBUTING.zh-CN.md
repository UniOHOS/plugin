[English](CONTRIBUTING.md) | **简体中文**

# 参与贡献 `UniOHOS/plugin`

1. **遵循插件独立协议**：对顶层框架与注册表的修改采用 `Apache-2.0`；对 `plugins/<id>/` 的贡献遵循该插件目录内的 `LICENSE`（如 `plugins/cb1-hdr/` 采用 `GPL-2.0-or-later`）。
2. **DCO 1.1 签署**：每次提交必须携带 `Signed-off-by: Name <email>`（`git commit -s`）。
3. **本地门禁校验**：提交 PR 前请确认 `make hygiene && make all && make test && make test-sanitizers` 全部通过。
