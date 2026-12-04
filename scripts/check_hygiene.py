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
    ".so", ".o", ".a", ".ko", ".img", ".erofs", ".bin", ".fw", ".ta", ".dtb", ".dtbo", ".aml",
    ".hap", ".apk", ".zip", ".tar", ".gz", ".xz", ".zst", ".key", ".pem", ".der", ".p12",
    ".ttf", ".otf", ".sdf", ".mp4", ".mov",
}
IMAGE_EXTS = {".png", ".jpg", ".jpeg", ".webp", ".gif", ".ico"}
ALLOWED_IMAGE_PREFIXES = ("docs/", "brand/", "assets/")

FORBIDDEN_TEXT_PATTERNS = [
    ("host_home", re.compile(r"(?<![A-Za-z0-9_./-])/home/(?!runner\b|ubuntu\b|user\b|debian\b|uniohos\b|builder\b|dev\b|yourname\b)[A-Za-z0-9._-]+/")),
    ("macos_users", re.compile(r"(?<![A-Za-z0-9_./-])/Users/(?!runner\b|user\b|yourname\b|currentUser\b)[A-Za-z0-9._-]+/")),
    ("priv_key", re.compile(r"-----BEGIN (?:RSA |EC |DSA |OPENSSH |PGP )?PRIVATE KEY-----")),
]


def _is_allowed_image(rel_s: str) -> bool:
    return rel_s.startswith(ALLOWED_IMAGE_PREFIXES)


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
        rel_s = rel.as_posix()
        ext = p.suffix.lower()
        if ext in BINARY_EXTS:
            errors.append(f"forbidden binary artifact: {rel}")
            continue
        if ext in IMAGE_EXTS:
            if not _is_allowed_image(rel_s):
                errors.append(f"image outside docs/brand/assets: {rel}")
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

        for label, pat in FORBIDDEN_TEXT_PATTERNS:
            if pat.search(text):
                errors.append(f"forbidden {label} pattern in {rel}")

        if p.suffix in {".c", ".h"}:
            head = "\n".join(text.splitlines()[:8])
            if "SPDX-License-Identifier:" not in head:
                errors.append(f"missing SPDX header in {rel}")
            if "plugins/cb1-hdr/" in rel_s and "GPL-3.0" in head:
                errors.append(f"GPL-3.0 header disallowed in GPL-2.0-or-later cb1-hdr plugin: {rel}")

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
        base_ref = os.environ.get("GITHUB_BASE_REF", "").strip()
        rev_range = f"origin/{base_ref}..HEAD" if base_ref else "HEAD~20..HEAD"
        try:
            revs = subprocess.check_output(
                ["git", "-C", str(ROOT), "rev-list", "--no-merges", rev_range],
                stderr=subprocess.DEVNULL,
                text=True,
            ).splitlines()
        except subprocess.CalledProcessError:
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
