"""Verify schema alignment, zero ID collisions, projectile coverage, and zero unintended overwrites
in a staged Black Dragon Nest overlay directory.
"""
import argparse
import json
import os
import struct
import sys

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, SCRIPT_DIR)
from act_parser import STE_PROJECTILE, parse_act
from dnt_io import read_dnt

INTENTIONAL_OVERRIDES = {
    os.path.normcase(os.path.join("resource", "ext", "filetable.dnt")),
    os.path.normcase(os.path.join("resource", "ext", "monstercompoundtable.dnt")),
    os.path.normcase(os.path.join("resource", "ext", "maptable.dnt")),
    os.path.normcase(os.path.join("resource", "ext", "stageentertable.dnt")),
    os.path.normcase(os.path.join("resource", "ext", "stagesettable.dnt")),
    os.path.normcase(os.path.join("resource", "ext", "stagecleartable.dnt")),
    os.path.normcase(os.path.join("resource", "ext", "itemtable_equipment.dnt")),
    os.path.normcase(os.path.join("resource", "ext", "itemdroptable.dnt")),
    os.path.normcase(os.path.join("resource", "ext", "itemdropgrouptable.dnt")),
    os.path.normcase(os.path.join("resource", "ext", "missiontable.dnt")),
    os.path.normcase(os.path.join("resource", "uistring", "uistring.xml")),
    os.path.normcase(os.path.join("resource", "uistring", "uistring_server.xml")),
    os.path.normcase(os.path.join("mapdata", "resource", "trigger", "action", "nestcleardrop.lua")),
}


def index_basenames(root):
    out = set()
    for dp, _, fns in os.walk(root):
        for fn in fns:
            out.add(fn.lower())
    return out


def parse_args():
    p = argparse.ArgumentParser(description="Verify a staged Black Dragon Nest overlay.")
    p.add_argument("--gameres", required=True, help="Baseline Cap 60 GameRes directory")
    p.add_argument("--staging", required=True, help="Staged Black Dragon Nest output directory")
    return p.parse_args()


def main():
    args = parse_args()
    ext60 = os.path.join(args.gameres, "resource", "ext")
    ext_stg = os.path.join(args.staging, "resource", "ext")

    bn_all = index_basenames(args.gameres) | index_basenames(args.staging)
    manifest_path = os.path.join(args.staging, "_asset_manifest.json")
    with open(manifest_path, "r", encoding="utf-8") as f:
        manifest = json.load(f)

    print("=== 1. Manifest Asset Completeness ===")
    missing_total = 0
    for bucket, items in manifest.items():
        miss = [x for x in items if os.path.basename(x.replace("\\", "/")).lower() not in bn_all]
        missing_total += len(miss)
        print(f"  {bucket:15s}: {len(items):3d} total | missing={len(miss)}")
        if miss:
            print(f"    MISSING: {miss[:20]}")
    assert missing_total == 0, f"{missing_total} manifest assets missing"

    print("\n=== 2. Projectile Weapon Coverage ===")
    known_weapons = set()
    for d in (ext60, ext_stg):
        for fn in os.listdir(d):
            if fn.lower().startswith("weapontable") and fn.lower().endswith(".dnt"):
                known_weapons |= {r["_id"] for r in read_dnt(os.path.join(d, fn))[1]}
    miss_proj = {}
    for dp, _, fns in os.walk(args.staging):
        for fn in fns:
            if fn.lower().endswith(".act"):
                for act in parse_act(os.path.join(dp, fn))["actions"]:
                    for sig in act["signals"]:
                        if sig["id"] == STE_PROJECTILE and len(sig["raw"]) >= 20:
                            wid = struct.unpack_from("<i", sig["raw"], 16)[0]
                            if wid > 0 and wid not in known_weapons:
                                miss_proj.setdefault(wid, []).append(fn)
    print(f"  Missing projectile WeaponTable IDs: {len(miss_proj)}")
    assert not miss_proj, f"Missing projectile WeaponTable IDs: {miss_proj}"

    print("\n=== 3. Additive DNT Schema & Collision Audit ===")
    additive_pairs = [
        ("actortable_bd.dnt", "actortable.dnt"),
        ("monstertable_bd.dnt", "monstertable_nest.dnt"),
        ("monsterweighttable_bd.dnt", "monsterweighttable.dnt"),
        ("monsterskilltable_bd.dnt", "monsterskilltable.dnt"),
        ("skilltable_bd.dnt", "skilltable_monster.dnt"),
        ("skillleveltable_bd.dnt", "skillleveltable_monster.dnt"),
        ("weapontable_bd.dnt", "weapontable_projectile.dnt"),
        ("itemtable_bd.dnt", "itemtable_projectile.dnt"),
        ("setitemtable_bd.dnt", "setitemtable.dnt"),
    ]
    for bd_fn, base_fn in additive_pairs:
        c_bd, r_bd = read_dnt(os.path.join(ext_stg, bd_fn))
        c_base, _ = read_dnt(os.path.join(ext60, base_fn))
        assert c_bd == c_base, f"Column mismatch on {bd_fn}"
        prefix = bd_fn.split("_")[0]
        existing_ids = set()
        for fn in os.listdir(ext60):
            if fn.lower().startswith(prefix) and fn.lower().endswith(".dnt"):
                existing_ids |= {r["_id"] for r in read_dnt(os.path.join(ext60, fn))[1]}
        coll = {r["_id"] for r in r_bd} & existing_ids
        assert not coll, f"ID collision in {bd_fn}: {sorted(coll)[:10]}"
        print(f"  {bd_fn:28s}: {len(c_bd):3d} cols, {len(r_bd):4d} rows, 0 collisions [OK]")

    print("\n=== 4. Unintended Baseline Overwrite Audit ===")
    unintended = []
    for dp, _, fns in os.walk(args.staging):
        for fn in fns:
            if fn == "_asset_manifest.json":
                continue
            rel = os.path.normcase(os.path.relpath(os.path.join(dp, fn), args.staging))
            if os.path.exists(os.path.join(args.gameres, rel)) and rel not in INTENTIONAL_OVERRIDES:
                unintended.append(rel)
    print(f"  Unintended baseline overwrites: {len(unintended)}")
    assert not unintended, f"Unintended overwrites: {unintended[:10]}"
    print("ALL VERIFICATION CHECKS PASSED!")


if __name__ == "__main__":
    main()
