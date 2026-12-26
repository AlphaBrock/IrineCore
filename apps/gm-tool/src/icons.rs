//! Item, skill, job and NPC pictures read straight from the game client's `*.pak` archives.
//!
//! `_IconImageIndex` addresses `ItemIconNN.dds` and `SkillIconNN.dds` atlases exactly like the client
//! does in `CDnSlotButton::GetIconTexture`: 200 icons per sheet, 50x50 pixels each, sheet number
//! `index / 200 + 1`. `_JobIcon` counts 55x55 cells of `JobIcon_Main.dds` (`CDnJobIconStatic`).
//! NPCs have no icon column; their dialogue portrait is found by the name of their dialogue file.
//! Zone pictures are `mapdata/grid/<map>/<map>_map.dds` or the smaller `<map>.dds`, cut like `CDnZoneMapDlg` cuts them, and doors
//! have a picture in `dungeonimage`.
//! Only the archive tables are read up front; one atlas is inflated the first time an icon on it is shown.

use crate::game_files::{PakEntry, client_dirs, list_paks, scan_pak};
use anyhow::{Context, Result, bail, ensure};
use gpui_kit::RenderImage;
use image::imageops::FilterType;
use std::collections::HashMap;
use std::path::{Path, PathBuf};
use std::sync::Arc;

const ICONS_PER_SHEET: i32 = 200;
const ICON_PX: usize = 50;
const JOB_ICON_PX: usize = 55;
/// Head and shoulders inside a 256x128 portrait: left, top, side.
const PORTRAIT_CROP: (usize, usize, usize) = (60, 2, 108);
/// Atlases are 512 KiB inflated; anything far above that is a damaged table entry.
const MAX_SHEET_BYTES: usize = 32 << 20;
const MAX_CACHED_SHEETS: usize = 48;
/// The part of a door picture without its black edges: left, top, width, height.
const DOOR_ART: [i32; 4] = [0, 44, 1024, 352];
/// Its middle in the shape of a list picture, and how much smaller that is drawn.
const DOOR_THUMB: [i32; 4] = [208, 56, 608, 340];
const THUMB_SCALE: usize = 4;
/// Empty border around a zone, as a fraction of its texture.
const ZONE_MARGIN: usize = 24;
/// Rows and columns with less than this fraction of visible pixels hold only specks.
const ZONE_SPECKS: usize = 128;
const MAX_CACHED_ICONS: usize = 1500;

/// One picture the UI can ask for.
#[derive(Debug, Clone, PartialEq, Eq, Hash, PartialOrd, Ord)]
pub enum IconId {
    /// `_IconImageIndex` of an item table.
    Item(i32),
    /// `_IconImageIndex` of a skill table.
    Skill(i32),
    /// `_JobIcon` of the job table.
    Job(i32),
    /// `_TalkFile` of the NPC table.
    Npc(Arc<str>),
    /// Portrait by its lower-case file stem.
    Portrait(Arc<str>),
    /// Zone map; the lower-case folder below `mapdata/grid`.
    Zone(Arc<str>),
    /// Wide picture of a dungeon door; its lower-case file stem.
    Door(Arc<str>),
    DoorThumb(Arc<str>),
}

/// One texture file that holds pictures.
#[derive(Debug, Clone, PartialEq, Eq, Hash, PartialOrd, Ord)]
pub enum SheetKey {
    Item(i32),
    Skill(i32),
    Job,
    /// File name without extension, lower case.
    Portrait(Arc<str>),
    Zone(Arc<str>),
    /// The minimap picture, for the few zones without a large one.
    SmallZone(Arc<str>),
    Door(Arc<str>),
}

/// Square cell of a texture.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
enum Cell {
    /// Position in a grid of cells with this side.
    Slot(usize, usize),
    /// Left, top, side.
    At(usize, usize, usize),
    /// Left, top, width, height, and the factor to shrink it by.
    Area([i32; 4], usize),
    /// Square around everything that is not transparent.
    Visible,
}

/// Same character, different spelling: dialogue file name -> portrait file.
const PORTRAIT_ALIASES: &[(&str, &str)] = &[
    ("acamedic_jasmin", "qn_npc_academic_jasmine"),
    ("adventure_alonzo", "qn_npc_master_alonzo"),
    ("adventurer_guildmaster_decud", "qn_master_decud"),
    ("adventurer_guildmaster_gunter", "qn_npc_master_gunter"),
    ("adventurer_guildmaster_hose", "qn_npc_master_jose"),
    ("adventurer_wilber", "qn_npc_adventure_wilber"),
    ("apocal_kevin", "qn_crew_kevin"),
    ("archer_master_adellin", "qn_npc_archer_adellin"),
    ("archer_master_diana", "qn_npc_archer_diana"),
    ("archer_master_ishilien", "qn_npc_archer_ishilien"),
    ("archer_zenya", "qn_npc_lotus_archerzenya"),
    ("auction_manger_duwen", "qn_duwen"),
    ("auction_manger_scrooge", "qn_scrooge"),
    ("auction_manger_shylock", "qn_shylock"),
    ("book_doctor", "qn_npc_bookdoc"),
    ("cleric_cedric", "qn_npc_cl_fallen_cedric"),
    ("cleric_jake", "qn_jake"),
    ("cleric_master_enoc", "qn_npc_cl_master_enoc"),
    ("cleric_master_germain", "qn_npc_cl_master_germain"),
    ("cleric_tomas", "qn_cl_tomas"),
    ("cleric_yohan", "qn_npc_lotus_yohan"),
    ("darkelf_teleju", "qn_teleju"),
    ("deathknight", "qn_npc_death_knight"),
    ("dream_chandler", "qn_npc_warrior_chandler"),
    ("dream_harold", "qn_elder_harold"),
    ("dream_lily", "qn_lily"),
    ("dream_rose", "qn_rose"),
    ("dream_velskud", "qn_npc_velskud"),
    ("eclair", "qn_npc_eclairer"),
    ("elf_guard_basha", "qn_npc_basha"),
    ("elite_soldier", "qn_npc_elite_soilder"),
    ("enoc", "qn_npc_cl_master_enoc"),
    ("event_ranger_fugus", "qn_ranger_fugus"),
    ("general_duglars", "qn_npc_genaral_duglas"),
    ("geraint_wounded", "qn_npc_geraint"),
    ("gereint", "qn_npc_geraint"),
    ("gereint_kid", "qn_npc_geraint_kid"),
    ("goblin_grandfather", "qn_npc_goblin_grandfa"),
    ("guard_pesent_dalcy", "qn_npc_guard_dalcy"),
    ("idol_harori", "qn_npc_idol_haloli"),
    ("item_destroy", "qn_npc_itemdissolution"),
    ("jasmin", "qn_npc_academic_jasmine"),
    ("kidnaped_trader_dorin", "qn_blacksmith_dorin"),
    ("littlegirl_daisy", "qn_npc_daisy"),
    ("mailbox", "qn_npc_postbox"),
    ("night_kasius", "qn_npc_king_casius"),
    ("pilot_hank", "qn_npc_pilothank"),
    ("plane_ticketer_arnene", "qn_npc_woman_tiketer_arnene"),
    ("plane_ticketer_sorene", "qn_npc_woman_tiketer_sorene"),
    ("prairie_prison", "qn_npc_prairietown_man_prison"),
    ("priest_leonardo", "qn_cl_leonardo"),
    ("rambert", "qn_npc_warrior_lambert"),
    ("saruhigedug", "qn_npc_saruhige"),
    ("scholar_bailey", "qn_npc_scholar_baily"),
    ("sleeping_rose", "qn_rose"),
    ("soceress_master_stella", "qn_npc_soceressstella"),
    ("soceress_master_tiana", "qn_npc_soceresstiana"),
    ("soceress_tamara", "qn_npc_soceresstamara"),
    ("sorceress_karakule", "qn_npc_karakule"),
    ("sorceress_master_cynthia", "qn_soceresscynthia"),
    ("sorceress_tara", "qn_soceresstara"),
    ("sorceress_yullia", "qn_npc_soceressyulliaprison"),
    ("tei", "qn_boy_tei"),
    ("teramai", "qn_cleric_teramai"),
    ("trader_dolis", "qn_npc_woman_trader_doris"),
    ("trader_dorin", "qn_blacksmith_dorin"),
    ("trader_lucita", "qn_npc_lucita"),
    ("trader_may", "qn_npc_woman_trader_may"),
    ("trainer_lindsay", "qn_animal trainer_lindsay"),
    ("velskud_injured_wing", "qn_npc_velskud"),
    ("wanderer_elf_riana", "qn_npc_elf_riana"),
    ("warehouse_champa", "qn_npc_lotus_champa"),
    ("warrior_fedro", "qn_npc_lotus_warriorfedro"),
    ("warrior_master_chandler", "qn_npc_warrior_chandler"),
    ("warrior_master_dunken", "qn_npc_warrior_dunken"),
    ("warrior_master_herman", "qn_npc_warrior_herman"),
    ("warrior_master_lodrigo", "qn_npc_warrior_lodrigo"),
    ("whilerose_lena", "qn_npc_white-rose_lena"),
    ("whilerose_lena_willdon", "qn_npc_white-rose_lena"),
    ("whiterose_lena_blackm", "qn_npc_white-rose_lena"),
    ("wisp_kevin", "qn_crew_kevin"),
    ("young_scholar_starshy", "qn_npc_scholar_starshy"),
    ("yuvenciel", "qn_npc_yubaensiael"),
];

/// Where every picture file of one client folder lives.
#[derive(Debug)]
pub struct IconIndex {
    pub client_dir: PathBuf,
    sheets: HashMap<SheetKey, PakEntry>,
}

impl IconIndex {
    pub fn sheet_count(&self) -> usize {
        self.sheets.len()
    }

    pub fn sheet(&self, key: &SheetKey) -> Option<&PakEntry> {
        self.sheets.get(key)
    }

    /// Portrait of the NPC that uses this dialogue file, e.g. `n001_elder_harold.xml`.
    fn portrait(&self, talk_file: &str) -> Option<SheetKey> {
        let file = talk_file.to_ascii_lowercase();
        let name = file.strip_suffix(".xml").unwrap_or(&file);
        let name = match name.split_once('_') {
            Some((no, rest))
                if no.len() > 1
                    && no.starts_with('n')
                    && no[1..].bytes().all(|b| b.is_ascii_digit()) =>
            {
                rest
            }
            _ => name,
        };
        if name.is_empty() {
            return None;
        }
        let alias = PORTRAIT_ALIASES
            .iter()
            .find(|(from, _)| *from == name)
            .map(|(_, to)| to.to_string());
        ["qn_npc_", "qn_", "qm_"]
            .iter()
            .map(|prefix| format!("{prefix}{name}"))
            .chain(alias)
            .map(|stem| SheetKey::Portrait(stem.into()))
            .find(|key| self.sheets.contains_key(key))
    }

    fn locate(&self, icon: &IconId) -> Option<(SheetKey, Cell)> {
        let atlas = |index: i32| {
            (index >= 0).then(|| {
                (
                    index / ICONS_PER_SHEET + 1,
                    Cell::Slot((index % ICONS_PER_SHEET) as usize, ICON_PX),
                )
            })
        };
        match icon {
            IconId::Item(index) => atlas(*index).map(|(no, cell)| (SheetKey::Item(no), cell)),
            IconId::Skill(index) => atlas(*index).map(|(no, cell)| (SheetKey::Skill(no), cell)),
            IconId::Job(index) => {
                let slot = usize::try_from(*index).ok()?;
                Some((SheetKey::Job, Cell::Slot(slot, JOB_ICON_PX)))
            }
            IconId::Npc(talk_file) => {
                let (x, y, side) = PORTRAIT_CROP;
                Some((self.portrait(talk_file)?, Cell::At(x, y, side)))
            }
            IconId::Portrait(stem) => {
                let (x, y, side) = PORTRAIT_CROP;
                Some((SheetKey::Portrait(stem.clone()), Cell::At(x, y, side)))
            }
            IconId::Zone(grid) => [SheetKey::Zone, SheetKey::SmallZone]
                .map(|size| size(grid.clone()))
                .into_iter()
                .find(|key| self.sheets.contains_key(key))
                .map(|key| (key, Cell::Visible)),
            IconId::Door(stem) => Some((SheetKey::Door(stem.clone()), Cell::Area(DOOR_ART, 1))),
            IconId::DoorThumb(stem) => Some((
                SheetKey::Door(stem.clone()),
                Cell::Area(DOOR_THUMB, THUMB_SCALE),
            )),
        }
    }

    /// Scans all archives of `client_dir`. The first archive in name order wins, as in `CEtFileSystem`.
    pub fn open(client_dir: &Path) -> Result<Self> {
        let mut sheets = HashMap::new();
        for pak in list_paks(client_dir)? {
            // One unreadable archive must not hide the icons of the others.
            for (key, sheet) in scan_pak(&pak, MAX_SHEET_BYTES, sheet_key_of).unwrap_or_default() {
                sheets.entry(key).or_insert(sheet);
            }
        }
        ensure!(
            !sheets.is_empty(),
            "{} 的 pak 中没有可读取的 ItemIcon 图集（官方加密客户端不支持）",
            client_dir.display()
        );
        Ok(Self {
            client_dir: client_dir.to_path_buf(),
            sheets,
        })
    }

    /// Uses the configured folder, or searches this computer when it is empty or does not work.
    pub fn open_configured(configured: &str) -> Result<Self> {
        let configured = configured.trim();
        if !configured.is_empty()
            && let Ok(index) = Self::open(Path::new(configured))
        {
            return Ok(index);
        }
        client_dirs()
            .iter()
            .find_map(|dir| Self::open(dir).ok())
            .context("这台电脑上没有找到游戏客户端")
    }
}

/// `path` is lower-case with forward slashes.
fn sheet_key_of(path: &str) -> Option<SheetKey> {
    let (dir, file) = path.rsplit_once('/')?;
    let stem = file.strip_suffix(".dds")?;
    let number = |prefix: &str| -> Option<i32> {
        let digits = stem.strip_prefix(prefix)?;
        if !digits.bytes().all(|b| b.is_ascii_digit()) {
            return None;
        }
        digits.parse().ok()
    };
    if let Some(no) = number("itemicon") {
        return Some(SheetKey::Item(no));
    }
    if let Some(no) = number("skillicon") {
        return Some(SheetKey::Skill(no));
    }
    if stem == "jobicon_main" {
        return Some(SheetKey::Job);
    }
    if let Some(grid) = dir.strip_prefix("mapdata/grid/") {
        return if stem == grid {
            Some(SheetKey::SmallZone(grid.into()))
        } else {
            (stem.strip_suffix("_map") == Some(grid)).then(|| SheetKey::Zone(grid.into()))
        };
    }
    if dir.ends_with("dungeonimage") {
        return Some(SheetKey::Door(stem.into()));
    }
    (dir.ends_with("npcimage") && (stem.starts_with("qn_") || stem.starts_with("qm_")))
        .then(|| SheetKey::Portrait(stem.into()))
}

fn u32_at(b: &[u8], at: usize) -> u32 {
    u32::from_le_bytes([b[at], b[at + 1], b[at + 2], b[at + 3]])
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
enum Format {
    Dxt1,
    Dxt3,
    Dxt5,
}

impl Format {
    fn block_len(self) -> usize {
        if self == Self::Dxt1 { 8 } else { 16 }
    }
}

/// One inflated texture.
pub struct Sheet {
    width: usize,
    height: usize,
    format: Format,
    blocks: Vec<u8>,
}

impl Sheet {
    pub fn load(src: &PakEntry) -> Result<Self> {
        Self::from_dds(src.read()?)
    }

    fn from_dds(mut dds: Vec<u8>) -> Result<Self> {
        ensure!(
            dds.len() > 128 && dds.starts_with(b"DDS "),
            "not a DDS file"
        );
        let height = u32_at(&dds, 12) as usize;
        let width = u32_at(&dds, 16) as usize;
        let format = match &dds[84..88] {
            b"DXT5" => Format::Dxt5,
            b"DXT3" => Format::Dxt3,
            b"DXT1" => Format::Dxt1,
            other => bail!(
                "unsupported DDS format {:?}",
                String::from_utf8_lossy(other)
            ),
        };
        ensure!(
            (ICON_PX..=8192).contains(&width) && (ICON_PX..=8192).contains(&height),
            "unexpected atlas size {width}x{height}"
        );
        dds.drain(..128);
        ensure!(
            dds.len() >= width.div_ceil(4) * height.div_ceil(4) * format.block_len(),
            "truncated DDS data"
        );
        Ok(Self {
            width,
            height,
            format,
            blocks: dds,
        })
    }

    /// Straight-alpha BGRA pixels of an area. Parts outside the texture stay transparent.
    fn area_bgra(&self, [x0, y0, w, h]: [i32; 4]) -> Option<Vec<u8>> {
        let mut out = vec![0u8; w as usize * h as usize * 4];
        let len = self.format.block_len();
        let (x1, y1) = (
            (x0 + w).min(self.width as i32),
            (y0 + h).min(self.height as i32),
        );
        for by in y0.max(0) / 4..(y1 + 3) / 4 {
            for bx in x0.max(0) / 4..(x1 + 3) / 4 {
                let at = (by as usize * self.width.div_ceil(4) + bx as usize) * len;
                let px = decode_block(self.blocks.get(at..at + len)?, self.format);
                for (i, c) in px.iter().enumerate() {
                    let (x, y) = (bx * 4 + i as i32 % 4, by * 4 + i as i32 / 4);
                    if (x0..x1).contains(&x) && (y0..y1).contains(&y) {
                        let o = ((y - y0) * w + x - x0) as usize * 4;
                        out[o..o + 4].copy_from_slice(c);
                    }
                }
            }
        }
        Some(out)
    }

    /// Pixels of one icon, or `None` when the slot is outside the atlas or empty.
    fn icon_bgra(&self, cell: Cell) -> Option<(usize, Vec<u8>)> {
        let (x0, y0, side) = match cell {
            Cell::Slot(slot, side) => {
                let cols = (self.width / side).max(1);
                (slot % cols * side, slot / cols * side, side)
            }
            Cell::At(x, y, side) => (x, y, side),
            Cell::Area(..) | Cell::Visible => return None,
        };
        if x0 + side > self.width || y0 + side > self.height {
            return None;
        }
        let out = self.area_bgra([x0 as i32, y0 as i32, side as i32, side as i32])?;
        out.chunks_exact(4)
            .any(|p| p[3] != 0)
            .then_some((side, out))
    }

    /// Centred square with everything visible, like `CDnZoneMapDlg` shows it. Unlike there, stray
    /// pixels do not count: they would make small zones tiny.
    fn visible_square(&self) -> Option<[i32; 4]> {
        let (width, height) = (self.width as i32, self.height as i32);
        let pixels = self.area_bgra([0, 0, width, height])?;
        let (mut columns, mut rows) = (vec![0; self.width], vec![0; self.height]);
        for (i, pixel) in pixels.chunks_exact(4).enumerate() {
            if pixel[3] > 10 {
                columns[i % self.width] += 1;
                rows[i / self.width] += 1;
            }
        }
        let bounds = |counts: &[usize]| {
            let filled = |count: &usize| *count >= self.width / ZONE_SPECKS;
            let first = counts.iter().position(filled)?;
            Some((first as i32, counts.iter().rposition(filled)? as i32))
        };
        let ((left, right), (top, bottom)) = (bounds(&columns)?, bounds(&rows)?);
        let side = (right - left).max(bottom - top) + 1 + 2 * (self.width / ZONE_MARGIN) as i32;
        Some([
            (left + right + 1 - side) / 2,
            (top + bottom + 1 - side) / 2,
            side,
            side,
        ])
    }

    /// Part of the texture that a cell covers: left, top, width and height as shares of it.
    fn crop(&self, area: [i32; 4]) -> [f32; 4] {
        let (width, height) = (self.width as f32, self.height as f32);
        [
            area[0] as f32 / width,
            area[1] as f32 / height,
            area[2] as f32 / width,
            area[3] as f32 / height,
        ]
    }

    fn icon(&self, cell: Cell) -> Option<Arc<RenderImage>> {
        let (area, shrink) = match cell {
            Cell::Area(area, shrink) => (area, shrink),
            Cell::Visible => (self.visible_square()?, 1),
            _ => {
                let (side, pixels) = self.icon_bgra(cell)?;
                return picture(side, side, pixels);
            }
        };
        let (width, height) = (area[2] as usize, area[3] as usize);
        let pixels = self.area_bgra(area)?;
        if shrink == 1 {
            return picture(width, height, pixels);
        }
        // Door pictures have no alpha, so plain averages are right.
        let (small_w, small_h) = (width / shrink, height / shrink);
        let mut small = Vec::with_capacity(small_w * small_h * 4);
        for y in 0..small_h {
            for x in 0..small_w {
                for channel in 0..4 {
                    let sum: usize = (0..shrink * shrink)
                        .map(|i| {
                            let (px, py) = (x * shrink + i % shrink, y * shrink + i / shrink);
                            pixels[(py * width + px) * 4 + channel] as usize
                        })
                        .sum();
                    small.push((sum / (shrink * shrink)) as u8);
                }
            }
        }
        picture(small_w, small_h, small)
    }
}

fn picture(width: usize, height: usize, pixels: Vec<u8>) -> Option<Arc<RenderImage>> {
    let buf = image::RgbaImage::from_raw(width as u32, height as u32, pixels)?;
    Some(Arc::new(RenderImage::new(vec![image::Frame::new(buf)])))
}

/// Enlarges a decoded icon by a whole factor, either smoothly or with hard pixel edges.
pub fn enlarge(icon: &RenderImage, factor: u32, sharp: bool) -> Option<Arc<RenderImage>> {
    let size = icon.size(0);
    let (w, h) = (size.width.0 as u32, size.height.0 as u32);
    let bytes = icon.as_bytes(0)?;
    let out = if sharp {
        let src = image::RgbaImage::from_raw(w, h, bytes.to_vec())?;
        image::imageops::resize(&src, w * factor, h * factor, FilterType::Nearest)
    } else {
        // Filter premultiplied colors, or transparent pixels would bleed into the edges.
        // `image` clamps float channels to 0..=1.
        let premultiplied = bytes
            .chunks_exact(4)
            .flat_map(|p| {
                let a = p[3] as f32 / 255.;
                [
                    p[0] as f32 / 255. * a,
                    p[1] as f32 / 255. * a,
                    p[2] as f32 / 255. * a,
                    a,
                ]
            })
            .collect();
        let src = image::ImageBuffer::<image::Rgba<f32>, Vec<f32>>::from_raw(w, h, premultiplied)?;
        let big = image::imageops::resize(&src, w * factor, h * factor, FilterType::CatmullRom);
        image::RgbaImage::from_fn(w * factor, h * factor, |x, y| {
            let [b, g, r, a] = big.get_pixel(x, y).0;
            if a <= 0. {
                return image::Rgba([0; 4]);
            }
            image::Rgba([b / a, g / a, r / a, a].map(|v| (v * 255.).round().clamp(0., 255.) as u8))
        })
    };
    Some(Arc::new(RenderImage::new(vec![image::Frame::new(out)])))
}

/// Decodes one 4x4 block into BGRA.
fn decode_block(b: &[u8], format: Format) -> [[u8; 4]; 16] {
    if format == Format::Dxt1 {
        // The same colors without an alpha part. The game uses no transparent DXT1 pixels.
        let mut with_alpha = [0xff; 16];
        with_alpha[8..].copy_from_slice(b);
        return decode_block(&with_alpha, Format::Dxt3);
    }
    let dxt5 = format == Format::Dxt5;
    let c0 = u16::from_le_bytes([b[8], b[9]]);
    let c1 = u16::from_le_bytes([b[10], b[11]]);
    let bgr = |c: u16| {
        let (r, g, b) = (c >> 11, c >> 5 & 0x3f, c & 0x1f);
        [
            (b << 3 | b >> 2) as u8,
            (g << 2 | g >> 4) as u8,
            (r << 3 | r >> 2) as u8,
        ]
    };
    let (p0, p1) = (bgr(c0), bgr(c1));
    let mix = |wa: u16, wb: u16| {
        std::array::from_fn(|i| ((p0[i] as u16 * wa + p1[i] as u16 * wb) / 3) as u8)
    };
    let palette: [[u8; 3]; 4] = [p0, p1, mix(2, 1), mix(1, 2)];
    let color_bits = u32_at(b, 12);
    let alpha_bits = u64::from_le_bytes([b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7]]);
    let (a0, a1) = (b[0] as u16, b[1] as u16);

    std::array::from_fn(|i| {
        let alpha = if dxt5 {
            match (alpha_bits >> (16 + 3 * i) & 7) as u16 {
                0 => a0,
                1 => a1,
                n if a0 > a1 => ((8 - n) * a0 + (n - 1) * a1) / 7,
                6 => 0,
                7 => 255,
                n => ((6 - n) * a0 + (n - 1) * a1) / 5,
            }
        } else {
            (alpha_bits >> (4 * i) & 0xf) as u16 * 17
        };
        let [b, g, r] = palette[(color_bits >> (2 * i) & 3) as usize];
        [b, g, r, alpha as u8]
    })
}

enum SheetState {
    Loading,
    Ready(Arc<Sheet>, u64),
    Failed,
}

/// What the UI should do for an icon it wants to paint.
pub enum IconLookup {
    Ready(Arc<RenderImage>),
    Missing,
    Pending,
    /// The caller must load this sheet and hand it to [`IconStore::sheet_loaded`].
    NeedsSheet(SheetKey, PakEntry),
}

/// Bounded cache of inflated atlases and decoded icons.
#[derive(Default)]
pub struct IconStore {
    index: Option<Arc<IconIndex>>,
    sheets: HashMap<SheetKey, SheetState>,
    icons: HashMap<IconId, (Option<Arc<RenderImage>>, u64)>,
    /// What part of its texture each zone picture shows.
    crops: HashMap<Arc<str>, [f32; 4]>,
    tick: u64,
    generation: u64,
}

impl IconStore {
    pub fn generation(&self) -> u64 {
        self.generation
    }

    /// Whether the client has a file for this picture.
    pub fn has(&self, icon: &IconId) -> bool {
        let index = self.index.as_ref();
        index.is_some_and(|index| {
            let found = index.locate(icon);
            found.is_some_and(|(key, _)| index.sheet(&key).is_some())
        })
    }

    /// Left, top, width and height of the shown part of a zone texture, once it is decoded.
    pub fn zone_crop(&self, grid: &str) -> Option<[f32; 4]> {
        self.crops.get(grid).copied()
    }

    /// Switches to another client folder; returns the images whose GPU copies must be released.
    pub fn set_index(&mut self, index: Option<Arc<IconIndex>>) -> Vec<Arc<RenderImage>> {
        self.index = index;
        self.generation += 1;
        self.sheets.clear();
        self.crops.clear();
        self.icons.drain().filter_map(|(_, (img, _))| img).collect()
    }

    pub fn lookup(&mut self, icon: &IconId) -> IconLookup {
        self.tick += 1;
        let tick = self.tick;
        if let Some((img, used)) = self.icons.get_mut(icon) {
            *used = tick;
            return img.clone().map_or(IconLookup::Missing, IconLookup::Ready);
        }
        let Some(index) = &self.index else {
            return IconLookup::Missing;
        };
        let Some((key, cell)) = index.locate(icon) else {
            return IconLookup::Missing;
        };
        match self.sheets.get_mut(&key) {
            Some(SheetState::Loading) => IconLookup::Pending,
            Some(SheetState::Failed) => IconLookup::Missing,
            Some(SheetState::Ready(sheet, used)) => {
                *used = tick;
                let img = sheet.icon(cell);
                if let IconId::Zone(grid) = icon
                    && let Some(area) = sheet.visible_square()
                {
                    self.crops.insert(grid.clone(), sheet.crop(area));
                }
                self.icons.insert(icon.clone(), (img.clone(), tick));
                img.map_or(IconLookup::Missing, IconLookup::Ready)
            }
            None => match index.sheet(&key) {
                Some(src) => {
                    let src = src.clone();
                    self.sheets.insert(key.clone(), SheetState::Loading);
                    IconLookup::NeedsSheet(key, src)
                }
                None => IconLookup::Missing,
            },
        }
    }

    /// Stores a loaded atlas and trims both caches; returns the evicted images.
    pub fn sheet_loaded(
        &mut self,
        generation: u64,
        key: SheetKey,
        sheet: Result<Sheet>,
    ) -> Vec<Arc<RenderImage>> {
        if generation != self.generation {
            return Vec::new();
        }
        let state = match sheet {
            Ok(s) => SheetState::Ready(Arc::new(s), self.tick),
            Err(_) => SheetState::Failed,
        };
        self.sheets.insert(key, state);

        let mut ready: Vec<(u64, SheetKey)> = self
            .sheets
            .iter()
            .filter_map(|(k, s)| match s {
                SheetState::Ready(_, used) => Some((*used, k.clone())),
                _ => None,
            })
            .collect();
        if ready.len() > MAX_CACHED_SHEETS {
            ready.sort_unstable();
            for (_, k) in &ready[..ready.len() - MAX_CACHED_SHEETS] {
                self.sheets.remove(k);
            }
        }

        if self.icons.len() <= MAX_CACHED_ICONS {
            return Vec::new();
        }
        let mut by_age: Vec<(u64, IconId)> =
            self.icons.iter().map(|(k, v)| (v.1, k.clone())).collect();
        by_age.sort_unstable();
        by_age[..by_age.len() - MAX_CACHED_ICONS / 2]
            .iter()
            .filter_map(|(_, k)| self.icons.remove(k)?.0)
            .collect()
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn maps_icon_index_to_client_sheet_and_slot() {
        let index = index_with(&[]);
        let item = |index_no| index.locate(&IconId::Item(index_no));
        assert_eq!(item(0), Some((SheetKey::Item(1), Cell::Slot(0, 50))));
        assert_eq!(item(199), Some((SheetKey::Item(1), Cell::Slot(199, 50))));
        assert_eq!(item(22200), Some((SheetKey::Item(112), Cell::Slot(0, 50))));
        assert_eq!(
            item(2199854),
            Some((SheetKey::Item(11000), Cell::Slot(54, 50)))
        );
        assert_eq!(item(-1), None);
        assert_eq!(
            index.locate(&IconId::Skill(1210)),
            Some((SheetKey::Skill(7), Cell::Slot(10, 50)))
        );
        assert_eq!(
            index.locate(&IconId::Job(11)),
            Some((SheetKey::Job, Cell::Slot(11, 55)))
        );

        let key = sheet_key_of;
        assert_eq!(
            key("resource/ui/mainbar/itemicon01.dds"),
            Some(SheetKey::Item(1))
        );
        assert_eq!(
            key("resource/uitemplatetexture/itemicon11000.dds"),
            Some(SheetKey::Item(11000))
        );
        assert_eq!(key("resource/ui/itemicon_bg.dds"), None);
        assert_eq!(key("resource/ui/itemicon.dds"), None);
        assert_eq!(
            key("resource/ui/mainbar/skillicon02.dds"),
            Some(SheetKey::Skill(2))
        );
        // The `_b` sheets are the greyed-out versions.
        assert_eq!(key("resource/ui/mainbar/skillicon02_b.dds"), None);
        assert_eq!(
            key("resource/ui/mainbar/jobicon_main.dds"),
            Some(SheetKey::Job)
        );
        assert_eq!(
            key("resource/ui/npc/npcimage/qn_rose.dds"),
            Some(SheetKey::Portrait("qn_rose".into()))
        );
        assert_eq!(
            key("mapdata/grid/windforest/windforest_map.dds"),
            Some(SheetKey::Zone("windforest".into()))
        );
        assert_eq!(
            key("mapdata/grid/windforest/windforest.dds"),
            Some(SheetKey::SmallZone("windforest".into()))
        );
        assert_eq!(
            key("resource/ui/dungeon/dungeonimage/potal1-1a.dds"),
            Some(SheetKey::Door("potal1-1a".into()))
        );
    }

    fn index_with(portraits: &[&str]) -> IconIndex {
        let sheet = PakEntry {
            pak: Path::new("").into(),
            offset: 0,
            packed_len: 0,
            len: 0,
        };
        IconIndex {
            client_dir: PathBuf::new(),
            sheets: portraits
                .iter()
                .map(|&p| (SheetKey::Portrait(p.into()), sheet.clone()))
                .collect(),
        }
    }

    #[test]
    fn finds_npc_portraits_by_dialogue_file() {
        let index = index_with(&["qn_elder_harold", "qn_npc_velskud", "qn_blacksmith_dorin"]);
        let portrait = |file| index.portrait(file);
        let found = |stem: &str| Some(SheetKey::Portrait(stem.into()));
        assert_eq!(portrait("n001_elder_harold.xml"), found("qn_elder_harold"));
        assert_eq!(portrait("N123_Velskud.xml"), found("qn_npc_velskud"));
        assert_eq!(
            portrait("n002_trader_dorin.xml"),
            found("qn_blacksmith_dorin")
        );
        assert_eq!(portrait("n900_light_pole.xml"), None);
        assert_eq!(portrait(""), None);
    }

    #[test]
    fn decodes_dxt_blocks_to_bgra() {
        // Alpha endpoints 255/0; every pixel uses alpha index 0 and color index 0 (pure red).
        let mut block = [0u8; 16];
        block[0] = 255;
        block[8..10].copy_from_slice(&0xf800u16.to_le_bytes());
        assert_eq!(decode_block(&block, Format::Dxt5), [[0, 0, 255, 255]; 16]);
        // Alpha index 1 on pixel 0, color index 1 (black) on pixel 0.
        block[2] = 1;
        block[12] = 1;
        let px = decode_block(&block, Format::Dxt5);
        assert_eq!(px[0], [0, 0, 0, 0]);
        assert_eq!(px[1], [0, 0, 255, 255]);
        // DXT1 is the color half alone, always opaque.
        let px = decode_block(&block[8..], Format::Dxt1);
        assert_eq!((px[0], px[1]), ([0, 0, 0, 255], [0, 0, 255, 255]));
        // DXT3 stores 4-bit alpha per pixel.
        let mut dxt3 = [0u8; 16];
        dxt3[0] = 0xf0;
        let px = decode_block(&dxt3, Format::Dxt3);
        assert_eq!((px[0][3], px[1][3]), (0, 255));
    }

    #[test]
    fn enlarges_icons_without_color_bleed() {
        // Left pixel opaque red (BGRA), right pixel transparent green.
        let buf = image::RgbaImage::from_raw(2, 1, vec![0, 0, 255, 255, 0, 255, 0, 0]).unwrap();
        let icon = RenderImage::new(vec![image::Frame::new(buf)]);
        for sharp in [true, false] {
            let big = enlarge(&icon, 4, sharp).unwrap();
            assert_eq!((big.size(0).width.0, big.size(0).height.0), (8, 4));
            let px: Vec<&[u8]> = big.as_bytes(0).unwrap().chunks_exact(4).collect();
            assert_eq!(px[0], [0, 0, 255, 255]);
            assert_eq!(px[7][3], 0);
            assert!(
                px.iter().all(|p| p[3] == 0 || p[1] == 0),
                "green bled into the icon"
            );
        }
    }

    #[test]
    fn reads_item_icons_when_client_present() {
        let gameres = std::env::var("IRINE_GAMERES").unwrap_or("../../env/GameRes".into());
        let client = std::env::var("IRINE_CLIENT").unwrap_or_default();
        let gameres = Path::new(&gameres);
        let Ok(index) = IconIndex::open_configured(&client) else {
            println!("skipped: no game client (set IRINE_CLIENT)");
            return;
        };
        if !gameres.is_dir() {
            println!("skipped: no GameRes (set IRINE_GAMERES)");
            return;
        }
        let data =
            crate::game_files::GameData::open_folder(gameres).expect("failed to open GameRes");
        let cat = crate::dnt::load_catalog(&data).expect("failed to load GameRes");
        let mut sheets: HashMap<SheetKey, Option<Sheet>> = HashMap::new();
        // (items, sheet missing, slot empty) per group: native, imported v739.
        let mut stats = [(0usize, 0usize, 0usize); 2];
        let mut missing = std::collections::BTreeMap::new();
        for it in &cat.items {
            let s = &mut stats[it.source_table.to_ascii_lowercase().contains("v739") as usize];
            s.0 += 1;
            let Some((key, cell)) = index.locate(&IconId::Item(it.icon_index)) else {
                s.1 += 1;
                continue;
            };
            let sheet = sheets.entry(key.clone()).or_insert_with(|| {
                index
                    .sheet(&key)
                    .map(|r| Sheet::load(r).expect("unreadable atlas"))
            });
            match sheet {
                None => {
                    s.1 += 1;
                    *missing.entry(key).or_insert(0usize) += 1;
                }
                Some(sheet) if sheet.icon_bgra(cell).is_none() => s.2 += 1,
                Some(_) => {}
            }
        }
        println!(
            "{} atlases; native (items, no sheet, empty slot) = {:?}, v739 = {:?}, missing sheets = {:?}",
            index.sheet_count(),
            stats[0],
            stats[1],
            missing
        );
        for (items, no_sheet, empty) in stats {
            assert!(
                (no_sheet + empty) * 20 <= items,
                "too many items without an icon"
            );
        }

        let shown = |icon: &IconId| {
            let Some((key, cell)) = index.locate(icon) else {
                return false;
            };
            let sheet = index
                .sheet(&key)
                .map(|r| Sheet::load(r).expect("unreadable picture"));
            sheet.is_some_and(|s| s.icon_bgra(cell).is_some())
        };
        for job in cat.jobs.iter().filter(|j| j.service) {
            let icon = job.icon.as_ref();
            assert!(icon.is_some_and(shown), "no badge for {}", job.name);
        }
        let skills: Vec<_> = cat.skills.iter().filter_map(|s| s.icon.as_ref()).collect();
        let blank = skills.iter().filter(|icon| !shown(icon)).count();
        println!(
            "{} skills, {} with an icon number, {blank} blank",
            cat.skills.len(),
            skills.len()
        );
        assert!(blank * 5 <= skills.len());
        let with_picture = cat.npcs.iter().filter(|n| shown(&n.icon())).count();
        println!("{with_picture} of {} NPCs have a portrait", cat.npcs.len());
        assert!(with_picture > 500);
    }
}
