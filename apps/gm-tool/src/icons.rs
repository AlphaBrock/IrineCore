//! Item icons read straight from the game client's `*.pak` archives.
//!
//! `_IconImageIndex` addresses `ItemIconNN.dds` atlases exactly like the client does in
//! `CDnSlotButton::GetIconTexture`: 200 icons per sheet, 50x50 pixels each, sheet number `index / 200 + 1`.
//! Only the archive tables are read up front; one atlas is inflated the first time an icon on it is shown.

use anyhow::{Context, Result, bail, ensure};
use gpui_kit::RenderImage;
use image::imageops::FilterType;
use std::collections::{BTreeMap, HashMap};
use std::io::{Read, Seek, SeekFrom};
use std::path::{Path, PathBuf};
use std::sync::Arc;

const ICONS_PER_SHEET: i32 = 200;
pub const ICON_PX: usize = 50;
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

/// Where every `ItemIcon` atlas of one client folder lives.
#[derive(Debug)]
pub struct IconIndex {
    pub client_dir: PathBuf,
    sheets: HashMap<i32, SheetRef>,
}

impl IconIndex {
    pub fn sheet_count(&self) -> usize {
        self.sheets.len()
    }

    pub fn sheet(&self, sheet_no: i32) -> Option<&SheetRef> {
        self.sheets.get(&sheet_no)
    }

    /// Scans all archives of `client_dir`. The first archive in name order wins, as in `CEtFileSystem`.
    pub fn open(client_dir: &Path) -> Result<Self> {
        let mut paks: Vec<PathBuf> = std::fs::read_dir(client_dir)
            .with_context(|| format!("无法读取客户端目录 {}", client_dir.display()))?
            .flatten()
            .map(|e| e.path())
            .filter(|p| p.extension().is_some_and(|e| e.eq_ignore_ascii_case("pak")))
            .collect();
        ensure!(!paks.is_empty(), "{} 下没有 .pak 文件", client_dir.display());
        paks.sort_by_key(|p| p.file_name().map(|n| n.to_ascii_lowercase()));

        let mut sheets = HashMap::new();
        for pak in &paks {
            // One unreadable archive must not hide the icons of the others.
            for (no, sheet) in scan_pak(pak).unwrap_or_default() {
                sheets.entry(no).or_insert(sheet);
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

/// Sheet number and slot of an `_IconImageIndex`.
pub fn locate(icon_index: i32) -> Option<(i32, usize)> {
    (icon_index >= 0).then(|| {
        (
            icon_index / ICONS_PER_SHEET + 1,
            (icon_index % ICONS_PER_SHEET) as usize,
        )
    })
}

fn sheet_no_of(entry_name: &[u8]) -> Option<i32> {
    let name = String::from_utf8_lossy(entry_name).to_ascii_lowercase();
    let file = name.rsplit(['\\', '/']).next()?;
    let digits = file.strip_prefix("itemicon")?.strip_suffix(".dds")?;
    if !digits.bytes().all(|b| b.is_ascii_digit()) {
        return None;
    }
    digits.parse().ok()
}

fn u32_at(b: &[u8], at: usize) -> u32 {
    u32::from_le_bytes([b[at], b[at + 1], b[at + 2], b[at + 3]])
}

fn scan_pak(pak: &Path) -> Result<BTreeMap<i32, SheetRef>> {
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
        let Some(no) = sheet_no_of(name) else {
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
        out.entry(no).or_insert(SheetRef {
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
        std::env::current_exe().ok().and_then(|p| p.parent().map(Path::to_path_buf)),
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
        ensure!(dds.len() > 128 && dds.starts_with(b"DDS "), "not a DDS file");
        let height = u32_at(&dds, 12) as usize;
        let width = u32_at(&dds, 16) as usize;
        let dxt5 = match &dds[84..88] {
            b"DXT5" => true,
            b"DXT3" => false,
            other => bail!("unsupported DDS format {:?}", String::from_utf8_lossy(other)),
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
    fn icon_bgra(&self, slot: usize) -> Option<Vec<u8>> {
        let cols = self.width / ICON_PX;
        let (x0, y0) = (slot % cols * ICON_PX, slot / cols * ICON_PX);
        if y0 + ICON_PX > self.height {
            return None;
        }
        let mut out = vec![0u8; ICON_PX * ICON_PX * 4];
        for by in y0 / 4..=(y0 + ICON_PX - 1) / 4 {
            for bx in x0 / 4..=(x0 + ICON_PX - 1) / 4 {
                let at = (by * self.width.div_ceil(4) + bx) * 16;
                let px = decode_block(self.blocks.get(at..at + 16)?, self.dxt5);
                for (i, c) in px.iter().enumerate() {
                    let (x, y) = (bx * 4 + i % 4, by * 4 + i / 4);
                    if (x0..x0 + ICON_PX).contains(&x) && (y0..y0 + ICON_PX).contains(&y) {
                        let o = ((y - y0) * ICON_PX + x - x0) * 4;
                        out[o..o + 4].copy_from_slice(c);
                    }
                }
            }
        }
        out.chunks_exact(4).any(|p| p[3] != 0).then_some(out)
    }

    pub fn icon(&self, slot: usize) -> Option<Arc<RenderImage>> {
        let buf = image::RgbaImage::from_raw(ICON_PX as u32, ICON_PX as u32, self.icon_bgra(slot)?)?;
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
                [p[0] as f32 / 255. * a, p[1] as f32 / 255. * a, p[2] as f32 / 255. * a, a]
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
    NeedsSheet(i32, SheetRef),
}

/// Bounded cache of inflated atlases and decoded icons.
#[derive(Default)]
pub struct IconStore {
    index: Option<Arc<IconIndex>>,
    sheets: HashMap<i32, SheetState>,
    icons: HashMap<i32, (Option<Arc<RenderImage>>, u64)>,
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

    pub fn lookup(&mut self, icon_index: i32) -> IconLookup {
        self.tick += 1;
        let tick = self.tick;
        if let Some((img, used)) = self.icons.get_mut(&icon_index) {
            *used = tick;
            return img.clone().map_or(IconLookup::Missing, IconLookup::Ready);
        }
        let (Some(index), Some((no, slot))) = (&self.index, locate(icon_index)) else {
            return IconLookup::Missing;
        };
        match self.sheets.get_mut(&no) {
            Some(SheetState::Loading) => IconLookup::Pending,
            Some(SheetState::Failed) => IconLookup::Missing,
            Some(SheetState::Ready(sheet, used)) => {
                *used = tick;
                let img = sheet.icon(slot);
                self.icons.insert(icon_index, (img.clone(), tick));
                img.map_or(IconLookup::Missing, IconLookup::Ready)
            }
            None => match index.sheet(no) {
                Some(src) => {
                    let src = src.clone();
                    self.sheets.insert(no, SheetState::Loading);
                    IconLookup::NeedsSheet(no, src)
                }
                None => IconLookup::Missing,
            },
        }
    }

    /// Stores a loaded atlas and trims both caches; returns the evicted images.
    pub fn sheet_loaded(
        &mut self,
        generation: u64,
        no: i32,
        sheet: Result<Sheet>,
    ) -> Vec<Arc<RenderImage>> {
        if generation != self.generation {
            return Vec::new();
        }
        let state = match sheet {
            Ok(s) => SheetState::Ready(Arc::new(s), self.tick),
            Err(_) => SheetState::Failed,
        };
        self.sheets.insert(no, state);

        let mut ready: Vec<(u64, i32)> = self
            .sheets
            .iter()
            .filter_map(|(&k, s)| match s {
                SheetState::Ready(_, used) => Some((*used, k)),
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
        let mut by_age: Vec<(u64, i32)> = self.icons.iter().map(|(&k, v)| (v.1, k)).collect();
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
        assert_eq!(locate(0), Some((1, 0)));
        assert_eq!(locate(199), Some((1, 199)));
        assert_eq!(locate(22200), Some((112, 0)));
        assert_eq!(locate(2199854), Some((11000, 54)));
        assert_eq!(locate(-1), None);
        assert_eq!(sheet_no_of(br"\resource\ui\mainbar\ItemIcon01.dds"), Some(1));
        assert_eq!(sheet_no_of(br"\resource\uitemplatetexture\itemicon11000.dds"), Some(11000));
        assert_eq!(sheet_no_of(br"\resource\ui\itemicon_bg.dds"), None);
        assert_eq!(sheet_no_of(br"\resource\ui\itemicon.dds"), None);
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
            assert!(px.iter().all(|p| p[3] == 0 || p[1] == 0), "green bled into the icon");
        }
    }

    #[test]
    fn reads_item_icons_when_client_present() {
        let gameres = Path::new("../../env/GameRes");
        let Ok(index) = IconIndex::open_configured("") else {
            return;
        };
        if !gameres.is_dir() {
            return;
        }
        let cat = crate::dnt::load_gameres_catalog(gameres).expect("failed to load GameRes");
        let mut sheets: HashMap<i32, Option<Sheet>> = HashMap::new();
        // (items, sheet missing, slot empty) per group: native, imported v739.
        let mut stats = [(0usize, 0usize, 0usize); 2];
        let mut missing = BTreeMap::new();
        for it in &cat.items {
            let s = &mut stats[it.source_table.to_ascii_lowercase().contains("v739") as usize];
            s.0 += 1;
            let Some((no, slot)) = locate(it.icon_index) else {
                s.1 += 1;
                continue;
            };
            let sheet = sheets
                .entry(no)
                .or_insert_with(|| index.sheet(no).map(|r| Sheet::load(r).expect("unreadable atlas")));
            match sheet {
                None => {
                    s.1 += 1;
                    *missing.entry(no).or_insert(0usize) += 1;
                }
                Some(sheet) if sheet.icon_bgra(slot).is_none() => s.2 += 1,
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
            assert!((no_sheet + empty) * 20 <= items, "too many items without an icon");
        }
    }
}
