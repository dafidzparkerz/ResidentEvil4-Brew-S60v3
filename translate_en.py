#!/usr/bin/env python3
"""Patch Resident Evil 4 Zeebo game data files in-place from Portuguese to English."""

import argparse
import json
from pathlib import Path

MOD_REPLACEMENTS = [
    (b"CARREGANDO...", b"LOADING...\x00\x00\x00"),
    (b"%s(%d tiro)", b"%s(%d rnd)\x00"),
    (b"MISS\x82\xafO COMPLETA", b"MISSION COMPLETE"),
    (b"TEMPO ESGOTADO", b"TIME UP\x00\x00\x00\x00\x00\x00\x00"),
]


def _validate_ascii(en_text: str, fname: str, off: int) -> bytes:
    """Encode en_text as ASCII and verify all bytes are printable ASCII or CRLF."""
    en_bytes = en_text.encode("ascii")
    for b in en_bytes:
        if not (0x20 <= b <= 0x7E or b in (0x0D, 0x0A)):
            raise ValueError(f"{fname}@{off}: invalid byte 0x{b:02x} in {en_text!r}")
    return en_bytes


def patch_mod(mod_path: Path) -> int:
    """Replace Portuguese strings in bio4_brew.mod in-place (idempotent)."""
    if not mod_path.is_file():
        raise FileNotFoundError(f"Missing file: {mod_path}")
    data = mod_path.read_bytes()
    total_replaced = 0
    for pt_bytes, en_bytes in MOD_REPLACEMENTS:
        assert len(pt_bytes) == len(en_bytes), (pt_bytes, en_bytes)
        count = data.count(pt_bytes)
        if count > 0:
            data = data.replace(pt_bytes, en_bytes)
            total_replaced += count
        elif en_bytes not in data:
            raise ValueError(f"{mod_path}: neither {pt_bytes!r} nor {en_bytes!r} found")
    if total_replaced > 0:
        mod_path.write_bytes(data)
    return total_replaced


def patch_h2z(file_path: Path, entries: list[dict]) -> int:
    """Patch NUL-terminated strings in an h2z archive in-place."""
    if not file_path.is_file():
        raise FileNotFoundError(f"Missing file: {file_path}")
    data = bytearray(file_path.read_bytes())
    fname = file_path.name
    patched = 0
    for entry in entries:
        off = entry["off"]
        orig_len = entry["len"]
        en_text = entry["en"]

        if off + orig_len >= len(data):
            raise ValueError(f"{fname}@{off}: offset + len ({orig_len}) out of range")
        if data[off + orig_len] != 0:
            raise ValueError(
                f"{fname}@{off}: expected NUL terminator at {off + orig_len}, "
                f"got 0x{data[off + orig_len]:02x}"
            )

        en_bytes = _validate_ascii(en_text, fname, off)
        assert len(en_bytes) <= orig_len, (
            f"{fname}@{off}: len {len(en_bytes)} > {orig_len} for {en_text!r}"
        )

        padded = en_bytes + b"\x00" * (orig_len - len(en_bytes))
        data[off : off + orig_len] = padded
        patched += 1

    file_path.write_bytes(data)
    return patched


def main() -> None:
    parser = argparse.ArgumentParser(description="Translate RE4 Zeebo game data to English.")
    parser.add_argument("target_dir", type=Path, help="Directory containing bio4_brew.mod, common.h2z, 3d_base.h2z")
    parser.add_argument(
        "--strings",
        type=Path,
        default=Path(__file__).resolve().parent / "en_strings.json",
        help="Path to en_strings.json",
    )
    args = parser.parse_args()

    with args.strings.open("r", encoding="utf-8") as f:
        en_map = json.load(f)

    mod_count = patch_mod(args.target_dir / "bio4_brew.mod")
    total_h2z = 0
    for fname, entries in en_map.items():
        n = patch_h2z(args.target_dir / fname, entries)
        print(f"{fname}: patched {n} strings")
        total_h2z += n

    print(f"bio4_brew.mod: replaced {mod_count} string(s)")
    print(f"Done: {total_h2z + mod_count} strings patched in {args.target_dir}")


if __name__ == "__main__":
    main()
