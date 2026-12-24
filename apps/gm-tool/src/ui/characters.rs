//! Plume-styled Character Manager & Safe Offline Editor (`CharacterStatus` direct write).

use super::{FontWeightExt, GmStudioApp, NavPage};
use crate::db;
use crate::models::{class_name, format_copper};
use crate::theme::{self, Palette};
use gpui_kit::assets::IconName as LucideIcon;
use gpui_kit::component::{
    Icon, Sizable,
    button::ButtonVariants,
    h_flex,
    input::Input,
    switch::Switch,
    tag::Tag,
    v_flex,
};
use gpui_kit::prelude::FluentBuilder as _;
use gpui_kit::*;

impl GmStudioApp {
    fn save_selected_character(
        &mut self,
        character_id: i64,
        character_name: String,
        window: &mut Window,
        cx: &mut Context<Self>,
    ) {
        let level = match self.edit_char_level_input.read(cx).value().trim().parse::<u8>() {
            Ok(v) if (1..=60).contains(&v) => v,
            _ => {
                Self::notify_err(window, cx, "等级无效", "Cap 60 等级范围须在 1 ~ 60 之间");
                return;
            }
        };
        let gold = match self.edit_char_gold_input.read(cx).value().trim().parse::<i64>() {
            Ok(v) if v >= 0 => v,
            _ => {
                Self::notify_err(window, cx, "金币无效", "请输入非负整数金币数");
                return;
            }
        };
        let ftg = self
            .edit_char_ftg_input
            .read(cx)
            .value()
            .trim()
            .parse::<i16>()
            .unwrap_or(700);
        let rebirth = self
            .edit_char_rebirth_input
            .read(cx)
            .value()
            .trim()
            .parse::<u8>()
            .unwrap_or(5);
        let sp = self
            .edit_char_sp_input
            .read(cx)
            .value()
            .trim()
            .parse::<i16>()
            .unwrap_or(0);

        let prof = self.config.active_profile().clone();
        let copper = gold.saturating_mul(10_000);
        self.busy_task = Some(format!("保存角色 {} 属性...", character_name));
        cx.notify();

        let task = cx.background_executor().spawn(async move {
            db::runtime().block_on(db::update_character_offline(
                &prof,
                character_id,
                level,
                copper,
                ftg,
                rebirth,
                sp,
            ))
        });

        cx.spawn_in(window, async move |this, cx| {
            let res = task.await;
            let _ = this.update_in(cx, |app, window, cx| {
                app.busy_task = None;
                match res {
                    Ok(()) => {
                        app.push_audit(
                            "角色",
                            format!(
                                "已更新角色 {} (Lv.{}, {}金, FTG={}, SP={})",
                                character_name, level, gold, ftg, sp
                            ),
                            true,
                        );
                        Self::notify_ok(
                            window,
                            cx,
                            "角色数据已保存",
                            format!("{} 已更新为 Lv.{} / {}金（建议角色下线后操作以避免回档）", character_name, level, gold),
                        );
                        app.fetch_characters(window, cx);
                    }
                    Err(e) => Self::notify_err(window, cx, "保存角色失败", format!("{:#}", e)),
                }
                cx.notify();
            });
        })
        .detach();
    }

    fn toggle_character_delete(
        &mut self,
        character_id: i64,
        character_name: String,
        deleted: bool,
        window: &mut Window,
        cx: &mut Context<Self>,
    ) {
        let prof = self.config.active_profile().clone();
        self.busy_task = Some(format!(
            "{}角色 {}...",
            if deleted { "软删除" } else { "恢复" },
            character_name
        ));
        cx.notify();

        let task = cx.background_executor().spawn(async move {
            db::runtime().block_on(db::set_character_deleted(&prof, character_id, deleted))
        });
        cx.spawn_in(window, async move |this, cx| {
            let res = task.await;
            let _ = this.update_in(cx, |app, window, cx| {
                app.busy_task = None;
                match res {
                    Ok(()) => {
                        let act = if deleted { "软删除" } else { "恢复" };
                        app.push_audit("角色", format!("已{}角色 {}", act, character_name), true);
                        Self::notify_ok(window, cx, "操作完成", format!("已{}角色 {}", act, character_name));
                        app.fetch_characters(window, cx);
                    }
                    Err(e) => Self::notify_err(window, cx, "操作失败", format!("{:#}", e)),
                }
                cx.notify();
            });
        })
        .detach();
    }

    pub fn render_characters(
        &self,
        pal: Palette,
        _window: &mut Window,
        cx: &mut Context<Self>,
    ) -> impl IntoElement {
        let selected = self
            .selected_character_id
            .and_then(|id| self.characters.iter().find(|c| c.character_id == id))
            .cloned();

        h_flex()
            .size_full()
            .gap(px(16.))
            .px(px(24.))
            .py(px(20.))
            // Left: Character list
            .child(
                v_flex()
                    .flex_1()
                    .h_full()
                    .min_w_0()
                    .gap(px(12.))
                    .child(
                        h_flex()
                            .items_center()
                            .justify_between()
                            .child(
                                div()
                                    .text_size(px(22.))
                                    .font_semibold()
                                    .text_color(pal.text)
                                    .child("角色"),
                            )
                            .child(
                                theme::tool_button("char-refresh")
                                    .outline()
                                    .icon(LucideIcon::RefreshCw)
                                    .label("刷新")
                                    .on_click(cx.listener(|this, _, window, cx| {
                                        this.fetch_characters(window, cx);
                                    })),
                            ),
                    )
                    .child(
                        h_flex()
                            .gap(px(10.))
                            .items_center()
                            .child(
                                div().flex_1().child(
                                    Input::new(&self.char_search_input).cleanable(true).prefix(
                                        Icon::new(LucideIcon::Search)
                                            .size(px(14.))
                                            .text_color(pal.text_dimmed),
                                    ),
                                ),
                            )
                            .child(
                                theme::tool_button("char-search-btn")
                                    .outline()
                                    .label("查询")
                                    .on_click(cx.listener(|this, _, window, cx| {
                                        this.fetch_characters(window, cx);
                                    })),
                            )
                            .child(
                                Switch::new("sw-show-del-chars")
                                    .checked(self.show_deleted_chars)
                                    .label("含已删")
                                    .on_change(cx.listener(|this, checked: &bool, window, cx| {
                                        this.show_deleted_chars = *checked;
                                        this.fetch_characters(window, cx);
                                    })),
                            ),
                    )
                    .child(
                        theme::surface_card(pal, cx)
                            .flex_1()
                            .min_h_0()
                            .overflow_hidden()
                            .child(
                                h_flex()
                                    .h(px(32.))
                                    .px(px(14.))
                                    .border_b_1()
                                    .border_color(pal.border)
                                    .bg(pal.muted_surface)
                                    .items_center()
                                    .text_size(px(11.5))
                                    .font_semibold()
                                    .text_color(pal.text_muted)
                                    .child(div().flex_1().child("角色名"))
                                    .child(div().w(px(76.)).child("职业"))
                                    .child(div().w(px(58.)).child("等级"))
                                    .child(div().w(px(124.)).child("身上金币"))
                                    .child(div().w(px(112.)).child("所属账号"))
                                    .child(div().w(px(62.)).child("状态")),
                            )
                            .child(
                                v_flex()
                                    .id("chars-list-scroll")
                                    .flex_1()
                                    .overflow_y_scroll()
                                    .when(self.characters.is_empty(), |s| {
                                        s.items_center().justify_center().p_8().child(
                                            div()
                                                .text_size(px(13.))
                                                .text_color(pal.text_muted)
                                                .child("暂无角色数据（连接数据库后点击“刷新角色”）"),
                                        )
                                    })
                                    .children(self.characters.iter().map(|ch| {
                                        let ch_clone = ch.clone();
                                        let cid = ch.character_id;
                                        let is_sel = self.selected_character_id == Some(cid);
                                        h_flex()
                                            .id(("char-row", cid as usize))
                                            .cursor_pointer()
                                            .h(px(40.))
                                            .px(px(14.))
                                            .items_center()
                                            .border_b_1()
                                            .border_color(pal.subtle_border)
                                            .bg(if is_sel { pal.accent_soft } else { transparent_black() })
                                            .hover(move |s| if is_sel { s } else { s.bg(pal.hover_bg) })
                                            .on_click(cx.listener(move |this, _, window, cx| {
                                                this.selected_character_id = Some(cid);
                                                this.sync_char_editor_inputs(&ch_clone, window, cx);
                                                cx.notify();
                                            }))
                                            .child(
                                                div()
                                                    .flex_1()
                                                    .text_size(px(13.))
                                                    .font_medium()
                                                    .text_color(pal.text)
                                                    .child(ch.character_name.clone()),
                                            )
                                            .child(
                                                div().w(px(76.)).child(
                                                    Tag::custom(pal.muted_surface, pal.text_muted, transparent_black())
                                                        .xsmall()
                                                        .child(class_name(ch.class_code)),
                                                ),
                                            )
                                            .child(
                                                div()
                                                    .w(px(58.))
                                                    .font(theme::mono_font())
                                                    .text_size(px(12.))
                                                    .font_semibold()
                                                    .text_color(pal.text)
                                                    .child(format!("Lv.{}", ch.level)),
                                            )
                                            .child(
                                                div()
                                                    .w(px(124.))
                                                    .font(theme::mono_font())
                                                    .text_size(px(12.))
                                                    .text_color(pal.text_muted)
                                                    .child(format_copper(ch.coin)),
                                            )
                                            .child(
                                                div()
                                                    .w(px(112.))
                                                    .text_size(px(12.))
                                                    .text_color(pal.text_dimmed)
                                                    .truncate()
                                                    .child(ch.account_name.clone()),
                                            )
                                            .child(div().w(px(62.)).child(if ch.delete_flag {
                                                Tag::custom(pal.status_err.opacity(0.14), pal.status_err, transparent_black())
                                                    .xsmall()
                                                    .child("已删")
                                            } else {
                                                Tag::custom(pal.status_ok.opacity(0.14), pal.status_ok, transparent_black())
                                                    .xsmall()
                                                    .child("正常")
                                            }))
                                    })),
                            ),
                    ),
            )
            // Right: Character editor
            .child(
                v_flex()
                    .id("char-inspector-scroll")
                    .w(px(364.))
                    .flex_none()
                    .h_full()
                    .overflow_y_scroll()
                    .gap(px(12.))
                    .child(if let Some(ch) = selected {
                        self.render_character_inspector(ch, pal, cx).into_any_element()
                    } else {
                        theme::surface_card(pal, cx)
                            .items_center()
                            .justify_center()
                            .p(px(28.))
                            .gap(px(10.))
                            .child(
                                Icon::new(LucideIcon::UserCheck)
                                    .size(px(28.))
                                    .text_color(pal.text_dimmed),
                            )
                            .child(
                                div()
                                    .text_size(px(13.))
                                    .text_color(pal.text_muted)
                                    .child("点击左侧角色进行安全离线属性编辑或发送邮件"),
                            )
                            .into_any_element()
                    }),
            )
    }

    fn render_character_inspector(
        &self,
        ch: crate::models::CharacterRow,
        pal: Palette,
        cx: &mut Context<Self>,
    ) -> impl IntoElement {
        let cid = ch.character_id;
        let cname = ch.character_name.clone();
        let deleted = ch.delete_flag;

        v_flex()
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
                                v_flex()
                                    .child(
                                        div()
                                            .text_size(px(15.))
                                            .font_semibold()
                                            .text_color(pal.text)
                                            .child(ch.character_name.clone()),
                                    )
                                    .child(
                                        div()
                                            .font(theme::mono_font())
                                            .text_size(px(11.5))
                                            .text_color(pal.text_dimmed)
                                            .child(format!(
                                                "CharID #{} · 账号 #{} ({}) · Map {}",
                                                ch.character_id, ch.account_id, ch.account_name, ch.last_map_id
                                            )),
                                    ),
                            )
                            .child(
                                Tag::custom(pal.accent_soft, pal.accent, transparent_black())
                                    .small()
                                    .child(class_name(ch.class_code)),
                            ),
                    )
                    .child(
                        div()
                            .font(theme::mono_font())
                            .text_size(px(11.5))
                            .text_color(pal.text_dimmed)
                            .child(format!(
                                "仓库 {} · 上次登录 {}",
                                format_copper(ch.warehouse_coin),
                                ch.last_login_date
                            )),
                    )
                    .child(
                        h_flex()
                            .gap(px(8.))
                            .child({
                                let nm = cname.clone();
                                theme::action_button("char-send-mail")
                                    .primary()
                                    .flex_1()
                                    .icon(LucideIcon::Mail)
                                    .label("发邮件")
                                    .on_click(cx.listener(move |this, _, window, cx| {
                                        this.mail_broadcast_mode = false;
                                        this.right_panel_open = true;
                                        this.right_panel_mode = super::CatalogRightPanel::Mail;
                                        this.mail_receiver_input
                                            .update(cx, |s, cx| s.set_value(nm.clone(), window, cx));
                                        this.active_page = NavPage::ItemsMail;
                                        cx.notify();
                                    }))
                            })
                            .child({
                                let nm = cname.clone();
                                if deleted {
                                    theme::tool_button("char-restore")
                                        .outline()
                                        .icon(LucideIcon::RotateCcw)
                                        .label("恢复")
                                        .on_click(cx.listener(move |this, _, window, cx| {
                                            this.toggle_character_delete(cid, nm.clone(), false, window, cx);
                                        }))
                                } else {
                                    theme::tool_button("char-soft-del")
                                        .danger()
                                        .icon(LucideIcon::Trash)
                                        .label("软删")
                                        .on_click(cx.listener(move |this, _, window, cx| {
                                            this.toggle_character_delete(cid, nm.clone(), true, window, cx);
                                        }))
                                }
                            }),
                    ),
            )
            .child(
                theme::surface_card(pal, cx)
                    .p(px(16.))
                    .gap(px(12.))
                    .child(
                        h_flex()
                            .items_center()
                            .justify_between()
                            .child(
                                div()
                                    .text_size(px(13.5))
                                    .font_semibold()
                                    .text_color(pal.text)
                                    .child("离线编辑"),
                            )
                            .child(
                                h_flex()
                                    .gap(px(5.))
                                    .child(
                                        theme::row_button("cp-lv60")
                                            .outline()
                                            .label("60级")
                                            .on_click(cx.listener(|this, _, window, cx| {
                                                this.edit_char_level_input
                                                    .update(cx, |s, cx| s.set_value("60", window, cx));
                                            })),
                                    )
                                    .child(
                                        theme::row_button("cp-ftg")
                                            .outline()
                                            .label("满疲劳")
                                            .on_click(cx.listener(|this, _, window, cx| {
                                                this.edit_char_ftg_input
                                                    .update(cx, |s, cx| s.set_value("700", window, cx));
                                            })),
                                    )
                                    .child(
                                        theme::row_button("cp-gold")
                                            .outline()
                                            .label("1万金")
                                            .on_click(cx.listener(|this, _, window, cx| {
                                                this.edit_char_gold_input
                                                    .update(cx, |s, cx| s.set_value("10000", window, cx));
                                            })),
                                    ),
                            ),
                    )
                    .child(
                        h_flex()
                            .gap(px(8.))
                            .child(
                                v_flex()
                                    .flex_1()
                                    .gap(px(5.))
                                    .child(div().text_size(px(12.)).font_medium().text_color(pal.text_muted).child("等级 (1~60)"))
                                    .child(Input::new(&self.edit_char_level_input)),
                            )
                            .child(
                                v_flex()
                                    .flex_1()
                                    .gap(px(5.))
                                    .child(div().text_size(px(12.)).font_medium().text_color(pal.text_muted).child("金币 (金)"))
                                    .child(Input::new(&self.edit_char_gold_input)),
                            ),
                    )
                    .child(
                        h_flex()
                            .gap(px(8.))
                            .child(
                                v_flex()
                                    .flex_1()
                                    .gap(px(5.))
                                    .child(div().text_size(px(12.)).font_medium().text_color(pal.text_muted).child("疲劳"))
                                    .child(Input::new(&self.edit_char_ftg_input)),
                            )
                            .child(
                                v_flex()
                                    .flex_1()
                                    .gap(px(5.))
                                    .child(div().text_size(px(12.)).font_medium().text_color(pal.text_muted).child("复活币"))
                                    .child(Input::new(&self.edit_char_rebirth_input)),
                            )
                            .child(
                                v_flex()
                                    .flex_1()
                                    .gap(px(5.))
                                    .child(div().text_size(px(12.)).font_medium().text_color(pal.text_muted).child("技能点"))
                                    .child(Input::new(&self.edit_char_sp_input)),
                            ),
                    )
                    .child({
                        let nm = cname.clone();
                        theme::action_button("btn-save-char")
                            .primary()
                            .w_full()
                            .icon(LucideIcon::Save)
                            .label("保存修改")
                            .loading(self.busy_task.is_some())
                            .on_click(cx.listener(move |this, _, window, cx| {
                                this.save_selected_character(cid, nm.clone(), window, cx);
                            }))
                    }),
            )
    }
}
