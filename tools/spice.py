#!/usr/bin/env python3
"""Build SPICEOS packages and manage them on offline SpiceFS disk images."""

import argparse
import hashlib
import json
import re
import stat
import sys
from pathlib import Path
from zipfile import ZIP_DEFLATED, BadZipFile, ZipFile

from install_workbench import (
    FLAG_DIRECTORY, FLAG_USED, GROUP_ID, GROUP_PERMISSIONS, MAX_PATH,
    OWNER_ID, SECTOR, image_lock, load_directory, parent_name, update_entries,
)

PREFIX = "install/SYS:/"
REGISTRY = ".spice.json"
LEGACY_REGISTRY = ".saspkg.json"


def registry_name(existing):
    if REGISTRY in existing and LEGACY_REGISTRY in existing:
        raise ValueError("both current and legacy package registries exist")
    return LEGACY_REGISTRY if LEGACY_REGISTRY in existing else REGISTRY
DEFAULTS = {"owner": OWNER_ID, "group": GROUP_ID, "permissions": GROUP_PERMISSIONS}


def json_bytes(value):
    return json.dumps(value, sort_keys=True, indent=2).encode("utf-8") + b"\n"


def valid_id(value):
    return isinstance(value, str) and re.fullmatch(r"[a-z0-9][a-z0-9._-]{0,62}", value)


def checked_path(path):
    if (not path or len(path) > MAX_PATH or
            any(not 32 <= ord(char) <= 126 or char in ":\\" for char in path) or
            any(part in ("", ".", "..") for part in path.split("/")) or
            path.split("/")[0].lower() in (REGISTRY, LEGACY_REGISTRY)):
        raise ValueError(f"invalid SYS: destination {path!r}")
    return path


def attributes(overrides):
    if not isinstance(overrides, dict) or overrides.keys() - DEFAULTS.keys():
        raise ValueError("metadata accepts owner, group and permissions")
    for key, value in overrides.items():
        limit = GROUP_PERMISSIONS if key == "permissions" else 2**64 - 1
        if type(value) is not int or not 0 <= value <= limit:
            raise ValueError(f"invalid {key}: {value!r}")
    return overrides


def package_metadata(manifest, items):
    if (not isinstance(manifest, dict) or type(manifest.get("format")) is not int
            or manifest["format"] != 1 or not valid_id(manifest.get("id"))
            or not isinstance(manifest.get("version"), str) or not manifest["version"]):
        raise ValueError("manifest requires format 1, a package id and a version string")
    defaults = DEFAULTS | attributes(manifest.get("defaults", {}))
    overrides = manifest.get("entries", {})
    if not isinstance(overrides, dict) or overrides.keys() - {
        "SYS:" + path for path in items
    }:
        raise ValueError("manifest entries must refer to package destinations")
    return {
        path: defaults | attributes(overrides.get("SYS:" + path, {}))
        for path in items
    }


def add_parent_directories(items):
    for path in list(items):
        parent = parent_name(path)
        while parent:
            if items.setdefault(parent, None) is not None:
                raise ValueError(f"package file is also a parent directory: SYS:{parent}")
            parent = parent_name(parent)


def pack(stage, output):
    root = stage / "install" / "SYS:"
    if not root.is_dir() or root.is_symlink() or root.parent.is_symlink():
        raise ValueError(f"missing stage directory {root}")
    manifest_path = stage / "manifest.json"
    if (output.resolve().is_relative_to(root.resolve()) or
            output.resolve() == manifest_path.resolve()):
        raise ValueError("package output must be separate from its inputs")
    items = {}
    for source in sorted(root.rglob("*")):
        path = checked_path(source.relative_to(root).as_posix())
        if source.is_symlink() or not (source.is_file() or source.is_dir()):
            raise ValueError(f"unsupported staged entry: {source}")
        items[path] = None if source.is_dir() else source
    if not items:
        raise ValueError("package payload is empty")
    manifest = json.loads(manifest_path.read_bytes())
    package_metadata(manifest, items)
    with ZipFile(output, "w", compression=ZIP_DEFLATED) as archive:
        archive.writestr("manifest.json", json_bytes(manifest))
        for path, source in items.items():
            if source is None:
                archive.writestr(PREFIX + path + "/", b"")
            else:
                archive.write(source, PREFIX + path)


def load_package(archive, capacity):
    items = {}
    manifest = None
    size = 0
    for entry in archive.infolist():
        kind = stat.S_IFMT(entry.external_attr >> 16)
        if entry.filename != entry.orig_filename or kind not in (0, stat.S_IFREG, stat.S_IFDIR):
            raise ValueError(f"unsupported archive entry: {entry.filename}")
        if entry.filename == "manifest.json":
            if manifest is not None or entry.file_size > 1024 * 1024:
                raise ValueError("duplicate or oversized manifest")
            manifest = json.loads(archive.read(entry))
            if not isinstance(manifest, dict):
                raise ValueError("manifest must be a JSON object")
            continue
        if not entry.filename.startswith(PREFIX):
            raise ValueError(f"unexpected archive entry: {entry.filename}")
        destination = entry.filename[len(PREFIX):]
        if entry.is_dir():
            destination = destination.removesuffix("/")
        path = checked_path(destination)
        if path in items or (entry.is_dir() and entry.file_size):
            raise ValueError(f"duplicate or invalid entry: {entry.filename}")
        size += entry.file_size
        if size > capacity:
            raise ValueError("package payload exceeds image size")
        items[path] = None if entry.is_dir() else entry
    if not items:
        raise ValueError("package payload is empty")
    add_parent_directories(items)
    return manifest, items, package_metadata(manifest, items)


def digest(payload):
    return hashlib.sha256(payload).hexdigest()


def read_payload(image, entry):
    start = entry["start"] * SECTOR
    return memoryview(image)[start:start + entry["size"]]


def load_registry(image, existing):
    name = registry_name(existing)
    if name not in existing:
        return {"format": 1, "packages": {}, "directories": []}
    entry = existing[name]
    if entry["flags"] & FLAG_DIRECTORY:
        raise ValueError(f"SYS:{name} is occupied by a directory")
    registry = json.loads(bytes(read_payload(image, entry)))
    if (registry["format"] != 1 or not isinstance(registry["packages"], dict)
            or not isinstance(registry["directories"], list)):
        raise ValueError("invalid package registry")
    for directory in registry["directories"]:
        checked_path(directory)
    for package_id, record in registry["packages"].items():
        if not valid_id(package_id) or not isinstance(record["version"], str):
            raise ValueError("invalid package receipt")
        for path, checksum in record["files"].items():
            checked_path(path)
            if not re.fullmatch(r"[a-f0-9]{64}", checksum):
                raise ValueError("invalid package file checksum")
        for directory in record["directories"]:
            checked_path(directory)
    return registry


class Progress:
    def __init__(self, total):
        self.total = total
        self.completed = 0

    def advance(self):
        self.completed += 1
        if sys.stderr.isatty():
            self.show()

    def show(self):
        filled = 30 * self.completed // self.total
        print(f"\r[{'#' * filled}{'-' * (30 - filled)}] {self.completed}/{self.total}",
              file=sys.stderr, end="", flush=True)

    def commit(self, disk, state, items, **options):
        self.show()
        try:
            update_entries(disk, state, items, progress=self.advance, **options)
            self.advance()  # Image replacement has completed.
            if not sys.stderr.isatty():
                print(file=sys.stderr)
                self.show()
        finally:
            print(file=sys.stderr)


def install(disk, state, existing, registry, archive):
    name = registry_name(existing)
    with ZipFile(archive) as package:
        manifest, items, metadata = load_package(package, len(state[0]))
        package_id = manifest["id"]
        receipts = registry["packages"]
        if package_id in receipts:
            raise ValueError(f"{package_id} is already installed")
        claimed_files = {path for record in receipts.values() for path in record["files"]}
        writes = []
        files = {}
        directories = []
        for path in sorted(items, key=lambda name: (name.count("/"), name)):
            source = items[path]
            is_directory = source is None
            if is_directory:
                directories.append(path)
            if path in claimed_files:
                raise ValueError(f"another package owns SYS:{path}")
            if path in existing:
                if is_directory and existing[path]["flags"] & FLAG_DIRECTORY:
                    continue
                raise ValueError(f"destination already exists: SYS:{path}")
            if is_directory:
                registry["directories"].append(path)
                writes.append((path, None))
            else:
                payload = package.read(source)
                files[path] = digest(payload)
                writes.append((path, payload))
    receipts[package_id] = {
        "version": manifest["version"], "files": files, "directories": directories,
    }
    registry["directories"] = sorted(set(registry["directories"]))
    writes.append((name, json_bytes(registry)))
    metadata[name] = {"permissions": 1}
    Progress(len(writes) + 1).commit(disk, state, writes, metadata=metadata)
    print(f"Installed {package_id} {manifest['version']}")


def uninstall(disk, state, existing, registry, package_id):
    name = registry_name(existing)
    receipts = registry["packages"]
    if package_id not in receipts:
        raise ValueError(f"{package_id} is not installed")
    removed = set()
    for path, checksum in receipts[package_id]["files"].items():
        entry = existing.get(path)
        if entry is None:
            continue
        if entry["flags"] & FLAG_DIRECTORY or digest(read_payload(state[0], entry)) != checksum:
            raise ValueError(f"installed file has changed: SYS:{path}")
        removed.add(path)
    del receipts[package_id]
    in_use = {path for record in receipts.values() for path in record["directories"]}
    retained = []
    remaining = set(existing) - removed
    for path in sorted(registry["directories"], key=lambda name: -name.count("/")):
        if path not in remaining or not existing[path]["flags"] & FLAG_DIRECTORY:
            continue
        if path in in_use or any(name.startswith(path + "/") for name in remaining):
            retained.append(path)
            continue
        remaining.remove(path)
        removed.add(path)
    registry["directories"] = sorted(retained)
    writes = [(name, json_bytes(registry))] if receipts or retained else []
    if not writes:
        removed.add(name)
    Progress(len(removed) + len(writes) + 1).commit(
        disk, state, writes, remove=removed, metadata={name: {"permissions": 1}},
    )
    print(f"Uninstalled {package_id}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    pack_parser = commands.add_parser("pack", help="bundle a staging directory")
    pack_parser.add_argument("stage", type=Path)
    pack_parser.add_argument("output", type=Path)
    for name in ("install", "uninstall", "list"):
        command = commands.add_parser(name)
        command.add_argument("disk", type=Path)
        if name == "install":
            command.add_argument("archive", type=Path)
        elif name == "uninstall":
            command.add_argument("package_id")
    args = parser.parse_args()
    try:
        if args.command == "pack":
            pack(args.stage, args.output)
            return
        with image_lock(args.disk):
            if not args.disk.is_file() or args.disk.is_symlink():
                raise ValueError("provide a regular SpiceFS disk image")
            state = load_directory(args.disk)
            existing = {entry["name"]: entry for entry in state[4] if entry["flags"] & FLAG_USED}
            registry = load_registry(state[0], existing)
            if args.command == "install":
                install(args.disk, state, existing, registry, args.archive)
            elif args.command == "uninstall":
                uninstall(args.disk, state, existing, registry, args.package_id)
            else:
                for package_id, record in sorted(registry["packages"].items()):
                    print(f"{package_id}\t{record['version']}")
    except (OSError, ValueError, BadZipFile, KeyError, TypeError, AttributeError, RuntimeError) as error:
        parser.exit(1, f"spice: {error}\n")


if __name__ == "__main__":
    main()
