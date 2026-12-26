"""Pure-stdlib Eternity Action File (.act) v1-v6 binary parser for asset and projectile auditing."""
import os
import re
import struct

EXTRA_PER_ACTION = {1: 0, 2: 4, 3: 8, 4: 9, 5: 13, 6: 14}
STE_PROJECTILE = 15


def load_cap60_signals(repo_root):
    header_path = os.path.join(repo_root, "game", "combat", "SignalHeader.h")
    if not os.path.exists(header_path):
        return {}
    with open(header_path, "r", encoding="utf-8", errors="replace") as f:
        text = f.read()
    return {int(v): k for k, v in re.findall(r"(STE_\w+)\s*=\s*(\d+)", text)}


def parse_act(path):
    """Parse a binary Eternity Action File (v1-v6) into a dict of actions and signals."""
    with open(path, "rb") as f:
        data = f.read()
    if len(data) < 40:
        raise ValueError(f"File too small: {path}")
    magic = data[:32].split(b"\x00")[0].decode("ascii", errors="replace")
    if magic != "Eternity Action File":
        raise ValueError(f"Not a binary ACT file (magic={magic!r}): {path}")
    ver, count = struct.unpack_from("<ii", data, 32)
    if ver not in EXTRA_PER_ACTION:
        raise ValueError(f"Unsupported ACT version {ver}: {path}")
    extra = EXTRA_PER_ACTION[ver]
    off = 40

    def read_str():
        nonlocal off
        slen = struct.unpack_from("<i", data, off)[0]
        off += 4
        raw = data[off:off + slen]
        off += slen
        return raw, raw.rstrip(b"\x00").decode("cp949", errors="replace")

    actions = []
    for _ in range(count):
        name_raw, name = read_str()
        ani_raw, ani = read_str()
        dw_length = struct.unpack_from("<I", data, off)[0]
        off += 4
        nxt_raw, nxt = read_str()
        blend, nxt_frame = struct.unpack_from("<II", data, off)
        off += 8
        unk = data[off:off + extra]
        off += extra
        has_sig_trailer = (ver == 6 and len(unk) == 14 and unk[13] != 0)
        sig_count = struct.unpack_from("<i", data, off)[0]
        off += 4
        sigs = []
        for _ in range(sig_count):
            sig_start = off
            sid, sf, ef, yord = struct.unpack_from("<iiii", data, off)
            off += 16 + 256  # header + 64 int32 payload slots
            for elem_size in (8, 12, 16):  # vec2, vec3, vec4
                vc = struct.unpack_from("<i", data, off)[0]
                off += 4 + vc * (4 + elem_size)
            stc = struct.unpack_from("<i", data, off)[0]
            off += 4 + stc * 4  # string slot indices
            strs = []
            for _ in range(stc):
                _, s = read_str()
                if s:
                    strs.append(s)
            sig_bytes = data[sig_start:off]
            if has_sig_trailer:
                off += 1
            sigs.append(dict(id=sid, start=sf, end=ef, order=yord, strings=strs, raw=sig_bytes))
        actions.append(dict(
            name=name, name_raw=name_raw,
            ani=ani, ani_raw=ani_raw,
            length=dw_length,
            next=nxt, next_raw=nxt_raw,
            blend=blend, next_frame=nxt_frame,
            unk=unk,
            signals=sigs,
        ))
    if off != len(data):
        raise ValueError(f"Trailing bytes in {path}: parsed {off}/{len(data)}")
    return dict(magic=data[:32], ver=ver, actions=actions)


def collect_fired_weapons(act_path):
    """Return all WeaponTable IDs referenced by STE_Projectile (15) signals in an .act file."""
    ids = set()
    for action in parse_act(act_path)["actions"]:
        for sig in action["signals"]:
            if sig["id"] == STE_PROJECTILE and len(sig["raw"]) >= 20:
                wid = struct.unpack_from("<i", sig["raw"], 16)[0]
                if wid > 0:
                    ids.add(wid)
    return ids
