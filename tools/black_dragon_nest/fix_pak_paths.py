"""Ensure every entry path in a Dragon Nest v10 .pak archive starts with a leading backslash.

The client resolves map roots from the first .pak containing a 'mapdata' prefix. Without a
leading backslash, folder prefixes are stripped and maps load mismatched scene files.

Usage:
    python fix_pak_paths.py <archive.pak>
"""
import os
import struct
import sys

HEADER_TEXT = 256
ENTRY_SIZE = 316
NAME_SIZE = 256


def fix_pak_paths(path):
    with open(path, "rb") as f:
        data = bytearray(f.read())
    if not data.startswith(b"EyedentityGames Packing File"):
        raise ValueError("Not an EyedentityGames PAK archive: " + path)
    _, count, offset = struct.unpack_from("<iiI", data, HEADER_TEXT)
    if offset + count * ENTRY_SIZE != len(data):
        raise ValueError("Unexpected PAK footer layout; file left unchanged: " + path)

    changed = 0
    for i in range(count):
        pos = offset + i * ENTRY_SIZE
        name = bytes(data[pos:pos + NAME_SIZE]).split(b"\0")[0]
        fixed = b"\\" + name.replace(b"/", b"\\").lstrip(b"\\")
        if len(fixed) >= NAME_SIZE:
            raise ValueError("Archive path exceeds 255 bytes: " + name.decode("latin1"))
        if fixed != name:
            data[pos:pos + NAME_SIZE] = fixed.ljust(NAME_SIZE, b"\0")
            changed += 1

    if changed:
        tmp = path + ".tmp"
        with open(tmp, "wb") as f:
            f.write(data)
        os.replace(tmp, path)
    return count, changed


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    count, changed = fix_pak_paths(sys.argv[1])
    print(f"{count} files, {changed} names fixed")


if __name__ == "__main__":
    main()
