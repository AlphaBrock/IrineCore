//! Finds the game data and reads it, from a `GameRes` folder or straight from a game client.
//!
//! The client ships the same `resource\ext\*.dnt` tables and texts inside its `*.pak` archives, so
//! a computer without the server files can still use the tool. No location is built in: a configured
//! folder is tried first, then the surroundings of the tool, then the usual places for games.

use anyhow::{Context, Result, ensure};
use std::collections::BTreeMap;
use std::io::{Read, Seek, SeekFrom};
use std::path::{Path, PathBuf};
use std::sync::Arc;

const PAK_MAGIC: &[u8] = b"EyedentityGames Packing File";
const PAK_HEADER_LEN: usize = 272;
const PAK_ENTRY_LEN: usize = 316;
/// Folders below `resource` that hold everything the tool reads.
const DATA_DIRS: [&str; 3] = ["ext", "uistring", "script/talk_quest"];
/// Files of `mapdata/grid/<map>/` that hold the size of a map and its gates.
const GRID_FILES: [&str; 2] = ["gridinfo.ini", "0_0/eventareainfo.ini"];
/// The largest table is far below this; anything above is a damaged archive entry.
const MAX_FILE_BYTES: usize = 256 << 20;

fn u32_at(b: &[u8], at: usize) -> u32 {
    u32::from_le_bytes([b[at], b[at + 1], b[at + 2], b[at + 3]])
}

/// One zlib-packed file inside an archive.
#[derive(Debug, Clone)]
pub struct PakEntry {
    pub pak: Arc<Path>,
    pub offset: u64,
    pub packed_len: usize,
    pub len: usize,
}

impl PakEntry {
    pub fn read(&self) -> Result<Vec<u8>> {
        let mut f = std::fs::File::open(&self.pak)?;
        f.seek(SeekFrom::Start(self.offset))?;
        let mut out = Vec::with_capacity(self.len);
        flate2::read::ZlibDecoder::new(f.take(self.packed_len as u64))
            .take(self.len as u64)
            .read_to_end(&mut out)?;
        Ok(out)
    }
}

/// All archives of a client folder, in the order `CEtFileSystem` searches them.
pub fn list_paks(client_dir: &Path) -> Result<Vec<PathBuf>> {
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
    Ok(paks)
}

/// Lists the readable files of one archive that `want` gives a key for. The first one of a key wins.
/// `want` gets the lower-case path with forward slashes and no leading slash.
pub fn scan_pak<K: Ord>(
    pak: &Path,
    max_len: usize,
    want: impl Fn(&str) -> Option<K>,
) -> Result<BTreeMap<K, PakEntry>> {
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

    let pak: Arc<Path> = pak.into();
    let mut out = BTreeMap::new();
    for e in table.chunks_exact(PAK_ENTRY_LEN) {
        let name = &e[..256];
        let name = &name[..name.iter().position(|&b| b == 0).unwrap_or(name.len())];
        let name = String::from_utf8_lossy(name)
            .to_ascii_lowercase()
            .replace('\\', "/");
        let Some(key) = want(name.trim_start_matches('/')) else {
            continue;
        };
        let packed_len = u32_at(e, 256) as usize;
        let len = u32_at(e, 260) as usize;
        let offset = u32_at(e, 268) as u64;
        // Patched archives keep empty entries of replaced files.
        if packed_len < 2 || len == 0 || len > max_len || packed_len > max_len {
            continue;
        }
        // Encrypted entries do not start with a zlib header.
        let mut magic = [0u8; 2];
        f.seek(SeekFrom::Start(offset))?;
        if f.read_exact(&mut magic).is_err()
            || magic[0] & 0x0f != 8
            || u16::from_be_bytes(magic) % 31 != 0
        {
            continue;
        }
        out.entry(key).or_insert_with(|| PakEntry {
            pak: pak.clone(),
            offset,
            packed_len,
            len,
        });
    }
    Ok(out)
}

#[derive(Debug, Clone)]
enum Place {
    Disk(PathBuf),
    Pak(PakEntry),
}

/// One table or text file, wherever it is stored.
#[derive(Debug, Clone)]
pub struct DataFile {
    pub name: String,
    place: Place,
}

impl DataFile {
    pub fn read(&self) -> Result<Vec<u8>> {
        match &self.place {
            Place::Disk(path) => {
                std::fs::read(path).with_context(|| format!("无法读取 {}", path.display()))
            }
            Place::Pak(entry) => entry
                .read()
                .with_context(|| format!("无法从 {} 读取 {}", entry.pak.display(), self.name)),
        }
    }
}

/// The game tables and texts of one folder.
#[derive(Debug)]
pub struct GameData {
    pub origin: PathBuf,
    pub from_client: bool,
    /// `mapdata/grid` of a `GameRes` folder; archives list these files in `files`.
    grids: Option<PathBuf>,
    /// Keyed by lower-case path below `resource`, e.g. `ext/itemtable.dnt`, or by `grid/<map>/<file>`.
    files: BTreeMap<String, DataFile>,
}

impl GameData {
    /// Opens a `GameRes` folder, or the `resource` folder inside it.
    pub fn open_folder(dir: &Path) -> Result<Self> {
        let resource = if sub_dir(dir, "ext").is_some() {
            dir.to_path_buf()
        } else {
            sub_dir(dir, "resource")
                .with_context(|| format!("在 {} 下未找到 resource 目录", dir.display()))?
        };
        let mut files = BTreeMap::new();
        for data_dir in DATA_DIRS {
            let found = data_dir
                .split('/')
                .try_fold(resource.clone(), |dir, part| sub_dir(&dir, part));
            let entries = found.and_then(|dir| std::fs::read_dir(dir).ok());
            for entry in entries.into_iter().flatten().flatten() {
                let name = entry.file_name().to_string_lossy().into_owned();
                let key = format!("{data_dir}/{}", name.to_ascii_lowercase());
                let place = Place::Disk(entry.path());
                files.insert(key, DataFile { name, place });
            }
        }
        let grids = [Some(dir), dir.parent()]
            .into_iter()
            .flatten()
            .find_map(|dir| sub_dir(&sub_dir(dir, "mapdata")?, "grid"));
        Self::checked(dir, false, grids, files)
    }

    /// Opens a client folder with unencrypted archives.
    pub fn open_client(dir: &Path) -> Result<Self> {
        let mut files = BTreeMap::new();
        for pak in list_paks(dir)? {
            let found = scan_pak(&pak, MAX_FILE_BYTES, |path| {
                if let Some(grid_file) = path.strip_prefix("mapdata/grid/") {
                    let (_, file) = grid_file.split_once('/')?;
                    return GRID_FILES
                        .contains(&file)
                        .then(|| format!("grid/{grid_file}"));
                }
                let key = path.strip_prefix("resource/")?;
                let (data_dir, _) = key.rsplit_once('/')?;
                DATA_DIRS.contains(&data_dir).then(|| key.to_string())
            });
            // One unreadable archive must not hide the files of the others.
            for (key, entry) in found.unwrap_or_default() {
                files.entry(key).or_insert_with_key(|key| DataFile {
                    name: key.rsplit('/').next().unwrap_or(key).to_string(),
                    place: Place::Pak(entry),
                });
            }
        }
        Self::checked(dir, true, None, files)
    }

    fn checked(
        dir: &Path,
        from_client: bool,
        grids: Option<PathBuf>,
        files: BTreeMap<String, DataFile>,
    ) -> Result<Self> {
        ensure!(
            files.contains_key("ext/itemtable.dnt"),
            "{} 里没有可读取的数据表{}",
            dir.display(),
            if from_client {
                "（官方加密客户端不支持）"
            } else {
                ""
            }
        );
        Ok(Self {
            origin: dir.to_path_buf(),
            from_client,
            grids,
            files,
        })
    }

    /// Uses the configured folders if they work, and searches this computer if they do not.
    pub fn find(gameres: &str, client: &str) -> Result<Self> {
        let (gameres, client) = (gameres.trim(), client.trim());
        let configured = |dir: &str, open: fn(&Path) -> Result<Self>| {
            (!dir.is_empty())
                .then(|| open(Path::new(dir)).ok())
                .flatten()
        };
        configured(gameres, Self::open_folder)
            .or_else(|| {
                gameres_dirs_near(&tool_dirs())
                    .iter()
                    .find_map(|dir| Self::open_folder(dir).ok())
            })
            .or_else(|| configured(client, Self::open_client))
            .or_else(|| {
                client_dirs()
                    .iter()
                    .find_map(|dir| Self::open_client(dir).ok())
            })
            .context("这台电脑上没有找到 GameRes 或游戏客户端")
    }

    /// `path` is the lower-case path below `resource`.
    pub fn file(&self, path: &str) -> Option<&DataFile> {
        self.files.get(path)
    }

    /// Content of one of the [`GRID_FILES`] of a map; `grid` is its lower-case `_ToolName1`.
    pub fn grid_file(&self, grid: &str, file: &str) -> Option<Vec<u8>> {
        if let Some(found) = self.files.get(&format!("grid/{grid}/{file}")) {
            return found.read().ok();
        }
        let (dirs, name) = file.rsplit_once('/').unwrap_or(("", file));
        let dir = sub_dir(self.grids.as_deref()?, grid)?;
        let dir = dirs
            .split('/')
            .filter(|part| !part.is_empty())
            .try_fold(dir, |dir, part| sub_dir(&dir, part))?;
        std::fs::read(dir.join(name)).ok()
    }

    /// Tables in `ext` whose name starts with `prefix`, in name order.
    pub fn tables(&self, prefix: &str) -> Vec<&DataFile> {
        let start = format!("ext/{prefix}");
        self.files
            .range(start.clone()..)
            .take_while(|(key, _)| key.starts_with(&start))
            .filter(|(key, _)| key.ends_with(".dnt"))
            .map(|(_, file)| file)
            .collect()
    }
}

/// What a folder picked by the user turned out to be.
#[derive(Debug, Clone, PartialEq, Eq)]
pub enum PickedDir {
    GameRes(PathBuf),
    Client(PathBuf),
}

/// Recognises a picked folder, also when it is a little too high or too deep.
pub fn recognise(dir: &Path) -> Option<PickedDir> {
    let gameres = [dir.join("env/GameRes"), dir.join("GameRes")];
    let gameres = dir.ancestors().take(3).chain(gameres.iter().map(|p| &**p));
    for candidate in gameres {
        if GameData::open_folder(candidate).is_ok() {
            return Some(PickedDir::GameRes(candidate.to_path_buf()));
        }
    }
    let mut clients = Vec::new();
    push_clients_below(dir, &mut clients);
    clients
        .into_iter()
        .find(|dir| GameData::open_client(dir).is_ok())
        .map(PickedDir::Client)
}

fn sub_dir(parent: &Path, name: &str) -> Option<PathBuf> {
    let direct = parent.join(name);
    if direct.is_dir() {
        return Some(direct);
    }
    // Linux file systems are case-sensitive.
    sub_dirs(parent)
        .into_iter()
        .find(|p| p.file_name().is_some_and(|n| n.eq_ignore_ascii_case(name)))
}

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

/// The folders of the executable and of the working directory.
fn tool_dirs() -> Vec<PathBuf> {
    let exe = std::env::current_exe().ok();
    let exe_dir = exe.as_deref().and_then(Path::parent);
    exe_dir
        .map(Path::to_path_buf)
        .into_iter()
        .chain(std::env::current_dir().ok())
        .collect()
}

/// `GameRes` next to any parent folder of the tool, nearest first.
fn gameres_dirs_near(starts: &[PathBuf]) -> Vec<PathBuf> {
    starts
        .iter()
        .flat_map(|start| start.ancestors())
        .flat_map(|base| [base.join("GameRes"), base.join("env/GameRes")])
        .filter(|dir| dir.is_dir())
        .collect()
}

/// The `GameRes` folder of the checkout the tool runs in, if there is one.
pub fn gameres_near_tool() -> Option<PathBuf> {
    gameres_dirs_near(&tool_dirs()).into_iter().next()
}

/// Adds `dir` and its folders up to two levels below when they look like a client.
fn push_clients_below(dir: &Path, out: &mut Vec<PathBuf>) {
    let mut push = |dir: PathBuf| {
        if dir.join("Resource00.pak").is_file() && !out.contains(&dir) {
            out.push(dir);
        }
    };
    push(dir.to_path_buf());
    for child in sub_dirs(dir) {
        let name = child.file_name().unwrap_or_default().to_string_lossy();
        // System folders hold no games and take long to list.
        if name.starts_with('$') || ["Windows", "Users", "ProgramData"].contains(&&*name) {
            continue;
        }
        push(child.clone());
        for grandchild in sub_dirs(&child) {
            push(grandchild);
        }
    }
}

/// Client folders around the tool, then on the desktop and similar places, then on local drives.
pub fn client_dirs() -> Vec<PathBuf> {
    let home = std::env::var_os("USERPROFILE")
        .or_else(|| std::env::var_os("HOME"))
        .map(PathBuf::from);
    let mut out = Vec::new();
    for start in tool_dirs() {
        for base in start.ancestors() {
            // The home folder and the drives have their own steps below.
            if home.as_deref() == Some(base) || base.components().count() <= 2 {
                break;
            }
            push_clients_below(base, &mut out);
        }
    }
    for name in ["Desktop", "Documents", "Downloads", "Games"] {
        if let Some(home) = &home {
            push_clients_below(&home.join(name), &mut out);
        }
    }
    for drive in crate::platform::local_drives() {
        push_clients_below(&drive, &mut out);
    }
    out
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::io::Write;

    struct TempDir(PathBuf);

    impl TempDir {
        fn new(name: &str) -> Self {
            let dir =
                std::env::temp_dir().join(format!("irine-gm-test-{}-{name}", std::process::id()));
            let _ = std::fs::remove_dir_all(&dir);
            std::fs::create_dir_all(&dir).unwrap();
            Self(dir)
        }

        fn file(&self, path: &str, data: &[u8]) -> PathBuf {
            let path = self.0.join(path);
            std::fs::create_dir_all(path.parent().unwrap()).unwrap();
            std::fs::write(&path, data).unwrap();
            path
        }
    }

    impl Drop for TempDir {
        fn drop(&mut self) {
            let _ = std::fs::remove_dir_all(&self.0);
        }
    }

    /// `None` stands for the empty entry that a patched archive keeps.
    fn pak(files: &[(&str, Option<&[u8]>)]) -> Vec<u8> {
        let mut body = vec![0u8; 1024];
        body[..PAK_MAGIC.len()].copy_from_slice(PAK_MAGIC);
        let mut table = Vec::new();
        for (name, data) in files {
            let offset = body.len() as u32;
            let mut packed = Vec::new();
            if let Some(data) = data {
                let mut z =
                    flate2::write::ZlibEncoder::new(&mut packed, flate2::Compression::fast());
                z.write_all(data).unwrap();
                z.finish().unwrap();
            }
            let mut e = vec![0u8; PAK_ENTRY_LEN];
            e[..name.len()].copy_from_slice(name.as_bytes());
            e[256..260].copy_from_slice(&(packed.len() as u32).to_le_bytes());
            e[260..264].copy_from_slice(&(data.map_or(0, <[u8]>::len) as u32).to_le_bytes());
            e[268..272].copy_from_slice(&offset.to_le_bytes());
            body.extend(packed);
            table.extend(e);
        }
        let at = body.len() as u32;
        body[260..264].copy_from_slice(&(files.len() as u32).to_le_bytes());
        body[264..268].copy_from_slice(&at.to_le_bytes());
        body.extend(table);
        body
    }

    #[test]
    fn reads_the_same_files_from_folder_and_client() {
        let tmp = TempDir::new("sources");
        tmp.file("env/GameRes/resource/ext/ItemTable.dnt", b"items");
        tmp.file("env/GameRes/resource/ext/itemtable_b.dnt", b"more");
        tmp.file("env/GameRes/resource/script/talk_quest/q1.xml", b"talk");
        let old = pak(&[
            (r"\resource\ext\itemtable.dnt", None),
            (r"\Resource\Ext\ItemTable.dnt", Some(b"items")),
            (r"\resource\ext\itemtable_b.dnt", Some(b"more")),
            (r"\resource\script\talk_quest\q1.xml", Some(b"talk")),
            (r"\resource\char\other.dnt", Some(b"unused")),
        ]);
        tmp.file("game/dn/Resource00.pak", &old);
        tmp.file("game/dn/Resource01.pak", b"not an archive");

        let folder = GameData::open_folder(&tmp.0.join("env/GameRes")).unwrap();
        let client = GameData::open_client(&tmp.0.join("game/dn")).unwrap();
        for data in [&folder, &client] {
            let read = |path| data.file(path).unwrap().read().unwrap();
            assert_eq!(read("ext/itemtable.dnt"), b"items");
            assert_eq!(read("script/talk_quest/q1.xml"), b"talk");
            assert_eq!(data.tables("itemtable").len(), 2);
            assert_eq!(data.files.len(), 3);
        }
    }

    #[test]
    fn recognises_picked_folders_above_and_below() {
        let tmp = TempDir::new("pick");
        tmp.file("repo/env/GameRes/resource/ext/itemtable.dnt", b"x");
        let archive = pak(&[(r"\resource\ext\itemtable.dnt", Some(b"x"))]);
        tmp.file("games/cn/dn/Resource00.pak", &archive);
        let gameres = tmp.0.join("repo/env/GameRes");
        for pick in [
            "repo",
            "repo/env",
            "repo/env/GameRes",
            "repo/env/GameRes/resource/ext",
        ] {
            // `resource` itself is accepted too, so compare what is read from it.
            let Some(PickedDir::GameRes(dir)) = recognise(&tmp.0.join(pick)) else {
                panic!("{pick} not recognised");
            };
            assert!(dir.starts_with(&gameres), "{pick} -> {}", dir.display());
        }
        let client = PickedDir::Client(tmp.0.join("games/cn/dn"));
        assert_eq!(recognise(&tmp.0.join("games/cn/dn")), Some(client.clone()));
        assert_eq!(recognise(&tmp.0.join("games")), Some(client));
        assert_eq!(recognise(&tmp.0.join("games/cn/none")), None);
    }

    #[test]
    fn ignores_configured_folders_that_are_gone() {
        let tmp = TempDir::new("stale");
        let archive = pak(&[(r"\resource\ext\itemtable.dnt", Some(b"x"))]);
        tmp.file("dn/Resource00.pak", &archive);
        let client = tmp.0.join("dn");
        let gone = tmp.0.join("gone");
        let data = GameData::find(&gone.to_string_lossy(), &client.to_string_lossy()).unwrap();
        // A checkout around the tests may offer its own GameRes; the old path must not be used.
        assert_ne!(data.origin, gone);
        assert!(data.file("ext/itemtable.dnt").is_some());
    }
}
