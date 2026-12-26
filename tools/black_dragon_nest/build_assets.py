"""Stage maps, props, trigger scripts, monster AI, models, and transitive VFX/SFX for Black Dragon Nest.

Never overwrites existing Cap 60 baseline files in --gameres (except explicit updated DNT/UI/nestcleardrop).
"""
import argparse
import concurrent.futures
import json
import os
import re
import shutil
import struct
import subprocess
import sys

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, SCRIPT_DIR)
from act_parser import parse_act

NEVER_OVERWRITE_BASENAMES = {
    "greenland_dungeon_stair.dds",
    "highlandgate01.dds",
}

MAPS_TO_COPY = [
    "aa_blackdragon_nesta_1",
    "aa_blackdragon_nesta_2",
    "aa_blackdragon_nestb",
    "aa_blackdragon_nestc_boss",
    "hell_aa_blackdragon_nesta_1",
    "hell_aa_blackdragon_nesta_2",
    "hell_aa_blackdragon_nestb",
    "hell_aa_blackdragon_nestc_boss",
]


def index_tree(root):
    by_bn = {}
    rels = set()
    if not root or not os.path.isdir(root):
        return by_bn, rels
    for dp, _, fns in os.walk(root):
        for fn in fns:
            full = os.path.join(dp, fn)
            rel = os.path.relpath(full, root)
            rels.add(rel.lower())
            low = fn.lower()
            if low not in by_bn:
                by_bn[low] = rel
    return by_bn, rels


def load_or_build_pak_index(dnpacker, client_dir, cache_path):
    if cache_path and os.path.exists(cache_path):
        with open(cache_path, "r", encoding="utf-8") as f:
            return json.load(f)
    idx = {}
    if not dnpacker or not client_dir or not os.path.isdir(client_dir):
        return idx
    print("Scanning reference client Resource00..31.pak archives...", flush=True)
    for i in range(32):
        pak = os.path.join(client_dir, f"Resource{i:02d}.pak")
        if not os.path.exists(pak):
            continue
        res = subprocess.run([dnpacker, "list", pak], capture_output=True, text=True, encoding="utf-8", errors="replace")
        for line in res.stdout.splitlines():
            if "\\" not in line:
                continue
            path_part = line[line.find("\\"):].strip()
            bn = os.path.basename(path_part).lower()
            if bn and bn not in idx:
                idx[bn] = [f"Resource{i:02d}.pak", path_part]
    if cache_path:
        os.makedirs(os.path.dirname(os.path.abspath(cache_path)), exist_ok=True)
        with open(cache_path, "w", encoding="utf-8") as f:
            json.dump(idx, f)
    return idx


def install_triggers(gameres, ref_gameres, staging):
    t_dst = os.path.join(staging, "mapdata", "resource", "trigger")
    t_ref = os.path.join(ref_gameres, "mapdata", "resource", "trigger")

    verbatim = [
        os.path.join("action", "keepoperationcancel.lua"),
        os.path.join("action", "m27_bufffromactor.lua"),
        os.path.join("action", "m28_removebufffromactor.lua"),
        os.path.join("event", "escapeuser.lua"),
        os.path.join("event", "s4_continuepracticemode.lua"),
    ]
    for rel in verbatim:
        src = os.path.join(t_ref, rel)
        dst = os.path.join(t_dst, rel)
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        shutil.copy2(src, dst)

    adapted = {
        os.path.join("action", "msg17_imagestring.lua"): (
            '-- Cap 60 adapter for Msg17_ImageString using native UserMessage type 6.\n'
            'g_Description = "[Msg] 17. Display NPC story/boss banner caption (Cap 60 adapter)."\n'
            'g_ParamType = { "Integer", "Integer", "Integer" }\n\n'
            'function Action(ImageID, StringID, ShowTime)\n'
            '\tlocal Count = api_trigger_GetPartyCount(g_room)\n'
            '\tlocal TableParam = {}\n'
            '\tfor i = 1, Count do\n'
            '\t\tlocal ActorHandle = api_trigger_GetPartyActor(g_room, i)\n'
            '\t\tapi_user_UserMessage(g_room, ActorHandle, 6, StringID, TableParam)\n'
            '\tend\n'
            '\treturn true\n'
            'end\n'
        ),
        os.path.join("condition", "s18_lodingfinishcheck.lua"): (
            '-- Cap 60 adapter: api_trigger_CheckPlayState returns integer eGameRoomState (_GAME_STATE_PLAY == 7).\n'
            'g_Description = "[S] 18. Check that every member has finished loading and the room is in play."\n'
            'g_ParamType = {}\n\n'
            'function Condition()\n'
            '\tif api_trigger_CheckPlayState(g_room) == 7 then\n'
            '\t\treturn true\n'
            '\tend\n'
            '\treturn false\n'
            'end\n'
        ),
        os.path.join("action", "buffskilluserlevel.lua"): (
            'g_Description = "[M] 29. Buff party members within level range (Cap 60 no-op)."\n'
            'g_ParamType = { "Integer", "Integer", "Integer", "Integer" }\n'
            'function Action(MinLevel, MaxLevel, SkillID, SkillLevel) return true end\n'
        ),
        os.path.join("action", "c24_opennesttrainingfinishui.lua"): (
            'g_Description = "[C] 24. Open nest training finish UI (Cap 60 no-op)."\n'
            'g_ParamType = {}\n'
            'function Action() return true end\n'
        ),
        os.path.join("action", "f14_nestclearcount_huntindday.lua"): (
            'g_Description = "[F] 14. Hunting Day clear count (Cap 60 no-op)."\n'
            'g_ParamType = {}\n'
            'function Action() return true end\n'
        ),
        os.path.join("action", "warpactorescape.lua"): (
            'g_Description = "[G] Warp escaped actor to target area (Cap 60 no-op)."\n'
            'g_ParamType = { "EventArea" }\n'
            'function Action(TargetEvent) return true end\n'
        ),
        os.path.join("condition", "e5_nestcleareventcount.lua"): (
            'g_Description = "[E] 5. Nest newbie event check (Cap 60 false)."\n'
            'g_ParamType = {}\n'
            'function Condition() return false end\n'
        ),
    }
    for rel, content in adapted.items():
        dst = os.path.join(t_dst, rel)
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        with open(dst, "w", encoding="utf-8", newline="\n") as f:
            f.write(content)

    # Enhance Cap 60 nestcleardrop.lua (DropType 8/9/10, Hardcore 14526..14529, RegisteredPartyCount fallback)
    ncd_src = os.path.join(gameres, "mapdata", "resource", "trigger", "action", "nestcleardrop.lua")
    ncd_dst = os.path.join(t_dst, "action", "nestcleardrop.lua")
    txt = open(ncd_src, "rb").read().decode("latin1")
    anchor1 = "local EventValue = GetEventValue( PartyActorHandles )"
    patch1 = (
        "if RegisteredPartyCount == 0 then\n"
        "\t\tRegisteredPartyCount = PartyCount\n"
        "\t\tRegisteredPartyActorHandles = PartyActorHandles\n"
        "\tend\n\n\t" + anchor1
    )
    assert anchor1 in txt, "Missing EventValue anchor in nestcleardrop.lua"
    txt = txt.replace(anchor1, patch1, 1)
    replacements = [
        ("elseif (MapID == 14504) and (DropType == 8) then", "elseif (MapID == 14504 or MapID == 14529) and (DropType == 8 or DropType == 9 or DropType == 10) then"),
        ("elseif (MapID == 14501) and (DropType == 1) then", "elseif (MapID == 14501 or MapID == 14526) and (DropType == 1) then"),
        ("elseif (MapID == 14502) and (DropType == 2) then", "elseif (MapID == 14502 or MapID == 14527) and (DropType == 2) then"),
        ("elseif (MapID == 14503) and (DropType == 3) then", "elseif (MapID == 14503 or MapID == 14528) and (DropType == 3) then"),
        ("elseif (MapID == 14503) and (DropType == 4) then", "elseif (MapID == 14503 or MapID == 14528) and (DropType == 4) then"),
        ("elseif (MapID == 14504) and (DropType == 7) then", "elseif (MapID == 14504 or MapID == 14529) and (DropType == 7) then"),
    ]
    for old, new in replacements:
        assert old in txt, f"Missing expected clause in nestcleardrop.lua: {old}"
        txt = txt.replace(old, new, 1)
    os.makedirs(os.path.dirname(ncd_dst), exist_ok=True)
    with open(ncd_dst, "wb") as f:
        f.write(txt.encode("latin1"))


def install_ai_scripts(ai_list, ref_gameres, staging, cap60_bn):
    ref_ai_idx, _ = index_tree(os.path.join(ref_gameres, "resource", "script", "monsterai"))
    out_dir = os.path.join(staging, "resource", "script", "monsterai", "nest")
    os.makedirs(out_dir, exist_ok=True)
    copied, missing = 0, []
    for aif in sorted(ai_list):
        low = aif.lower()
        if low in cap60_bn:
            continue
        rel = ref_ai_idx.get(low)
        if not rel:
            missing.append(aif)
            continue
        src = os.path.join(ref_gameres, "resource", "script", "monsterai", rel)
        txt = open(src, "rb").read().decode("latin1")
        if low == "blackdragonnest_gate4_ruin.lua" and "g_Lua_NearValue6" in txt and "g_Lua_NearValue2" not in txt:
            txt = txt.replace("g_Lua_NearValue6", "g_Lua_NearValue2")
        txt = txt.replace("prioriy", "priority").replace("SelfHppercent", "selfhppercent")
        with open(os.path.join(out_dir, aif), "wb") as f:
            f.write(txt.encode("latin1"))
        copied += 1
    if missing:
        raise FileNotFoundError(f"Missing AI scripts in ref-gameres: {missing}")
    print(f"Installed {copied} AI scripts (0 missing)")


def extract_refs_from_file(fp):
    refs = set()
    low = fp.lower()
    if low.endswith(".act"):
        try:
            for action in parse_act(fp)["actions"]:
                for sig in action["signals"]:
                    for st in sig["strings"]:
                        if "." in st:
                            ext = st.rsplit(".", 1)[-1].lower()
                            if ext in ("eff", "ptc", "skn", "msh", "ani", "act", "dds", "tga", "ogg", "wav", "cam"):
                                refs.add(os.path.basename(st.replace("\\", "/")))
        except Exception:
            pass
    elif low.endswith((".skn", ".eff", ".ptc")):
        data = open(fp, "rb").read()
        for m in re.findall(rb"[A-Za-z0-9_\-\.]+\.(?:dds|tga|msh|skn|ani|act|ptc|eff|ogg|wav)", data, re.I):
            bn = os.path.basename(m.decode("ascii", "replace"))
            if len(bn) >= 5 and bn[0].isalnum():
                refs.add(bn)
    elif low.endswith(("propinfo.ini", "textable.ini")):
        data = open(fp, "rb").read()
        for m in re.findall(rb"[A-Za-z0-9_\\/\-\.]+\.(?:dds|tga|skn|msh|act|ani|ptc|eff|ogg|wav|cam)", data, re.I):
            bn = os.path.basename(m.decode("ascii", "replace").replace("\\", "/"))
            if len(bn) >= 5 and bn[0].isalnum():
                refs.add(bn)
    return refs


def audit_binary_formats(staging):
    vers = {"act": {}, "skn": {}, "msh": {}, "ptc": {}, "eff": {}}
    for dp, _, fns in os.walk(staging):
        for fn in fns:
            fp = os.path.join(dp, fn)
            low = fn.lower()
            if low.endswith(".act"):
                d = open(fp, "rb").read(40)
                if len(d) >= 40 and d.startswith(b"Eternity Action File"):
                    v = struct.unpack_from("<i", d, 32)[0]
                    vers["act"][v] = vers["act"].get(v, 0) + 1
            elif low.endswith(".skn"):
                d = open(fp, "rb").read(520)
                if len(d) >= 516 and d.startswith(b"Eternity Engine Skin File"):
                    v = struct.unpack_from("<i", d, 512)[0]
                    vers["skn"][v] = vers["skn"].get(v, 0) + 1
            elif low.endswith(".msh"):
                d = open(fp, "rb").read(264)
                if len(d) >= 260 and d.startswith(b"Eternity Engine Mesh File"):
                    v = struct.unpack_from("<i", d, 256)[0]
                    vers["msh"][v] = vers["msh"].get(v, 0) + 1
            elif low.endswith(".ptc"):
                d = open(fp, "rb").read(264)
                v = struct.unpack_from("<i", d, 256)[0] if d.startswith(b"Eternity Engine Particle File") else (struct.unpack_from("<i", d, 0)[0] if len(d) >= 4 else -1)
                vers["ptc"][v] = vers["ptc"].get(v, 0) + 1
            elif low.endswith(".eff"):
                d = open(fp, "rb").read(264)
                v = struct.unpack_from("<i", d, 256)[0] if d.startswith(b"Eternity Engine Effect") else (struct.unpack_from("<i", d, 0)[0] if len(d) >= 4 else -1)
                vers["eff"][v] = vers["eff"].get(v, 0) + 1
    print("Binary format audit:", vers)


def parse_args():
    p = argparse.ArgumentParser(description="Stage all Black Dragon Nest maps, triggers, AI, models, and VFX/SFX.")
    p.add_argument("--gameres", required=True, help="Baseline Cap 60 GameRes directory (read-only)")
    p.add_argument("--ref-gameres", required=True, help="Reference higher-cap server GameRes directory")
    p.add_argument("--staging", required=True, help="Output staging directory containing _asset_manifest.json")
    p.add_argument("--v739-client", default="", help="Reference client directory containing Resource00..31.pak")
    p.add_argument("--dnpacker", default="", help="Path to dnpacker executable")
    p.add_argument("--cache-dir", action="append", default=[], help="Optional local unpacked asset cache directories")
    p.add_argument("--pak-index-cache", default="", help="Optional path to cache the Resource00..31.pak file index JSON")
    p.add_argument("--workers", type=int, default=12, help="Parallel threads for dnpacker extraction")
    return p.parse_args()


def main():
    args = parse_args()
    manifest_path = os.path.join(args.staging, "_asset_manifest.json")
    with open(manifest_path, "r", encoding="utf-8") as f:
        manifest = json.load(f)

    cap60_bn, cap60_rels = index_tree(args.gameres)
    ref_bn, _ = index_tree(args.ref_gameres)
    caches = [(d, index_tree(d)[0]) for d in args.cache_dir if os.path.isdir(d)]
    pak_idx = load_or_build_pak_index(args.dnpacker, args.v739_client, args.pak_index_cache)

    def safe_copy(src, rel_dst):
        if os.path.basename(rel_dst).lower() in NEVER_OVERWRITE_BASENAMES:
            return False
        if rel_dst.lower() in cap60_rels:
            return False
        dst = os.path.join(args.staging, rel_dst)
        if os.path.exists(dst) and os.path.getsize(dst) > 0:
            return True
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        shutil.copy2(src, dst)
        return True

    install_triggers(args.gameres, args.ref_gameres, args.staging)
    install_ai_scripts(manifest["ai_files"], args.ref_gameres, args.staging, cap60_bn)

    for mname in MAPS_TO_COPY:
        src_dir = os.path.join(args.ref_gameres, "mapdata", "grid", mname)
        if not os.path.isdir(src_dir):
            continue
        for dp, _, fns in os.walk(src_dir):
            for fn in fns:
                src = os.path.join(dp, fn)
                safe_copy(src, os.path.relpath(src, args.ref_gameres))

    prop_dir = os.path.join(args.ref_gameres, "mapdata", "resource", "prop", "sainthaven", "blackdragon_nest")
    if os.path.isdir(prop_dir):
        for dp, _, fns in os.walk(prop_dir):
            for fn in fns:
                src = os.path.join(dp, fn)
                safe_copy(src, os.path.relpath(src, args.ref_gameres))

    needed = set()
    for bucket in ("actor_files", "weapon_files", "gear_files", "ui_bgm_files"):
        for fn in manifest.get(bucket, []):
            needed.add(os.path.basename(fn.replace("\\", "/")))

    scanned_files = set()
    unlocated = set()

    def extract_from_pak(item):
        bn_low, pak_name, pak_path = item
        rel = pak_path.lstrip("\\/")
        if rel.lower() in cap60_rels or os.path.basename(rel).lower() in NEVER_OVERWRITE_BASENAMES:
            return (bn_low, "skipped")
        dst = os.path.join(args.staging, rel)
        if os.path.exists(dst) and os.path.getsize(dst) > 0:
            return (bn_low, "already")
        pak_full = os.path.join(args.v739_client, pak_name)
        subprocess.run(
            [args.dnpacker, "unpack", pak_full, args.staging, "--filter", pak_path],
            capture_output=True, text=True, encoding="utf-8", errors="replace",
        )
        return (bn_low, "extracted" if (os.path.exists(dst) and os.path.getsize(dst) > 0) else "failed")

    for pass_num in range(1, 12):
        for dp, _, fns in os.walk(args.staging):
            for fn in fns:
                fp = os.path.join(dp, fn)
                if fp in scanned_files:
                    continue
                scanned_files.add(fp)
                if fn.lower().endswith((".act", ".skn", ".eff", ".ptc", "propinfo.ini", "textable.ini")):
                    needed |= extract_refs_from_file(fp)

        staged_bn, _ = index_tree(args.staging)
        missing = sorted(
            fn for fn in needed
            if fn.lower() not in cap60_bn
            and fn.lower() not in staged_bn
            and fn.lower() not in unlocated
            and fn.lower() not in NEVER_OVERWRITE_BASENAMES
        )
        if not missing:
            print(f"Pass {pass_num}: 0 missing resolvable assets.")
            break

        pak_jobs = []
        disk_hits = 0
        for fn in missing:
            low = fn.lower()
            sources = ([(args.ref_gameres, ref_bn)] + caches) if low.endswith(".act") else (caches + [(args.ref_gameres, ref_bn)])
            copied_now = False
            for root, idx in sources:
                if low in idx:
                    rel = idx[low]
                    if safe_copy(os.path.join(root, rel), rel):
                        disk_hits += 1
                    copied_now = True
                    break
            if not copied_now:
                if low in pak_idx:
                    pak_name, pak_path = pak_idx[low]
                    pak_jobs.append((low, pak_name, pak_path))
                else:
                    unlocated.add(low)

        pak_ok = 0
        if pak_jobs and args.dnpacker and args.v739_client:
            with concurrent.futures.ThreadPoolExecutor(max_workers=args.workers) as ex:
                for bn_low, st in ex.map(extract_from_pak, pak_jobs):
                    if st == "extracted":
                        pak_ok += 1
                    elif st == "failed":
                        unlocated.add(bn_low)

        print(f"Pass {pass_num}: missing={len(missing)}, disk_copy={disk_hits}, pak_extract={pak_ok}, unlocated={len(unlocated)}")
        if disk_hits == 0 and pak_ok == 0:
            break

    audit_binary_formats(args.staging)


if __name__ == "__main__":
    main()
