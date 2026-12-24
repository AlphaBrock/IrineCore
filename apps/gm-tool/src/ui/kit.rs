//! Shared layout pieces. Pages are built from these so that spacing, type sizes and
//! the place of each action stay the same everywhere.

use super::FontWeightExt;
use crate::theme::{self, Palette};
use gpui_kit::assets::IconName as LucideIcon;
use gpui_kit::component::{
    Icon, Sizable, WindowExt,
    button::ButtonVariant,
    h_flex,
    input::{Input, InputState},
    separator::Separator,
    tag::Tag,
    v_flex,
};
use gpui_kit::prelude::FluentBuilder as _;
use gpui_kit::*;

/// Width of the detail panel on list pages.
pub const DETAIL_W: f32 = 348.;
/// Text column of form pages.
const COLUMN_W: f32 = 680.;
/// Height of a two-line list row.
pub const ROW_H: f32 = 58.;

pub fn page_title(title: &'static str, pal: Palette) -> Div {
    div()
        .text_size(px(22.))
        .font_semibold()
        .text_color(pal.text)
        .child(title)
}

/// Page title with its actions on the right.
pub fn page_header(title: &'static str, actions: impl IntoElement, pal: Palette) -> Div {
    h_flex()
        .w_full()
        .min_h(px(34.))
        .items_center()
        .justify_between()
        .gap(px(16.))
        .child(page_title(title, pal))
        .child(actions)
}

/// Scrolling page with one centred column.
pub fn column_page(id: &'static str, children: Vec<AnyElement>) -> AnyElement {
    div()
        .id(id)
        .size_full()
        .overflow_y_scroll()
        .child(
            v_flex()
                .w_full()
                .max_w(px(COLUMN_W + 72.))
                .mx_auto()
                .px(px(36.))
                .py(px(28.))
                .gap(px(22.))
                .children(children),
        )
        .into_any_element()
}

/// List on the left, details of the selected row on the right.
pub fn split_page(list: impl IntoElement, detail: impl IntoElement, pal: Palette) -> AnyElement {
    h_flex()
        .size_full()
        .min_w_0()
        .min_h_0()
        .child(
            v_flex()
                .flex_1()
                .h_full()
                .min_w_0()
                .min_h_0()
                .px(px(28.))
                .pt(px(24.))
                .pb(px(20.))
                .gap(px(16.))
                .child(list),
        )
        .child(
            v_flex()
                .w(px(DETAIL_W))
                .flex_none()
                .h_full()
                .min_h_0()
                .border_l_1()
                .border_color(pal.border)
                .bg(pal.card_surface)
                .child(detail),
        )
        .into_any_element()
}

/// Scrolling body of the detail panel.
pub fn detail_body(id: impl Into<ElementId>) -> Stateful<Div> {
    div()
        .id(id)
        .flex()
        .flex_col()
        .flex_1()
        .min_h_0()
        .w_full()
        .overflow_y_scroll()
        .px(px(22.))
        .py(px(24.))
        .gap(px(22.))
}

/// Card that holds a list and fills the rest of the page.
pub fn list_card(pal: Palette, cx: &App) -> Div {
    theme::surface_card(pal, cx)
        .flex_1()
        .min_h_0()
        .w_full()
        .overflow_hidden()
}

/// Two-line clickable row of a list card.
pub fn list_row(
    id: impl Into<ElementId>,
    label: impl Into<SharedString>,
    selected: bool,
    pal: Palette,
) -> Stateful<Div> {
    h_flex()
        .id(id)
        .role(Role::Button)
        .aria_label(label)
        .h(px(ROW_H))
        .flex_none()
        .w_full()
        .px(px(18.))
        .gap(px(14.))
        .items_center()
        .cursor_pointer()
        .border_b_1()
        .border_color(pal.subtle_border)
        .when(selected, |d| d.bg(pal.accent_soft))
        .when(!selected, |d| d.hover(move |s| s.bg(pal.hover_bg)))
}

/// Title and one quiet line below it; takes the free width of a row.
pub fn row_text(
    title: impl Into<SharedString>,
    title_color: Hsla,
    sub: impl Into<SharedString>,
    pal: Palette,
) -> Div {
    let sub = sub.into();
    v_flex()
        .flex_1()
        .min_w_0()
        .gap(px(3.))
        .child(
            div()
                .w_full()
                .truncate()
                .text_size(px(14.))
                .font_medium()
                .text_color(title_color)
                .child(title.into()),
        )
        .when(!sub.is_empty(), |d| {
            d.child(
                div()
                    .w_full()
                    .truncate()
                    .text_size(px(12.))
                    .text_color(pal.text_dimmed)
                    .child(sub),
            )
        })
}

/// Settings-style group: a small heading over a card whose rows are split by hairlines.
pub fn group(title: impl Into<SharedString>, rows: Vec<AnyElement>, pal: Palette, cx: &App) -> Div {
    let title = title.into();
    let last = rows.len().saturating_sub(1);
    v_flex()
        .w_full()
        .gap(px(8.))
        .when(!title.is_empty(), |d| d.child(group_title(title, pal)))
        .child(
            theme::surface_card(pal, cx)
                .w_full()
                .overflow_hidden()
                .children(rows.into_iter().enumerate().map(|(i, row)| {
                    v_flex()
                        .w_full()
                        .child(row)
                        .when(i < last, |d| d.child(Separator::horizontal()))
                })),
        )
}

pub fn group_title(title: impl Into<SharedString>, pal: Palette) -> Div {
    div()
        .px(px(4.))
        .text_size(px(12.))
        .font_semibold()
        .text_color(pal.text_muted)
        .child(title.into())
}

/// One row of a [`group`]: what it is, what it does, and its control.
pub fn row(
    title: impl Into<SharedString>,
    desc: impl Into<SharedString>,
    control: impl IntoElement,
    pal: Palette,
) -> AnyElement {
    let desc = desc.into();
    h_flex()
        .w_full()
        .items_center()
        .justify_between()
        .gap(px(18.))
        .px(px(20.))
        .py(px(14.))
        .child(
            v_flex()
                .flex_1()
                .min_w_0()
                .gap(px(3.))
                .child(
                    div()
                        .text_size(px(14.))
                        .font_medium()
                        .text_color(pal.text)
                        .child(title.into()),
                )
                .when(!desc.is_empty(), |d| {
                    d.child(
                        div()
                            .text_size(px(12.5))
                            .line_height(px(18.))
                            .text_color(pal.text_muted)
                            .child(desc),
                    )
                }),
        )
        .child(div().flex_shrink_0().child(control))
        .into_any_element()
}

/// [`row`] with a text input of fixed width.
pub fn input_row(
    title: impl Into<SharedString>,
    desc: impl Into<SharedString>,
    input: &Entity<InputState>,
    width: f32,
    pal: Palette,
) -> AnyElement {
    row(title, desc, div().w(px(width)).child(Input::new(input)), pal)
}

/// Input under its label.
pub fn field(label: impl Into<SharedString>, input: impl IntoElement, pal: Palette) -> Div {
    v_flex()
        .flex_1()
        .min_w_0()
        .gap(px(6.))
        .child(
            div()
                .text_size(px(12.5))
                .text_color(pal.text_muted)
                .child(label.into()),
        )
        .child(input)
}

/// Heading of a section inside the detail panel.
pub fn section_title(title: impl Into<SharedString>, pal: Palette) -> Div {
    div()
        .text_size(px(13.))
        .font_semibold()
        .text_color(pal.text)
        .child(title.into())
}

/// Label and value on one line.
pub fn fact(label: impl Into<SharedString>, value: impl Into<SharedString>, pal: Palette) -> Div {
    h_flex()
        .w_full()
        .items_start()
        .justify_between()
        .gap(px(14.))
        .text_size(px(13.))
        .child(
            div()
                .flex_shrink_0()
                .text_color(pal.text_muted)
                .child(label.into()),
        )
        .child(
            div()
                .flex_1()
                .min_w_0()
                .text_right()
                .text_color(pal.text)
                .child(value.into()),
        )
}

pub fn pill(text: impl Into<SharedString>, color: Hsla) -> Tag {
    Tag::custom(color.opacity(0.12), color, transparent_black())
        .small()
        .rounded_full()
        .child(text.into())
}

/// Coloured note that explains a problem next to the thing it is about.
pub fn note(text: impl Into<SharedString>, color: Hsla, pal: Palette) -> Div {
    h_flex()
        .w_full()
        .items_start()
        .gap(px(9.))
        .p(px(12.))
        .rounded(px(9.))
        .bg(color.opacity(0.10))
        .child(
            Icon::new(LucideIcon::TriangleAlert)
                .size(px(15.))
                .mt(px(2.))
                .flex_shrink_0()
                .text_color(color),
        )
        .child(
            div()
                .flex_1()
                .min_w_0()
                .text_size(px(12.5))
                .line_height(px(19.))
                .text_color(pal.text)
                .child(text.into()),
        )
}

/// Command text exactly as it will be copied.
pub fn command_line(text: impl Into<SharedString>, pal: Palette) -> Div {
    div()
        .w_full()
        .px(px(12.))
        .py(px(10.))
        .rounded(px(8.))
        .bg(pal.muted_surface)
        .font(theme::mono_font())
        .text_size(px(12.5))
        .line_height(px(19.))
        .text_color(pal.text)
        .child(text.into())
}

pub fn empty_state(
    icon: LucideIcon,
    text: impl Into<SharedString>,
    action: Option<AnyElement>,
    pal: Palette,
) -> Div {
    v_flex()
        .flex_1()
        .size_full()
        .items_center()
        .justify_center()
        .gap(px(12.))
        .p(px(28.))
        .child(Icon::new(icon).size(px(30.)).text_color(pal.text_dimmed.opacity(0.7)))
        .child(
            div()
                .max_w(px(320.))
                .text_center()
                .text_size(px(13.5))
                .line_height(px(21.))
                .text_color(pal.text_muted)
                .child(text.into()),
        )
        .children(action)
}

/// Asks before an action that is hard to take back. Nothing runs unless the user confirms.
pub fn confirm(
    title: impl Into<SharedString>,
    message: impl Into<SharedString>,
    ok_text: &'static str,
    danger: bool,
    window: &mut Window,
    cx: &mut App,
    on_ok: impl Fn(&mut Window, &mut App) + 'static,
) {
    let title = title.into();
    let message = message.into();
    let on_ok = std::rc::Rc::new(on_ok);
    window.open_alert_dialog(cx, move |alert, _, _| {
        let on_ok = on_ok.clone();
        alert
            .confirm()
            .title(title.clone())
            .description(message.clone())
            .ok_text(ok_text)
            .cancel_text("取消")
            .ok_variant(if danger {
                ButtonVariant::Danger
            } else {
                ButtonVariant::Primary
            })
            .on_ok(move |_, window, cx| {
                on_ok(window, cx);
                true
            })
    });
}
