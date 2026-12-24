#![cfg_attr(not(debug_assertions), windows_subsystem = "windows")]

mod commands;
mod config;
mod db;
mod dnt;
mod icons;
mod models;
mod platform;
mod theme;
mod ui;

use config::AppConfig;
use gpui_kit::assets::AllAssets;
use gpui_kit::component::TitleBar;
use gpui_kit::{actions, *};
use std::borrow::Cow;

pub const APP_ICON_ASSET: &str = "icons/app-icon.png";

struct AppAssets;

impl AssetSource for AppAssets {
    fn load(&self, path: &str) -> gpui_kit::Result<Option<Cow<'static, [u8]>>> {
        if path == APP_ICON_ASSET {
            return Ok(Some(Cow::Borrowed(include_bytes!(
                "../assets/icon-64.png"
            ))));
        }
        AllAssets.load(path)
    }

    fn list(&self, path: &str) -> gpui_kit::Result<Vec<SharedString>> {
        AllAssets.list(path)
    }
}

actions!(irine_gm_studio, [Quit, RefreshAll]);

fn main() {
    platform::enable_dpi_awareness();

    let app = gpui_kit::application().with_assets(AppAssets);

    app.run(move |cx| {
        gpui_kit::init(cx);

        cx.bind_keys([
            #[cfg(target_os = "macos")]
            KeyBinding::new("cmd-q", Quit, None),
            #[cfg(not(target_os = "macos"))]
            KeyBinding::new("alt-f4", Quit, None),
            KeyBinding::new("ctrl-r", RefreshAll, None),
        ]);

        cx.on_action(|_: &Quit, cx: &mut App| {
            cx.quit();
        });

        let initial_config = AppConfig::load();
        let dark = initial_config.dark_mode;
        let glass = initial_config.glass_mode && platform::supports_glass();

        cx.set_global(theme::ShellVisual { dark, glass });
        theme::apply(cx);

        let mut window_options = WindowOptions {
            window_bounds: Some(WindowBounds::centered(
                None,
                size(px(1420.), px(880.)),
                cx,
            )),
            titlebar: Some(TitleBar::title_bar_options()),
            window_min_size: Some(size(px(1080.), px(680.))),
            ..Default::default()
        };
        if glass {
            if let Some(backdrop) = platform::backdrop() {
                window_options.window_background = backdrop;
            }
        }

        let opening = gpui_kit::open_window(window_options, cx, move |window, cx| {
            window.activate_window();
            window.set_window_title("IrineCore GM Studio — Cap 60 运维控制台");
            platform::set_dark_frame(window, dark);
            platform::set_window_icon(window);
            cx.new(|cx| ui::GmStudioApp::new(initial_config, window, cx))
        });

        cx.spawn(async move |cx| {
            let Ok((handle, _entity)) = opening.await else {
                return;
            };
            let _ = handle.update(cx, |_, window, cx| {
                let is_glass = theme::is_glass(cx);
                gpui_kit::base::Root::update(window, cx, |root, _, _| {
                    if is_glass {
                        root.style().background = Some(transparent_black().into());
                    }
                    root.style().text.font_family = Some(platform::UI_FONT.into());
                    root.style().text.font_fallbacks = Some(theme::ui_fallbacks());
                });
            });
        })
        .detach();
    });
}
