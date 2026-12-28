#!/usr/bin/env python3
"""Puts a built xkl-ws into the archive that a release offers, with the licences it must carry.

    python3 scripts/package.py --name macos-arm64 --version v0.1.0 \
        --binary build-macos/xkl-ws --installed build-macos/vcpkg_installed/arm64-osx-release

The archive holds one folder, xkl-ws/, which the desktop app looks for beside itself: the program,
config/config.yaml, and the licence of every library vcpkg installed for the build.
"""
import argparse
import json
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--name", required=True, help="system and chip, e.g. windows-x64")
    parser.add_argument("--version", required=True)
    parser.add_argument("--binary", required=True, type=Path)
    parser.add_argument("--installed", required=True, type=Path, help="vcpkg_installed/<triplet>")
    parser.add_argument("--out", default="dist", type=Path)
    args = parser.parse_args()

    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp) / "xkl-ws"
        (root / "config").mkdir(parents=True)
        (root / "licenses").mkdir()
        shutil.copy2(args.binary, root / args.binary.name)
        shutil.copy2(REPO / "config" / "config.yaml", root / "config")
        for file in ("LICENSE", "THIRD_PARTY_NOTICES.md", "legacy/xkl/PROVENANCE.md"):
            shutil.copy2(REPO / file, root)

        # vcpkg-* are its own build helpers: nothing of theirs is in the program.
        for text in sorted((args.installed / "share").glob("*/copyright")):
            if not text.parent.name.startswith("vcpkg-"):
                shutil.copy2(text, root / "licenses" / f"{text.parent.name}.txt")
        wanted = json.loads((REPO / "vcpkg.json").read_text())["dependencies"]
        names = [d if isinstance(d, str) else d["name"] for d in wanted]
        missing = [n for n in names if not (root / "licenses" / f"{n}.txt").is_file()]
        if missing:
            sys.exit(f"no licence text for: {', '.join(missing)}")

        # Apache-2.0: Arrow's NOTICE file must be passed on, and vcpkg does not install it.
        lists = list((args.installed.parent / "vcpkg" / "info").glob(f"arrow_*_{args.installed.name}.list"))
        if len(lists) != 1:
            sys.exit(f"cannot tell which Arrow was installed: {lists}")
        arrow = lists[0].name.split("_")[1].split("#")[0]
        url = f"https://raw.githubusercontent.com/apache/arrow/apache-arrow-{arrow}/NOTICE.txt"
        subprocess.run(["curl", "-fsSL", "--retry", "3", "-o", str(root / "licenses" / "arrow-NOTICE.txt"), url],
                       check=True)

        args.out.mkdir(parents=True, exist_ok=True)
        kind = "zip" if args.name.startswith("windows") else "gztar"
        made = shutil.make_archive(str(args.out / f"xkl-ws-{args.version}-{args.name}"), kind, tmp, "xkl-ws")
        print(made)
        print("\n".join(sorted(p.relative_to(root).as_posix() for p in root.rglob("*") if p.is_file())))


if __name__ == "__main__":
    main()
