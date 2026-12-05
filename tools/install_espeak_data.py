#!/usr/bin/env python3
"""Install eSpeak NG dictionaries, voices, and narrator.bin onto a SpiceFS disk."""

import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from install_workbench import install_entries

ROOT = Path(__file__).resolve().parents[1] / "build" / "espeak-host" / "espeak-ng-data"
DEST_PREFIX = "espeak/espeak-ng-data"

# Välj vilka språk som ska med (samtliga *_dict + lang/* om du vill ha allt,
# eller välj språk här så 16 MB-disken inte blir full):
INCLUDED_LANGS = {"en", "sv", "de", "fr", "es", "no", "da"}

CORE_FILES = {
    "phontab",
    "phonindex",
    "phondata",
    "intonations",
}


def should_include(rel_path: Path) -> bool:
    parts = rel_path.parts
    if not parts:
        return False

    # 1. Kärntabeller och valda *_dict i roten av espeak-ng-data
    if len(parts) == 1:
        name = parts[0]
        if name in CORE_FILES:
            return True
        if name.endswith("_dict"):
            lang_code = name[:-5]
            return lang_code in INCLUDED_LANGS
        return False

    # 2. Hela voices/-trädet (inklusive voices/!v/klatt, klatt2, klatt3, f1..f5, m1..m7)
    if parts[0] == "voices":
        return True

    # 3. Språkdefinitioner under lang/ (t.ex. lang/gmw/en, lang/gmq/sv)
    if parts[0] == "lang":
        # Behåll kataloger och filer vars filnamn matchar INCLUDED_LANGS
        if len(parts) == 2:
            return True
        return parts[-1] in INCLUDED_LANGS

    return False


def package_entries(narrator_bin=None):
    if not ROOT.is_dir():
        raise SystemExit(f"missing {ROOT}; run 'make host-espeak-data' first")

    items = [
        ("espeak", None),
        (DEST_PREFIX, None),
    ]
    created_dirs = {"espeak", DEST_PREFIX}

    for entry in sorted(ROOT.rglob("*")):
        rel = entry.relative_to(ROOT)
        if not should_include(rel):
            continue

        # Skapa alla överordnade kataloger i rätt ordning
        for parent in reversed(rel.parents):
            if parent == Path("."):
                continue
            dir_str = f"{DEST_PREFIX}/{parent.as_posix()}"
            if dir_str not in created_dirs:
                items.append((dir_str, None))
                created_dirs.add(dir_str)

        dest_str = f"{DEST_PREFIX}/{rel.as_posix()}"
        if entry.is_dir():
            if dest_str not in created_dirs:
                items.append((dest_str, None))
                created_dirs.add(dest_str)
        elif entry.is_file():
            items.append((dest_str, entry.read_bytes()))

    if narrator_bin is not None and narrator_bin.is_file():
        items.append(("System", None))
        items.append(("System/narrator", narrator_bin.read_bytes()))
    return items


def main():
    if len(sys.argv) < 2:
        raise SystemExit("usage: install_espeak_data.py <disk-image> [narrator.bin]")
    narrator = Path(sys.argv[2]) if len(sys.argv) >= 3 else None
    installed = install_entries(sys.argv[1], package_entries(narrator))
    print(f"installed {len(installed)} eSpeak NG entries (voices, dicts, narrator)")


if __name__ == "__main__":
    main()
