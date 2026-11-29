#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Public CI hygiene and multi-license boundary gate for UniOHOS/plugin."""
from __future__ import annotations

import json
import os
import pathlib
import re
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parents[1]

BINARY_EXTS = {
    ".so", ".o", ".a", ".ko", ".img", ".erofs", ".bin", ".fw", ".ta", ".dtb", ".dtbo",
    ".hap", ".apk", ".zip", ".tar", ".gz", ".xz", ".zst", ".key", ".pem", ".der",
    ".ttf", ".otf", ".sdf", ".png", ".jpg", ".jpeg", ".webp", ".mp4", ".mov",
}

FORBIDDEN_TEXT_PATTERNS = [
    ("host_home", re.compile(r"/home/(?!runner\b|ubuntu\b|user\b|dijun\b|debian\b|uniohos\b)[A-Za-z0-9._-]+")),
    ("macos_users", re.compile(r"/Users/(?!runner\b)[A-Za-z0-9._-]+/")),
    ("priv_key", re.compile(r"-----BEGIN (?:RSA |EC |OPENSSH )?PRIVATE KEY-----")),
    ("serial_hex", re.compile(r"(?<![A-Fa-f0-9])0285[A-Fa-f0-9]{8,16}(?![A-Fa-f0-9])", re.I)),
    ("rec_rm", re.compile(r"\brm\s+-[a-zA-Z]*r[a-zA-Z]*f\b")),
    ("optical_tm_en", re.compile("\x6c\x65\x69\x63\x61", re.I)),
    ("optical_tm_zh", re.compile("\u5f95\u5361")),
    ("root_kw", re.compile("\x73\x75\x6b\x69\x73\x75|\x6b\x65\x72\x6e\x65\x6c\x73\x75|\x73\x75\x73\x66\x73", re.I)),
]

BRAND_WORD = "dol" + "by"
BRAND_RE = re.compile(BRAND_WORD, re.IGNORECASE)


def main() -> int:
    errors: list[str] = []
    checked = 0

    reg_path = ROOT / "registry/plugins.json"
    if not reg_path.is_file():
        print("[FAIL] missing registry/plugins.json", file=sys.stderr)
        return 1

    reg = json.loads(reg_path.read_text(encoding="utf-8"))
    for entry in reg.get("plugins", []):
        if entry.get("external_repo"):
            continue
        pdir = ROOT / entry["path"]
        pjson = pdir / "plugin.json"
        plic = pdir / "LICENSE"
        if not pjson.is_file() or not plic.is_file():
            errors.append(f"plugin {entry['id']} missing plugin.json or LICENSE")
            continue
        meta = json.loads(pjson.read_text(encoding="utf-8"))
        if meta.get("license") != entry.get("license"):
            errors.append(f"plugin {entry['id']} license mismatch between registry and plugin.json")

    for p in sorted(ROOT.rglob("*")):
        rel = p.relative_to(ROOT)
        parts = rel.parts
        if ".git" in parts or "build" in parts or "__pycache__" in parts:
            continue
        if p.is_symlink():
            if not p.exists():
                errors.append(f"broken symlink: {rel}")
            continue
        if p.is_dir():
            continue

        checked += 1
        if p.suffix.lower() in BINARY_EXTS:
            errors.append(f"forbidden binary artifact: {rel}")
            continue

        raw = p.read_bytes()
        if b"\x00" in raw:
            errors.append(f"NUL byte (binary file): {rel}")
            continue

        try:
            text = raw.decode("utf-8")
        except UnicodeDecodeError:
            errors.append(f"non-UTF-8 file: {rel}")
            continue

        if "\u00b7" in text or "\u30fb" in text:
            errors.append(f"forbidden middle-dot character in {rel}")

        for label, pat in FORBIDDEN_TEXT_PATTERNS:
            if pat.search(text):
                errors.append(f"forbidden {label} pattern in {rel}")

        if p.suffix in {".c", ".h"}:
            head = "\n".join(text.splitlines()[:8])
            if "SPDX-License-Identifier:" not in head:
                errors.append(f"missing SPDX header in {rel}")
            if "plugins/cb1-hdr/" in rel.as_posix() and "GPL-3.0" in head:
                errors.append(f"GPL-3.0 header disallowed in GPL-2.0-or-later cb1-hdr plugin: {rel}")

        rel_s = rel.as_posix()
        if (
            rel_s.startswith("plugins/cb1-hdr/include/")
            or rel_s.startswith("plugins/cb1-hdr/src/")
            or rel_s.startswith("plugins/cb1-hdr/tests/")
            or (rel_s.startswith("scripts/") and rel_s != "scripts/check_hygiene.py")
        ):
            if BRAND_RE.search(text):
                errors.append(f"brand term leaked into own source file: {rel}")

    for rf in (
        "LICENSE",
        "NOTICE",
        "README.md",
        "README.zh-CN.md",
        "Makefile",
        "LICENSES/Apache-2.0.txt",
        "LICENSES/GPL-2.0-or-later.txt",
        "LICENSES/LGPL-2.1-or-later.txt",
    ):
        if not (ROOT / rf).is_file():
            errors.append(f"missing required top-level file: {rf}")

    if (ROOT / ".git").exists():
        revs = subprocess.check_output(
            ["git", "-C", str(ROOT), "rev-list", "--no-merges", "--all"], text=True
        ).splitlines()
        for rev in revs:
            if not rev.strip():
                continue
            body = subprocess.check_output(
                ["git", "-C", str(ROOT), "show", "-s", "--format=%B", rev], text=True
            )
            if "Signed-off-by:" not in body:
                errors.append(f"missing DCO Signed-off-by in commit {rev[:12]}")

    if errors:
        for e in errors:
            print(f"[FAIL] {e}", file=sys.stderr)
        return 1

    print(f"[PASS] UniOHOS/plugin hygiene & multi-license gate passed ({checked} files, 0 binaries, 0 leaks)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
