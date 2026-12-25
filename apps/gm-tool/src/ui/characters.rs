//! Characters: search, edit stored attributes while offline, delete and restore.

use super::char_picker::PickerSlot;
use super::{FontWeightExt, GmStudioApp, NavPage, kit};
use crate::db;
use crate::models::{CharacterRef, CharacterRow, class_name, format_copper};
use crate::theme::{self, Palette};
use gpui_kit::assets::IconName as LucideIcon;
use gpui_kit::component::{
    Disableable, Icon,
    button::ButtonVariants,
    h_flex,
    input::{Input, InputState, NumberInput},
    separator::Separator,
    switch::Switch,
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
        let level = match self
            .edit_char_level_input
            .read(cx)
            .value()
            .trim()
            .parse::<u8>()
        {
            Ok(v) if (1..=60).contains(&v) => v,
            _ => {
                Self::notify_err(window, cx, "等级无效", "Cap 60 等级范围须在 1 ~ 60 之间");
                return;
            }
        };
        let gold = match self
            .edit_char_gold_input
            .read(cx)
            .value()
            .trim()
            .parse::<i64>()
        {
            Ok(v) if v >= 0 => v,
            _ => {
                Self::notify_err(window, cx, "金币无效", "请输入非负整数金币数");
                return;
            }
        };
        // A typo must not quietly overwrite the stored value with a default.
        let Ok(ftg) = self
            .edit_char_ftg_input
            .read(cx)
            .value()
            .trim()
            .parse::<i16>()
        else {
            Self::notify_err(window, cx, "疲劳无效", "请输入 0 到 32767 的整数");
            return;
        };
        let Ok(rebirth) = self
            .edit_char_rebirth_input
            .read(cx)
            .value()
            .trim()
            .parse::<u8>()
        else {
            Self::notify_err(window, cx, "复活币无效", "请输入 0 到 255 的整数");
            return;
        };
        let Ok(sp) = self
            .edit_char_sp_input
            .read(cx)
            .value()
            .trim()
            .parse::<i16>()
        else {
            Self::notify_err(window, cx, "技能点无效", "请输入 0 到 32767 的整数");
            return;
        };

        let Some(before) = self
            .characters
            .iter()
            .find(|c| c.character_id == character_id)
            .cloned()
        else {
            return;
        };
        // Only what changed is written, so values the list no longer has right stay as they are.
        let mut edit = db::CharacterEdit::default();
        let mut changes: Vec<String> = Vec::new();
        if level != before.level {
            let Some(exp) = self.catalog.exp_for_level(before.job_code, level) else {
                Self::notify_err(
                    window,
                    cx,
                    "暂时不能改等级",
                    "改等级要同时改经验，经验表在游戏数据里。请先在“设置”里选择游戏数据目录。",
                );
                return;
            };
            edit.level = Some((level, exp));
            changes.push(format!("等级 {level}"));
        }
        if gold != before.coin / 10_000 {
            // The field only shows whole gold; keep the silver and copper.
            edit.coin_copper = Some(gold.saturating_mul(10_000) + before.coin % 10_000);
            changes.push(format!("{gold} 金"));
        }
        if ftg != before.fatigue {
            edit.fatigue = Some(ftg);
            changes.push(format!("疲劳 {ftg}"));
        }
        if rebirth != before.rebirth_coin {
            edit.rebirth_coin = Some(rebirth);
            changes.push(format!("复活币 {rebirth}"));
        }
        if sp != before.skill_point {
            edit.skill_point = Some(sp);
            changes.push(format!("技能点 {sp}"));
        }
        if changes.is_empty() {
            Self::notify_info(window, cx, "没有改动", "数值和现在的一样");
            return;
        }
        let changes = changes.join("、");

        let prof = self.config.active_profile().clone();
        self.busy_task = Some(format!("保存角色 {} 属性...", character_name));
        cx.notify();

        let task = cx.background_executor().spawn(async move {
            db::runtime().block_on(db::update_character_offline(&prof, character_id, &edit))
        });

        cx.spawn_in(window, async move |this, cx| {
            let res = task.await;
            let _ = this.update_in(cx, |app, window, cx| {
                app.busy_task = None;
                match res {
                    Ok(()) => {
                        app.push_audit(
                            "角色",
                            format!("已更新角色 {character_name}：{changes}"),
                            true,
                        );
                        Self::notify_ok(
                            window,
                            cx,
                            "角色数据已保存",
                            format!("{character_name}：{changes}"),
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
                        Self::notify_ok(
                            window,
                            cx,
                            "操作完成",
                            format!("已{}角色 {}", act, character_name),
                        );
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
        let rows: Vec<AnyElement> = self
            .characters
            .iter()
            .map(|ch| self.render_character_row(ch, pal, cx))
            .collect();

        let list = v_flex()
            .size_full()
            .min_h_0()
            .gap(px(16.))
            .child(kit::page_header(
                "角色",
                Switch::new("sw-show-del-chars")
                    .checked(self.show_deleted_chars)
                    .label("显示已删除")
                    .on_change(cx.listener(|this, checked: &bool, window, cx| {
                        this.show_deleted_chars = *checked;
                        this.fetch_characters(window, cx);
                    })),
                pal,
            ))
            .child(
                Input::new(&self.char_search_input).cleanable(true).prefix(
                    Icon::new(LucideIcon::Search)
                        .size(px(15.))
                        .text_color(pal.text_dimmed),
                ),
            )
            .child(kit::list_card(pal, cx).child(if rows.is_empty() {
                kit::empty_state(LucideIcon::UserCheck, self.no_rows_text("角色"), None, pal)
                    .into_any_element()
            } else {
                div()
                    .id("chars-list-scroll")
                    .flex()
                    .flex_col()
                    .size_full()
                    .overflow_y_scroll()
                    .children(rows)
                    .into_any_element()
            }));

        let selected = self
            .selected_character_id
            .and_then(|id| self.characters.iter().find(|c| c.character_id == id))
            .cloned();
        let detail = match selected {
            Some(ch) => self.render_character_detail(ch, pal, cx),
            None => kit::empty_state(
                LucideIcon::MousePointerClick,
                "选中一个角色，可以改属性或发邮件",
                None,
                pal,
            )
            .into_any_element(),
        };

        kit::split_page(list, detail, pal)
    }

    fn render_character_row(
        &self,
        ch: &CharacterRow,
        pal: Palette,
        cx: &mut Context<Self>,
    ) -> AnyElement {
        let cid = ch.character_id;
        let row = ch.clone();
        kit::list_row(
            ("char-row", cid as usize),
            ch.character_name.clone(),
            self.selected_character_id == Some(cid),
            pal,
        )
        .on_click(cx.listener(move |this, _, window, cx| {
            this.selected_character_id = Some(cid);
            this.sync_char_editor_inputs(&row, window, cx);
            cx.notify();
        }))
        .child(kit::row_text(
            ch.character_name.clone(),
            pal.text,
            format!(
                "Lv.{} {} · 账号 {}",
                ch.level,
                class_name(ch.class_code),
                ch.account_name
            ),
            pal,
        ))
        .when(ch.delete_flag, |d| {
            d.child(kit::pill("已删除", pal.status_err))
        })
        .child(
            div()
                .flex_none()
                .text_size(px(13.))
                .text_color(pal.text_muted)
                .child(format!("{} 金", ch.coin / 10_000)),
        )
        .into_any_element()
    }

    fn render_character_detail(
        &self,
        ch: CharacterRow,
        pal: Palette,
        cx: &mut Context<Self>,
    ) -> AnyElement {
        let cid = ch.character_id;
        let deleted = ch.delete_flag;
        let mail_to = CharacterRef::from(&ch);
        let save_name = ch.character_name.clone();
        let del_name = ch.character_name.clone();

        let preset = |id: &'static str,
                      label: &'static str,
                      input: &Entity<InputState>,
                      value: &'static str,
                      cx: &mut Context<Self>| {
            let input = input.clone();
            theme::row_button(id)
                .outline()
                .label(label)
                .on_click(cx.listener(move |_, _, window, cx| {
                    input.update(cx, |s, cx| s.set_value(value, window, cx));
                }))
        };

        kit::detail_body("char-detail-scroll")
            .child(
                v_flex()
                    .w_full()
                    .gap(px(4.))
                    .child(
                        h_flex()
                            .w_full()
                            .items_center()
                            .gap(px(8.))
                            .child(
                                div()
                                    .min_w_0()
                                    .truncate()
                                    .text_size(px(16.))
                                    .line_height(px(23.))
                                    .font_semibold()
                                    .text_color(pal.text)
                                    .child(ch.character_name.clone()),
                            )
                            .when(deleted, |d| d.child(kit::pill("已删除", pal.status_err))),
                    )
                    .child(
                        div()
                            .text_size(px(12.5))
                            .text_color(pal.text_muted)
                            .child(format!(
                                "Lv.{} {} · 编号 {cid}",
                                ch.level,
                                class_name(ch.class_code)
                            )),
                    ),
            )
            .child(
                v_flex()
                    .w_full()
                    .gap(px(10.))
                    .child(kit::fact(
                        "账号",
                        format!("{}（{}）", ch.account_name, ch.account_id),
                        pal,
                    ))
                    .child(kit::fact("身上", format_copper(ch.coin), pal))
                    .child(kit::fact("仓库", format_copper(ch.warehouse_coin), pal))
                    .child(kit::fact("所在地图", ch.last_map_id.to_string(), pal))
                    .child(kit::fact("上次登录", ch.last_login_date.clone(), pal)),
            )
            .child(
                theme::action_button("char-send-mail")
                    .outline()
                    .w_full()
                    .icon(LucideIcon::Mail)
                    .label("给这个角色发邮件")
                    .disabled(deleted)
                    .on_click(cx.listener(move |this, _, window, cx| {
                        this.mail_broadcast_mode = false;
                        this.choose_character(PickerSlot::Mail, mail_to.clone(), window, cx);
                        this.active_page = NavPage::Mail;
                        cx.notify();
                    })),
            )
            .child(Separator::horizontal())
            .child(
                v_flex()
                    .w_full()
                    .gap(px(14.))
                    .child(kit::section_title("修改属性", pal))
                    .child(
                        div()
                            .text_size(px(12.5))
                            .line_height(px(19.))
                            .text_color(pal.text_muted)
                            .child("请先让角色下线，否则修改会被游戏里的数据覆盖。"),
                    )
                    .child(
                        h_flex()
                            .w_full()
                            .gap(px(12.))
                            .child(kit::field(
                                "等级（1–60）",
                                NumberInput::new(&self.edit_char_level_input),
                                pal,
                            ))
                            .child(kit::field(
                                "疲劳",
                                NumberInput::new(&self.edit_char_ftg_input),
                                pal,
                            )),
                    )
                    .child(
                        kit::field(
                            "金币（单位：金）",
                            NumberInput::new(&self.edit_char_gold_input),
                            pal,
                        )
                        .flex_none(),
                    )
                    .child(
                        h_flex()
                            .w_full()
                            .gap(px(12.))
                            .child(kit::field(
                                "复活币",
                                NumberInput::new(&self.edit_char_rebirth_input),
                                pal,
                            ))
                            .child(kit::field(
                                "技能点",
                                NumberInput::new(&self.edit_char_sp_input),
                                pal,
                            )),
                    )
                    .child(
                        h_flex()
                            .w_full()
                            .gap(px(8.))
                            .child(preset(
                                "cp-lv60",
                                "60 级",
                                &self.edit_char_level_input,
                                "60",
                                cx,
                            ))
                            .child(preset(
                                "cp-ftg",
                                "满疲劳",
                                &self.edit_char_ftg_input,
                                "800",
                                cx,
                            ))
                            .child(preset(
                                "cp-gold",
                                "1 万金",
                                &self.edit_char_gold_input,
                                "10000",
                                cx,
                            )),
                    )
                    .child(
                        theme::action_button("btn-save-char")
                            .primary()
                            .w_full()
                            .label("保存修改")
                            .loading(self.busy_task.is_some())
                            .on_click(cx.listener(move |this, _, window, cx| {
                                this.save_selected_character(cid, save_name.clone(), window, cx);
                            })),
                    ),
            )
            .child(Separator::horizontal())
            .child(if deleted {
                theme::tool_button("char-restore")
                    .outline()
                    .w_full()
                    .label("恢复角色")
                    .on_click(cx.listener(move |this, _, window, cx| {
                        this.toggle_character_delete(cid, del_name.clone(), false, window, cx);
                    }))
            } else {
                theme::tool_button("char-soft-del")
                    .outline()
                    .w_full()
                    .text_color(pal.status_err)
                    .label("删除角色")
                    .on_click(cx.listener(move |_, _, window, cx| {
                        let name = del_name.clone();
                        let app = cx.entity();
                        kit::confirm(
                            "删除这个角色？",
                            format!("角色「{name}」会从选人界面消失。打开“显示已删除”后可以恢复。"),
                            "删除",
                            true,
                            window,
                            cx,
                            move |window, cx| {
                                app.update(cx, |this, cx| {
                                    this.toggle_character_delete(
                                        cid,
                                        name.clone(),
                                        true,
                                        window,
                                        cx,
                                    )
                                });
                            },
                        );
                    }))
            })
            .into_any_element()
    }
}
