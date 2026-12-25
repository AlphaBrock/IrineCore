//! Platform integration modeled after Plume:
//! - Windows 11 22H2+ (build >= 22621) MicaAlt backdrop detection
//! - Real-time DWM dark-frame synchronization when toggling themes
//! - Per-monitor DPI awareness and native font defaults

#[cfg(windows)]
use std::ffi::c_void;
#[cfg(windows)]
use std::sync::OnceLock;

use gpui_kit::{Window, WindowBackgroundAppearance};

#[cfg(windows)]
pub const UI_FONT: &str = "Microsoft YaHei UI";
#[cfg(not(windows))]
pub const UI_FONT: &str = "PingFang SC";

#[cfg(windows)]
pub const MONO_FONT: &str = "Consolas";
#[cfg(not(windows))]
pub const MONO_FONT: &str = "Menlo";

/// Enable per-monitor DPI awareness on Windows so text and borders stay crisp on high-DPI displays.
pub fn enable_dpi_awareness() {
    #[cfg(windows)]
    {
        use windows::Win32::UI::HiDpi::{PROCESS_PER_MONITOR_DPI_AWARE, SetProcessDpiAwareness};
        let _ = unsafe { SetProcessDpiAwareness(PROCESS_PER_MONITOR_DPI_AWARE) };
    }
}

#[cfg(windows)]
fn build_number() -> u32 {
    use windows::Wdk::System::SystemServices::RtlGetVersion;
    use windows::Win32::System::SystemInformation::OSVERSIONINFOW;

    static BUILD: OnceLock<u32> = OnceLock::new();
    *BUILD.get_or_init(|| {
        let mut version = OSVERSIONINFOW {
            dwOSVersionInfoSize: std::mem::size_of::<OSVERSIONINFOW>() as u32,
            ..Default::default()
        };
        if unsafe { RtlGetVersion(&mut version) }.is_ok() {
            version.dwBuildNumber
        } else {
            0
        }
    })
}

/// Returns `MicaAltBackdrop` on Windows 11 22H2+ (build >= 22621); falls back to solid surface on older OSes.
pub fn backdrop() -> Option<WindowBackgroundAppearance> {
    #[cfg(windows)]
    {
        (build_number() >= 22621).then_some(WindowBackgroundAppearance::MicaAltBackdrop)
    }
    #[cfg(not(windows))]
    {
        None
    }
}

pub fn supports_glass() -> bool {
    backdrop().is_some()
}

/// Synchronizes Windows DWM immersive dark mode so MicaAlt tint matches manual light/dark toggles immediately.
pub fn set_dark_frame(window: &Window, dark: bool) {
    #[cfg(windows)]
    {
        use raw_window_handle::{HasWindowHandle, RawWindowHandle};
        use windows::Win32::Foundation::HWND;
        use windows::Win32::Graphics::Dwm::{
            DWMWA_USE_IMMERSIVE_DARK_MODE, DwmFlush, DwmSetWindowAttribute,
        };
        use windows::Win32::Graphics::Gdi::{RDW_FRAME, RDW_INVALIDATE, RedrawWindow};
        use windows::Win32::UI::WindowsAndMessaging::{
            SWP_FRAMECHANGED, SWP_NOACTIVATE, SWP_NOMOVE, SWP_NOSIZE, SWP_NOZORDER, SetWindowPos,
        };
        use windows::core::BOOL;

        let Ok(handle) = HasWindowHandle::window_handle(window) else {
            return;
        };
        let RawWindowHandle::Win32(win_handle) = handle.as_raw() else {
            return;
        };
        let hwnd = HWND(win_handle.hwnd.get() as *mut c_void);
        let value = BOOL::from(dark);
        unsafe {
            let _ = DwmSetWindowAttribute(
                hwnd,
                DWMWA_USE_IMMERSIVE_DARK_MODE,
                &value as *const BOOL as *const c_void,
                std::mem::size_of::<BOOL>() as u32,
            );
            if build_number() >= 22621 {
                let _ = SetWindowPos(
                    hwnd,
                    None,
                    0,
                    0,
                    0,
                    0,
                    SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED,
                );
                let _ = RedrawWindow(Some(hwnd), None, None, RDW_INVALIDATE | RDW_FRAME);
                let _ = DwmFlush();
            }
        }
    }
    #[cfg(not(windows))]
    {
        let _ = (window, dark);
    }
}

/// Applies the embedded executable icon resource (ID 1) to the native window taskbar and Alt-Tab switcher.
pub fn set_window_icon(window: &Window) {
    #[cfg(windows)]
    {
        use raw_window_handle::{HasWindowHandle, RawWindowHandle};
        use windows::Win32::Foundation::{HWND, LPARAM, WPARAM};
        use windows::Win32::System::LibraryLoader::GetModuleHandleW;
        use windows::Win32::UI::WindowsAndMessaging::{
            GetSystemMetrics, ICON_BIG, ICON_SMALL, IMAGE_ICON, LR_DEFAULTCOLOR, LoadImageW,
            PostMessageW, SM_CXICON, SM_CXSMICON, SM_CYICON, SM_CYSMICON, WM_SETICON,
        };
        use windows::core::PCWSTR;

        let Ok(handle) = HasWindowHandle::window_handle(window) else {
            return;
        };
        let RawWindowHandle::Win32(win_handle) = handle.as_raw() else {
            return;
        };
        let hwnd = HWND(win_handle.hwnd.get() as *mut c_void);

        static ICONS: OnceLock<(isize, isize)> = OnceLock::new();
        let (small, big) = *ICONS.get_or_init(|| {
            let Ok(module) = (unsafe { GetModuleHandleW(None) }) else {
                return (0, 0);
            };
            let load = |cx_metric, cy_metric| -> isize {
                let w = unsafe { GetSystemMetrics(cx_metric) };
                let h = unsafe { GetSystemMetrics(cy_metric) };
                unsafe {
                    LoadImageW(
                        Some(module.into()),
                        PCWSTR(1 as *const u16),
                        IMAGE_ICON,
                        w,
                        h,
                        LR_DEFAULTCOLOR,
                    )
                }
                .map(|icon| icon.0 as isize)
                .unwrap_or(0)
            };
            (load(SM_CXSMICON, SM_CYSMICON), load(SM_CXICON, SM_CYICON))
        });

        for (kind, icon) in [(ICON_SMALL, small), (ICON_BIG, big)] {
            if icon != 0 {
                let _ = unsafe {
                    PostMessageW(Some(hwnd), WM_SETICON, WPARAM(kind as usize), LPARAM(icon))
                };
            }
        }
    }
    #[cfg(not(windows))]
    {
        let _ = window;
    }
}

/// Root folders of the built-in drives. Network drives are left out because they can hang.
pub fn local_drives() -> Vec<std::path::PathBuf> {
    #[cfg(windows)]
    {
        use windows::Win32::Storage::FileSystem::GetDriveTypeW;
        use windows::core::HSTRING;
        const DRIVE_FIXED: u32 = 3;
        ('C'..='Z')
            .map(|letter| format!("{letter}:\\"))
            .filter(|root| unsafe { GetDriveTypeW(&HSTRING::from(root.as_str())) } == DRIVE_FIXED)
            .map(Into::into)
            .collect()
    }
    #[cfg(not(windows))]
    {
        Vec::new()
    }
}
