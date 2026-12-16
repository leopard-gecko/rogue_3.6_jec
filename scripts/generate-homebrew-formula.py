#!/usr/bin/env python3
"""Build rogue36.rb from the exact source tar.gz staged for the Release.

The Homebrew Formula is an artifact only. Publish the GitHub draft Release
before copying the production Formula into homebrew-game.
"""

import argparse
import hashlib
from pathlib import Path
import re

REPO = "leopard-gecko/rogue_3.6_jec"
TEMPLATE = (Path(__file__).resolve().parent.parent / "homebrew" /
            "templates" / "rogue36.rb.in")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--tag", required=True, help="Release tag: v followed by three digits")
    parser.add_argument("--source", required=True, type=Path,
                        help="Source tar.gz downloaded from THIS Actions run")
    parser.add_argument("--output-dir", required=True, type=Path)
    args = parser.parse_args()

    if not re.fullmatch(r"v[0-9]{3}", args.tag, flags=re.ASCII):
        parser.error("tag must be v followed by exactly three decimal digits")
    # The game and archive names stay fixed; Homebrew derives its version
    # solely from the GitHub Release tag.
    release_number = args.tag[1:]
    expected_name = "rogue_3.6_jec-src.tar.gz"
    if args.source.name != expected_name:
        parser.error(f"source archive must be named {expected_name}")
    if not args.source.is_file() or args.source.stat().st_size == 0:
        parser.error("source archive is missing or empty")

    sha = hashlib.sha256()
    with args.source.open("rb") as source:
        for chunk in iter(lambda: source.read(1024 * 1024), b""):
            sha.update(chunk)

    url = f"https://github.com/{REPO}/releases/download/{args.tag}/{expected_name}"
    values = {
        "@SOURCE_URL@": url,
        "@VERSION@": f"3.6.{release_number}",
        "@SHA256@": sha.hexdigest(),
    }
    rendered = TEMPLATE.read_text(encoding="utf-8")
    for placeholder, value in values.items():
        if rendered.count(placeholder) != 1:
            raise ValueError(f"expected exactly one {placeholder} placeholder")
        rendered = rendered.replace(placeholder, value)
    if re.search(r"@[A-Z_]+@", rendered):
        raise ValueError("unresolved Formula placeholder")

    args.output_dir.mkdir(parents=True, exist_ok=True)
    out = args.output_dir / "rogue36.rb"
    out.write_text(rendered, encoding="utf-8")
    print(f"Generated {out}")
    print(f"SHA-256: {values['@SHA256@']}")
    print(f"Formula source URL: {url}")
    print("Publish the draft Release before updating homebrew-game.")


if __name__ == "__main__":
    main()
