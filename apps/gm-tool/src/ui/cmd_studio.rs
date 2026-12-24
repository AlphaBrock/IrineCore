//! Plume-styled Offline GM & QA Command Builder Studio.

use super::{FontWeightExt, GmStudioApp};
use crate::commands::GM_COMMANDS;
use crate::theme::{self, Palette};
use gpui_kit::assets::IconName as LucideIcon;
use gpui_kit::component::{
    Icon, Selectable, Sizable,
    button::ButtonVariants,
    h_flex,
    input::Input,
    tag::Tag,
    v_flex,
};
use gpui_kit::*;

impl GmStudioApp {
    pub fn render_cmd_studio(
        &self,
        pal: Palette,
        _window: &mut Window,
        cx: &mut Context<Self>,
    ) -> impl IntoElement {
        let kw = self.cmd_search_input.read(cx).value().trim().to_lowercase();
        let categories: &[(&'static str, Option<&'static str>)] = &[
            ("全部", None),
            ("道具与货币", Some("道具与货币")),
            ("角色与成长", Some("角色与成长")),
            ("地图与副本", Some("地图与副本")),
            ("玩家管理与公告", Some("玩家管理与公告")),
            ("热重载与调试", Some("热重载与调试")),
            ("Player-Bots 队友", Some("Player-Bots 队友")),
        ];

        let filtered: Vec<_> = GM_COMMANDS
            .iter()
            .filter(|c| {
                if let Some(cat) = self.cmd_category_filter {
                    if c.category != cat {
                        return false;
                    }
                }
                if !kw.is_empty() {
                    return c.command.to_lowercase().contains(&kw)
                        || c.description.to_lowercase().contains(&kw)
                        || c.syntax.to_lowercase().contains(&kw);
                }
                true
            })
            .collect();

        let selected = GM_COMMANDS
            .iter()
            .find(|c| c.id == self.selected_cmd_id)
            .unwrap_or(&GM_COMMANDS[0]);

        let current_args = self.cmd_args_input.read(cx).value().trim().to_string();
        let preview_cmd = if current_args.is_empty() {
            selected.command.to_string()
        } else {
            format!("{} {}", selected.command, current_args)
        };

        h_flex()
            .size_full()
            .gap(px(16.))
            .px(px(24.))
            .py(px(20.))
            // Left: Searchable command library
            .child(
                v_flex()
                    .flex_1()
                    .h_full()
                    .min_w_0()
                    .gap(px(12.))
                    .child(
                        div()
                            .text_size(px(22.))
                            .font_semibold()
                            .text_color(pal.text)
                            .child("GM 指令"),
                    )
                    .child(
                        Input::new(&self.cmd_search_input).cleanable(true).prefix(
                            Icon::new(LucideIcon::Search)
                                .size(px(14.))
                                .text_color(pal.text_dimmed),
                        ),
                    )
                    .child(
                        h_flex().flex_wrap().gap(px(6.)).children(
                            categories.iter().enumerate().map(|(idx, &(lbl, cat))| {
                                theme::row_button(("cmd-cat", idx))
                                    .outline()
                                    .selected(self.cmd_category_filter == cat)
                                    .label(lbl)
                                    .on_click(cx.listener(move |this, _, _, cx| {
                                        this.cmd_category_filter = cat;
                                        cx.notify();
                                    }))
                            }),
                        ),
                    )
                    .child(
                        v_flex()
                            .id("cmd-list-scroll")
                            .flex_1()
                            .overflow_y_scroll()
                            .gap(px(6.))
                            .children(filtered.into_iter().enumerate().map(|(idx, cmd)| {
                                let is_sel = cmd.id == self.selected_cmd_id;
                                let cid = cmd.id;
                                let def_args = cmd.default_args;
                                h_flex()
                                    .id(("cmd-card", idx))
                                    .cursor_pointer()
                                    .px(px(14.))
                                    .py(px(10.))
                                    .rounded(px(10.))
                                    .border_1()
                                    .border_color(if is_sel { pal.accent } else { pal.border })
                                    .bg(if is_sel { pal.accent_soft } else { pal.card_surface })
                                    .hover(move |s| if is_sel { s } else { s.bg(pal.hover_bg) })
                                    .items_center()
                                    .justify_between()
                                    .gap(px(12.))
                                    .on_click(cx.listener(move |this, _, window, cx| {
                                        this.selected_cmd_id = cid;
                                        this.cmd_args_input
                                            .update(cx, |s, cx| s.set_value(def_args, window, cx));
                                        cx.notify();
                                    }))
                                    .child(
                                        v_flex()
                                            .flex_1()
                                            .min_w_0()
                                            .gap(px(3.))
                                            .child(
                                                h_flex()
                                                    .items_center()
                                                    .gap(px(8.))
                                                    .child(
                                                        div()
                                                            .font(theme::mono_font())
                                                            .text_size(px(13.))
                                                            .font_semibold()
                                                            .text_color(pal.accent)
                                                            .child(cmd.command),
                                                    )
                                                    .child(
                                                        Tag::custom(pal.muted_surface, pal.text_muted, transparent_black())
                                                            .xsmall()
                                                            .child(cmd.category),
                                                    )
                                                    .child(
                                                        div()
                                                            .text_size(px(11.))
                                                            .text_color(pal.text_dimmed)
                                                            .child(format!("权限 {}", cmd.min_level)),
                                                    ),
                                            )
                                            .child(
                                                div()
                                                    .text_size(px(12.))
                                                    .text_color(pal.text_muted)
                                                    .truncate()
                                                    .child(cmd.description),
                                            ),
                                    )
                                    .child(
                                        theme::row_button(("cmd-quick-copy", idx))
                                            .outline()
                                            .icon(LucideIcon::Copy)
                                            .label("复制")
                                            .on_click(cx.listener(move |this, _, window, cx| {
                                                let s = if def_args.is_empty() {
                                                    cmd.command.to_string()
                                                } else {
                                                    format!("{} {}", cmd.command, def_args)
                                                };
                                                this.copy_text(s, cmd.command, window, cx);
                                            })),
                                    )
                            })),
                    ),
            )
            // Right: Command Builder + Verified MapID Reference
            .child(
                v_flex()
                    .w(px(370.))
                    .flex_none()
                    .h_full()
                    .gap(px(12.))
                    .child(
                        theme::surface_card(pal, cx)
                            .p(px(16.))
                            .gap(px(12.))
                            .child(
                                h_flex()
                                    .items_center()
                                    .justify_between()
                                    .child(
                                        h_flex()
                                            .items_center()
                                            .gap(px(8.))
                                            .child(
                                                Icon::new(LucideIcon::Terminal)
                                                    .size(px(15.5))
                                                    .text_color(pal.accent),
                                            )
                                            .child(
                                                div()
                                                    .text_size(px(14.))
                                                    .font_semibold()
                                                    .text_color(pal.text)
                                                    .child("指令参数构造器"),
                                            ),
                                    )
                                    .child(
                                        Tag::custom(pal.muted_surface, pal.text_muted, transparent_black())
                                            .xsmall()
                                            .child(selected.scope),
                                    ),
                            )
                            .child(
                                v_flex()
                                    .gap(px(3.))
                                    .child(
                                        div()
                                            .font(theme::mono_font())
                                            .text_size(px(15.))
                                            .font_semibold()
                                            .text_color(pal.accent)
                                            .child(selected.command),
                                    )
                                    .child(
                                        div()
                                            .text_size(px(12.))
                                            .text_color(pal.text_muted)
                                            .child(selected.description),
                                    ),
                            )
                            .child(
                                v_flex()
                                    .gap(px(5.))
                                    .child(div().text_size(px(12.)).font_medium().text_color(pal.text_muted).child("标准语法"))
                                    .child(
                                        div()
                                            .p(px(10.))
                                            .rounded(px(8.))
                                            .bg(pal.code_bg)
                                            .border_1()
                                            .border_color(pal.code_border)
                                            .font(theme::mono_font())
                                            .text_size(px(12.))
                                            .text_color(pal.text)
                                            .child(selected.syntax),
                                    ),
                            )
                            .child(
                                v_flex()
                                    .gap(px(5.))
                                    .child(div().text_size(px(12.)).font_medium().text_color(pal.text_muted).child("参数"))
                                    .child(Input::new(&self.cmd_args_input)),
                            )
                            .child(
                                v_flex()
                                    .gap(px(5.))
                                    .child(div().text_size(px(12.)).font_medium().text_color(pal.text_muted).child("最终指令预览"))
                                    .child(
                                        div()
                                            .p(px(12.))
                                            .rounded(px(8.))
                                            .bg(pal.code_bg)
                                            .border_1()
                                            .border_color(pal.accent.opacity(0.45))
                                            .font(theme::mono_font())
                                            .text_size(px(13.))
                                            .font_semibold()
                                            .text_color(pal.text)
                                            .child(preview_cmd.clone()),
                                    ),
                            )
                            .child({
                                let to_copy = preview_cmd.clone();
                                theme::action_button("btn-copy-built-cmd")
                                    .primary()
                                    .w_full()
                                    .icon(LucideIcon::Copy)
                                    .label("复制生成指令到剪贴板")
                                    .on_click(cx.listener(move |this, _, window, cx| {
                                        this.copy_text(to_copy.clone(), "GM 指令", window, cx);
                                    }))
                            }),
                    )
                    .child(
                        theme::surface_card(pal, cx)
                            .p(px(16.))
                            .gap(px(8.))
                            .child(
                                div()
                                    .text_size(px(13.5))
                                    .font_semibold()
                                    .text_color(pal.text)
                                    .child("常用主城 MapID 速查（Cap 60 实测）"),
                            )
                            .child(
                                v_flex()
                                    .gap(px(4.))
                                    .font(theme::mono_font())
                                    .text_size(px(12.))
                                    .text_color(pal.text_muted)
                                    .child("1  · 普雷利镇 (PrairieTown)")
                                    .child("5  · 魔法山脊 (ManaRidge)")
                                    .child("8  · 凯德拉关卡 (CataractGateway)")
                                    .child("11 · 神圣天堂 (SaintHaven)")
                                    .child("15 · 莲花沼泽 (LotusMarsh)"),
                            ),
                    ),
            )
    }
}
