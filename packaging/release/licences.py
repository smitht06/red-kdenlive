#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 EditSyn authors
# SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
"""The licence files both packages ship: EditSyn's own licence, THIRD-PARTY-NOTICES.txt
listing every package the Craft root installed (name, version, SPDX ids), and the text
of each of those licences. packaging/licenses/bundled.json maps packages to SPDX ids;
texts come from the repository's LICENSES/ or packaging/licenses/texts/. An unmapped
package or a licence without a text stops the build, so nothing ships unlisted.
Standard library only.

    licences.py CRAFT_ROOT OUT_DIR
"""

from __future__ import annotations

import json
import shutil
import sqlite3
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
BUNDLED = ROOT / "packaging" / "licenses" / "bundled.json"
TEXT_DIRS = (ROOT / "LICENSES", ROOT / "packaging" / "licenses" / "texts")
# Craft itself, build tools and the scripting modules Craft builds with: never in a package
TOOL_CATEGORIES = ("dev-utils/", "craft/", "core/", "virtual/", "python-modules/", "perl-modules/")
NOTICES = "THIRD-PARTY-NOTICES.txt"


def installed_packages(craft_root: Path) -> list[tuple[str, str]]:
    """(package path, version) of everything in the Craft root's install database."""
    db = craft_root / "etc" / "blueprints" / "install.db"
    if not db.is_file():
        raise FileNotFoundError(f"{db} missing: not a Craft root")
    con = sqlite3.connect(f"file:{db}?mode=ro", uri=True)
    try:
        rows = con.execute("SELECT packagePath, version FROM packageList ORDER BY packagePath").fetchall()
    finally:
        con.close()
    return [(path, version or "") for path, version in rows]


def rule_ids(rule) -> list[str]:
    """The SPDX ids of a bundled.json rule: a list, or an object with "licences" (and a "note")."""
    return list(rule["licences"] if isinstance(rule, dict) else rule)


def licence_ids(package: str, rules: dict) -> list[str] | None:
    """The package's SPDX ids: its exact entry, else the longest matching prefix rule."""
    if package in rules["packages"]:
        return rule_ids(rules["packages"][package])
    prefixes = [p for p in rules["prefixes"] if package.startswith(p)]
    if not prefixes:
        return None
    return rule_ids(rules["prefixes"][max(prefixes, key=len)])


def shipped_packages(packages: list[tuple[str, str]], rules: dict) -> list[tuple[str, str]]:
    """The packages that end up in a package: tool categories and the skip list left out."""
    return [(p, v) for p, v in packages if not p.startswith(TOOL_CATEGORIES) and p not in rules["skip"]]


def find_text(spdx: str, text_dirs=TEXT_DIRS) -> Path | None:
    for directory in text_dirs:
        path = Path(directory) / f"{spdx}.txt"
        if path.is_file():
            return path
    return None


def write_licences(packages, rules: dict, out: Path, text_dirs=TEXT_DIRS) -> list[str]:
    """Write the notices and licence texts to OUT; returns the problems (then writes nothing)."""
    rows, problems, ids = [], [], set()
    for package, version in shipped_packages(packages, rules):
        found = licence_ids(package, rules)
        if not found:
            problems.append(f"no licence in packaging/licenses/bundled.json for {package}")
            continue
        rows.append((package, version, found))
        ids.update(found)
    texts = {}
    for spdx in sorted(ids):
        texts[spdx] = find_text(spdx, text_dirs)
        if texts[spdx] is None:
            problems.append(f"no text for licence {spdx}: add packaging/licenses/texts/{spdx}.txt")
    if problems:
        return problems

    out.mkdir(parents=True, exist_ok=True)
    width = max([len(p) for p, _, _ in rows] + [7])
    vwidth = max([len(v) for _, v, _ in rows] + [7])
    lines = [
        "EditSyn bundles the following packages, built by KDE Craft. Each licence's text is in",
        "the file named after its SPDX id, next to this one; EditSyn's own licence is",
        "EditSyn-COPYING.txt. The source of EditSyn's own release is linked from its GitHub release.",
        "",
        f"{'package':<{width}}  {'version':<{vwidth}}  licences",
    ]
    lines += [f"{p:<{width}}  {v:<{vwidth}}  {', '.join(found)}" for p, v, found in rows]
    (out / NOTICES).write_text("\n".join(lines) + "\n")
    for spdx, path in texts.items():
        shutil.copyfile(path, out / f"{spdx}.txt")
    shutil.copyfile(ROOT / "COPYING", out / "EditSyn-COPYING.txt")
    return []


def main(argv: list[str] | None = None, *, bundled: Path = BUNDLED, text_dirs=TEXT_DIRS) -> int:
    """Command-line entry point; returns the exit code."""
    args = sys.argv[1:] if argv is None else argv
    if len(args) != 2:
        print(__doc__.strip().splitlines()[-1].strip(), file=sys.stderr)
        return 2
    craft_root, out = Path(args[0]), Path(args[1])
    rules = json.loads(Path(bundled).read_text())
    problems = write_licences(installed_packages(craft_root), rules, out, text_dirs)
    for problem in problems:
        print(problem, file=sys.stderr)
    if problems:
        return 1
    print(f"wrote {out / NOTICES}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
