"""Generate Cap 60-compatible DNT tables and UIString updates for the Black Dragon Nest port.

Builds Gates 1-6 (Standard 14501..14504, Practice 14521..14524, Hardcore 14526..14529),
all 52 monsters, 31 actors, 28 monster skill groups (including 467 for Phase 4 Pather),
181 sanitized skills, 52 projectile/monster weapons, 8 class/accessory set bonuses,
63 rescaled Cap 60 Black Dragon gear items, drops, and 42 level-adjusted achievements.

Outputs into --staging without modifying the baseline Cap 60 --gameres directory.
"""
import argparse
import json
import os
import re
import sys

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
REPO_ROOT = os.path.abspath(os.path.join(SCRIPT_DIR, "..", ".."))
sys.path.insert(0, SCRIPT_DIR)

from act_parser import collect_fired_weapons
from dnt_io import project_row, read_dnt, write_dnt

# Cap 60 Boss scaling based on Desert Dragon Nest baseline (base HP 839,034, Atk 27,648..30,413)
BOSS_SPEC = {
    503611: dict(hp_w=480.0,  atk_w=36.0, def_v=7920,  drop_group=92276784),  # Gate 1: Baropa
    503621: dict(hp_w=600.0,  atk_w=36.0, def_v=7920,  drop_group=92276785),  # Gate 2/3: Umbara
    503639: dict(hp_w=720.0,  atk_w=36.0, def_v=7920,  drop_group=92276786),  # Gate 4 Z1: Meruka
    503652: dict(hp_w=720.0,  atk_w=36.0, def_v=7920,  drop_group=92276786),  # Gate 4 Z2: Meruka
    503661: dict(hp_w=768.0,  atk_w=36.0, def_v=7920,  drop_group=92276832),  # Gate 5: Titanion
    503681: dict(hp_w=1500.0, atk_w=40.0, def_v=15000, drop_group=0, name_param="{1000063980}"),
    503682: dict(hp_w=1500.0, atk_w=40.0, def_v=15000, drop_group=0, name_param="{1000063980}"),
    503696: dict(hp_w=1500.0, atk_w=40.0, def_v=15000, drop_group=92276776, name_param="{1000064887}", skill_group=467),
}

NONEXISTENT_SKILLS = {34761, 34762, 34795, 34796, 34813, 34814}
EXTRA_SKILLS = {34831, 34881, 34882, 34921}

# Dedicated SkillGroup 467 for Phase 4 Pather (503696) including 34881 and 34882
PATHER_P4_SKILLS = [
    34841, 34842, 34843, 34844, 34845, 34846, 34847, 34848, 34849, 34850,
    34851, 34852, 34853, 34854, 34855, 34856, 34857, 34858, 34859, 34860,
    34861, 34862, 34863, 34864, 34874, 34875, 34877, 34878, 34879, 34880,
    34881, 34882,
]

# UTF-8 Chinese "Level 70" -> "Level 60" encoded as ASCII escapes for ticket descriptions
LVL70_LABEL = "\u7b49\u7ea770"
LVL60_LABEL = "\u7b49\u7ea760"


def load_cap60_blows(repo_root):
    blow_def = os.path.join(repo_root, "game", "characters", "DnBlowDef.h")
    with open(blow_def, "r", encoding="utf-8", errors="ignore") as f:
        txt = f.read()
    return {int(m.group(1)) for m in re.finditer(r"BLOW_\d+\s*=\s*(\d+)", txt)}


def index_dir_ci(root):
    idx = {}
    if not root or not os.path.isdir(root):
        return idx
    for dp, _, fns in os.walk(root):
        for fn in fns:
            idx[fn.lower()] = os.path.join(dp, fn)
    return idx


def scale_numeric_str(s, mult):
    if s is None or str(s).strip() == "":
        return s
    try:
        v = float(s)
        if v == 0.0:
            return s
        return f"{v * mult:.4f}".rstrip("0").rstrip(".")
    except ValueError:
        return s


def parse_args():
    p = argparse.ArgumentParser(description="Build Cap 60 Black Dragon Nest DNT tables and UIString updates.")
    p.add_argument("--gameres", required=True, help="Baseline Cap 60 GameRes directory (read-only)")
    p.add_argument("--ref-gameres", required=True, help="Reference higher-cap server GameRes directory (with AI/maps/DNTs)")
    p.add_argument("--v739-ref", default="", help="Optional unpacked v739 client reference directory")
    p.add_argument("--staging", required=True, help="Output staging directory")
    p.add_argument("--repo-root", default=REPO_ROOT, help="IrineCore repository root")
    return p.parse_args()


def main():
    args = parse_args()
    ext60 = os.path.join(args.gameres, "resource", "ext")
    ext_ref = os.path.join(args.ref_gameres, "resource", "ext")
    ext_739 = os.path.join(args.v739_ref, "resource", "ext") if args.v739_ref else ""

    out_ext = os.path.join(args.staging, "resource", "ext")
    out_ui = os.path.join(args.staging, "resource", "uistring")
    os.makedirs(out_ext, exist_ok=True)
    os.makedirs(out_ui, exist_ok=True)

    cap60_blows = load_cap60_blows(args.repo_root)
    print(f"Loaded {len(cap60_blows)} Cap 60 StateBlow IDs (max={max(cap60_blows)})")

    asset_manifest = {
        "actor_files": set(),
        "weapon_files": set(),
        "gear_files": set(),
        "ui_bgm_files": set(),
        "ai_files": set(),
    }

    # 1. FileTable (Cap 60 baseline + appended filenames)
    ft60_cols, ft60_rows = read_dnt(os.path.join(ext60, "filetable.dnt"))
    ft60_by_id = {r["_id"]: r["_FileName"] for r in ft60_rows}
    ft60_by_name = {r["_FileName"].lower(): r["_id"] for r in ft60_rows}
    next_ft_id = max(r["_id"] for r in ft60_rows) + 1
    new_ft_rows = list(ft60_rows)
    added_ft = []

    ft_ref = {r["_id"]: r["_FileName"] for r in read_dnt(os.path.join(ext_ref, "filetable.dnt"))[1]}
    ft_739 = {}
    if ext_739 and os.path.exists(os.path.join(ext_739, "filetable.dnt")):
        ft_739 = {r["_id"]: r["_FileName"] for r in read_dnt(os.path.join(ext_739, "filetable.dnt"))[1]}

    def remap_file_id(old_id, src_map, manifest_bucket=None):
        nonlocal next_ft_id
        if not old_id or old_id <= 0:
            return 0
        fname = src_map.get(old_id, "")
        if not fname:
            return 0
        if manifest_bucket:
            asset_manifest[manifest_bucket].add(fname)
        low = fname.lower()
        if low in ft60_by_name:
            return ft60_by_name[low]
        new_id = next_ft_id
        next_ft_id += 1
        ft60_by_name[low] = new_id
        ft60_by_id[new_id] = fname
        new_ft_rows.append({"_id": new_id, "_FileName": fname})
        added_ft.append((new_id, fname))
        return new_id

    # 2. Target monster roster (503601..503699 not already in Cap 60)
    m60_ids = set()
    for fn in os.listdir(ext60):
        if fn.lower().startswith("monstertable") and fn.lower().endswith(".dnt"):
            m60_ids |= {r["_id"] for r in read_dnt(os.path.join(ext60, fn))[1]}

    m_ref = {}
    for fn in os.listdir(ext_ref):
        if fn.lower().startswith("monstertable") and fn.lower().endswith(".dnt"):
            for r in read_dnt(os.path.join(ext_ref, fn))[1]:
                m_ref[r["_id"]] = r
    m_739 = {}
    if ext_739 and os.path.exists(os.path.join(ext_739, "monstertable_nest.dnt")):
        m_739 = {r["_id"]: r for r in read_dnt(os.path.join(ext_739, "monstertable_nest.dnt"))[1]}

    target_monsters = sorted(
        mid for mid in (set(m_ref) | set(m_739))
        if 503601 <= mid <= 503699 and mid not in m60_ids
    )
    print(f"Target BD monsters: {len(target_monsters)} ({target_monsters[0]}..{target_monsters[-1]})")

    mw_ref = {}
    for fn in os.listdir(ext_ref):
        if fn.lower().startswith("monsterweighttable") and fn.lower().endswith(".dnt"):
            for r in read_dnt(os.path.join(ext_ref, fn))[1]:
                mid = r.get("_MonsterTableIndex", 0)
                if mid in target_monsters:
                    mw_ref.setdefault(mid, {})[r.get("_Difficulty", 0)] = r

    # 3. Actors
    a60_cols, a60_rows = read_dnt(os.path.join(ext60, "actortable.dnt"))
    existing_actors = {r["_id"] for r in a60_rows}
    a_ref = {}
    for fn in os.listdir(ext_ref):
        if fn.lower().startswith("actortable") and fn.lower().endswith(".dnt"):
            for r in read_dnt(os.path.join(ext_ref, fn))[1]:
                a_ref[r["_id"]] = r
    a_739 = {}
    if ext_739 and os.path.exists(os.path.join(ext_739, "actortable.dnt")):
        a_739 = {r["_id"]: r for r in read_dnt(os.path.join(ext_739, "actortable.dnt"))[1]}

    actors_needed = set()
    for mid in target_monsters:
        r = m_ref.get(mid) or m_739.get(mid)
        aid = r.get("_ActorTableID", 0)
        if aid:
            actors_needed.add(aid)

    actor_out = []
    actor_act_names = set()
    for aid in sorted(actors_needed - existing_actors):
        src_map = ft_ref if aid in a_ref else ft_739
        r = a_ref.get(aid) or a_739.get(aid)
        assert r is not None, f"Actor {aid} missing from reference tables"
        pr = project_row(r, a60_cols)
        for col in ("_SkinName", "_AniName", "_ActName", "_CamName"):
            if col in pr and isinstance(pr[col], int) and pr[col] > 0:
                fname = src_map.get(pr[col], "")
                if col == "_ActName" and fname:
                    actor_act_names.add(fname)
                pr[col] = remap_file_id(pr[col], src_map, "actor_files")
        actor_out.append(pr)
    print(f"New actors: {len(actor_out)}")

    # 4. Monsters and MonsterWeightTable
    m60_cols, _ = read_dnt(os.path.join(ext60, "monstertable_nest.dnt"))
    monster_out = []
    skill_groups = set()
    extra_weapons = set()
    mon_scaling = {}

    pather_w_rows = mw_ref.get(503681, {})
    pather_w_hp = (pather_w_rows.get(4) or pather_w_rows.get(1) or next(iter(pather_w_rows.values()), {})).get("_HPWeight", 90.0) or 90.0
    ref_pather_eff = 74691315.0 * float(pather_w_hp)
    cap60_pather_eff = 839034.0 * 1500.0

    for mid in target_monsters:
        src_map = ft_ref if mid in m_ref else ft_739
        r = m_ref.get(mid) or m_739.get(mid)
        pr = project_row(r, m60_cols)
        pr["_Level"] = 60

        w_rows = mw_ref.get(mid, {})
        std_w_row = w_rows.get(4) or w_rows.get(1) or w_rows.get(2) or next(iter(w_rows.values()), None)
        std_ai = (std_w_row.get("_CustomAI") if std_w_row and std_w_row.get("_CustomAI") else pr.get("_CustomAI", ""))
        if "memoria" in std_ai.lower():
            std_ai = pr.get("_CustomAI", "")
        pr["_CustomAI"] = std_ai
        if std_ai:
            asset_manifest["ai_files"].add(std_ai)

        if mid in BOSS_SPEC:
            spec = BOSS_SPEC[mid]
            pr["_HP"] = 839034
            pr["_StrPMin"] = 27648
            pr["_StrPMax"] = 30413
            pr["_StrMMin"] = 27648
            pr["_StrMMax"] = 30413
            pr["_DefP"] = spec["def_v"]
            pr["_DefM"] = spec["def_v"]
            if spec.get("drop_group"):
                pr["_ItemDropGroupID"] = spec["drop_group"]
            if spec.get("name_param"):
                pr["_NameID"] = 1000003651
                pr["_NameIDParam"] = spec["name_param"]
            if spec.get("skill_group"):
                pr["_SkillTable"] = spec["skill_group"]
            mon_scaling[mid] = (spec["hp_w"], spec["atk_w"])
        else:
            raw_hp = int(r.get("_HP", 100000) or 100000)
            w_hp = float((std_w_row or {}).get("_HPWeight", 1.0) or 1.0)
            if mid == 503631:
                pr["_HP"] = 500
                mon_scaling[mid] = (1.0, 10.0)
            elif mid == 503693:
                pr["_HP"] = 50000
                mon_scaling[mid] = (1.0, 14.0)
            elif mid in (503627, 503641):
                pr["_HP"] = 200000
                mon_scaling[mid] = (20.0, 18.0)
            elif raw_hp <= 150000:
                pr["_HP"] = max(15000, min(120000, raw_hp))
                mon_scaling[mid] = (max(2.0, min(15.0, w_hp * 0.25)), 15.0)
            else:
                target_eff = (raw_hp * w_hp) * (cap60_pather_eff / ref_pather_eff)
                base_hp = 120000
                calc_w = max(2.0, min(350.0, round(target_eff / base_hp, 2)))
                pr["_HP"] = base_hp
                mon_scaling[mid] = (calc_w, 18.0)
            pr["_StrPMin"] = 14000
            pr["_StrPMax"] = 16500
            pr["_StrMMin"] = 14000
            pr["_StrMMax"] = 16500
            pr["_DefP"] = 7920
            pr["_DefM"] = 7920

        for col, ctype in m60_cols:
            if ctype in (2, 3) and ("File" in col or "Sound" in col) and pr[col] > 0 and pr[col] in src_map:
                pr[col] = remap_file_id(pr[col], src_map, "actor_files")
        sg = pr.get("_SkillTable", 0)
        if sg and sg != 467:
            skill_groups.add(sg)
        for wc in ("_Weapon1Index", "_Weapon2Index"):
            wid = pr.get(wc, 0)
            if wid and wid > 0:
                extra_weapons.add(wid)
        monster_out.append(pr)

    mw60_cols, mw60_rows = read_dnt(os.path.join(ext60, "monsterweighttable.dnt"))
    next_mw_id = max(r["_id"] for r in mw60_rows) + 1
    std_ai_by_mid = {r["_id"]: r.get("_CustomAI", "") for r in monster_out}
    mw_out = []
    for mid in target_monsters:
        hp_w, atk_w = mon_scaling[mid]
        std_ai = std_ai_by_mid.get(mid, "")
        hc_ai = std_ai
        for wr in mw_ref.get(mid, {}).values():
            cand = wr.get("_CustomAI", "")
            if cand and "hardcore" in cand.lower():
                hc_ai = cand
                asset_manifest["ai_files"].add(hc_ai)
                break
        for diff in range(5):
            scale_hp = 0.4 if diff == 0 else (1.5 if diff == 3 else 1.0)
            scale_atk = 0.5 if diff == 0 else (2.0 if diff == 3 else 1.0)
            row = {"_id": next_mw_id}
            next_mw_id += 1
            for cname, ctype in mw60_cols:
                if cname == "_MonsterTableIndex":
                    row[cname] = mid
                elif cname == "_Difficulty":
                    row[cname] = diff
                elif cname == "_CustomAI":
                    row[cname] = hc_ai if diff == 3 else std_ai
                elif cname == "_HPWeight":
                    row[cname] = hp_w * scale_hp
                elif cname in ("_AttackPMinWeight", "_AttackPMaxWeight", "_AttackMMinWeight", "_AttackMMaxWeight"):
                    row[cname] = atk_w * scale_atk
                elif cname == "_MoveSpeedWeight":
                    row[cname] = 0
                elif cname == "_DurabilityWeight":
                    row[cname] = 2.0
                elif cname in ("_DeadExperienceWeight", "_CompleteExperienceWeight", "_DeadDurabilityWeight"):
                    row[cname] = 0.0
                elif ctype in (4, 5):
                    row[cname] = 1.0
                else:
                    row[cname] = "" if ctype == 1 else 0
            mw_out.append(row)

    # 5. MonsterSkillTable (27 new groups + 467 for Phase 4 Pather)
    ms60_cols, ms60_rows = read_dnt(os.path.join(ext60, "monsterskilltable.dnt"))
    existing_ms = {r["_id"] for r in ms60_rows}
    assert 467 not in existing_ms, "SkillGroup 467 collides with Cap 60 monsterskilltable"
    ms_ref = {}
    for fn in os.listdir(ext_ref):
        if fn.lower().startswith("monsterskilltable") and fn.lower().endswith(".dnt"):
            for r in read_dnt(os.path.join(ext_ref, fn))[1]:
                ms_ref[r["_id"]] = r
    ms_739 = {}
    if ext_739 and os.path.exists(os.path.join(ext_739, "monsterskilltable.dnt")):
        ms_739 = {r["_id"]: r for r in read_dnt(os.path.join(ext_739, "monsterskilltable.dnt"))[1]}

    ms_out = []
    skill_ids = set(EXTRA_SKILLS) | set(PATHER_P4_SKILLS)
    for sg in sorted(skill_groups - existing_ms):
        r = ms_ref.get(sg) or ms_739.get(sg)
        assert r is not None, f"SkillGroup {sg} missing from reference tables"
        pr = project_row(r, ms60_cols)
        for i in range(1, 41):
            k = f"_SkillIndex{i}"
            sid = pr.get(k, 0)
            if sid in NONEXISTENT_SKILLS:
                pr[k] = -1
            elif sid > 0:
                skill_ids.add(sid)
        ms_out.append(pr)

    sg467 = {"_id": 467}
    for cname, ctype in ms60_cols:
        sg467[cname] = "" if ctype == 1 else -1
    for idx, sid in enumerate(PATHER_P4_SKILLS, start=1):
        sg467[f"_SkillIndex{idx}"] = sid
        if f"_SkillLevel{idx}" in sg467:
            sg467[f"_SkillLevel{idx}"] = 1
    ms_out.append(sg467)
    print(f"New MonsterSkillTable groups: {len(ms_out)}")

    # 6. SkillTable_Monster & SkillLevelTable_Monster (Cap 60 sanitized)
    existing_skills = set()
    for fn in os.listdir(ext60):
        if fn.lower().startswith("skilltable") and fn.lower().endswith(".dnt"):
            existing_skills |= {r["_id"] for r in read_dnt(os.path.join(ext60, fn))[1]}

    st_ref, sl_ref = {}, {}
    for fn in os.listdir(ext_ref):
        low = fn.lower()
        if low.startswith("skilltable_monster") and low.endswith(".dnt"):
            for r in read_dnt(os.path.join(ext_ref, fn))[1]:
                st_ref[r["_id"]] = r
        elif low.startswith("skillleveltable_monster") and low.endswith(".dnt"):
            for r in read_dnt(os.path.join(ext_ref, fn))[1]:
                sl_ref.setdefault(r.get("_SkillIndex", 0), []).append(r)

    st_739, sl_739 = {}, {}
    if ext_739 and os.path.exists(os.path.join(ext_739, "skilltable_monster.dnt")):
        st_739 = {r["_id"]: r for r in read_dnt(os.path.join(ext_739, "skilltable_monster.dnt"))[1]}
    if ext_739 and os.path.exists(os.path.join(ext_739, "skillleveltable_monster.dnt")):
        for r in read_dnt(os.path.join(ext_739, "skillleveltable_monster.dnt"))[1]:
            sl_739.setdefault(r.get("_SkillIndex", 0), []).append(r)

    st60_cols, _ = read_dnt(os.path.join(ext60, "skilltable_monster.dnt"))
    sl60_cols, sl60_rows = read_dnt(os.path.join(ext60, "skillleveltable_monster.dnt"))
    existing_sl_ids = {r["_id"] for r in sl60_rows}
    next_sl_id = max(existing_sl_ids) + 1

    st_out, sl_out = [], []
    sanitizations = 0

    for sid in sorted(skill_ids - existing_skills):
        r = st_ref.get(sid) or st_739.get(sid)
        if not r:
            print(f"  WARN: skill {sid} not found in reference tables")
            continue
        pr = project_row(r, st60_cols)
        removed_slots = set()
        for i in range(1, 11):
            ec_col = f"_EffectClass{i}"
            ec = pr.get(ec_col, 0)
            if ec and ec not in cap60_blows:
                if ec == 326:
                    pr[ec_col] = 0
                    removed_slots.add(i)
                    sanitizations += 1
                elif ec in (302, 319):
                    pr[ec_col] = 308
                    sanitizations += 1
                else:
                    raise ValueError(f"Unhandled StateBlow {ec} on skill {sid} slot {i}")
        st_out.append(pr)

        for sr in (sl_ref.get(sid) or sl_739.get(sid) or []):
            psr = project_row(sr, sl60_cols)
            for i in range(1, 11):
                vc = f"_EffectClassValue{i}"
                dc = f"_EffectClassValue{i}Duration"
                ec = pr.get(f"_EffectClass{i}", 0)
                if i in removed_slots:
                    psr[vc] = ""
                    if dc in psr:
                        psr[dc] = 0
                    continue
                val = str(psr.get(vc, "") or "")
                if sid == 34821 and i == 1:
                    psr[vc] = "1"
                    psr[dc] = 30000
                    sanitizations += 1
                elif sid == 34749 and i == 1:
                    psr[vc] = "1"
                    sanitizations += 1
                elif ec == 42 and val:
                    parts = val.split(";")
                    if len(parts) >= 3:
                        try:
                            if float(parts[2]) >= 50000:
                                psr[vc] = "1;0.2" if sid == 34955 else f"{parts[0]};{parts[1]};8000"
                                sanitizations += 1
                        except ValueError:
                            pass
                elif ec == 161 and val:
                    try:
                        if float(val) >= 50000:
                            psr[vc] = "15000"
                            sanitizations += 1
                    except ValueError:
                        pass
            if psr["_id"] in existing_sl_ids:
                psr["_id"] = next_sl_id
                next_sl_id += 1
            existing_sl_ids.add(psr["_id"])
            sl_out.append(psr)

    # Assert clean Cap 60 StateBlow & flat damage invariants
    st_by_id = {r["_id"]: r for r in st_out}
    for r in st_out:
        for i in range(1, 11):
            ec = r.get(f"_EffectClass{i}", 0)
            assert not ec or ec in cap60_blows, f"Unsupported BLOW_{ec} left on skill {r['_id']}"
    for sr in sl_out:
        st_row = st_by_id.get(sr["_SkillIndex"], {})
        for i in range(1, 11):
            ec = st_row.get(f"_EffectClass{i}", 0)
            if not ec:
                continue
            val = str(sr.get(f"_EffectClassValue{i}", "") or "")
            for tok in re.split(r"[;,]", val):
                try:
                    assert abs(float(tok)) < 100000, f"Uncapped flat value {val!r} on skill {sr['_SkillIndex']} BLOW_{ec}"
                except ValueError:
                    pass
    print(f"New skills: {len(st_out)} | skill levels: {len(sl_out)} | sanitizations: {sanitizations}")

    # 7. Projectiles & Monster Weapons (recursive STE_Projectile resolution)
    ref_char_idx = index_dir_ci(os.path.join(args.ref_gameres, "resource", "char"))
    ref_wep_idx = index_dir_ci(os.path.join(args.ref_gameres, "resource", "weapon"))
    v739_char_idx = index_dir_ci(os.path.join(args.v739_ref, "resource", "char")) if args.v739_ref else {}
    v739_wep_idx = index_dir_ci(os.path.join(args.v739_ref, "resource", "weapon")) if args.v739_ref else {}

    known_weapons, known_items = set(), set()
    for fn in os.listdir(ext60):
        low = fn.lower()
        if low.startswith("weapontable") and low.endswith(".dnt"):
            known_weapons |= {r["_id"] for r in read_dnt(os.path.join(ext60, fn))[1]}
        elif low.startswith("itemtable") and low.endswith(".dnt"):
            known_items |= {r["_id"] for r in read_dnt(os.path.join(ext60, fn))[1]}

    w_src_map, it_src_map = {}, {}
    for fn in os.listdir(ext_ref):
        low = fn.lower()
        if low.startswith("weapontable") and low.endswith(".dnt"):
            for r in read_dnt(os.path.join(ext_ref, fn))[1]:
                w_src_map[r["_id"]] = (r, ft_ref)
        elif low.startswith("itemtable") and low.endswith(".dnt"):
            for r in read_dnt(os.path.join(ext_ref, fn))[1]:
                it_src_map[r["_id"]] = (r, ft_ref)
    if ext_739 and os.path.exists(os.path.join(ext_739, "weapontable_projectile.dnt")):
        for r in read_dnt(os.path.join(ext_739, "weapontable_projectile.dnt"))[1]:
            w_src_map.setdefault(r["_id"], (r, ft_739))
    if ext_739 and os.path.exists(os.path.join(ext_739, "itemtable_projectile.dnt")):
        for r in read_dnt(os.path.join(ext_739, "itemtable_projectile.dnt"))[1]:
            it_src_map.setdefault(r["_id"], (r, ft_739))

    queue = set(extra_weapons)
    for act_name in sorted(actor_act_names):
        p = ref_char_idx.get(act_name.lower()) or v739_char_idx.get(act_name.lower())
        if p:
            queue |= collect_fired_weapons(p)

    proj_add, proj_missing = set(), set()
    while queue:
        wid = queue.pop()
        if wid in known_weapons or wid in proj_add or wid in proj_missing:
            continue
        if wid not in w_src_map:
            proj_missing.add(wid)
            continue
        proj_add.add(wid)
        wr, smap = w_src_map[wid]
        act_fname = smap.get(wr.get("_ActName", 0), "")
        if act_fname:
            wp = ref_wep_idx.get(act_fname.lower()) or v739_wep_idx.get(act_fname.lower())
            if wp:
                queue |= collect_fired_weapons(wp)

    wp60_cols, _ = read_dnt(os.path.join(ext60, "weapontable_projectile.dnt"))
    it60_cols, _ = read_dnt(os.path.join(ext60, "itemtable_projectile.dnt"))
    wp_out, it_out = [], []
    for wid in sorted(proj_add):
        wr, smap = w_src_map[wid]
        pr = project_row(wr, wp60_cols)
        for col in ("_SkinName", "_AniName", "_ActName"):
            if isinstance(pr.get(col), int) and pr[col] > 0:
                pr[col] = remap_file_id(pr[col], smap, "weapon_files")
        wp_out.append(pr)
        if wid not in known_items and wid in it_src_map:
            ir, ismap = it_src_map[wid]
            pir = project_row(ir, it60_cols)
            for col in ("_DropSkinName", "_DropAniName", "_DropActName"):
                if isinstance(pir.get(col), int) and pir[col] > 0:
                    pir[col] = remap_file_id(pir[col], ismap, "weapon_files")
            it_out.append(pir)
    print(f"New projectiles/weapons: {len(wp_out)} (item rows: {len(it_out)}, unresolvable: {sorted(proj_missing)})")

    # 8. SetItemTable_BD (all 8 class and accessory sets scaled to Cap 60)
    si60_cols, si60_rows = read_dnt(os.path.join(ext60, "setitemtable.dnt"))
    existing_sets = {r["_id"] for r in si60_rows}
    si_ref = {r["_id"]: r for r in read_dnt(os.path.join(ext_ref, "setitemtable.dnt"))[1]}
    bd_set_ids = [864027220, 864027258, 864027259, 864027260, 864027261, 864027262, 864027263, 864027264]
    set_scale = 665.0 / 747.65625
    si_out = []
    for sid in bd_set_ids:
        assert sid not in existing_sets, f"Set {sid} already exists in Cap 60"
        pr = project_row(si_ref[sid], si60_cols)
        for i in range(1, 13):
            vc = f"_State{i}Value"
            if pr.get(vc):
                try:
                    val = float(pr[vc])
                    if val > 0:
                        pr[vc] = str(int(round(val * set_scale)))
                except ValueError:
                    pass
        si_out.append(pr)

    # 9. MonsterCompoundTable (fix 5 legacy Cap 60 typos + 21010 + add 10 missing compounds)
    mc60_cols, mc60_rows = read_dnt(os.path.join(ext60, "monstercompoundtable.dnt"))
    mc_ref = {r["_id"]: r for r in read_dnt(os.path.join(ext_ref, "monstercompoundtable.dnt"))[1]}
    mc60_by_id = {r["_id"]: r for r in mc60_rows}
    for gid, fixed_mid in {21017: 503641, 21019: 503643, 21020: 503644, 21021: 503645, 21028: 503639, 21010: 503622}.items():
        if gid in mc60_by_id:
            r = mc60_by_id[gid]
            for d in range(1, 6):
                r[f"_MonsterTableID{d}_1"] = fixed_mid
                if r.get(f"_Value{d}_1", 0) == 0:
                    r[f"_Value{d}_1"] = 100
    for gid in (21029, 21035, 21036, 21037, 21044, 21045, 21046, 21047, 21048, 21049):
        assert gid not in mc60_by_id, f"MonsterCompoundTable collision on {gid}"
        mc60_rows.append(project_row(mc_ref[gid], mc60_cols))

    # 10. MapTable (link Standard 14501..14504 + add Practice 14521..14524 and Hardcore 14526..14529)
    mt60_cols, mt60_rows = read_dnt(os.path.join(ext60, "maptable.dnt"))
    mt60_by_id = {r["_id"]: r for r in mt60_rows}

    def set_map_gates(row, g1_map, g2_map):
        row["_Gate1_MapIndex"] = g1_map
        row["_Gate1_MapIndex_txt"] = str(g1_map)
        row["_Gate1_StartGate"] = 1
        row["_Gate1_StartGate_txt"] = "1"
        row["_Gate2_MapIndex"] = g2_map
        row["_Gate2_MapIndex_txt"] = str(g2_map)
        row["_Gate2_StartGate"] = 1 if g2_map else 0
        row["_Gate2_StartGate_txt"] = "1" if g2_map else "0"

    set_map_gates(mt60_by_id[14501], 33, 14502)
    set_map_gates(mt60_by_id[14502], 14501, 14503)
    set_map_gates(mt60_by_id[14503], 14502, 14504)
    set_map_gates(mt60_by_id[14504], 14503, 0)
    for mid in (14501, 14502, 14503, 14504):
        mt60_by_id[mid]["_EnterConditionTableID"] = 14451
        for col in ("_LoadingImage", "_BattleBGM", "_BossBGM", "_NestBGM"):
            fid = mt60_by_id[mid].get(col, 0)
            if fid and fid in ft60_by_id:
                asset_manifest["ui_bgm_files"].add(ft60_by_id[fid])

    extra_maps = [
        (14521, 14501, "AA_BlackDragon_NestA_1",        14521, 8, 0, 33,    14522),
        (14522, 14502, "AA_BlackDragon_NestA_2",        14521, 8, 0, 14521, 14523),
        (14523, 14503, "AA_BlackDragon_NestB",          14521, 8, 0, 14522, 14524),
        (14524, 14504, "AA_BlackDragon_NestC_Boss",     14521, 8, 0, 14523, 0),
        (14526, 14501, "Hell_AA_BlackDragon_NestA_1",   14526, 1, 1, 33,    14527),
        (14527, 14502, "Hell_AA_BlackDragon_NestA_2",   14526, 1, 1, 14526, 14528),
        (14528, 14503, "Hell_AA_BlackDragon_NestB",     14526, 1, 1, 14527, 14529),
        (14529, 14504, "Hell_AA_BlackDragon_NestC_Boss", 14526, 1, 1, 14528, 0),
    ]
    for new_id, tpl_id, tool_name, enter_id, sub_type, max_clear, g1, g2 in extra_maps:
        if new_id in mt60_by_id:
            continue
        nr = dict(mt60_by_id[tpl_id])
        nr["_id"] = new_id
        nr["_ToolName1"] = tool_name
        nr["_EnterConditionTableID"] = enter_id
        nr["_MapSubType"] = sub_type
        nr["_MaxClearCount"] = max_clear
        set_map_gates(nr, g1, g2)
        mt60_rows.append(nr)
        mt60_by_id[new_id] = nr

    # 11. StageEnterTable (14451 Lv60 + 1-8 players, plus 14521 Practice & 14526 Hardcore)
    se60_cols, se60_rows = read_dnt(os.path.join(ext60, "stageentertable.dnt"))
    se60_by_id = {r["_id"]: r for r in se60_rows}
    for eid in (14451, 14461, 14462, 14463):
        if eid in se60_by_id:
            r = se60_by_id[eid]
            r["_LvlMin"] = 60
            r["_AbyssLvlMin"] = 60
            for col in ("_RecommendEasyLevel", "_RecommendNormalLevel", "_RecommendHardLevel", "_RecommendVeryHardLevel", "_RecommendNightmareLevel"):
                if col in r:
                    r[col] = 60
            if eid == 14451:
                r["_PartyOneNumMin"] = 1
                r["_PartyOneNumMax"] = 8
                r["_NeedItemID"] = 268449284
                r["_NeedItemCount"] = 1
    for new_eid, ticket_id, sort_val in ((14521, 0, 14049), (14526, 268449285, 14051)):
        if new_eid not in se60_by_id:
            nr = dict(se60_by_id[14451])
            nr["_id"] = new_eid
            nr["_NeedItemID"] = ticket_id
            nr["_NeedItemCount"] = 1 if ticket_id else 0
            nr["_ListSort"] = sort_val
            se60_rows.append(nr)
            se60_by_id[new_eid] = nr

    # 12. StageSetTable (wire Garden of Time & Space portals to Black Dragon Nest)
    ss60_cols, ss60_rows = read_dnt(os.path.join(ext60, "stagesettable.dnt"))
    ss60_by_id = {r["_id"]: r for r in ss60_rows}
    if 35112 in ss60_by_id:
        ss60_by_id[35112]["_MapIndex4"] = 14501
        ss60_by_id[35112]["_Map4_StartGate"] = 1
        ss60_by_id[35112]["_MapIndex5"] = 14526
        ss60_by_id[35112]["_Map5_StartGate"] = 1
    if 35116 in ss60_by_id:
        ss60_by_id[35116]["_MapIndex1"] = 14521
        ss60_by_id[35116]["_MapIndex2"] = 14501
        ss60_by_id[35116]["_MapIndex3"] = 14526
        asset_manifest["ui_bgm_files"].add(ss60_by_id[35116].get("_GateEnterImage", "PotalAA_BlackDragonNest.dds"))
    if 35005 in ss60_by_id:
        ss60_by_id[35005]["_MapIndex3"] = 14200
        ss60_by_id[35005]["_MapIndex4"] = 14501

    # 13. StageClearTable (add 14300 and 14310)
    sc60_cols, sc60_rows = read_dnt(os.path.join(ext60, "stagecleartable.dnt"))
    sc60_by_id = {r["_id"]: r for r in sc60_rows}
    sc_ref = {r["_id"]: r for r in read_dnt(os.path.join(ext_ref, "stagecleartable.dnt"))[1]}
    tpl_sc = sc_ref.get(14300) or sc60_by_id.get(14065)
    for sc_id in (14300, 14310):
        if sc_id not in sc60_by_id:
            pr = project_row(tpl_sc, sc60_cols)
            pr["_id"] = sc_id
            pr["_GoldItemTableID"] = 226494595
            pr["_PlatinumItemTableID"] = 226494596
            sc60_rows.append(pr)
            sc60_by_id[sc_id] = pr

    # 14. ItemTable_Equipment (rescale all 63 BD gear items from Lv70 -> Lv60)
    ie60_cols, ie60_rows = read_dnt(os.path.join(ext60, "itemtable_equipment.dnt"))
    ie60_by_id = {r["_id"]: r for r in ie60_rows}
    pe60_by_id = {r["_id"]: r for r in read_dnt(os.path.join(ext60, "partstable_equipment.dnt"))[1]}
    we60_by_id = {r["_id"]: r for r in read_dnt(os.path.join(ext60, "weapontable_equipment.dnt"))[1]}

    recipe_src = {}
    for r in read_dnt(os.path.join(ext60, "itemcompoundtable_set.dnt"))[1]:
        if r.get("_Slot2Id") in (268449286, 268449287):
            recipe_src[r["_SuccessItemID1"]] = r["_Slot1Id"]

    bd_gear_ids = sorted({iid for iid, r in ie60_by_id.items() if "1000065109" in str(r.get("_NameIDParam", ""))} | set(recipe_src))
    for iid in bd_gear_ids:
        r = ie60_by_id[iid]
        r["_LevelLimit"] = 60
        src_id = recipe_src.get(iid)
        is_weapon = iid in we60_by_id
        if src_id and src_id in ie60_by_id:
            src_r = ie60_by_id[src_id]
            mult = 1.45 if is_weapon else 1.25
            src_states = {}
            for j in range(1, 11):
                st = src_r.get(f"_State{j}", -1)
                if st >= 0:
                    src_states[st] = (src_r.get(f"_State{j}_Min", "0"), src_r.get(f"_State{j}_Max", "0"))
            for j in range(1, 11):
                st = r.get(f"_State{j}", -1)
                if st >= 0:
                    if st in src_states:
                        r[f"_State{j}_Min"] = scale_numeric_str(src_states[st][0], mult)
                        r[f"_State{j}_Max"] = scale_numeric_str(src_states[st][1], mult)
                    else:
                        fallback_m = (1.45 / 1.73) if is_weapon else (1.25 / 1.73)
                        r[f"_State{j}_Min"] = scale_numeric_str(r.get(f"_State{j}_Min", "0"), fallback_m)
                        r[f"_State{j}_Max"] = scale_numeric_str(r.get(f"_State{j}_Max", "0"), fallback_m)
        for tbl_row in (pe60_by_id.get(iid), we60_by_id.get(iid)):
            if not tbl_row:
                continue
            for k, v in tbl_row.items():
                if ("Skin" in k or "Act" in k or "Ani" in k) and isinstance(v, int) and v > 0:
                    fn = ft60_by_id.get(v, "")
                    if fn:
                        asset_manifest["gear_files"].add(fn)

    # 15. ItemDropTable & ItemDropGroupTable
    id60_cols, id60_rows = read_dnt(os.path.join(ext60, "itemdroptable.dnt"))
    id60_by_id = {r["_id"]: r for r in id60_rows}

    def make_drop_row(did, items):
        r = {"_id": did}
        for cname, ctype in id60_cols:
            r[cname] = "" if ctype == 1 else 0
        for idx, (item_id, prob, info, is_grp) in enumerate(items, start=1):
            r[f"_IsGroup{idx}"] = is_grp
            r[f"_Item{idx}Index"] = item_id
            r[f"_Item{idx}Prob"] = prob
            r[f"_Item{idx}Info"] = info
        return r

    hc_ticket_drop = 226494598
    if hc_ticket_drop not in id60_by_id:
        r = make_drop_row(hc_ticket_drop, [(268449285, 500000000, 1, 0)])
        id60_rows.append(r)
        id60_by_id[hc_ticket_drop] = r
    for did in range(5242953, 5242963):
        if did not in id60_by_id:
            r = make_drop_row(did, [(268449286, 600000000, 1, 0), (268449287, 400000000, 1, 0)])
            id60_rows.append(r)
            id60_by_id[did] = r

    dg60_cols, dg60_rows = read_dnt(os.path.join(ext60, "itemdropgrouptable.dnt"))
    bd_dgs = set(range(92276776, 92276795)) | {92276832}
    dg60_rows = [r for r in dg60_rows if r.get("_DropGroupID") not in bd_dgs]
    next_dg_id = max(r["_id"] for r in dg60_rows) + 1

    def add_dg(dg_id, diff, drop_id, exp):
        nonlocal next_dg_id
        dg60_rows.append({"_id": next_dg_id, "_DropGroupID": dg_id, "_Difficulty": diff, "_DropID": drop_id, "_Expectation": float(exp)})
        next_dg_id += 1

    for dg_id in (92276784, 92276785, 92276786, 92276832):
        for diff in (1, 2, 4):
            add_dg(dg_id, diff, 226494595, 1.0)
        add_dg(dg_id, 3, 226494595, 2.0)
    for dg_id in range(92276776, 92276784):
        for diff in (1, 2, 4):
            add_dg(dg_id, diff, 226494595, 4.0)
            add_dg(dg_id, diff, 226494596, 3.0)
            add_dg(dg_id, diff, hc_ticket_drop, 1.0)
        add_dg(dg_id, 3, 226494595, 6.0)
        add_dg(dg_id, 3, 226494596, 5.0)
    for dg_id in range(92276787, 92276795):
        for diff in (1, 2, 4):
            add_dg(dg_id, diff, 226494597, 1.0)
        add_dg(dg_id, 3, 226494597, 2.0)

    # 16. MissionTable (BD achievements Lv70 -> Lv60)
    mi60_cols, mi60_rows = read_dnt(os.path.join(ext60, "missiontable.dnt"))
    ach_ids = set(range(3500, 3545)) | set(range(3677, 3682)) | {3706}
    for r in mi60_rows:
        if r["_id"] in ach_ids:
            for k, v in list(r.items()):
                if ("level" in k.lower() or "param" in k.lower()) and v == 70:
                    r[k] = 60

    # 17. UIString XML updates (ticket descriptions Lv70 -> Lv60 + 5 practice MIDs)
    ui_ref_path = os.path.join(args.ref_gameres, "resource", "uistring", "uistring.xml")
    extra_mids = []
    if os.path.exists(ui_ref_path):
        ui_ref_txt = open(ui_ref_path, encoding="utf-8", errors="ignore").read()
        for m_id in (1013943, 1013945, 1013946, 1013947, 1013948):
            hit = re.search(rf'(<message mid="{m_id}"[^>]*>.*?</message>)', ui_ref_txt, re.S)
            if hit:
                extra_mids.append(hit.group(1))

    for ui_name in ("uistring.xml", "uistring_server.xml"):
        src_p = os.path.join(args.gameres, "resource", "uistring", ui_name)
        if not os.path.exists(src_p):
            continue
        txt = open(src_p, encoding="utf-8", errors="ignore").read()
        for tmid in (1000065119, 1000065120):
            pat = re.compile(rf'(<message mid="{tmid}"[^>]*>)(.*?)(</message>)', re.S)
            txt = pat.sub(lambda m: m.group(1) + m.group(2).replace(LVL70_LABEL, LVL60_LABEL) + m.group(3), txt, count=1)
        to_add = [line for line in extra_mids if re.search(r'mid="(\d+)"', line).group(1) not in txt]
        if to_add:
            txt = txt.replace("</messages>", "\n" + "\n".join(to_add) + "\n</messages>", 1)
        with open(os.path.join(out_ui, ui_name), "w", encoding="utf-8") as f:
            f.write(txt)

    # 18. Write all 19 DNT files with round-trip verification
    outputs = [
        ("filetable.dnt", ft60_cols, new_ft_rows),
        ("actortable_bd.dnt", a60_cols, actor_out),
        ("monstertable_bd.dnt", m60_cols, monster_out),
        ("monsterweighttable_bd.dnt", mw60_cols, mw_out),
        ("monsterskilltable_bd.dnt", ms60_cols, ms_out),
        ("skilltable_bd.dnt", st60_cols, st_out),
        ("skillleveltable_bd.dnt", sl60_cols, sl_out),
        ("weapontable_bd.dnt", wp60_cols, wp_out),
        ("itemtable_bd.dnt", it60_cols, it_out),
        ("setitemtable_bd.dnt", si60_cols, si_out),
        ("monstercompoundtable.dnt", mc60_cols, mc60_rows),
        ("maptable.dnt", mt60_cols, mt60_rows),
        ("stageentertable.dnt", se60_cols, se60_rows),
        ("stagesettable.dnt", ss60_cols, ss60_rows),
        ("stagecleartable.dnt", sc60_cols, sc60_rows),
        ("itemtable_equipment.dnt", ie60_cols, ie60_rows),
        ("itemdroptable.dnt", id60_cols, id60_rows),
        ("itemdropgrouptable.dnt", dg60_cols, dg60_rows),
        ("missiontable.dnt", mi60_cols, mi60_rows),
    ]
    for fn, cols, rows in outputs:
        sz = write_dnt(os.path.join(out_ext, fn), cols, rows)
        print(f"  {fn:30s}: {len(cols):3d} cols, {len(rows):6d} rows, {sz:10d} bytes [OK]")

    manifest_path = os.path.join(args.staging, "_asset_manifest.json")
    with open(manifest_path, "w", encoding="utf-8") as f:
        json.dump({k: sorted(v) for k, v in asset_manifest.items()}, f, indent=2)
    print(f"Wrote asset manifest ({len(added_ft)} new FileTable entries): {manifest_path}")


if __name__ == "__main__":
    main()
