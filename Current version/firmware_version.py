"""Stable Arduino firmware build identity derived from the local sketch sources."""
from __future__ import annotations

import hashlib
import re
from pathlib import Path

SOURCE_SUFFIXES = {".ino", ".h", ".hpp", ".c", ".cpp"}


def current_firmware_id(sketch_dir: str | Path | None = None) -> str:
    """Return an ID that changes whenever any Arduino source file changes."""
    root = Path(sketch_dir) if sketch_dir else Path(__file__).with_name("Main")
    digest = hashlib.sha256()
    sources = sorted(
        path for path in root.rglob("*")
        if path.is_file() and path.suffix.lower() in SOURCE_SUFFIXES
        and path.name.lower() != "firmware_build_id.h"
    )
    for path in sources:
        relative = path.relative_to(root).as_posix().encode("utf-8")
        payload = path.read_bytes()
        if path.name.lower() == "main.ino":
            payload = re.sub(
                rb'(?m)^[ \t]*#define[ \t]+FIRMWARE_ID[ \t]+"[^"]+"[ \t]*\r?\n',
                b"",
                payload,
            )
        digest.update(relative + b"\0" + payload + b"\0")
    return "MOSS-" + digest.hexdigest()[:16].upper()


def write_firmware_id(sketch_dir: str | Path | None = None) -> str:
    """Write the computed ID into Main.ino immediately before compile/upload."""
    root = Path(sketch_dir) if sketch_dir else Path(__file__).with_name("Main")
    source = root / "Main.ino"
    payload = source.read_bytes()
    build_id = current_firmware_id(root)
    updated, count = re.subn(
        rb'(?m)^([ \t]*#define[ \t]+FIRMWARE_ID[ \t]+)"[^"]+"',
        lambda match: match.group(1) + b'"' + build_id.encode("ascii") + b'"',
        payload,
        count=1,
    )
    if count != 1:
        raise RuntimeError(f"Could not update the firmware ID in {source}")
    if updated != payload:
        source.write_bytes(updated)
    return build_id
