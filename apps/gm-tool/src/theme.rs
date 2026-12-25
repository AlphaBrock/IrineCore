//! Plume-inspired MicaAlt glass + Apple single-accent design system:
//! - Windows 11 22H2+ renders translucent MicaAlt behind floating 16px-rounded panels separated by 10px gaps
//! - Older OSes or solid mode degrade gracefully to the same layout with calm neutral canvases
//! - Single interactive accent `#006CCA` (lightened in dark mode); popovers and inputs stay opaque for legibility

use std::sync::OnceLock;
use std::time::Duration;

use gpui_kit::base::motion::Spring as BaseSpring;
use gpui_kit::component::button::Button;
use gpui_kit::component::{ActiveTheme, Colorize, Theme, ThemeMode};
use gpui_kit::{
    App, BoxShadow, Div, Font, FontFallbacks, Global, Hsla, div, font, point, prelude::*, px, rgb,
    rgba, transparent_black,
};

use crate::platform;

/// Global visual shell state mirroring Plume's `Shell` global.
pub struct ShellVisual {
    pub dark: bool,
    pub glass: bool,
}

impl Global for ShellVisual {}

const HOVER_STEP: f32 = 0.08;
const ACTIVE_STEP: f32 = 0.14;

/// Single Apple/Plume interactive accent color (`#006CCA`).
const ACCENT: u32 = 0x006cca;
const SIDEBAR_ACTIVE_ALPHA: f32 = 0.10;

/// Solid canvas, panel, and popover colors directly aligned with Plume.
const LIGHT_CANVAS: u32 = 0xf4f5f7;
const DARK_CANVAS: u32 = 0x121315;
const LIGHT_BACKGROUND: u32 = 0xffffff;
const DARK_BACKGROUND: u32 = 0x191a1c;
const LIGHT_HOME_CANVAS: u32 = 0xf6f7f9;
const DARK_HOME_CANVAS: u32 = 0x191a1c;
const LIGHT_SIDEBAR: u32 = 0xf2f3f5;
const DARK_SIDEBAR: u32 = 0x1e1f22;
const LIGHT_BORDER: u32 = 0xe4e4e7;
const DARK_POPOVER: u32 = 0x25272b;
const DARK_INPUT: u32 = 0x494b51;

/// Subtle glass tint alpha over MicaAlt for (light, dark) modes.
const GLASS_BAR_ALPHA: (f32, f32) = (0.42, 0.04);

/// Floating panel spacing and corner radius matching Plume.
pub const GAP: f32 = 10.;
pub const PANEL_RADIUS: f32 = 16.;
pub const TOP_BAR_HEIGHT: f32 = 38.;
pub const NAV_RAIL_W: f32 = 196.;

/// Spring physics tokens aligned with Plume's `motion.rs`.
const FADE_FAST: Duration = Duration::from_millis(120);
const CONTROL_SPRING: BaseSpring = BaseSpring::new(Duration::from_millis(200)).with_damping(0.64);
const MOVE_SPRING: BaseSpring = BaseSpring::new(Duration::from_millis(250))
    .with_damping(0.64)
    .with_epsilon(0.1);

pub fn ui_fallbacks() -> FontFallbacks {
    static FALLBACKS: OnceLock<FontFallbacks> = OnceLock::new();
    FALLBACKS
        .get_or_init(|| {
            FontFallbacks::from_fonts(vec![
                platform::UI_FONT.to_string(),
                "Segoe UI Emoji".to_string(),
            ])
        })
        .clone()
}

pub fn mono_fallbacks() -> FontFallbacks {
    static FALLBACKS: OnceLock<FontFallbacks> = OnceLock::new();
    FALLBACKS
        .get_or_init(|| {
            FontFallbacks::from_fonts(vec![
                "Cascadia Mono".to_string(),
                platform::MONO_FONT.to_string(),
                platform::UI_FONT.to_string(),
                "Segoe UI Emoji".to_string(),
            ])
        })
        .clone()
}

pub fn ui_font() -> Font {
    Font {
        fallbacks: Some(ui_fallbacks()),
        ..font(platform::UI_FONT)
    }
}

pub fn mono_font() -> Font {
    Font {
        fallbacks: Some(mono_fallbacks()),
        ..font(platform::MONO_FONT)
    }
}

pub fn is_dark(cx: &App) -> bool {
    cx.try_global::<ShellVisual>()
        .map(|s| s.dark)
        .unwrap_or(false)
}

pub fn is_glass(cx: &App) -> bool {
    cx.try_global::<ShellVisual>()
        .map(|s| s.glass)
        .unwrap_or(false)
}

fn white_alpha(alpha: f32) -> Hsla {
    Hsla::from(rgb(0xffffff)).opacity(alpha)
}

fn glass_tint(cx: &App, (light, dark): (f32, f32)) -> Hsla {
    white_alpha(if is_dark(cx) { dark } else { light })
}

pub fn window_bg(cx: &App) -> Hsla {
    if is_glass(cx) {
        transparent_black()
    } else {
        rgb(if is_dark(cx) {
            DARK_CANVAS
        } else {
            LIGHT_CANVAS
        })
        .into()
    }
}

pub fn panel_bg(cx: &App) -> Hsla {
    if is_glass(cx) {
        glass_tint(cx, GLASS_BAR_ALPHA)
    } else {
        cx.theme().sidebar
    }
}

pub fn nav_selected(cx: &App) -> Hsla {
    if is_glass(cx) {
        white_alpha(if is_dark(cx) { 0.11 } else { 0.86 })
    } else {
        cx.theme().sidebar_accent
    }
}

fn shades(color: Hsla, dark: bool) -> (Hsla, Hsla) {
    if dark {
        (color.lighten(HOVER_STEP), color.lighten(ACTIVE_STEP))
    } else {
        (color.darken(HOVER_STEP), color.darken(ACTIVE_STEP))
    }
}

fn apply_accent(theme: &mut Theme, accent: Hsla, button: Hsla, dark: bool) {
    let white: Hsla = rgb(0xffffff).into();
    let (hover, active) = shades(accent, dark);
    theme.primary = accent;
    theme.tokens.primary = accent.into();
    theme.primary_hover = hover;
    theme.primary_active = active;
    theme.primary_foreground = if dark { rgb(0x0a0a0a).into() } else { white };
    let (hover, active) = shades(button, dark);
    theme.button_primary = button;
    theme.button_primary_hover = hover;
    theme.button_primary_active = active;
    theme.button_primary_foreground = white;
    theme.sidebar_primary = button;
    theme.sidebar_primary_foreground = white;
    theme.link = accent;
}

pub fn apply(cx: &mut App) {
    let dark = is_dark(cx);
    let glass = is_glass(cx);
    let mode = if dark {
        ThemeMode::Dark
    } else {
        ThemeMode::Light
    };
    Theme::change(mode, None, cx);

    let button: Hsla = rgb(ACCENT).into();
    let accent: Hsla = if dark { button.lighten(0.3) } else { button };

    Theme::update(cx, |theme| {
        theme.font_family = platform::UI_FONT.into();
        theme.mono_font_family = platform::MONO_FONT.into();
        theme.radius = px(8.);
        theme.radius_lg = px(12.);
        theme.ring = rgba(if dark { 0xffffff52 } else { 0xa7b1beff }).into();
        theme.motion.duration_fast = FADE_FAST;
        theme.motion.duration_normal = Duration::from_millis(180);
        theme.motion.duration_slow = Duration::from_millis(260);
        theme.motion.spring_control = CONTROL_SPRING;
        theme.motion.spring_move = MOVE_SPRING;
        theme.focus_ring = false;

        apply_accent(theme, accent, button, dark);

        if dark {
            let background: Hsla = rgb(DARK_BACKGROUND).into();
            theme.background = background;
            theme.tokens.background = background.into();
            theme.popover = rgb(DARK_POPOVER).into();
            theme.tokens.popover = theme.popover.into();
            theme.input = rgb(DARK_INPUT).into();
            theme.sidebar = rgb(DARK_SIDEBAR).into();
            let seg_track: Hsla = rgba(0x00000038).into();
            theme.tab_bar_segmented = seg_track;
            theme.tokens.tab_bar_segmented = seg_track.into();
            let muted: Hsla = rgba(0xffffff0f).into();
            theme.muted = muted;
            theme.tokens.muted = muted.into();
            theme.skeleton = rgba(0xffffff14).into();
            theme.secondary_hover = rgba(0xffffff16).into();
            let thumb: Hsla = rgb(0xffffff).into();
            let track: Hsla = rgba(0xffffff2e).into();
            theme.switch_thumb = thumb;
            theme.tokens.switch_thumb = thumb.into();
            theme.switch = track;
            theme.tokens.switch = track.into();
        } else {
            let background: Hsla = rgb(LIGHT_BACKGROUND).into();
            theme.background = background;
            theme.tokens.background = background.into();
            theme.border = rgb(LIGHT_BORDER).into();
            theme.sidebar = rgb(LIGHT_SIDEBAR).into();
            let seg_track: Hsla = rgba(0x0f172a0d).into();
            theme.tab_bar_segmented = seg_track;
            theme.tokens.tab_bar_segmented = seg_track.into();
            let muted: Hsla = rgba(0x0f172a0a).into();
            theme.muted = muted;
            theme.tokens.muted = muted.into();
            theme.skeleton = rgb(0xf0f1f4).into();
            theme.secondary_hover = rgba(0x0f172a12).into();
        }

        // Tables sit on a card and take its colour.
        theme.table = transparent_black();
        theme.tokens.table = theme.table.into();
        theme.table_head = transparent_black();
        theme.tokens.table_head = theme.table_head.into();
        theme.table_head_foreground = theme.muted_foreground;

        theme.tab_bar = theme.sidebar;
        theme.tokens.tab_bar = theme.sidebar.into();
        theme.tab_active = theme.background;
        theme.tokens.tab_active = theme.background.into();
        theme.tab_active_foreground = theme.foreground;
        theme.tab_foreground = theme.muted_foreground;

        theme.title_bar = theme.background;
        theme.title_bar_border = theme.border;
        theme.sidebar_border = theme.border;
        theme.sidebar_accent = accent.opacity(if dark { 0.18 } else { SIDEBAR_ACTIVE_ALPHA });
        theme.sidebar_accent_foreground = theme.foreground;

        if glass {
            theme.title_bar = transparent_black();
            theme.sidebar = transparent_black();
            theme.border = if dark {
                Hsla::from(rgb(0xffffff)).opacity(0.09)
            } else {
                Hsla::from(rgb(0x0f172a)).opacity(0.09)
            };
            theme.sidebar_border = theme.border;
        }
    });
}

/// Subtle elevation shadow for cards resting on the neutral workspace canvas (matches Plume).
pub fn card_shadow(cx: &App) -> Vec<BoxShadow> {
    let dark = is_dark(cx);
    vec![
        BoxShadow {
            color: rgba(if dark { 0x00000038 } else { 0x0f172a0b }).into(),
            offset: point(px(0.), px(2.)),
            blur_radius: px(8.),
            spread_radius: px(-1.),
            inset: false,
        },
        BoxShadow {
            color: rgba(if dark { 0x00000024 } else { 0x0f172a06 }).into(),
            offset: point(px(0.), px(1.)),
            blur_radius: px(2.),
            spread_radius: px(0.),
            inset: false,
        },
    ]
}

/// Standard primary action button matching Plume (34px height, 15px horizontal padding, 7px radius).
pub fn action_button(id: impl Into<gpui_kit::ElementId>) -> Button {
    Button::new(id)
        .h(px(34.))
        .px(px(15.))
        .rounded(px(7.))
        .text_size(px(13.5))
}

/// Standard toolbar / secondary button (32px height, breathable vertical alignment for CJK labels).
pub fn tool_button(id: impl Into<gpui_kit::ElementId>) -> Button {
    Button::new(id)
        .h(px(32.))
        .px(px(12.))
        .rounded(px(7.))
        .text_size(px(13.))
}

/// Compact inline / table-row / chip button (28px height — never cramped like 20px xsmall).
pub fn row_button(id: impl Into<gpui_kit::ElementId>) -> Button {
    Button::new(id)
        .h(px(28.))
        .px(px(10.))
        .rounded(px(6.))
        .text_size(px(12.5))
}

/// Elevated Plume card surface with crisp 1px border and subtle shadow.
pub fn surface_card(pal: Palette, cx: &App) -> Div {
    div()
        .flex()
        .flex_col()
        .rounded(px(12.))
        .bg(pal.card_surface)
        .border_1()
        .border_color(pal.border)
        .shadow(card_shadow(cx))
}

#[derive(Clone, Copy)]
pub struct Palette {
    pub canvas_bg: Hsla,
    pub sidebar_bg: Hsla,
    pub home_canvas_bg: Hsla,
    pub card_surface: Hsla,
    pub muted_surface: Hsla,
    pub panel_border: Hsla,
    pub border: Hsla,
    pub subtle_border: Hsla,
    pub text: Hsla,
    pub text_muted: Hsla,
    pub text_dimmed: Hsla,
    pub accent: Hsla,
    pub accent_soft: Hsla,
    pub active_bg: Hsla,
    pub hover_bg: Hsla,
    pub status_ok: Hsla,
    pub status_warn: Hsla,
    pub status_err: Hsla,
}

pub fn palette(cx: &App) -> Palette {
    let theme = cx.theme();
    let dark = is_dark(cx);
    let glass = is_glass(cx);
    let accent = theme.primary;
    let border = theme.border;

    if dark {
        Palette {
            canvas_bg: window_bg(cx),
            sidebar_bg: panel_bg(cx),
            home_canvas_bg: rgb(DARK_HOME_CANVAS).into(),
            card_surface: rgb(0x222428).into(),
            muted_surface: white_alpha(0.06),
            panel_border: if glass { white_alpha(0.08) } else { border },
            border: rgba(0xffffff16).into(),
            subtle_border: rgba(0xffffff10).into(),
            text: theme.foreground,
            text_muted: theme.muted_foreground,
            text_dimmed: rgb(0x7c8391).into(),
            accent,
            accent_soft: accent.opacity(0.16),
            active_bg: nav_selected(cx),
            hover_bg: white_alpha(0.06),
            status_ok: rgb(0x30d158).into(),
            status_warn: rgb(0xff9f0a).into(),
            status_err: rgb(0xff453a).into(),
        }
    } else {
        Palette {
            canvas_bg: window_bg(cx),
            sidebar_bg: panel_bg(cx),
            home_canvas_bg: rgb(LIGHT_HOME_CANVAS).into(),
            card_surface: rgb(0xffffff).into(),
            muted_surface: rgb(0xf1f2f5).into(),
            panel_border: if glass {
                Hsla::from(rgb(0x0f172a)).opacity(0.08)
            } else {
                rgb(LIGHT_BORDER).into()
            },
            border: rgb(LIGHT_BORDER).into(),
            subtle_border: rgb(0xededf0).into(),
            text: rgb(0x1d1d1f).into(),
            text_muted: rgb(0x52525b).into(),
            text_dimmed: rgb(0x71717a).into(),
            accent,
            accent_soft: accent.opacity(0.10),
            active_bg: nav_selected(cx),
            hover_bg: rgba(0x0f172a08).into(),
            status_ok: rgb(0x34c759).into(),
            status_warn: rgb(0xd97706).into(),
            status_err: rgb(0xff3b30).into(),
        }
    }
}

/// Subtle, restrained Dragon Nest rarity tint (maintains Plume readability on both light & dark surfaces).
pub fn rank_color(rank: i32, dark: bool) -> Hsla {
    if dark {
        match rank {
            1 => rgb(0x4ade80).into(), // Magic (C)
            2 => rgb(0x60a5fa).into(), // Rare (B)
            3 => rgb(0xfbbf24).into(), // Epic (A)
            4 => rgb(0xc084fc).into(), // Unique (S)
            5 => rgb(0xf87171).into(), // Legend (L)
            6 => rgb(0xfde047).into(), // Ancient
            _ => rgb(0xe4e4e7).into(), // Normal (D)
        }
    } else {
        match rank {
            1 => rgb(0x15803d).into(), // Magic (C)
            2 => rgb(0x0369a1).into(), // Rare (B)
            3 => rgb(0xb45309).into(), // Epic (A)
            4 => rgb(0x7e22ce).into(), // Unique (S)
            5 => rgb(0xb91c1c).into(), // Legend (L)
            6 => rgb(0xa16207).into(), // Ancient
            _ => rgb(0x1d1d1f).into(), // Normal (D)
        }
    }
}
