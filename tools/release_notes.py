"""Extract a prerelease's notes from the changelog using its exact Git tag."""

import argparse
import re
from pathlib import Path


parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("tag")
parser.add_argument("output", type=Path)
args = parser.parse_args()

tag = re.fullmatch(r"((?:0|[1-9]\d*)\.(?:0|[1-9]\d*)\.(?:0|[1-9]\d*))-"
                   r"[A-Za-z0-9][A-Za-z0-9-]*(?:\.[A-Za-z0-9][A-Za-z0-9-]*)*", args.tag, re.ASCII)
if not tag:
    parser.error("expected a tag such as 0.1.0-beta or 0.1.0-rc.1")

root = Path(__file__).resolve().parents[1]
cmake = (root / "desktop/CMakeLists.txt").read_text(encoding="utf-8")
if not re.search(rf"(?m)^project\(AncientPulse VERSION {re.escape(tag[1])}\s", cmake):
    parser.error(f"the desktop project version must be {tag[1]}")

changelog = (root / "CHANGELOG.md").read_text(encoding="utf-8")
changelog = re.sub(r"(?:^\[[^\]\n]+\]:[^\n]+\n?)+\s*\Z", "", changelog, flags=re.MULTILINE)
section = re.compile(rf"^##[ \t]+\[{re.escape(args.tag)}\](?:[ \t]+-[ \t]+[^\n]+)?[ \t]*\n"
                     r"(.*?)(?=^##[ \t]|\Z)", re.MULTILINE | re.DOTALL)
matches = section.findall(changelog)
if len(matches) != 1 or not matches[0].strip():
    parser.error(f"expected one non-empty changelog section for {args.tag}")

args.output.parent.mkdir(parents=True, exist_ok=True)
args.output.write_text(matches[0].strip() + "\n", encoding="utf-8")
