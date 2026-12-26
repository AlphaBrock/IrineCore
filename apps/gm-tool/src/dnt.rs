//! Full Dragon Nest Cap 60 GameRes DNT + UIString loader.
//! Parses Items (joined with `partstable*.dnt`, `weapontable*.dnt`, `glyphskilltable.dnt`, and `jobtable.dnt`),
//! Monsters, Maps, Skills, NPCs, Jobs, Titles (`appellationtable.dnt`), and Quests (`questtable.dnt`).

use crate::game_files::{DataFile, GameData};
use crate::icons::IconId;
use crate::models::{
    BagTab, GameItem, GameJob, GameMap, GameMonster, GameNpc, GameQuest, GameSkill, GameTitle,
    ItemBinding, ItemSubSlot, class_name, classify_item,
};
use crate::quests::Book;
use crate::world::World;
use anyhow::{Context, Result, bail};
use std::collections::{BTreeSet, HashMap, HashSet};

#[derive(Debug, Clone, Default)]
pub struct LoadedCatalog {
    pub items: Vec<GameItem>,
    pub item_tables: Vec<String>,
    pub release_years: Vec<String>,
    pub monsters: Vec<GameMonster>,
    pub maps: Vec<GameMap>,
    pub skills: Vec<GameSkill>,
    pub npcs: Vec<GameNpc>,
    pub jobs: Vec<GameJob>,
    pub titles: Vec<GameTitle>,
    pub quests: Vec<GameQuest>,
    /// Zones, gates and the way to every dungeon.
    pub world: World,
    /// Quests in detail, and the main story.
    pub book: Book,
    /// `potentialtable*.dnt`: potential ID -> weight of every option, in table order.
    pub potentials: HashMap<i32, Vec<i32>>,
    /// `_Experience` of `playerleveltable.dnt`, keyed by row ID.
    level_exp: HashMap<i32, i32>,
    pub dnt_count: usize,
    pub uistring_count: usize,
    pub load_ms: u128,
}

fn load_uistring(file: &DataFile) -> Result<HashMap<i32, String>> {
    let bytes = file.read()?;
    let text = match String::from_utf8(bytes) {
        Ok(s) => s,
        Err(e) => {
            let raw = e.into_bytes();
            let (cow, _, _) = encoding_rs::UTF_8.decode(&raw);
            cow.into_owned()
        }
    };

    let mut map = HashMap::with_capacity(120_000);
    let mut pos = 0usize;
    let bytes_ref = text.as_bytes();
    while let Some(rel) = text[pos..].find("<message") {
        let start = pos + rel;
        let Some(tag_end_rel) = text[start..].find('>') else {
            break;
        };
        let tag_end = start + tag_end_rel;
        let header = &text[start..tag_end];
        if let Some(mid_idx) = header.find("mid=\"") {
            let num_start = mid_idx + 5;
            if let Some(num_end_rel) = header[num_start..].find('"') {
                if let Ok(mid) = header[num_start..num_start + num_end_rel].parse::<i32>() {
                    if let Some(close_rel) = text[tag_end + 1..].find("</message>") {
                        let mut body = &text[tag_end + 1..tag_end + 1 + close_rel];
                        if body.starts_with("<![CDATA[") && body.ends_with("]]>") {
                            body = &body[9..body.len() - 3];
                        }
                        map.insert(mid, body.to_string());
                        pos = tag_end + 1 + close_rel + 10;
                        continue;
                    }
                }
            }
        }
        pos = (tag_end + 1).min(bytes_ref.len());
    }
    Ok(map)
}

fn resolve_ui_text(uistr: &HashMap<i32, String>, mid: i32, param: &str) -> String {
    let Some(tpl) = uistr.get(&mid) else {
        return if mid > 0 {
            format!("[MID:{}]", mid)
        } else {
            String::new()
        };
    };
    let mut out = tpl.clone();
    if !param.is_empty() {
        for (i, part) in param.split(',').enumerate() {
            let p = part.trim();
            let resolved = if p.starts_with('{') && p.ends_with('}') && p.len() > 2 {
                if let Ok(sub_mid) = p[1..p.len() - 1].parse::<i32>() {
                    uistr.get(&sub_mid).map(|s| s.as_str()).unwrap_or(p)
                } else {
                    p
                }
            } else {
                p
            };
            let placeholder = format!("{{{}}}", i);
            if out.contains(&placeholder) {
                out = out.replace(&placeholder, resolved);
            }
        }
    }
    strip_dn_color_codes(&out)
}

fn strip_dn_color_codes(input: &str) -> String {
    let mut raw = String::with_capacity(input.len());
    let mut chars = input.chars().peekable();
    while let Some(c) = chars.next() {
        if c == '#' {
            if let Some(&next) = chars.peek() {
                if next.is_ascii_alphabetic() {
                    chars.next();
                    continue;
                }
            }
        } else if c == '\\' {
            if let Some(&'n') = chars.peek() {
                chars.next();
                raw.push('\n');
                continue;
            }
        } else if c == '\r' {
            continue;
        }
        raw.push(c);
    }

    let mut lines: Vec<&str> = Vec::new();
    let mut prev_empty = false;
    for line in raw.split('\n') {
        let trimmed = line.trim();
        if trimmed.is_empty() {
            if !lines.is_empty() && !prev_empty {
                lines.push("");
                prev_empty = true;
            }
        } else {
            lines.push(trimmed);
            prev_empty = false;
        }
    }
    while lines.last().is_some_and(|l| l.is_empty()) {
        lines.pop();
    }
    lines.join("\n")
}

/// Normalizes DN DNT date strings into `YYYY-MM-DD`:
/// - `YYYY-MM-DD` (fixes official DN typo `22013-01-01` -> `2013-01-01`)
/// - `MM/DD/YY` or `MM/DD/YYYY` (used in `cashlimittable.dnt`)
fn normalize_dn_date(raw: &str) -> Option<String> {
    let s = raw.trim();
    if s.is_empty() || s == "0" {
        return None;
    }
    if s.contains('-') {
        let mut parts = s.split('-');
        let y_str = parts.next()?.trim();
        let m: u32 = parts.next()?.trim().parse().ok()?;
        let d: u32 = parts.next()?.trim().parse().ok()?;
        let mut y: u32 = y_str.parse().ok()?;
        if (22000..=22099).contains(&y) {
            y -= 20000;
        }
        if (2009..=2035).contains(&y) && (1..=12).contains(&m) && (1..=31).contains(&d) {
            return Some(format!("{:04}-{:02}-{:02}", y, m, d));
        }
    } else if s.contains('/') {
        let mut parts = s.split('/');
        let m: u32 = parts.next()?.trim().parse().ok()?;
        let d: u32 = parts.next()?.trim().parse().ok()?;
        let mut y: u32 = parts.next()?.trim().parse().ok()?;
        if y < 100 {
            y += 2000;
        }
        if (2009..=2035).contains(&y) && (1..=12).contains(&m) && (1..=31).contains(&d) {
            return Some(format!("{:04}-{:02}-{:02}", y, m, d));
        }
    }
    None
}

fn state_label(st: i32) -> (&'static str, bool) {
    match st {
        0 => ("力量", false),
        1 => ("敏捷", false),
        2 => ("智力", false),
        3 => ("体质", false),
        4 => ("最小物攻", false),
        5 => ("最大物攻", false),
        6 => ("最小魔攻", false),
        7 => ("最大魔攻", false),
        8 => ("物理防御", false),
        9 => ("魔法防御", false),
        10 => ("硬直", false),
        11 => ("硬直抵抗", false),
        12 => ("致命一击", false),
        13 => ("致命抵抗", false),
        14 => ("眩晕", false),
        15 => ("眩晕抵抗", false),
        16 => ("火攻", true),
        17 => ("水攻", true),
        18 => ("光攻", true),
        19 => ("暗攻", true),
        20 => ("火防", true),
        21 => ("水防", true),
        22 => ("光防", true),
        23 => ("暗防", true),
        24 => ("移动速度", false),
        25 => ("最大HP", false),
        26 => ("最大MP", false),
        27 => ("MP恢复", false),
        28 => ("超级盔甲", false),
        29 => ("最终伤害", false),
        30 => ("城镇移速", false),
        31 => ("经验加成", true),
        32 => ("物理攻击", false),
        33 => ("魔法攻击", false),
        37 => ("全属性", false),
        50 => ("力量", true),
        51 => ("敏捷", true),
        52 => ("智力", true),
        53 => ("体质", true),
        54 => ("最小物攻", true),
        55 => ("最大物攻", true),
        56 => ("最小魔攻", true),
        57 => ("最大魔攻", true),
        58 => ("物理防御", true),
        59 => ("魔法防御", true),
        60 => ("硬直", true),
        61 => ("硬直抵抗", true),
        62 => ("致命一击", true),
        63 => ("致命抵抗", true),
        64 => ("眩晕", true),
        65 => ("眩晕抵抗", true),
        74 => ("移动速度", true),
        75 => ("最大HP", true),
        76 => ("最大MP", true),
        77 => ("MP恢复", true),
        78 => ("超级盔甲", true),
        79 => ("最终伤害", true),
        81 => ("城镇移速", true),
        87 => ("全属性", true),
        88 => ("全属攻", true),
        100 => ("精神", false),
        101 => ("物理攻击", true),
        102 => ("魔法攻击", true),
        103 => ("致命伤害", false),
        110 => ("物/魔攻", false),
        113 => ("物/魔攻", true),
        _ => ("属性", false),
    }
}

fn format_stat_range(raw_min: &str, raw_max: &str, is_ratio: bool) -> String {
    let fmin = format_stat_val(raw_min, is_ratio);
    let max_t = raw_max.trim();
    if !max_t.is_empty() && max_t != "0" && max_t != "0.0" {
        let fmax = format_stat_val(max_t, is_ratio);
        if fmax != fmin {
            return format!("+{} ~ {}", fmin, fmax);
        }
    }
    format!("+{}", fmin)
}

/// Builds clean structured stat pairs, combining adjacent Min/Max attack slots (`4+5`, `6+7`, `54+55`, `56+57`).
fn collect_structured_stats(
    st_types: &[i32; 10],
    st_mins: &[String; 10],
    st_maxs: Option<&[String; 10]>,
) -> Vec<(String, String)> {
    let mut raw_entries: Vec<(i32, String)> = Vec::new();
    for slot in 0..10 {
        let st = st_types[slot];
        let vmin = st_mins[slot].trim();
        if st >= 0 && !vmin.is_empty() && vmin != "0" && vmin != "0.0" {
            let (_, is_ratio) = state_label(st);
            let vmax = st_maxs.map(|m| m[slot].as_str()).unwrap_or("");
            raw_entries.push((st, format_stat_range(vmin, vmax, is_ratio)));
        }
    }

    let mut used = vec![false; raw_entries.len()];
    let mut out: Vec<(String, String)> = Vec::new();
    let pairs = [
        (4, 5, "物理攻击"),
        (6, 7, "魔法攻击"),
        (54, 55, "物理攻击"),
        (56, 57, "魔法攻击"),
    ];

    for i in 0..raw_entries.len() {
        if used[i] {
            continue;
        }
        let (st, ref val) = raw_entries[i];
        let mut merged = false;
        for &(lo, hi, merged_lbl) in &pairs {
            if st == lo {
                if let Some(j) =
                    (i + 1..raw_entries.len()).find(|&j| !used[j] && raw_entries[j].0 == hi)
                {
                    used[i] = true;
                    used[j] = true;
                    let lo_v = val.trim_start_matches('+');
                    let hi_v = raw_entries[j].1.trim_start_matches('+');
                    let combined = if lo_v == hi_v {
                        format!("+{}", lo_v)
                    } else {
                        format!("+{} ~ {}", lo_v, hi_v)
                    };
                    out.push((merged_lbl.to_string(), combined));
                    merged = true;
                    break;
                }
            }
        }
        if !merged {
            used[i] = true;
            let (lbl, _) = state_label(st);
            out.push((lbl.to_string(), val.clone()));
        }
    }
    out
}

fn format_stat_val(raw: &str, is_ratio: bool) -> String {
    if let Ok(v) = raw.trim().parse::<f64>() {
        if is_ratio {
            let pct = (v * 100.0 * 100.0).round() / 100.0;
            if (pct - pct.round()).abs() < 1e-6 {
                format!("{}%", pct.round() as i64)
            } else {
                format!("{}%", pct)
            }
        } else if (v - v.round()).abs() < 1e-4 {
            format!("{}", v.round() as i64)
        } else {
            format!("{:.2}", v)
        }
    } else {
        raw.trim().to_string()
    }
}

struct SliceReader<'a> {
    data: &'a [u8],
    pos: usize,
}

impl<'a> SliceReader<'a> {
    fn new(data: &'a [u8]) -> Self {
        Self { data, pos: 0 }
    }

    #[inline]
    fn take(&mut self, n: usize) -> Result<&'a [u8]> {
        let end = self.pos.checked_add(n).context("DNT offset overflow")?;
        if end > self.data.len() {
            bail!("Unexpected EOF in DNT");
        }
        let s = &self.data[self.pos..end];
        self.pos = end;
        Ok(s)
    }

    #[inline]
    fn skip(&mut self, n: usize) -> Result<()> {
        let end = self.pos.checked_add(n).context("DNT skip overflow")?;
        if end > self.data.len() {
            bail!("Unexpected EOF skipping in DNT");
        }
        self.pos = end;
        Ok(())
    }

    #[inline]
    fn read_u8(&mut self) -> Result<u8> {
        Ok(self.take(1)?[0])
    }

    #[inline]
    fn read_i16(&mut self) -> Result<i16> {
        let b = self.take(2)?;
        Ok(i16::from_le_bytes([b[0], b[1]]))
    }

    #[inline]
    fn read_i32(&mut self) -> Result<i32> {
        let b = self.take(4)?;
        Ok(i32::from_le_bytes([b[0], b[1], b[2], b[3]]))
    }

    #[inline]
    fn read_or_skip_str(&mut self, need: bool) -> Result<Option<String>> {
        let slen = self.read_i16()? as usize;
        if slen == 0 {
            return Ok(None);
        }
        if need {
            let bytes = self.take(slen)?;
            // Untranslated names are still in the Korean code page.
            let text = match std::str::from_utf8(bytes) {
                Ok(text) => text.into(),
                Err(_) => encoding_rs::EUC_KR.decode_without_bom_handling(bytes).0,
            };
            Ok(Some(text.trim_end_matches('\0').to_string()))
        } else {
            self.skip(slen)?;
            Ok(None)
        }
    }
}

struct DntHeader {
    field_names: Vec<String>,
    field_types: Vec<u8>,
    data_count: usize,
}

fn parse_dnt_header(r: &mut SliceReader<'_>) -> Result<DntHeader> {
    let _ver = r.read_i16()?;
    let res_len = r.read_i16()?;
    if res_len > 0 {
        r.skip(res_len as usize)?;
    }

    let field_count = r.read_i16()? as usize;
    let data_count = r.read_i32()? as usize;

    let mut field_names = Vec::with_capacity(field_count);
    let mut field_types = Vec::with_capacity(field_count);

    for _ in 0..field_count {
        let nlen = r.read_i16()? as usize;
        let bytes = r.take(nlen)?;
        let ftype = r.read_u8()?;
        field_names.push(String::from_utf8_lossy(bytes).into_owned());
        field_types.push(ftype);
    }

    Ok(DntHeader {
        field_names,
        field_types,
        data_count,
    })
}

impl DntHeader {
    fn col(&self, name: &str) -> Option<usize> {
        self.field_names.iter().position(|n| n == name)
    }
}

/// One row of [`read_rows`]; numbers and texts sit at the place of their column in the request.
pub struct Row {
    pub id: i32,
    pub nums: Vec<i32>,
    pub texts: Vec<String>,
}

/// Reads the named columns of a table. A missing column stays 0 or empty.
pub fn read_rows(file: &DataFile, cols: &[&str]) -> Result<Vec<Row>> {
    let raw = file.read()?;
    let mut r = SliceReader::new(&raw);
    let hdr = parse_dnt_header(&mut r)?;
    let wanted: Vec<Option<usize>> = hdr
        .field_names
        .iter()
        .map(|field| cols.iter().position(|col| col == field))
        .collect();
    let mut rows = Vec::with_capacity(hdr.data_count);
    for _ in 0..hdr.data_count {
        let mut row = Row {
            id: r.read_i32()?,
            nums: vec![0; cols.len()],
            texts: vec![String::new(); cols.len()],
        };
        for (&kind, &want) in hdr.field_types.iter().zip(&wanted) {
            match (kind, want) {
                (1, _) => {
                    if let (Some(text), Some(at)) = (r.read_or_skip_str(want.is_some())?, want) {
                        row.texts[at] = text;
                    }
                }
                (6, _) => r.skip(8)?,
                (_, Some(at)) => row.nums[at] = r.read_i32()?,
                _ => r.skip(4)?,
            }
        }
        rows.push(row);
    }
    Ok(rows)
}

/// Read a single `i32` lookup column keyed by row ID (or a specified ID column).
fn load_int_lookup(
    file: &DataFile,
    key_col: Option<&str>,
    val_col: &str,
    out: &mut HashMap<i32, i32>,
) -> Result<()> {
    let raw = file.read()?;
    let mut r = SliceReader::new(&raw);
    let hdr = parse_dnt_header(&mut r)?;
    let key_idx = key_col.and_then(|k| hdr.col(k));
    let Some(val_idx) = hdr.col(val_col) else {
        return Ok(());
    };

    for _ in 0..hdr.data_count {
        let row_id = r.read_i32()?;
        let mut key = row_id;
        let mut val = -1i32;
        for (i, &ft) in hdr.field_types.iter().enumerate() {
            match ft {
                1 => {
                    let _ = r.read_or_skip_str(false)?;
                }
                6 => r.skip(8)?,
                _ => {
                    let v = r.read_i32()?;
                    if Some(i) == key_idx {
                        key = v;
                    } else if i == val_idx {
                        val = v;
                    }
                }
            }
        }
        // Keys may be item types, where 0 (weapon) is a real one.
        if key >= 0 {
            out.entry(key).or_insert(val);
        }
    }
    Ok(())
}

/// Resolve `_NeedJobClass` strings like `"1"`, `"1;3"`, or `"46"` into a base-class bitmask and Chinese display label.
fn resolve_job_requirement(raw: &str, job_info: &HashMap<i32, (String, u8)>) -> (u16, String) {
    let trimmed = raw.trim();
    if trimmed.is_empty() || trimmed == "0" {
        return (0, "全职业".to_string());
    }
    let mut mask = 0u16;
    let mut names: Vec<String> = Vec::new();
    for tok in trimmed.split(';') {
        let t = tok.trim();
        if t.is_empty() || t == "0" {
            continue;
        }
        if let Ok(jid) = t.parse::<i32>() {
            if let Some((jname, base_cls)) = job_info.get(&jid) {
                if *base_cls >= 1 && *base_cls <= 15 {
                    mask |= 1u16 << (*base_cls as u16);
                }
                if !jname.is_empty() && !names.contains(jname) {
                    names.push(jname.clone());
                }
            } else if (1..=9).contains(&jid) {
                mask |= 1u16 << (jid as u16);
                let n = class_name(jid as u8).to_string();
                if !names.contains(&n) {
                    names.push(n);
                }
            }
        }
    }
    let display = if names.is_empty() {
        trimmed.to_string()
    } else if names.len() > 2 {
        format!("{} 等{}职", names[..2].join("/"), names.len())
    } else {
        names.join("/")
    };
    (mask, display)
}

fn parse_jobs(file: &DataFile, uistr: &HashMap<i32, String>) -> Result<Vec<GameJob>> {
    let raw = file.read()?;
    let mut r = SliceReader::new(&raw);
    let hdr = parse_dnt_header(&mut r)?;
    let c_name = hdr.col("_JobName");
    let c_num = hdr.col("_JobNumber");
    let c_parent = hdr.col("_ParentJob");
    let c_en = hdr.col("_EnglishName");
    let c_cls = hdr.col("_Class");
    let c_svc = hdr.col("_Service");
    let c_icon = hdr.col("_JobIcon");

    let mut out = Vec::with_capacity(hdr.data_count);

    for _ in 0..hdr.data_count {
        let id = r.read_i32()?;
        let mut name_id = 0i32;
        let mut job_tier = 0i32;
        let mut parent_job = 0i32;
        let mut english_name = String::new();
        let mut base_class = 0u8;
        let mut service = false;
        let mut icon = 0i32;

        for (i, &ft) in hdr.field_types.iter().enumerate() {
            match ft {
                1 => {
                    if let Some(s) = r.read_or_skip_str(Some(i) == c_en)? {
                        english_name = s;
                    }
                }
                6 => r.skip(8)?,
                _ => {
                    let v = r.read_i32()?;
                    if Some(i) == c_name {
                        name_id = v;
                    } else if Some(i) == c_num {
                        job_tier = v;
                    } else if Some(i) == c_parent {
                        parent_job = v;
                    } else if Some(i) == c_cls {
                        base_class = v.clamp(0, 255) as u8;
                    } else if Some(i) == c_svc {
                        service = v != 0;
                    } else if Some(i) == c_icon {
                        icon = v;
                    }
                }
            }
        }

        if id <= 0 || base_class == 0 {
            continue;
        }
        let name = resolve_ui_text(uistr, name_id, "");
        if name.is_empty() || name.starts_with('[') || name.len() > 36 {
            continue;
        }
        let name_lower = name.to_lowercase();
        out.push(GameJob {
            id,
            name,
            name_lower,
            english_name,
            base_class,
            job_tier,
            parent_job,
            service,
            // Badge 0 is the warrior; everyone else with a 0 has none.
            icon: (icon > 0 || id == 1).then_some(IconId::Job(icon)),
        });
    }
    out.sort_by_key(|j| j.id);
    Ok(out)
}

#[derive(Default)]
struct CashItemMeta {
    release_date: String,
    limit_sale_window: String,
    cash_sn: i32,
    cash_price: i32,
    cash_on_sale: bool,
    cash_period: i32,
    cash_tag: String,
}

fn load_cash_limit_dates(file: &DataFile) -> HashMap<i32, (String, String)> {
    let mut map = HashMap::new();
    let Ok(raw) = file.read() else {
        return map;
    };
    let mut r = SliceReader::new(&raw);
    let Ok(hdr) = parse_dnt_header(&mut r) else {
        return map;
    };
    let c_sn = hdr.col("_SN");
    let c_start = hdr.col("_StartDate");
    let c_end = hdr.col("_EndDate");
    if c_sn.is_none() || (c_start.is_none() && c_end.is_none()) {
        return map;
    }

    for _ in 0..hdr.data_count {
        if r.read_i32().is_err() {
            break;
        }
        let mut sn = 0i32;
        let mut start_raw = String::new();
        let mut end_raw = String::new();
        for (i, &ft) in hdr.field_types.iter().enumerate() {
            match ft {
                1 => {
                    let need = Some(i) == c_start || Some(i) == c_end;
                    if let Ok(Some(s)) = r.read_or_skip_str(need) {
                        if Some(i) == c_start {
                            start_raw = s;
                        } else if Some(i) == c_end {
                            end_raw = s;
                        }
                    }
                }
                6 => {
                    let _ = r.skip(8);
                }
                _ => {
                    if let Ok(v) = r.read_i32() {
                        if Some(i) == c_sn {
                            sn = v;
                        }
                    }
                }
            }
        }
        if sn > 0 {
            let start = normalize_dn_date(&start_raw).unwrap_or_default();
            let end = normalize_dn_date(&end_raw).unwrap_or_default();
            if !start.is_empty() || !end.is_empty() {
                map.entry(sn).or_insert((start, end));
            }
        }
    }
    map
}

fn load_cash_commodities(
    file: &DataFile,
    limit_dates: &HashMap<i32, (String, String)>,
    out: &mut HashMap<i32, CashItemMeta>,
) -> Result<()> {
    let raw = file.read()?;
    let mut r = SliceReader::new(&raw);
    let hdr = parse_dnt_header(&mut r)?;

    let c_sn = hdr.col("_SN");
    let c_sync = hdr.col("_SyncDate");
    let c_price = hdr.col("_Price");
    let c_on = hdr.col("_OnSale");
    let c_on_real = hdr.col("_OnSaleREAL");
    let c_period = hdr.col("_Period");
    let c_state_dup = hdr.col("_StateDuplicate");
    let item_cols = [
        hdr.col("_ItemID01"),
        hdr.col("_ItemID02"),
        hdr.col("_ItemID03"),
        hdr.col("_ItemID04"),
        hdr.col("_ItemID05"),
    ];

    let mut wanted = vec![false; hdr.field_types.len()];
    for opt in [
        c_sn,
        c_sync,
        c_price,
        c_on,
        c_on_real,
        c_period,
        c_state_dup,
    ]
    .into_iter()
    .chain(item_cols)
    .flatten()
    {
        wanted[opt] = true;
    }

    for _ in 0..hdr.data_count {
        let row_id = r.read_i32()?;
        let mut sn = row_id;
        let mut sync_raw = String::new();
        let mut price = 0i32;
        let mut on_sale = false;
        let mut period = 0i32;
        let mut state_dup = String::new();
        let mut item_ids = [0i32; 5];

        for (i, &ft) in hdr.field_types.iter().enumerate() {
            let need = wanted[i];
            match ft {
                1 => {
                    if let Some(s) = r.read_or_skip_str(need)? {
                        if Some(i) == c_sync {
                            sync_raw = s;
                        } else if Some(i) == c_state_dup {
                            state_dup = s;
                        }
                    }
                }
                6 => r.skip(8)?,
                _ => {
                    let v = r.read_i32()?;
                    if need {
                        if Some(i) == c_sn && v > 0 {
                            sn = v;
                        } else if Some(i) == c_price {
                            price = v;
                        } else if Some(i) == c_on || Some(i) == c_on_real {
                            if v != 0 {
                                on_sale = true;
                            }
                        } else if Some(i) == c_period {
                            period = v;
                        } else {
                            for slot in 0..5 {
                                if item_cols[slot] == Some(i) {
                                    item_ids[slot] = v;
                                    break;
                                }
                            }
                        }
                    }
                }
            }
        }

        let limit_pair = limit_dates.get(&sn);
        let sync_date = normalize_dn_date(&sync_raw);
        let effective_date = sync_date.or_else(|| {
            limit_pair
                .map(|(s, _)| s)
                .filter(|s| !s.is_empty())
                .cloned()
        });
        let limit_window = limit_pair
            .map(|(s, e)| match (s.is_empty(), e.is_empty()) {
                (false, false) => format!("{} ~ {}", s, e),
                (false, true) => format!("{} 起", s),
                (true, false) => format!("至 {}", e),
                (true, true) => String::new(),
            })
            .unwrap_or_default();

        let tag_clean = state_dup.trim();
        let clean_tag =
            if tag_clean.is_empty() || tag_clean.eq_ignore_ascii_case("NONE") || tag_clean == "0" {
                String::new()
            } else {
                tag_clean.to_string()
            };

        for item_id in item_ids {
            if item_id <= 0 {
                continue;
            }
            let entry = out.entry(item_id).or_default();
            if let Some(ref dt) = effective_date {
                if entry.release_date.is_empty() || dt < &entry.release_date {
                    entry.release_date = dt.clone();
                }
            }
            if entry.limit_sale_window.is_empty() && !limit_window.is_empty() {
                entry.limit_sale_window = limit_window.clone();
            }
            if entry.cash_tag.is_empty() && !clean_tag.is_empty() {
                entry.cash_tag = clean_tag.clone();
            }
            let should_replace_sku = entry.cash_sn == 0
                || (on_sale && !entry.cash_on_sale)
                || (on_sale == entry.cash_on_sale && price > 0 && entry.cash_price == 0)
                || (on_sale == entry.cash_on_sale
                    && price > 0
                    && period <= 0
                    && entry.cash_period > 0);
            if should_replace_sku {
                entry.cash_sn = sn;
                entry.cash_price = price;
                entry.cash_period = period;
            }
            if on_sale {
                entry.cash_on_sale = true;
            }
        }
    }
    Ok(())
}

#[derive(Default)]
struct ItemColIndices {
    name_id: Option<usize>,
    desc_id: Option<usize>,
    name_param: Option<usize>,
    desc_param: Option<usize>,
    item_type: Option<usize>,
    rank: Option<usize>,
    level_limit: Option<usize>,
    is_cash: Option<usize>,
    overlap_count: Option<usize>,
    reversion: Option<usize>,
    is_sealed: Option<usize>,
    seal_count: Option<usize>,
    cash_trade_count: Option<usize>,
    icon_index: Option<usize>,
    need_job_class: Option<usize>,
    type_param1: Option<usize>,
    states: [(Option<usize>, Option<usize>, Option<usize>); 10],
}

/// Tables that decide where a delivered item goes and whether it is of any use.
#[derive(Default)]
struct DeliveryLookups {
    /// Item `_Type` -> `_Tab_Type` of the client's cash inventory (`cashinventab.dnt`).
    cash_tabs: HashMap<i32, i32>,
    /// Tooltip-only guild perk items keyed by item ID (`guildrewardtable.dnt`).
    guild_placeholders: HashMap<i32, i32>,
    /// Items the server deletes at login, keyed by item ID (`instantitemtable.dnt`).
    instant_items: HashMap<i32, i32>,
    /// `_Durability` of weapons and armour, keyed by item ID.
    durability: HashMap<i32, i32>,
}

/// Item types that get a random option when the server creates them (`CDNUserItem::MakeItemStruct`):
/// weapon, armour, crest and talisman.
fn rolls_option(item_type: i32) -> bool {
    matches!(item_type, 0 | 1 | 38 | 132)
}

/// Collects option weights the way `CDNGameDataManager::LoadPotentialData` does.
fn load_potentials(file: &DataFile, out: &mut HashMap<i32, Vec<i32>>) -> Result<()> {
    let raw = file.read()?;
    let mut r = SliceReader::new(&raw);
    let hdr = parse_dnt_header(&mut r)?;
    let (Some(id_col), Some(ratio_col)) = (hdr.col("_PotentialID"), hdr.col("_PotentialRatio"))
    else {
        return Ok(());
    };
    for _ in 0..hdr.data_count {
        let _ = r.read_i32()?;
        let mut id = 0i32;
        let mut ratio = 0f32;
        for (i, &ft) in hdr.field_types.iter().enumerate() {
            match ft {
                1 => {
                    let _ = r.read_or_skip_str(false)?;
                }
                6 => r.skip(8)?,
                _ => {
                    let v = r.read_i32()?;
                    if i == id_col {
                        id = v;
                    } else if i == ratio_col {
                        ratio = f32::from_bits(v as u32);
                    }
                }
            }
        }
        if id >= 1 {
            out.entry(id)
                .or_default()
                .push(((ratio + 0.001) * 100.0) as i32);
        }
    }
    Ok(())
}

impl LoadedCatalog {
    /// Experience at which a character of `job` reaches `level`. `None` while no table is loaded.
    pub fn exp_for_level(&self, job: u8, level: u8) -> Option<i32> {
        const LEVELS_PER_JOB: i32 = 100;
        let row = |job: i32| (job - 1) * LEVELS_PER_JOB + level as i32;
        self.level_exp
            .get(&row(job as i32))
            .or_else(|| self.level_exp.get(&row(1)))
            .copied()
    }

    /// How many random options an item has; 0 when it has none.
    pub fn option_count(&self, item: &GameItem) -> usize {
        self.potentials.get(&item.potential_id).map_or(0, Vec::len)
    }

    fn option_weights(&self, item: &GameItem) -> (&[i32], i64) {
        let weights = self
            .potentials
            .get(&item.potential_id)
            .map_or(&[][..], Vec::as_slice);
        (weights, weights.iter().map(|&w| w.max(0) as i64).sum())
    }

    /// Whether the server picks an option by itself. Much gear lists options with no chance at
    /// all, so it only gets one when the option is given.
    pub fn option_is_random(&self, item: &GameItem) -> bool {
        self.option_weights(item).1 > 0
    }

    /// Picks an option by the table weights. `roll` is any random number.
    pub fn roll_option(&self, item: &GameItem, roll: u32) -> u8 {
        let (weights, total) = self.option_weights(item);
        if total <= 0 {
            return 0;
        }
        let mut left = roll as i64 % total;
        for (ix, &w) in weights.iter().enumerate() {
            left -= w.max(0) as i64;
            if left < 0 {
                return u8::try_from(ix + 1).unwrap_or(0);
            }
        }
        0
    }
}

#[allow(clippy::too_many_arguments)]
fn parse_item_dnt(
    file: &DataFile,
    uistr: &HashMap<i32, String>,
    parts: &HashMap<i32, i32>,
    weapons: &HashMap<i32, i32>,
    glyphs: &HashMap<i32, i32>,
    job_info: &HashMap<i32, (String, u8)>,
    cash_meta: &HashMap<i32, CashItemMeta>,
    cash_goods_info: &HashMap<i32, i32>,
    item_periods: &HashMap<i32, i32>,
    delivery: &DeliveryLookups,
    seen_ids: &mut HashSet<i32>,
    out: &mut Vec<GameItem>,
) -> Result<()> {
    let raw = file.read()?;
    let mut r = SliceReader::new(&raw);
    let hdr = parse_dnt_header(&mut r)?;

    let mut idx = ItemColIndices::default();
    for (i, col_name) in hdr.field_names.iter().enumerate() {
        match col_name.as_str() {
            "_NameID" => idx.name_id = Some(i),
            "_DescriptionID" => idx.desc_id = Some(i),
            "_NameIDParam" => idx.name_param = Some(i),
            "_DescriptionIDParam" => idx.desc_param = Some(i),
            "_Type" => idx.item_type = Some(i),
            "_Rank" => idx.rank = Some(i),
            "_LevelLimit" => idx.level_limit = Some(i),
            "_IsCash" => idx.is_cash = Some(i),
            "_OverlapCount" => idx.overlap_count = Some(i),
            "_Reversion" => idx.reversion = Some(i),
            "_IsSealed" => idx.is_sealed = Some(i),
            "_SealCount" => idx.seal_count = Some(i),
            "_CashTradeCount" => idx.cash_trade_count = Some(i),
            "_IconImageIndex" => idx.icon_index = Some(i),
            "_NeedJobClass" => idx.need_job_class = Some(i),
            "_TypeParam1" => idx.type_param1 = Some(i),
            s if s.starts_with("_State") => {
                for slot in 0..10 {
                    let prefix = format!("_State{}", slot + 1);
                    if s == prefix {
                        idx.states[slot].0 = Some(i);
                    } else if s == format!("{}_Min", prefix) {
                        idx.states[slot].1 = Some(i);
                    } else if s == format!("{}_Max", prefix) {
                        idx.states[slot].2 = Some(i);
                    }
                }
            }
            _ => {}
        }
    }

    let mut wanted = vec![false; hdr.field_types.len()];
    for opt in [
        idx.name_id,
        idx.desc_id,
        idx.name_param,
        idx.desc_param,
        idx.item_type,
        idx.rank,
        idx.level_limit,
        idx.is_cash,
        idx.overlap_count,
        idx.reversion,
        idx.is_sealed,
        idx.seal_count,
        idx.cash_trade_count,
        idx.icon_index,
        idx.need_job_class,
        idx.type_param1,
    ]
    .into_iter()
    .flatten()
    {
        wanted[opt] = true;
    }
    for (st_i, min_i, max_i) in idx.states {
        if let Some(a) = st_i {
            wanted[a] = true;
        }
        if let Some(b) = min_i {
            wanted[b] = true;
        }
        if let Some(c) = max_i {
            wanted[c] = true;
        }
    }

    let source_name = file.name.clone();

    for _ in 0..hdr.data_count {
        let row_id = r.read_i32()?;

        let mut name_id = 0i32;
        let mut desc_id = 0i32;
        let mut name_param = String::new();
        let mut desc_param = String::new();
        let mut item_type = 0i32;
        let mut rank = 0i32;
        let mut level_limit = 0i32;
        let mut is_cash = false;
        let mut overlap_count = 1i32;
        let mut reversion = 0i32;
        let mut is_sealed = false;
        let mut seal_count = 0i32;
        let mut cash_trade_count = 0i32;
        let mut icon_index = 0i32;
        let mut need_job_class = String::new();
        let mut type_param1 = 0i32;
        let mut st_types = [-1i32; 10];
        let mut st_mins: [String; 10] = Default::default();
        let mut st_maxs: [String; 10] = Default::default();

        for (col_i, &ft) in hdr.field_types.iter().enumerate() {
            let need = wanted[col_i];
            match ft {
                1 => {
                    if let Some(s) = r.read_or_skip_str(need)? {
                        if Some(col_i) == idx.name_param {
                            name_param = s;
                        } else if Some(col_i) == idx.desc_param {
                            desc_param = s;
                        } else if Some(col_i) == idx.need_job_class {
                            need_job_class = s;
                        } else {
                            for slot in 0..10 {
                                if idx.states[slot].1 == Some(col_i) {
                                    st_mins[slot] = s;
                                    break;
                                } else if idx.states[slot].2 == Some(col_i) {
                                    st_maxs[slot] = s;
                                    break;
                                }
                            }
                        }
                    }
                }
                6 => r.skip(8)?,
                _ => {
                    let val = r.read_i32()?;
                    if need {
                        if Some(col_i) == idx.name_id {
                            name_id = val;
                        } else if Some(col_i) == idx.desc_id {
                            desc_id = val;
                        } else if Some(col_i) == idx.item_type {
                            item_type = val;
                        } else if Some(col_i) == idx.rank {
                            rank = val;
                        } else if Some(col_i) == idx.level_limit {
                            level_limit = val;
                        } else if Some(col_i) == idx.is_cash {
                            is_cash = val != 0;
                        } else if Some(col_i) == idx.overlap_count {
                            overlap_count = val.max(1);
                        } else if Some(col_i) == idx.reversion {
                            reversion = val;
                        } else if Some(col_i) == idx.is_sealed {
                            is_sealed = val != 0;
                        } else if Some(col_i) == idx.seal_count {
                            seal_count = val;
                        } else if Some(col_i) == idx.cash_trade_count {
                            cash_trade_count = val;
                        } else if Some(col_i) == idx.icon_index {
                            icon_index = val;
                        } else if Some(col_i) == idx.type_param1 {
                            type_param1 = val;
                        } else {
                            for slot in 0..10 {
                                if idx.states[slot].0 == Some(col_i) {
                                    st_types[slot] = val;
                                    break;
                                }
                            }
                        }
                    }
                }
            }
        }

        if row_id <= 0 || !seen_ids.insert(row_id) {
            continue;
        }

        let name = resolve_ui_text(uistr, name_id, &name_param);
        let display_name = if name.is_empty() {
            format!("Item #{}", row_id)
        } else {
            name
        };
        let description = resolve_ui_text(uistr, desc_id, &desc_param);

        let sub_slot = match item_type {
            0 => weapons
                .get(&row_id)
                .and_then(|&et| ItemSubSlot::from_weapon_equip_type(et)),
            // `_Parts` numbering differs between cash and normal gear; the item's own `_IsCash` decides.
            1 => parts.get(&row_id).and_then(|&pt| {
                if is_cash {
                    ItemSubSlot::from_cash_parts(pt)
                } else {
                    ItemSubSlot::from_normal_parts(pt)
                }
            }),
            128 => Some(ItemSubSlot::Ring),
            _ => None,
        };
        let glyph_type = glyphs.get(&row_id).copied();
        let fine_category = classify_item(item_type, is_cash, sub_slot, glyph_type);
        let (base_class_mask, job_display) = resolve_job_requirement(&need_job_class, job_info);

        let stats = collect_structured_stats(&st_types, &st_mins, Some(&st_maxs));
        let stats_summary = if stats.is_empty() {
            String::new()
        } else {
            stats
                .iter()
                .map(|(k, v)| format!("{} {}", k, v))
                .collect::<Vec<_>>()
                .join(" · ")
        };

        let cm = cash_meta.get(&row_id);
        let cash_info = cash_goods_info
            .get(&row_id)
            .map(|&sid| resolve_ui_text(uistr, sid, ""))
            .filter(|s| !s.is_empty() && !s.starts_with("[MID:") && s != &description)
            .unwrap_or_default();
        let cash_period = cm
            .map(|m| m.cash_period)
            .filter(|&p| p != 0)
            .or_else(|| item_periods.get(&row_id).copied())
            .unwrap_or(0);

        let name_lower = display_name.to_lowercase();
        let desc_lower = if cash_info.is_empty() {
            description.to_lowercase()
        } else {
            format!("{}\n{}", description, cash_info).to_lowercase()
        };
        out.push(GameItem {
            id: row_id,
            name: display_name,
            name_lower,
            description,
            desc_lower,
            item_type,
            fine_category,
            sub_slot,
            rank,
            level_limit,
            is_cash,
            bag_tab: BagTab::resolve(
                item_type,
                is_cash,
                delivery.cash_tabs.get(&item_type).copied(),
            ),
            guild_placeholder: delivery.guild_placeholders.contains_key(&row_id),
            removed_at_login: delivery.instant_items.contains_key(&row_id),
            overlap_count,
            binding: ItemBinding::resolve(
                is_cash,
                reversion,
                is_sealed,
                seal_count,
                cash_trade_count,
            ),
            durability: delivery.durability.get(&row_id).copied().unwrap_or(0),
            potential_id: if rolls_option(item_type) {
                type_param1
            } else {
                0
            },
            icon_index,
            need_job_class,
            base_class_mask,
            job_display,
            stats,
            stats_summary,
            source_table: source_name.clone(),
            release_date: cm.map(|m| m.release_date.clone()).unwrap_or_default(),
            limit_sale_window: cm.map(|m| m.limit_sale_window.clone()).unwrap_or_default(),
            cash_sn: cm.map(|m| m.cash_sn).unwrap_or(0),
            cash_price: cm.map(|m| m.cash_price).unwrap_or(0),
            cash_on_sale: cm.map(|m| m.cash_on_sale).unwrap_or(false),
            cash_period,
            cash_tag: cm.map(|m| m.cash_tag.clone()).unwrap_or_default(),
            cash_info,
        });
    }

    Ok(())
}

fn parse_monster_dnt(
    file: &DataFile,
    uistr: &HashMap<i32, String>,
    seen: &mut HashSet<i32>,
    out: &mut Vec<GameMonster>,
) -> Result<()> {
    let raw = file.read()?;
    let mut r = SliceReader::new(&raw);
    let hdr = parse_dnt_header(&mut r)?;
    let c_name = hdr.col("_NameID");
    let c_param = hdr.col("_NameIDParam");
    let c_lv = hdr.col("_Level");
    let c_hp = hdr.col("_HP");
    let c_pmax = hdr.col("_StrPMax");
    let c_mmax = hdr.col("_StrMMax");
    let c_pdef = hdr.col("_DefP");
    let c_mdef = hdr.col("_DefM");
    let c_ai = hdr.col("_CustomAI");

    let source_table = file.name.clone();

    for _ in 0..hdr.data_count {
        let id = r.read_i32()?;
        let mut name_id = 0i32;
        let mut name_param = String::new();
        let mut level = 0i32;
        let mut hp = 0i32;
        let mut atk_phys = 0i32;
        let mut atk_magic = 0i32;
        let mut def_phys = 0i32;
        let mut def_magic = 0i32;
        let mut custom_ai = String::new();

        for (i, &ft) in hdr.field_types.iter().enumerate() {
            match ft {
                1 => {
                    let need = Some(i) == c_param || Some(i) == c_ai;
                    if let Some(s) = r.read_or_skip_str(need)? {
                        if Some(i) == c_param {
                            name_param = s;
                        } else if Some(i) == c_ai {
                            custom_ai = s;
                        }
                    }
                }
                6 => r.skip(8)?,
                _ => {
                    let v = r.read_i32()?;
                    if Some(i) == c_name {
                        name_id = v;
                    } else if Some(i) == c_lv {
                        level = v;
                    } else if Some(i) == c_hp {
                        hp = v;
                    } else if Some(i) == c_pmax {
                        atk_phys = v;
                    } else if Some(i) == c_mmax {
                        atk_magic = v;
                    } else if Some(i) == c_pdef {
                        def_phys = v;
                    } else if Some(i) == c_mdef {
                        def_magic = v;
                    }
                }
            }
        }

        if id <= 0 || !seen.insert(id) {
            continue;
        }
        let name = resolve_ui_text(uistr, name_id, &name_param);
        let display = if name.is_empty() {
            format!("Monster #{}", id)
        } else {
            name
        };
        let name_lower = display.to_lowercase();
        out.push(GameMonster {
            id,
            name: display,
            name_lower,
            level,
            hp,
            atk_phys,
            atk_magic,
            def_phys,
            def_magic,
            custom_ai,
            source_table: source_table.clone(),
        });
    }
    Ok(())
}

fn parse_maps(file: &DataFile, uistr: &HashMap<i32, String>) -> Result<Vec<GameMap>> {
    let raw = file.read()?;
    let mut r = SliceReader::new(&raw);
    let hdr = parse_dnt_header(&mut r)?;
    let c_name = hdr.col("_MapNameID");
    let c_type = hdr.col("_MapType");
    let c_sub = hdr.col("_MapSubType");
    let c_tool = hdr.col("_ToolName1");

    let mut out = Vec::with_capacity(hdr.data_count);

    for _ in 0..hdr.data_count {
        let id = r.read_i32()?;
        let mut name_id = 0i32;
        let mut map_type = 0i32;
        let mut map_sub_type = 0i32;
        let mut tool_name = String::new();

        for (i, &ft) in hdr.field_types.iter().enumerate() {
            match ft {
                1 => {
                    if let Some(s) = r.read_or_skip_str(Some(i) == c_tool)? {
                        tool_name = s;
                    }
                }
                6 => r.skip(8)?,
                _ => {
                    let v = r.read_i32()?;
                    if Some(i) == c_name {
                        name_id = v;
                    } else if Some(i) == c_type {
                        map_type = v;
                    } else if Some(i) == c_sub {
                        map_sub_type = v;
                    }
                }
            }
        }
        if id <= 0 {
            continue;
        }
        let resolved = resolve_ui_text(uistr, name_id, "");
        let name = if resolved.is_empty() {
            if tool_name.is_empty() {
                format!("Map #{}", id)
            } else {
                tool_name.clone()
            }
        } else {
            resolved
        };
        let name_lower = name.to_lowercase();
        out.push(GameMap {
            id,
            name,
            name_lower,
            map_type,
            map_sub_type,
            tool_name,
        });
    }
    out.sort_by_key(|m| m.id);
    Ok(out)
}

fn parse_skill_dnt(
    file: &DataFile,
    uistr: &HashMap<i32, String>,
    job_info: &HashMap<i32, (String, u8)>,
    seen: &mut HashSet<i32>,
    out: &mut Vec<GameSkill>,
) -> Result<()> {
    let raw = file.read()?;
    let mut r = SliceReader::new(&raw);
    let hdr = parse_dnt_header(&mut r)?;
    let c_name = hdr.col("_NameID");
    let c_static = hdr.col("_StaticName");
    let c_job = hdr.col("_NeedJob");
    let c_max = hdr.col("_MaxLevel");
    let c_elem = hdr.col("_Element");
    let c_icon = hdr.col("_IconImageIndex");

    let source_table = file.name.clone();

    for _ in 0..hdr.data_count {
        let id = r.read_i32()?;
        let mut name_id = 0i32;
        let mut static_name = String::new();
        let mut need_job = 0i32;
        let mut max_level = 0i32;
        let mut element = -1i32;
        let mut icon = 0i32;

        for (i, &ft) in hdr.field_types.iter().enumerate() {
            match ft {
                1 => {
                    if let Some(s) = r.read_or_skip_str(Some(i) == c_static)? {
                        static_name = s;
                    }
                }
                6 => r.skip(8)?,
                _ => {
                    let v = r.read_i32()?;
                    if Some(i) == c_name {
                        name_id = v;
                    } else if Some(i) == c_job {
                        need_job = v;
                    } else if Some(i) == c_max {
                        max_level = v;
                    } else if Some(i) == c_elem {
                        element = v;
                    } else if Some(i) == c_icon {
                        icon = v;
                    }
                }
            }
        }
        if id <= 0 || !seen.insert(id) {
            continue;
        }
        let resolved = resolve_ui_text(uistr, name_id, "");
        let name = if resolved.is_empty() {
            if static_name.is_empty() {
                format!("Skill #{}", id)
            } else {
                static_name.clone()
            }
        } else {
            resolved
        };
        let job_display = if need_job <= 0 {
            "通用/非职业".to_string()
        } else if let Some((jn, _)) = job_info.get(&need_job) {
            jn.clone()
        } else {
            format!("Job #{}", need_job)
        };
        let name_lower = name.to_lowercase();
        out.push(GameSkill {
            id,
            name,
            name_lower,
            static_name,
            need_job,
            job_display,
            max_level,
            element,
            // Icon 0 is the side kick of the first classes; anywhere else a 0 means "not set".
            icon: (icon > 0 || icon == 0 && id < 5000 && source_table.contains("character"))
                .then_some(IconId::Skill(icon)),
            source_table: source_table.clone(),
        });
    }
    Ok(())
}

fn parse_npcs(file: &DataFile, uistr: &HashMap<i32, String>) -> Result<Vec<GameNpc>> {
    let raw = file.read()?;
    let mut r = SliceReader::new(&raw);
    let hdr = parse_dnt_header(&mut r)?;
    let c_name = hdr.col("_NameID");
    let c_func = hdr.col("_FunctionDescriptionID");
    let c_talk = hdr.col("_TalkFile");
    let c_script = hdr.col("_ScriptFile");

    let mut out = Vec::with_capacity(hdr.data_count);

    for _ in 0..hdr.data_count {
        let id = r.read_i32()?;
        let mut name_id = 0i32;
        let mut func_id = 0i32;
        let mut talk_file = String::new();
        let mut script_file = String::new();

        for (i, &ft) in hdr.field_types.iter().enumerate() {
            match ft {
                1 => {
                    let need = Some(i) == c_talk || Some(i) == c_script;
                    if let Some(s) = r.read_or_skip_str(need)? {
                        if Some(i) == c_talk {
                            talk_file = s;
                        } else if Some(i) == c_script {
                            script_file = s;
                        }
                    }
                }
                6 => r.skip(8)?,
                _ => {
                    let v = r.read_i32()?;
                    if Some(i) == c_name {
                        name_id = v;
                    } else if Some(i) == c_func {
                        func_id = v;
                    }
                }
            }
        }
        if id <= 0 {
            continue;
        }
        let resolved = resolve_ui_text(uistr, name_id, "");
        let name = if resolved.is_empty() {
            format!("NPC #{}", id)
        } else {
            resolved
        };
        let function_desc = resolve_ui_text(uistr, func_id, "");
        let name_lower = name.to_lowercase();
        out.push(GameNpc {
            id,
            name,
            name_lower,
            function_desc,
            talk_file,
            script_file,
        });
    }
    out.sort_by_key(|n| n.id);
    Ok(out)
}

fn parse_titles(file: &DataFile, uistr: &HashMap<i32, String>) -> Result<Vec<GameTitle>> {
    let raw = file.read()?;
    let mut r = SliceReader::new(&raw);
    let hdr = parse_dnt_header(&mut r)?;
    let c_name = hdr.col("_NameID");
    let c_lv = hdr.col("_LevelLimit");
    let c_desc = hdr.col("_DescriptionID");
    let mut states: [(Option<usize>, Option<usize>); 10] = [(None, None); 10];
    for slot in 0..10 {
        states[slot].0 = hdr.col(&format!("_State{}", slot + 1));
        states[slot].1 = hdr.col(&format!("_StateValue{}", slot + 1));
    }

    let mut out = Vec::with_capacity(hdr.data_count);

    for _ in 0..hdr.data_count {
        let id = r.read_i32()?;
        let mut name_id = 0i32;
        let mut level_limit = 0i32;
        let mut desc_id = 0i32;
        let mut st_types = [-1i32; 10];
        let mut st_vals: [String; 10] = Default::default();

        for (i, &ft) in hdr.field_types.iter().enumerate() {
            match ft {
                1 => {
                    let slot_opt = states.iter().position(|&(_, vi)| vi == Some(i));
                    if let Some(s) = r.read_or_skip_str(slot_opt.is_some())? {
                        if let Some(slot) = slot_opt {
                            st_vals[slot] = s;
                        }
                    }
                }
                6 => r.skip(8)?,
                _ => {
                    let v = r.read_i32()?;
                    if Some(i) == c_name {
                        name_id = v;
                    } else if Some(i) == c_lv {
                        level_limit = v;
                    } else if Some(i) == c_desc {
                        desc_id = v;
                    } else if let Some(slot) = states.iter().position(|&(si, _)| si == Some(i)) {
                        st_types[slot] = v;
                    }
                }
            }
        }
        if id <= 0 {
            continue;
        }
        let resolved = resolve_ui_text(uistr, name_id, "");
        let name = if resolved.is_empty() {
            format!("Title #{}", id)
        } else {
            resolved
        };
        let description = resolve_ui_text(uistr, desc_id, "");
        let stats = collect_structured_stats(&st_types, &st_vals, None);
        let stats_summary = stats
            .iter()
            .map(|(k, v)| format!("{} {}", k, v))
            .collect::<Vec<_>>()
            .join(" · ");
        let name_lower = name.to_lowercase();
        out.push(GameTitle {
            id,
            name,
            name_lower,
            level_limit,
            description,
            stats,
            stats_summary,
        });
    }
    out.sort_by_key(|t| t.id);
    Ok(out)
}

/// Quest name shown in game: `<qkname>` near the top of the quest's dialogue file.
fn quest_display_name(file: &DataFile) -> Option<String> {
    let text = file.read().ok()?;
    let head = String::from_utf8_lossy(&text[..text.len().min(4096)]);
    let (_, rest) = head.split_once("<qkname")?;
    let (_, rest) = rest.split_once('>')?;
    let (body, _) = rest.split_once("</qkname>")?;
    let name = body
        .trim()
        .trim_start_matches("<![CDATA[")
        .trim_end_matches("]]>")
        .trim();
    (!name.is_empty()).then(|| strip_dn_color_codes(name))
}

/// The dialogue files in `data` carry the translated names.
fn parse_quests(
    file: &DataFile,
    data: &GameData,
    uistr: &HashMap<i32, String>,
) -> Result<Vec<GameQuest>> {
    let raw = file.read()?;
    let mut r = SliceReader::new(&raw);
    let hdr = parse_dnt_header(&mut r)?;
    let c_name = hdr.col("_Name");
    let c_type = hdr.col("_QuestType");
    let c_lv = hdr.col("_QuestLv");
    let c_rep = hdr.col("_QuestRepeatable");
    let c_map = hdr.col("_Map");
    let c_talk = hdr.col("_QuestTalk");

    let mut out = Vec::with_capacity(hdr.data_count);

    for _ in 0..hdr.data_count {
        let id = r.read_i32()?;
        let mut raw_name = String::new();
        let mut quest_type = 0i32;
        let mut level = 0i32;
        let mut repeatable = false;
        let mut map_id = 0i32;
        let mut talk_file = String::new();

        for (i, &ft) in hdr.field_types.iter().enumerate() {
            match ft {
                1 => {
                    let need = Some(i) == c_name || Some(i) == c_talk;
                    if let Some(s) = r.read_or_skip_str(need)? {
                        if Some(i) == c_name {
                            raw_name = s;
                        } else if Some(i) == c_talk {
                            talk_file = s;
                        }
                    }
                }
                6 => r.skip(8)?,
                _ => {
                    let v = r.read_i32()?;
                    if Some(i) == c_type {
                        quest_type = v;
                    } else if Some(i) == c_lv {
                        level = v;
                    } else if Some(i) == c_rep {
                        repeatable = v != 0;
                    } else if Some(i) == c_map {
                        map_id = v;
                    }
                }
            }
        }
        if id <= 0 {
            continue;
        }
        let talk_path = format!("script/talk_quest/{}", talk_file.to_ascii_lowercase());
        let shown = data.file(&talk_path).and_then(quest_display_name);
        let name = if let Some(name) = shown {
            name
        } else if let Ok(mid) = raw_name.trim().parse::<i32>() {
            let r_txt = resolve_ui_text(uistr, mid, "");
            if r_txt.is_empty() {
                format!("Quest #{}", id)
            } else {
                r_txt
            }
        } else if !raw_name.trim().is_empty() {
            strip_dn_color_codes(&raw_name)
        } else {
            format!("Quest #{}", id)
        };
        let name_lower = name.to_lowercase();
        out.push(GameQuest {
            id,
            name,
            name_lower,
            level,
            quest_type,
            repeatable,
            map_id,
            talk_file,
        });
    }
    out.sort_by_key(|q| q.id);
    Ok(out)
}

pub fn load_catalog(data: &GameData) -> Result<LoadedCatalog> {
    let t0 = std::time::Instant::now();
    let uistr = match data.file("uistring/uistring.xml") {
        Some(file) => load_uistring(file)?,
        None => HashMap::new(),
    };

    let mut dnt_count = 0usize;

    // 1. Load jobs first so Items & Skills resolve 1st/2nd job IDs accurately
    let jobs = if let Some(p) = data.file("ext/jobtable.dnt") {
        dnt_count += 1;
        parse_jobs(p, &uistr).unwrap_or_default()
    } else {
        Vec::new()
    };
    let mut job_info: HashMap<i32, (String, u8)> = HashMap::with_capacity(jobs.len() + 16);
    for j in &jobs {
        job_info.insert(j.id, (j.name.clone(), j.base_class));
    }

    // 2. Load lookup tables for parts, weapons, and glyphs
    // Item IDs are unique across all split tables, so one map covers every `partstable*.dnt`.
    let mut delivery = DeliveryLookups::default();
    let mut parts: HashMap<i32, i32> = HashMap::with_capacity(56_000);
    for p in data.tables("partstable") {
        dnt_count += 1;
        let _ = load_int_lookup(p, None, "_Parts", &mut parts);
        let _ = load_int_lookup(p, None, "_Durability", &mut delivery.durability);
    }

    let mut weapons: HashMap<i32, i32> = HashMap::with_capacity(10_000);
    for p in data.tables("weapontable") {
        dnt_count += 1;
        let _ = load_int_lookup(p, None, "_EquipType", &mut weapons);
        let _ = load_int_lookup(p, None, "_Durability", &mut delivery.durability);
    }

    let mut glyphs: HashMap<i32, i32> = HashMap::with_capacity(4_000);
    if let Some(p) = data.file("ext/glyphskilltable.dnt") {
        dnt_count += 1;
        let _ = load_int_lookup(p, Some("_ID"), "_GlyphType", &mut glyphs);
    }

    // 2b. Load cash shop listing dates, limited-sale windows, extra goods info, and default periods
    let limit_dates = if let Some(p) = data.file("ext/cashlimittable.dnt") {
        dnt_count += 1;
        load_cash_limit_dates(p)
    } else {
        HashMap::new()
    };
    let mut cash_meta: HashMap<i32, CashItemMeta> = HashMap::with_capacity(28_000);
    for p in data.tables("cashcommodity") {
        dnt_count += 1;
        let _ = load_cash_commodities(p, &limit_dates, &mut cash_meta);
    }
    let mut cash_goods_info: HashMap<i32, i32> = HashMap::with_capacity(32_000);
    for p in data.tables("cashgoodsinfotable") {
        dnt_count += 1;
        let _ = load_int_lookup(p, Some("_ItemID"), "_StringID", &mut cash_goods_info);
    }
    let mut item_periods: HashMap<i32, i32> = HashMap::with_capacity(256);
    for p in data.tables("itemperiod") {
        dnt_count += 1;
        let _ = load_int_lookup(p, None, "_Period", &mut item_periods);
    }

    // 2c. Load where delivered items end up, guild tooltip placeholders, and login-removed items
    if let Some(p) = data.file("ext/cashinventab.dnt") {
        dnt_count += 1;
        let _ = load_int_lookup(p, Some("_Item_Type"), "_Tab_Type", &mut delivery.cash_tabs);
    }
    if let Some(p) = data.file("ext/guildrewardtable.dnt") {
        dnt_count += 1;
        let _ = load_int_lookup(
            p,
            Some("_TooltipItemID"),
            "_Type",
            &mut delivery.guild_placeholders,
        );
    }
    if let Some(p) = data.file("ext/instantitemtable.dnt") {
        dnt_count += 1;
        let _ = load_int_lookup(p, Some("_ItemID"), "_ItemID", &mut delivery.instant_items);
    }

    // 2d. Load random option weights and the experience needed for each level
    let mut potentials: HashMap<i32, Vec<i32>> = HashMap::with_capacity(16_000);
    for p in data.tables("potentialtable") {
        dnt_count += 1;
        let _ = load_potentials(p, &mut potentials);
    }
    let mut level_exp: HashMap<i32, i32> = HashMap::with_capacity(6_500);
    if let Some(p) = data.file("ext/playerleveltable.dnt") {
        dnt_count += 1;
        let _ = load_int_lookup(p, None, "_Experience", &mut level_exp);
    }

    // 3. Load all itemtable*.dnt files with joined classification & cash listing metadata
    let item_files = data.tables("itemtable");
    let mut items = Vec::with_capacity(50_000);
    let mut seen_items = HashSet::with_capacity(50_000);
    let mut item_table_set = BTreeSet::new();
    for fp in item_files {
        dnt_count += 1;
        item_table_set.insert(fp.name.clone());
        let _ = parse_item_dnt(
            fp,
            &uistr,
            &parts,
            &weapons,
            &glyphs,
            &job_info,
            &cash_meta,
            &cash_goods_info,
            &item_periods,
            &delivery,
            &mut seen_items,
            &mut items,
        );
    }
    items.sort_by_key(|it| it.id);
    let item_tables: Vec<String> = item_table_set.into_iter().collect();
    let mut year_set: BTreeSet<String> = BTreeSet::new();
    for it in &items {
        if it.release_date.len() >= 4 {
            year_set.insert(it.release_date[..4].to_string());
        }
    }
    let release_years: Vec<String> = year_set.into_iter().rev().collect();

    // 4. Load monsters
    let mut monsters = Vec::with_capacity(10_000);
    let mut seen_monsters = HashSet::with_capacity(10_000);
    for fp in data.tables("monstertable") {
        dnt_count += 1;
        let _ = parse_monster_dnt(fp, &uistr, &mut seen_monsters, &mut monsters);
    }
    monsters.sort_by_key(|m| m.id);

    // 5. Load maps
    let maps = if let Some(p) = data.file("ext/maptable.dnt") {
        dnt_count += 1;
        parse_maps(p, &uistr).unwrap_or_default()
    } else {
        Vec::new()
    };

    // 6. Load skills (character, item, pet, monster, totalskill)
    let mut skills = Vec::with_capacity(6_000);
    let mut seen_skills = HashSet::with_capacity(6_000);
    for fp in data.tables("skilltable_") {
        dnt_count += 1;
        let _ = parse_skill_dnt(fp, &uistr, &job_info, &mut seen_skills, &mut skills);
    }
    skills.sort_by_key(|s| s.id);

    // 7. Load NPCs
    let npcs = if let Some(p) = data.file("ext/npctable.dnt") {
        dnt_count += 1;
        parse_npcs(p, &uistr).unwrap_or_default()
    } else {
        Vec::new()
    };

    // 8. Load Titles (Appellations)
    let titles = if let Some(p) = data.file("ext/appellationtable.dnt") {
        dnt_count += 1;
        parse_titles(p, &uistr).unwrap_or_default()
    } else {
        Vec::new()
    };

    // 9. Load Quests
    let quests = if let Some(p) = data.file("ext/questtable.dnt") {
        dnt_count += 1;
        parse_quests(p, data, &uistr).unwrap_or_default()
    } else {
        Vec::new()
    };

    // 10. Load zones and dungeon doors
    let world = World::load(data, &maps, &npcs, |mid| resolve_ui_text(&uistr, mid, ""));

    // 11. Load the quests in detail; their texts name items, monsters and NPCs by ID
    let monster_names: HashMap<i32, &str> =
        monsters.iter().map(|m| (m.id, m.name.as_str())).collect();
    let names = |kind: &str, id: i32| match kind {
        "item" => {
            let ix = items.binary_search_by_key(&id, |item| item.id).ok()?;
            Some(items[ix].name.clone())
        }
        "monster" => monster_names.get(&id).map(|name| name.to_string()),
        "npc" => {
            let npc = npcs.iter().find(|npc| npc.id == id)?;
            Some(npc.name.clone())
        }
        "ui_string" => Some(resolve_ui_text(&uistr, id, "")),
        _ => None,
    };
    let text = |mid| resolve_ui_text(&uistr, mid, "");
    let book = Book::load(data, &npcs, &jobs, &world, text, &names);

    Ok(LoadedCatalog {
        items,
        item_tables,
        release_years,
        monsters,
        maps,
        skills,
        npcs,
        jobs,
        titles,
        quests,
        world,
        book,
        potentials,
        level_exp,
        dnt_count,
        uistring_count: uistr.len(),
        load_ms: t0.elapsed().as_millis(),
    })
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::models::{CashTab, ItemFineCategory};

    #[test]
    fn strips_dn_color_tags_and_interpolates_params() {
        let mut map = HashMap::new();
        map.insert(100, "#y{0}的#r神秘之剑#w\\n第二行说明".to_string());
        map.insert(200, "强化".to_string());
        let resolved = resolve_ui_text(&map, 100, "{200}");
        assert_eq!(resolved, "强化的神秘之剑\n第二行说明");
    }

    #[test]
    fn normalizes_dn_release_and_limit_dates() {
        assert_eq!(
            normalize_dn_date("2013-07-17").as_deref(),
            Some("2013-07-17")
        );
        assert_eq!(
            normalize_dn_date("22013-01-01").as_deref(),
            Some("2013-01-01")
        );
        assert_eq!(normalize_dn_date("07/26/11").as_deref(), Some("2011-07-26"));
        assert_eq!(normalize_dn_date("0"), None);
        assert_eq!(normalize_dn_date(""), None);
    }

    #[test]
    fn client_and_gameres_give_the_same_catalog() {
        let (Ok(gameres), Ok(client)) = (
            std::env::var("IRINE_GAMERES"),
            std::env::var("IRINE_CLIENT"),
        ) else {
            println!("skipped: set IRINE_GAMERES and IRINE_CLIENT");
            return;
        };
        let folder = GameData::open_folder(gameres.as_ref()).unwrap();
        let client = GameData::open_client(client.as_ref()).unwrap();
        let (a, b) = (
            load_catalog(&folder).unwrap(),
            load_catalog(&client).unwrap(),
        );
        println!("GameRes {} ms, client {} ms", a.load_ms, b.load_ms);
        assert_eq!(
            (a.dnt_count, a.uistring_count),
            (b.dnt_count, b.uistring_count)
        );
        assert_eq!(format!("{:?}", a.items), format!("{:?}", b.items));
        assert_eq!(format!("{:?}", a.monsters), format!("{:?}", b.monsters));
        assert_eq!(format!("{:?}", a.skills), format!("{:?}", b.skills));
        assert_eq!(format!("{:?}", a.npcs), format!("{:?}", b.npcs));
        let differ = a
            .quests
            .iter()
            .zip(&b.quests)
            .filter(|(x, y)| x.name != y.name);
        let differ: Vec<_> = differ.map(|(x, y)| (&x.name, &y.name)).collect();
        println!("quest names that differ: {differ:?}");
        assert_eq!(a.quests.len(), b.quests.len());
    }

    #[test]
    fn loads_full_cap60_gameres_when_present() {
        let gameres = std::env::var_os("IRINE_GAMERES")
            .map(std::path::PathBuf::from)
            .unwrap_or_else(|| "../../env/GameRes".into());
        let gameres = gameres.as_path();
        if !gameres.is_dir() {
            return;
        }
        let data = GameData::open_folder(gameres).expect("failed to open GameRes");
        let cat = load_catalog(&data).expect("failed to load Cap 60 GameRes catalog");
        let dated_items = cat
            .items
            .iter()
            .filter(|it| !it.release_date.is_empty())
            .count();
        let limited_items = cat
            .items
            .iter()
            .filter(|it| !it.limit_sale_window.is_empty())
            .count();
        println!(
            "Loaded {} items ({} with release_date, {} with limit window, years={:?}), {} monsters, {} maps, {} skills, {} npcs, {} jobs, {} titles, {} quests ({} DNTs, {} UIStrings) in {}ms",
            cat.items.len(),
            dated_items,
            limited_items,
            cat.release_years,
            cat.monsters.len(),
            cat.maps.len(),
            cat.skills.len(),
            cat.npcs.len(),
            cat.jobs.len(),
            cat.titles.len(),
            cat.quests.len(),
            cat.dnt_count,
            cat.uistring_count,
            cat.load_ms
        );
        assert!(cat.items.len() >= 30_000);
        assert!(
            dated_items >= 5_000,
            "expected thousands of cash items with release dates"
        );
        assert!(
            limited_items >= 500,
            "expected limited-sale cash items from cashlimittable.dnt"
        );
        assert!(!cat.release_years.is_empty());
        assert!(cat.monsters.len() >= 2_000);
        assert!(cat.maps.len() >= 500);
        assert!(cat.skills.len() >= 1_000);
        assert!(cat.npcs.len() >= 800);
        assert!(cat.jobs.len() >= 30);
        assert!(cat.titles.len() >= 1_000);
        assert!(cat.quests.len() >= 2_000);
        assert!(
            cat.items
                .iter()
                .any(|it| it.fine_category == ItemFineCategory::Wing),
            "expected wings classified via partstable_cash.dnt"
        );
        assert!(
            cat.items
                .iter()
                .any(|it| it.fine_category == ItemFineCategory::Tail),
            "expected tails classified via partstable_cash.dnt"
        );
        assert!(
            cat.items
                .iter()
                .any(|it| it.fine_category == ItemFineCategory::Fairy),
            "expected fairies classified via partstable_cash.dnt"
        );
        assert!(
            cat.items
                .iter()
                .any(|it| it.sub_slot == Some(ItemSubSlot::Sword)),
            "expected swords classified via weapontable.dnt"
        );

        assert_eq!(cat.quests[0].name, "失踪的少女Ⅰ");
        let broken = cat
            .quests
            .iter()
            .filter(|q| q.name.contains('\u{FFFD}'))
            .count();
        assert_eq!(broken, 0, "unreadable quest names");

        // Level edits must also store the matching experience.
        assert_eq!(cat.exp_for_level(1, 1), Some(0));
        assert_eq!(cat.exp_for_level(1, 60), Some(218_318_601));
        assert_eq!(cat.exp_for_level(23, 60), Some(218_318_601));

        // Mailed gear carries the table durability and one of its own options.
        let sword = cat
            .items
            .iter()
            .find(|it| it.item_type == 0 && it.durability == 24_000 && cat.option_is_random(it))
            .expect("no weapon with durability and options");
        for roll in [0, 1, 12_345, u32::MAX] {
            let option = cat.roll_option(sword, roll) as usize;
            assert!((1..=cat.option_count(sword)).contains(&option));
        }
        println!(
            "most options on one item: {:?}",
            cat.items.iter().map(|it| cat.option_count(it)).max()
        );

        // Mailed items start with the bind state the server gives them.
        let binding = |id: i32| {
            let it = cat.items.iter().find(|it| it.id == id);
            let b = it.unwrap_or_else(|| panic!("item {id} missing")).binding;
            (b.bound, b.seal_count)
        };
        assert_eq!(binding(1_073_756_550), (true, 5), "cash EXP book");
        assert_eq!(binding(1_073_741_952), (true, 5), "cash costume");
        assert_eq!(binding(1_078_591_616), (true, 2), "tradable cash weapon");
        assert_eq!(binding(300_151), (true, 0), "gear bound on pickup");
        assert_eq!(binding(287_971_712), (false, 7), "sealed gear");
        assert_eq!(binding(336_617_728), (false, 0), "free material");
        assert!(
            cat.items.iter().all(|it| !it.is_cash || it.binding.bound),
            "an unbound cash item cannot be unsealed in the cash bag"
        );

        // Delivery page and guild tooltip placeholders.
        let guild_gem = cat
            .items
            .iter()
            .find(|it| it.id == 536_871_251)
            .expect("guild perk tooltip item missing");
        assert_eq!(guild_gem.bag_tab, BagTab::Cash(CashTab::Consumable));
        assert!(guild_gem.guild_placeholder);
        let placeholders = cat.items.iter().filter(|it| it.guild_placeholder).count();
        assert!(
            (100..500).contains(&placeholders),
            "unexpected number of guild placeholders: {placeholders}"
        );
        for tab in [
            BagTab::Normal,
            BagTab::Quest,
            BagTab::Companion,
            BagTab::Cash(CashTab::Costume),
            BagTab::Cash(CashTab::Consumable),
            BagTab::Cash(CashTab::Functional),
            BagTab::Cash(CashTab::Etc),
        ] {
            let n = cat.items.iter().filter(|it| it.bag_tab == tab).count();
            println!("{}: {}", tab.label(), n);
            assert!(n > 0, "no item goes to {}", tab.label());
        }
        println!(
            "guild placeholders: {placeholders}, removed at login: {}",
            cat.items.iter().filter(|it| it.removed_at_login).count()
        );

        // Imported v739 split tables must join exactly like the native ones.
        let ext = gameres.join("resource/ext");
        let v739: Vec<&GameItem> = cat
            .items
            .iter()
            .filter(|it| it.source_table.eq_ignore_ascii_case("itemtable_v739.dnt"))
            .collect();
        if ext.join("itemtable_v739.dnt").is_file() {
            assert!(
                !v739.is_empty(),
                "itemtable_v739.dnt present but no items loaded"
            );
            assert!(
                cat.item_tables
                    .iter()
                    .any(|t| t.eq_ignore_ascii_case("itemtable_v739.dnt")),
                "itemtable_v739.dnt must be selectable in the table filter"
            );
            let named = v739
                .iter()
                .filter(|it| !it.name.starts_with("Item #") && !it.name.contains("[MID:"))
                .count();
            assert!(
                named * 100 >= v739.len() * 99,
                "v739 names unresolved: {named}/{}",
                v739.len()
            );
        }
        if ext.join("partstable_v739.dnt").is_file() && ext.join("weapontable_v739.dnt").is_file() {
            for it in v739.iter().filter(|it| matches!(it.item_type, 0 | 1)) {
                assert!(it.sub_slot.is_some(), "v739 item {} has no slot", it.id);
                assert_ne!(
                    it.fine_category,
                    ItemFineCategory::MaterialEtc,
                    "v739 item {} fell back to the generic category",
                    it.id
                );
            }
        }
        if ext.join("cashcommodity_v739.dnt").is_file() {
            let priced = v739
                .iter()
                .filter(|it| it.cash_sn > 0 && it.cash_price > 0)
                .count();
            assert!(
                priced * 4 >= v739.len(),
                "v739 shop rows not joined: {priced}/{}",
                v739.len()
            );
        }
    }
}
