//! Item, skill, job and NPC pictures read straight from the game client's `*.pak` archives.
//!
//! `_IconImageIndex` addresses `ItemIconNN.dds` and `SkillIconNN.dds` atlases exactly like the client
//! does in `CDnSlotButton::GetIconTexture`: 200 icons per sheet, 50x50 pixels each, sheet number
//! `index / 200 + 1`. `_JobIcon` counts 55x55 cells of `JobIcon_Main.dds` (`CDnJobIconStatic`).
//! NPCs have no icon column; their dialogue portrait is found by the name of their dialogue file.
//! Only the archive tables are read up front; one atlas is inflated the first time an icon on it is shown.

use anyhow::{Context, Result, bail, ensure};
use gpui_kit::RenderImage;
use image::imageops::FilterType;
use std::collections::{BTreeMap, HashMap};
use std::io::{Read, Seek, SeekFrom};
use std::path::{Path, PathBuf};
use std::sync::Arc;

const ICONS_PER_SHEET: i32 = 200;
const ICON_PX: usize = 50;
const JOB_ICON_PX: usize = 55;
/// Head and shoulders inside a 256x128 portrait: left, top, side.
const PORTRAIT_CROP: (usize, usize, usize) = (60, 2, 108);
const PAK_MAGIC: &[u8] = b"EyedentityGames Packing File";
const PAK_HEADER_LEN: usize = 272;
const PAK_ENTRY_LEN: usize = 316;
/// Atlases are 512 KiB inflated; anything far above that is a damaged table entry.
const MAX_SHEET_BYTES: usize = 32 << 20;
const MAX_CACHED_SHEETS: usize = 48;
const MAX_CACHED_ICONS: usize = 1500;

#[derive(Debug, Clone)]
pub struct SheetRef {
    pak: PathBuf,
    offset: u64,
    packed_len: usize,
    len: usize,
}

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
}

/// One texture file that holds pictures.
#[derive(Debug, Clone, PartialEq, Eq, Hash, PartialOrd, Ord)]
pub enum SheetKey {
    Item(i32),
    Skill(i32),
    Job,
    /// File name without extension, lower case.
    Portrait(Arc<str>),
}

/// Square cell of a texture.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
enum Cell {
    /// Position in a grid of cells with this side.
    Slot(usize, usize),
    /// Left, top, side.
    At(usize, usize, usize),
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
    sheets: HashMap<SheetKey, SheetRef>,
}

impl IconIndex {
    pub fn sheet_count(&self) -> usize {
        self.sheets.len()
    }

    pub fn sheet(&self, key: &SheetKey) -> Option<&SheetRef> {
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
        }
    }

    /// Scans all archives of `client_dir`. The first archive in name order wins, as in `CEtFileSystem`.
    pub fn open(client_dir: &Path) -> Result<Self> {
        let mut paks: Vec<PathBuf> = std::fs::read_dir(client_dir)
            .with_context(|| format!("无法读取客户端目录 {}", client_dir.display()))?
            .flatten()
            .map(|e| e.path())
            .filter(|p| p.extension().is_some_and(|e| e.eq_ignore_ascii_case("pak")))
            .collect();
        ensure!(
            !paks.is_empty(),
            "{} 下没有 .pak 文件",
            client_dir.display()
        );
        paks.sort_by_key(|p| p.file_name().map(|n| n.to_ascii_lowercase()));

        let mut sheets = HashMap::new();
        for pak in &paks {
            // One unreadable archive must not hide the icons of the others.
            for (key, sheet) in scan_pak(pak).unwrap_or_default() {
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

    /// Uses the configured folder, or searches near the tool when the setting is empty.
    pub fn open_configured(configured: &str) -> Result<Self> {
        let configured = configured.trim();
        if !configured.is_empty() {
            return Self::open(Path::new(configured));
        }
        candidate_client_dirs()
            .iter()
            .find_map(|dir| Self::open(dir).ok())
            .context("未找到游戏客户端，可在“连接设置 > 资源与外观”中填写客户端目录")
    }
}

fn sheet_key_of(entry_name: &[u8]) -> Option<SheetKey> {
    let name = String::from_utf8_lossy(entry_name).to_ascii_lowercase();
    let (dir, file) = name.rsplit_once(['\\', '/'])?;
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
    (dir.ends_with("npcimage") && (stem.starts_with("qn_") || stem.starts_with("qm_")))
        .then(|| SheetKey::Portrait(stem.into()))
}

fn u32_at(b: &[u8], at: usize) -> u32 {
    u32::from_le_bytes([b[at], b[at + 1], b[at + 2], b[at + 3]])
}

fn scan_pak(pak: &Path) -> Result<BTreeMap<SheetKey, SheetRef>> {
    let mut f = std::fs::File::open(pak)?;
    let file_len = f.metadata()?.len();
    let mut header = [0u8; PAK_HEADER_LEN];
    f.read_exact(&mut header)?;
    ensure!(header.starts_with(PAK_MAGIC), "not a Dragon Nest archive");
    let table_len = u32_at(&header, 260) as u64 * PAK_ENTRY_LEN as u64;
    ensure!(table_len <= file_len, "truncated archive");
    let table_at = match u32_at(&header, 264) as u64 {
        at if at != 0 && at + table_len <= file_len => at,
        _ => file_len - table_len,
    };
    f.seek(SeekFrom::Start(table_at))?;
    let mut table = vec![0u8; table_len as usize];
    f.read_exact(&mut table)?;

    let mut out = BTreeMap::new();
    for e in table.chunks_exact(PAK_ENTRY_LEN) {
        let name = &e[..256];
        let name = &name[..name.iter().position(|&b| b == 0).unwrap_or(name.len())];
        let Some(key) = sheet_key_of(name) else {
            continue;
        };
        let packed_len = u32_at(e, 256) as usize;
        let len = u32_at(e, 260) as usize;
        let offset = u32_at(e, 268) as u64;
        if packed_len < 2 || len == 0 || len > MAX_SHEET_BYTES || packed_len > MAX_SHEET_BYTES {
            continue;
        }
        // Encrypted entries do not start with a zlib header.
        let mut magic = [0u8; 2];
        f.seek(SeekFrom::Start(offset))?;
        f.read_exact(&mut magic)?;
        if magic[0] & 0x0f != 8 || u16::from_be_bytes(magic) % 31 != 0 {
            continue;
        }
        out.entry(key).or_insert(SheetRef {
            pak: pak.to_path_buf(),
            offset,
            packed_len,
            len,
        });
    }
    Ok(out)
}

/// Client folders up to two levels below any parent folder of the tool, nearest first.
fn candidate_client_dirs() -> Vec<PathBuf> {
    fn sub_dirs(dir: &Path) -> Vec<PathBuf> {
        let mut dirs: Vec<PathBuf> = std::fs::read_dir(dir)
            .into_iter()
            .flatten()
            .flatten()
            .filter(|e| e.file_type().is_ok_and(|t| t.is_dir()))
            .map(|e| e.path())
            .collect();
        dirs.sort();
        dirs
    }
    let home = std::env::var_os("USERPROFILE")
        .or_else(|| std::env::var_os("HOME"))
        .map(PathBuf::from);
    let mut out: Vec<PathBuf> = Vec::new();
    let mut push = |dir: &Path| {
        if dir.join("Resource00.pak").is_file() && !out.iter().any(|d| d == dir) {
            out.push(dir.to_path_buf());
        }
    };
    let starts = [
        std::env::current_exe()
            .ok()
            .and_then(|p| p.parent().map(Path::to_path_buf)),
        std::env::current_dir().ok(),
    ];
    for start in starts.into_iter().flatten() {
        for base in start.ancestors() {
            // Never sweep a whole profile or drive.
            if home.as_deref() == Some(base) || base.components().count() <= 2 {
                break;
            }
            push(base);
            for child in sub_dirs(base) {
                push(&child);
                for grandchild in sub_dirs(&child) {
                    push(&grandchild);
                }
            }
        }
    }
    out
}

/// One inflated DXT3/DXT5 atlas.
pub struct Sheet {
    width: usize,
    height: usize,
    dxt5: bool,
    blocks: Vec<u8>,
}

impl Sheet {
    pub fn load(src: &SheetRef) -> Result<Self> {
        let mut f = std::fs::File::open(&src.pak)?;
        f.seek(SeekFrom::Start(src.offset))?;
        let mut dds = Vec::with_capacity(src.len);
        flate2::read::ZlibDecoder::new(f.take(src.packed_len as u64))
            .take(src.len as u64)
            .read_to_end(&mut dds)?;
        Self::from_dds(dds)
    }

    fn from_dds(mut dds: Vec<u8>) -> Result<Self> {
        ensure!(
            dds.len() > 128 && dds.starts_with(b"DDS "),
            "not a DDS file"
        );
        let height = u32_at(&dds, 12) as usize;
        let width = u32_at(&dds, 16) as usize;
        let dxt5 = match &dds[84..88] {
            b"DXT5" => true,
            b"DXT3" => false,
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
            dds.len() >= width.div_ceil(4) * height.div_ceil(4) * 16,
            "truncated DDS data"
        );
        Ok(Self {
            width,
            height,
            dxt5,
            blocks: dds,
        })
    }

    /// Straight-alpha BGRA pixels of one icon, or `None` when the slot is outside the atlas or empty.
    fn icon_bgra(&self, cell: Cell) -> Option<(usize, Vec<u8>)> {
        let (x0, y0, side) = match cell {
            Cell::Slot(slot, side) => {
                let cols = (self.width / side).max(1);
                (slot % cols * side, slot / cols * side, side)
            }
            Cell::At(x, y, side) => (x, y, side),
        };
        if x0 + side > self.width || y0 + side > self.height {
            return None;
        }
        let mut out = vec![0u8; side * side * 4];
        for by in y0 / 4..=(y0 + side - 1) / 4 {
            for bx in x0 / 4..=(x0 + side - 1) / 4 {
                let at = (by * self.width.div_ceil(4) + bx) * 16;
                let px = decode_block(self.blocks.get(at..at + 16)?, self.dxt5);
                for (i, c) in px.iter().enumerate() {
                    let (x, y) = (bx * 4 + i % 4, by * 4 + i / 4);
                    if (x0..x0 + side).contains(&x) && (y0..y0 + side).contains(&y) {
                        let o = ((y - y0) * side + x - x0) * 4;
                        out[o..o + 4].copy_from_slice(c);
                    }
                }
            }
        }
        out.chunks_exact(4)
            .any(|p| p[3] != 0)
            .then_some((side, out))
    }

    fn icon(&self, cell: Cell) -> Option<Arc<RenderImage>> {
        let (side, pixels) = self.icon_bgra(cell)?;
        let buf = image::RgbaImage::from_raw(side as u32, side as u32, pixels)?;
        Some(Arc::new(RenderImage::new(vec![image::Frame::new(buf)])))
    }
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

/// Decodes one 4x4 DXT3/DXT5 block into BGRA.
fn decode_block(b: &[u8], dxt5: bool) -> [[u8; 4]; 16] {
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
    NeedsSheet(SheetKey, SheetRef),
}

/// Bounded cache of inflated atlases and decoded icons.
#[derive(Default)]
pub struct IconStore {
    index: Option<Arc<IconIndex>>,
    sheets: HashMap<SheetKey, SheetState>,
    icons: HashMap<IconId, (Option<Arc<RenderImage>>, u64)>,
    tick: u64,
    generation: u64,
}

impl IconStore {
    pub fn generation(&self) -> u64 {
        self.generation
    }

    /// Switches to another client folder; returns the images whose GPU copies must be released.
    pub fn set_index(&mut self, index: Option<Arc<IconIndex>>) -> Vec<Arc<RenderImage>> {
        self.index = index;
        self.generation += 1;
        self.sheets.clear();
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
            key(br"\resource\ui\mainbar\ItemIcon01.dds"),
            Some(SheetKey::Item(1))
        );
        assert_eq!(
            key(br"\resource\uitemplatetexture\itemicon11000.dds"),
            Some(SheetKey::Item(11000))
        );
        assert_eq!(key(br"\resource\ui\itemicon_bg.dds"), None);
        assert_eq!(key(br"\resource\ui\itemicon.dds"), None);
        assert_eq!(
            key(br"\resource\ui\mainbar\SkillIcon02.dds"),
            Some(SheetKey::Skill(2))
        );
        // The `_b` sheets are the greyed-out versions.
        assert_eq!(key(br"\resource\ui\mainbar\SkillIcon02_b.dds"), None);
        assert_eq!(
            key(br"\resource\ui\mainbar\JobIcon_Main.dds"),
            Some(SheetKey::Job)
        );
        assert_eq!(
            key(br"\resource\ui\npc\npcimage\QN_Rose.dds"),
            Some(SheetKey::Portrait("qn_rose".into()))
        );
    }

    fn index_with(portraits: &[&str]) -> IconIndex {
        let sheet = SheetRef {
            pak: PathBuf::new(),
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
        assert_eq!(decode_block(&block, true), [[0, 0, 255, 255]; 16]);
        // Alpha index 1 on pixel 0, color index 1 (black) on pixel 0.
        block[2] = 1;
        block[12] = 1;
        let px = decode_block(&block, true);
        assert_eq!(px[0], [0, 0, 0, 0]);
        assert_eq!(px[1], [0, 0, 255, 255]);
        // DXT3 stores 4-bit alpha per pixel.
        let mut dxt3 = [0u8; 16];
        dxt3[0] = 0xf0;
        let px = decode_block(&dxt3, false);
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
        let cat = crate::dnt::load_gameres_catalog(gameres).expect("failed to load GameRes");
        let mut sheets: HashMap<SheetKey, Option<Sheet>> = HashMap::new();
        // (items, sheet missing, slot empty) per group: native, imported v739.
        let mut stats = [(0usize, 0usize, 0usize); 2];
        let mut missing = BTreeMap::new();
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
