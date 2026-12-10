#!/usr/bin/env python3
"""Pack a Moodify .arch module package (Android spec, MODULES.md).

Usage:  python3 package_arch.py <source-dir> <output.arch>

<source-dir> must contain manifest.json (authoring shape, without the
sha256 field) and the entry script named by manifest "entry"
(provider.js). The packager inserts the SHA-256 of the exact script
bytes into the packaged manifest and writes a deflated ZIP with the
files at the archive root. An optional icon.png in the source dir is
included when present.

Python 3.9+ standard library only.
"""

import hashlib
import json
import sys
import zipfile
from pathlib import Path


def main() -> int:
    if len(sys.argv) != 3:
        print(__doc__.strip())
        return 2
    src = Path(sys.argv[1])
    out = Path(sys.argv[2])
    if not src.is_dir():
        print(f"source directory not found: {src}", file=sys.stderr)
        return 1

    manifest_path = src / "manifest.json"
    if not manifest_path.is_file():
        print(f"manifest.json not found in {src}", file=sys.stderr)
        return 1
    manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    entry = manifest.get("entry", "provider.js")
    entry_path = src / entry
    if not entry_path.is_file():
        print(f"entry script not found: {entry_path}", file=sys.stderr)
        return 1

    script_bytes = entry_path.read_bytes()
    manifest["sha256"] = hashlib.sha256(script_bytes).hexdigest()
    manifest_bytes = json.dumps(manifest, indent=2).encode("utf-8")

    if out.parent.name:
        out.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as zf:
        zf.writestr("manifest.json", manifest_bytes)
        zf.writestr(entry, script_bytes)
        icon = src / "icon.png"
        if icon.is_file():
            zf.writestr("icon.png", icon.read_bytes())

    print(f"wrote {out} ({out.stat().st_size} bytes, sha256={manifest['sha256'][:12]}...)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
