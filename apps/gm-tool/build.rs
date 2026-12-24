//! Embeds `assets/icon.ico` and `VS_VERSION_INFO` into the Windows executable
//! by emitting a standard `.res` resource file directly for the MSVC linker
//! (no dependency on external `rc.exe` or extra build crates).

use std::path::PathBuf;
use std::{env, fs};

const RT_ICON: u16 = 3;
const RT_GROUP_ICON: u16 = 14;
const RT_VERSION: u16 = 16;
const GROUP_ID: u16 = 1;
const VERSION_ID: u16 = 1;
const MEMORY_FLAGS: u16 = 0x1030;
const LANGUAGE_NEUTRAL: u16 = 0;

struct IcoEntry<'a> {
    header12: [u8; 12],
    data: &'a [u8],
}

fn parse_ico(bytes: &[u8]) -> Vec<IcoEntry<'_>> {
    assert!(bytes.len() >= 6, "assets/icon.ico is too small");
    let kind = u16::from_le_bytes([bytes[2], bytes[3]]);
    let count = u16::from_le_bytes([bytes[4], bytes[5]]) as usize;
    assert_eq!(kind, 1, "assets/icon.ico must be a valid ICO file");
    assert!(count > 0, "assets/icon.ico contains no images");

    let mut entries = Vec::with_capacity(count);
    for i in 0..count {
        let base = 6 + i * 16;
        assert!(base + 16 <= bytes.len(), "truncated ICO directory entry");
        let mut header12 = [0u8; 12];
        header12.copy_from_slice(&bytes[base..base + 12]);
        let size = u32::from_le_bytes([
            bytes[base + 8],
            bytes[base + 9],
            bytes[base + 10],
            bytes[base + 11],
        ]) as usize;
        let offset = u32::from_le_bytes([
            bytes[base + 12],
            bytes[base + 13],
            bytes[base + 14],
            bytes[base + 15],
        ]) as usize;
        assert!(offset + size <= bytes.len(), "truncated ICO image payload");
        entries.push(IcoEntry {
            header12,
            data: &bytes[offset..offset + size],
        });
    }
    entries
}

fn push_utf16_nul(out: &mut Vec<u8>, s: &str) {
    for unit in s.encode_utf16().chain(std::iter::once(0)) {
        out.extend_from_slice(&unit.to_le_bytes());
    }
}

fn pad4(out: &mut Vec<u8>) {
    out.resize(out.len().next_multiple_of(4), 0);
}

fn version_node(
    key: &str,
    value_len: u16,
    value_type: u16,
    value: &[u8],
    children: &[Vec<u8>],
) -> Vec<u8> {
    let mut buf = Vec::new();
    buf.extend_from_slice(&0u16.to_le_bytes());
    buf.extend_from_slice(&value_len.to_le_bytes());
    buf.extend_from_slice(&value_type.to_le_bytes());
    push_utf16_nul(&mut buf, key);
    pad4(&mut buf);
    if !value.is_empty() {
        buf.extend_from_slice(value);
        if !children.is_empty() {
            pad4(&mut buf);
        }
    }
    for (idx, child) in children.iter().enumerate() {
        buf.extend_from_slice(child);
        if idx + 1 < children.len() {
            pad4(&mut buf);
        }
    }
    let len = buf.len() as u16;
    buf[0..2].copy_from_slice(&len.to_le_bytes());
    buf
}

fn version_string(key: &str, val: &str) -> Vec<u8> {
    let mut bytes = Vec::new();
    push_utf16_nul(&mut bytes, val);
    let words = (bytes.len() / 2) as u16;
    version_node(key, words, 1, &bytes, &[])
}

fn parse_pkg_version() -> (u16, u16, u16, u16, String) {
    let raw = env::var("CARGO_PKG_VERSION").unwrap_or_else(|_| "0.2.0".to_string());
    let mut parts = raw.split('.').map(|p| p.parse::<u16>().unwrap_or(0));
    let major = parts.next().unwrap_or(0);
    let minor = parts.next().unwrap_or(0);
    let patch = parts.next().unwrap_or(0);
    let build = parts.next().unwrap_or(0);
    (major, minor, patch, build, raw)
}

fn version_info_data() -> Vec<u8> {
    let (major, minor, patch, build, raw_ver) = parse_pkg_version();
    let dotted = format!("{major}.{minor}.{patch}.{build}");
    let ver_ms = (u32::from(major) << 16) | u32::from(minor);
    let ver_ls = (u32::from(patch) << 16) | u32::from(build);

    let mut fixed = Vec::with_capacity(52);
    for field in [
        0xFEEF_04BDu32,
        0x0001_0000,
        ver_ms,
        ver_ls,
        ver_ms,
        ver_ls,
        0x0000_003F,
        0x0000_0000,
        0x0004_0004,
        0x0000_0001,
        0x0000_0000,
        0x0000_0000,
        0x0000_0000,
    ] {
        fixed.extend_from_slice(&field.to_le_bytes());
    }

    let strings = vec![
        version_string("CompanyName", "IrineCore"),
        version_string("FileDescription", "IrineCore GM Studio"),
        version_string("FileVersion", &dotted),
        version_string("InternalName", "irine-gm-studio"),
        version_string("OriginalFilename", "irine-gm-studio.exe"),
        version_string("ProductName", "IrineCore GM Studio"),
        version_string("ProductVersion", &raw_ver),
        version_string("Comments", "Dragon Nest Cap 60 GM Operations Console"),
    ];
    let string_table = version_node("040904b0", 0, 1, &[], &strings);
    let string_file_info = version_node("StringFileInfo", 0, 1, &[], &[string_table]);

    let mut trans = Vec::with_capacity(4);
    trans.extend_from_slice(&0x0409u16.to_le_bytes());
    trans.extend_from_slice(&0x04B0u16.to_le_bytes());
    let var = version_node("Translation", 4, 0, &trans, &[]);
    let var_file_info = version_node("VarFileInfo", 0, 1, &[], &[var]);

    version_node(
        "VS_VERSION_INFO",
        fixed.len() as u16,
        0,
        &fixed,
        &[string_file_info, var_file_info],
    )
}

fn write_resource(output: &mut Vec<u8>, kind: u16, id: u16, data: &[u8]) {
    for value in [data.len() as u32, 32] {
        output.extend_from_slice(&value.to_le_bytes());
    }
    for value in [0xFFFF, kind, 0xFFFF, id] {
        output.extend_from_slice(&value.to_le_bytes());
    }
    output.extend_from_slice(&0u32.to_le_bytes());
    output.extend_from_slice(&MEMORY_FLAGS.to_le_bytes());
    output.extend_from_slice(&LANGUAGE_NEUTRAL.to_le_bytes());
    output.extend_from_slice(&[0; 8]);
    output.extend_from_slice(data);
    output.resize(output.len().next_multiple_of(4), 0);
}

fn build_windows_res(entries: &[IcoEntry<'_>]) -> Vec<u8> {
    let mut output = Vec::new();
    // Standard 32-byte null header required at start of .res files
    write_resource(&mut output, 0, 0, &[]);

    let mut group = Vec::with_capacity(6 + entries.len() * 14);
    for value in [0u16, 1, entries.len() as u16] {
        group.extend_from_slice(&value.to_le_bytes());
    }
    for (idx, entry) in entries.iter().enumerate() {
        let id = idx as u16 + 1;
        write_resource(&mut output, RT_ICON, id, entry.data);
        group.extend_from_slice(&entry.header12);
        group.extend_from_slice(&id.to_le_bytes());
    }
    write_resource(&mut output, RT_GROUP_ICON, GROUP_ID, &group);
    write_resource(&mut output, RT_VERSION, VERSION_ID, &version_info_data());
    output
}

fn main() {
    println!("cargo:rerun-if-changed=assets/icon.ico");
    println!("cargo:rerun-if-changed=Cargo.toml");

    let windows = env::var("CARGO_CFG_TARGET_OS").as_deref() == Ok("windows");
    let msvc = env::var("CARGO_CFG_TARGET_ENV").as_deref() == Ok("msvc");
    if !(windows && msvc) {
        return;
    }

    let manifest_dir = PathBuf::from(env::var("CARGO_MANIFEST_DIR").unwrap());
    let ico_path = manifest_dir.join("assets").join("icon.ico");
    if !ico_path.exists() {
        return;
    }

    let ico_bytes = fs::read(&ico_path).expect("read assets/icon.ico");
    let entries = parse_ico(&ico_bytes);
    let out_dir = PathBuf::from(env::var("OUT_DIR").unwrap());
    let res_path = out_dir.join("irine-gm-studio.res");
    fs::write(&res_path, build_windows_res(&entries)).expect("write irine-gm-studio.res");
    println!("cargo:rustc-link-arg-bins={}", res_path.display());
}
