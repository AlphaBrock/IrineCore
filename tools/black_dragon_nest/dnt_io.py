"""Minimal pure-stdlib Dragon Nest .dnt binary table reader and writer."""
import struct


def read_dnt(path):
    """Read a .dnt file and return (columns, rows).

    columns: list of (name: str, col_type: int)
    rows:    list of dict with '_id' (uint32) plus each column name.
    """
    with open(path, "rb") as f:
        buf = f.read()
    off = 4
    num_cols, num_rows = struct.unpack_from("<HI", buf, off)
    off += 6
    cols = []
    for _ in range(num_cols):
        name_len, = struct.unpack_from("<H", buf, off)
        off += 2
        name = buf[off:off + name_len].decode("latin1")
        ctype = buf[off + name_len]
        off += name_len + 1
        cols.append((name, ctype))
    rows = []
    for _ in range(num_rows):
        row_id, = struct.unpack_from("<I", buf, off)
        off += 4
        row = {"_id": row_id}
        for name, ctype in cols:
            if ctype == 1:
                slen, = struct.unpack_from("<H", buf, off)
                off += 2
                row[name] = buf[off:off + slen].decode("utf-8", "replace")
                off += slen
            elif ctype in (2, 3):
                row[name], = struct.unpack_from("<i", buf, off)
                off += 4
            elif ctype in (4, 5):
                row[name], = struct.unpack_from("<f", buf, off)
                off += 4
            elif ctype == 6:
                row[name], = struct.unpack_from("<q", buf, off)
                off += 8
            else:
                raise ValueError(f"Unknown DNT column type {ctype} on column {name}")
        rows.append(row)
    return cols, rows


def write_dnt(path, cols, rows):
    """Write a .dnt file and verify binary round-trip row and column counts."""
    buf = bytearray()
    buf += struct.pack("<IHI", 0, len(cols), len(rows))
    for name, ctype in cols:
        nb = name.encode("latin1")
        buf += struct.pack("<H", len(nb)) + nb + struct.pack("<B", ctype)
    for row in rows:
        buf += struct.pack("<I", int(row["_id"]))
        for name, ctype in cols:
            val = row.get(name, "" if ctype == 1 else 0)
            if ctype == 1:
                sb = ("" if val is None else str(val)).encode("utf-8")
                buf += struct.pack("<H", len(sb)) + sb
            elif ctype in (2, 3):
                buf += struct.pack("<i", int(val or 0))
            elif ctype in (4, 5):
                buf += struct.pack("<f", float(val or 0.0))
            elif ctype == 6:
                buf += struct.pack("<q", int(val or 0))
            else:
                raise ValueError(f"Unknown DNT column type {ctype} on column {name}")
    with open(path, "wb") as f:
        f.write(buf)
    cols2, rows2 = read_dnt(path)
    assert len(cols2) == len(cols) and len(rows2) == len(rows), f"Round-trip mismatch on {path}"
    return len(buf)


def project_row(row, cols):
    """Project a source row dict onto the target column schema."""
    out = {"_id": row["_id"]}
    for name, ctype in cols:
        out[name] = row.get(name, "" if ctype == 1 else 0)
    return out
