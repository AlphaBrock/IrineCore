#!/usr/bin/env python3
"""
IrineCore — DNLauncher Patch Builder (EyedentityGames Packing File 0.1, v11)
=============================================================================
Creates an incremental DNLauncher patch directory (<out>/<00000NNN>/) containing:
  - Patch<00000NNN>.pak       (CEtPackingFile v11 archive with zlib-compressed entries)
  - Patch<00000NNN>.pak.md5   (MD5 checksum expected by CDnPatchDownloadThread::GetMD5Checksum)
  - Patch<00000NNN>.txt       (Copy 'C' / Delete 'D' manifest for CDnPatchDownloadThread::LoadPatchList)
and optionally updates <out>/PatchInfoServer.cfg (`version <NNN>`).

Usage examples:
  # Patch DragonNest.exe directly into the client root directory (Copy 'C' entry)
  python make-patch.py --version 355 --out ./www/Game/DragonNest/patch \\
      --copy DragonNest.exe=./env/client/DragonNest.exe --update-cfg

  # Mix Copy ('C'), Resource-pack ('P'), and Delete ('D') entries
  python make-patch.py --version 356 --out ./www/Game/DragonNest/patch \\
      --copy DragonNest.exe=./DragonNest.exe \\
      --pack resource/ext/itemtable.dnt=./itemtable.dnt \\
      --delete resource/ext/obsolete.dnt --update-cfg
"""

from __future__ import annotations

import argparse
import hashlib
import struct
import sys
import zlib
from pathlib import Path
from typing import List, Tuple

PACKING_FILE_STRING = b"EyedentityGames Packing File 0.1"
PACKING_FILE_VERSION = 11
HEADER_STRUCT_FMT = "<256siiIB3s"  # 256 + 4 + 4 + 4 + 1 + 3 = 272 bytes
HEADER_TOTAL_SIZE = 1024
FILEINFO_STRUCT_FMT = "<256sIIIIII36s"  # 256 + 24 + 36 = 316 bytes
ET_SEED_CNT = 50


def normalize_pak_entry_name(rel_path: str) -> str:
    clean = rel_path.strip().replace("/", "\\").lstrip("\\")
    if not clean:
        raise ValueError("Empty archive entry path")
    if len(clean) + 1 >= 256:
        raise ValueError(f"Entry path exceeds _MAX_FNAME (255): {clean}")
    return "\\" + clean


def parse_mapping(spec: str) -> Tuple[str, Path]:
    if "=" in spec:
        rel, src = spec.split("=", 1)
        return rel.strip(), Path(src.strip())
    p = Path(spec.strip())
    return p.name, p


def build_pak(pak_path: Path, entries: List[Tuple[str, Path]], compress_level: int = 6) -> None:
    if not entries:
        raise ValueError("Refusing to create an empty .pak with 0 entries")

    pak_path.parent.mkdir(parents=True, exist_ok=True)
    file_infos: List[Tuple[bytes, int, int, int, int, int, int]] = []
    blobs: List[bytes] = []
    cur_offset = HEADER_TOTAL_SIZE

    for rel_name, src_path in entries:
        if not src_path.is_file():
            raise FileNotFoundError(f"Input file not found: {src_path}")
        raw = src_path.read_bytes()
        if not raw:
            raise ValueError(f"Input file is empty (0 bytes): {src_path}")

        compressed = zlib.compress(raw, level=compress_level)
        if len(compressed) >= 4:
            seed_key = struct.unpack_from("<I", compressed, 0)[0]
            seed_idx = seed_key % ET_SEED_CNT
        else:
            seed_idx = 0

        entry_name = normalize_pak_entry_name(rel_name).encode("ascii")
        file_infos.append((
            entry_name,
            len(compressed),
            len(raw),
            len(compressed),
            cur_offset,
            seed_idx,
            0,
        ))
        blobs.append(compressed)
        cur_offset += len(compressed)

    file_info_offset = cur_offset
    header = struct.pack(
        HEADER_STRUCT_FMT,
        PACKING_FILE_STRING,
        PACKING_FILE_VERSION,
        len(file_infos),
        file_info_offset,
        0,  # bRequireHeaderWrite = false
        b"\x00\x00\x00",
    )
    assert len(header) == 272
    header_padded = header + b"\x00" * (HEADER_TOTAL_SIZE - len(header))

    with pak_path.open("wb") as fh:
        fh.write(header_padded)
        for blob in blobs:
            fh.write(blob)
        for info in file_infos:
            rec = struct.pack(FILEINFO_STRUCT_FMT, *info, b"\x00" * 36)
            assert len(rec) == 316
            fh.write(rec)


def verify_pak(pak_path: Path, expected: List[Tuple[str, Path]]) -> None:
    data = pak_path.read_bytes()
    hdr_str, ver, count, info_off, req_write, _ = struct.unpack_from(HEADER_STRUCT_FMT, data, 0)
    assert hdr_str.rstrip(b"\x00") == PACKING_FILE_STRING, f"Bad header string: {hdr_str!r}"
    assert ver == PACKING_FILE_VERSION, f"Bad version: {ver}"
    assert req_write == 0, "bRequireHeaderWrite must be 0"
    assert count == len(expected), f"Entry count mismatch: {count} != {len(expected)}"

    for idx, (rel_name, src_path) in enumerate(expected):
        rec_off = info_off + idx * 316
        fname_b, csize, osize, asize, doff, seed, csum, _ = struct.unpack_from(FILEINFO_STRUCT_FMT, data, rec_off)
        fname = fname_b.rstrip(b"\x00").decode("ascii")
        expected_name = normalize_pak_entry_name(rel_name)
        assert fname == expected_name, f"Name mismatch: {fname!r} != {expected_name!r}"
        assert csize <= asize, f"dwCompressSize > dwAllocSize ({csize} > {asize})"
        extracted = zlib.decompress(data[doff : doff + csize])
        assert len(extracted) == osize, f"Decompressed size mismatch: {len(extracted)} != {osize}"
        orig = src_path.read_bytes()
        assert hashlib.sha256(extracted).digest() == hashlib.sha256(orig).digest(), (
            f"SHA-256 mismatch for {fname}!"
        )


def main() -> int:
    parser = argparse.ArgumentParser(description="Build an IrineCore DNLauncher incremental patch")
    parser.add_argument("--version", type=int, required=True, help="Patch version number (e.g. 355)")
    parser.add_argument("--out", required=True, help="Patch root directory (contains 00000NNN/ and PatchInfoServer.cfg)")
    parser.add_argument(
        "--copy",
        action="append",
        default=[],
        help="File to copy directly into client root ('relpath=localpath' or 'localpath'); adds 'C <relpath>' to .txt",
    )
    parser.add_argument(
        "--pack",
        action="append",
        default=[],
        help="File to patch into Resource*.pak ('relpath=localpath'); not listed in 'C'",
    )
    parser.add_argument(
        "--delete",
        action="append",
        default=[],
        help="Relative file/folder path to delete ('D <relpath>' in .txt)",
    )
    parser.add_argument("--level", type=int, default=6, help="zlib compression level 1..9 (default: 6)")
    parser.add_argument("--update-cfg", action="store_true", help="Write/update PatchInfoServer.cfg to this version")
    args = parser.parse_args()

    out_root = Path(args.out).resolve()
    ver_str = f"{args.version:08d}"
    ver_dir = out_root / ver_str
    ver_dir.mkdir(parents=True, exist_ok=True)

    copy_entries = [parse_mapping(spec) for spec in args.copy]
    pack_entries = [parse_mapping(spec) for spec in args.pack]
    all_entries = copy_entries + pack_entries

    pak_path = ver_dir / f"Patch{ver_str}.pak"
    txt_path = ver_dir / f"Patch{ver_str}.txt"
    md5_path = ver_dir / f"Patch{ver_str}.pak.md5"

    build_pak(pak_path, all_entries, compress_level=args.level)
    verify_pak(pak_path, all_entries)

    txt_lines: List[str] = []
    for d in args.delete:
        rel_del = d.strip().replace("/", "\\").lstrip("\\")
        if rel_del:
            txt_lines.append(f"D {rel_del}")
    for rel_name, _ in copy_entries:
        rel_copy = rel_name.strip().replace("/", "\\").lstrip("\\")
        txt_lines.append(f"C {rel_copy}")
    txt_content = ("\r\n".join(txt_lines) + "\r\n") if txt_lines else ""
    txt_path.write_bytes(txt_content.encode("ascii"))

    md5_hex = hashlib.md5(pak_path.read_bytes()).hexdigest()
    md5_path.write_text(f"{md5_hex}\n", encoding="ascii")

    if args.update_cfg:
        cfg_path = out_root / "PatchInfoServer.cfg"
        cfg_path.write_text(f"version {args.version}\n", encoding="ascii")

    print(f"[OK] Built & verified Patch {ver_str}:")
    print(f"  PAK : {pak_path} ({pak_path.stat().st_size:,} bytes)")
    print(f"  MD5 : {md5_path} ({md5_hex})")
    print(f"  TXT : {txt_path} ({len(txt_lines)} directive(s))")
    if args.update_cfg:
        print(f"  CFG : {out_root / 'PatchInfoServer.cfg'} -> version {args.version}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
