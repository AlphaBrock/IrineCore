//! System mail: who gets it, what it says, what is attached. Sending always asks first.

use super::char_picker::PickerSlot;
use super::{FontWeightExt, GmStudioApp, kit};
use crate::db;
use crate::icons::IconId;
use crate::models::{GameItem, MailAttachment, MakeItemArgs};
use crate::theme::{self, Palette};
use gpui_kit::assets::IconName as LucideIcon;
use gpui_kit::component::{
    Icon,
    button::ButtonVariants,
    h_flex,
    input::{Input, NumberInput, Textarea},
    menu::{DropdownMenu, PopupMenuItem},
    tab::{Tab, TabBar},
    v_flex,
};
use gpui_kit::prelude::FluentBuilder as _;
use gpui_kit::*;

pub const MAX_ATTACHMENTS: usize = 5;
const MAX_HITS: usize = 6;

/// Form contents frozen at the moment the user is asked to confirm.
#[derive(Clone)]
struct OutgoingMail {
    broadcast: bool,
    /// Character and account name.
    receiver: (String, String),
    sender: String,
    subject: String,
    content: String,
    gold: i64,
    attachments: Vec<MailAttachment>,
}

impl GmStudioApp {
    /// Checks the form, then asks once more with the full summary before anything is sent.
    fn request_send_mail(&mut self, window: &mut Window, cx: &mut Context<Self>) {
        let broadcast = self.mail_broadcast_mode;
        let receiver = self
            .picked_character(PickerSlot::Mail)
            .map(|ch| (ch.character_name.clone(), ch.account_name.clone()))
            .unwrap_or_default();
        let sender = self.mail_sender_input.read(cx).value().trim().to_string();
        let subject = self.mail_subject_input.read(cx).value().trim().to_string();
        let content = self.mail_content_input.read(cx).value().trim().to_string();
        let gold = match self.mail_gold_input.read(cx).value().trim() {
            "" => 0,
            text => match text.parse::<i64>() {
                Ok(v) if v >= 0 => v,
                _ => {
                    Self::notify_err(window, cx, "金币无效", "请输入不小于 0 的整数");
                    return;
                }
            },
        };
        let attachments = self.mail_attachments.clone();

        if !broadcast && receiver.0.is_empty() {
            Self::notify_err(
                window,
                cx,
                "还没有选收件角色",
                "请先选择角色，或改为发给全服",
            );
            return;
        }
        if attachments.is_empty() && gold == 0 && subject.is_empty() {
            Self::notify_err(window, cx, "邮件内容为空", "请至少填写标题、金币或添加附件");
            return;
        }

        let target = if broadcast {
            "全服所有角色".to_string()
        } else {
            format!("角色「{}」（账号 {}）", receiver.0, receiver.1)
        };
        let mut parts: Vec<String> = attachments
            .iter()
            .map(|a| {
                if a.enchant_level > 0 {
                    format!("{} +{} × {}", a.item_name, a.enchant_level, a.count)
                } else {
                    format!("{} × {}", a.item_name, a.count)
                }
            })
            .collect();
        if gold > 0 {
            parts.push(format!("{gold} 金"));
        }
        let contents = if parts.is_empty() {
            "不带附件".to_string()
        } else {
            parts.join("、")
        };
        let cash_warning = if attachments.iter().any(|a| a.is_cash) {
            "点券物品会进点券背包，但旧版服务端会错放进普通背包、无法使用。"
        } else {
            ""
        };
        let mail = OutgoingMail {
            broadcast,
            receiver,
            sender,
            subject,
            content,
            gold,
            attachments,
        };
        let app = cx.entity();
        kit::confirm(
            if broadcast {
                "发给全服？"
            } else {
                "发送这封邮件？"
            },
            format!("收件人：{target}。内容：{contents}。{cash_warning}发出后无法撤回。"),
            "发送",
            broadcast,
            window,
            cx,
            move |window, cx| {
                let mail = mail.clone();
                app.update(cx, |this, cx| this.submit_mail(mail, window, cx));
            },
        );
    }

    fn submit_mail(&mut self, mail: OutgoingMail, window: &mut Window, cx: &mut Context<Self>) {
        let prof = self.config.active_profile().clone();
        let OutgoingMail {
            broadcast,
            receiver: (receiver, _),
            sender,
            subject,
            content,
            gold,
            attachments,
        } = mail;

        self.busy_task = Some(if broadcast {
            "创建全服广播邮件...".to_string()
        } else {
            format!("发送系统邮件给 {}...", receiver)
        });
        cx.notify();

        let att_count = attachments.len();
        let recv_log = receiver.clone();
        let task = cx.background_executor().spawn(async move {
            db::runtime().block_on(async move {
                if broadcast {
                    db::send_broadcast_mail(&prof, &sender, &subject, &content, gold, &attachments)
                        .await
                        .map(|_| 0)
                } else {
                    db::send_system_mail(
                        &prof,
                        &receiver,
                        &sender,
                        &subject,
                        &content,
                        gold,
                        &attachments,
                    )
                    .await
                }
            })
        });

        cx.spawn_in(window, async move |this, cx| {
            let res = task.await;
            let _ = this.update_in(cx, |app, window, cx| {
                app.busy_task = None;
                match res {
                    Ok(mail_id) => {
                        let summary = if broadcast {
                            format!(
                                "已投递全服定时邮件（附件 {} 件, 金币 {} 金）",
                                att_count, gold
                            )
                        } else {
                            format!(
                                "已发送系统邮件 #{} 给 {}（附件 {} 件, 金币 {} 金）",
                                mail_id, recv_log, att_count, gold
                            )
                        };
                        app.push_audit("邮件", summary.clone(), true);
                        Self::notify_ok(window, cx, "邮件发送成功", summary);
                    }
                    Err(e) => {
                        let msg = format!("{:#}", e);
                        app.push_audit("邮件", format!("发送邮件失败: {}", msg), false);
                        Self::notify_err(window, cx, "邮件发送失败", msg);
                    }
                }
                cx.notify();
            });
        })
        .detach();
    }

    pub(super) fn item_by_id(&self, id: i32) -> Option<&GameItem> {
        // The catalog is sorted by ID.
        self.catalog
            .items
            .binary_search_by_key(&id, |it| it.id)
            .ok()
            .and_then(|ix| self.catalog.items.get(ix))
    }

    /// Items offered under the attachment search box, best match first.
    pub(super) fn update_mail_hits(&mut self, cx: &mut Context<Self>) {
        let query = self.mail_item_input.read(cx).value().trim().to_lowercase();
        self.mail_item_hits.clear();
        if !query.is_empty() {
            let id = query.parse::<i32>().ok();
            let mut hits: Vec<(usize, usize, usize)> = self
                .catalog
                .items
                .iter()
                .enumerate()
                .filter_map(|(ix, it)| {
                    if id == Some(it.id) {
                        return Some((0, 0, ix));
                    }
                    // Tooltip-only items can still be reached by their full ID.
                    if it.guild_placeholder {
                        return None;
                    }
                    let at = it.name_lower.find(&query)?;
                    Some((1 + (at > 0) as usize, it.name_lower.len(), ix))
                })
                .collect();
            hits.sort_unstable();
            self.mail_item_hits = hits.into_iter().take(MAX_HITS).map(|h| h.2).collect();
        }
        cx.notify();
    }

    pub fn render_mail(
        &self,
        pal: Palette,
        _window: &mut Window,
        cx: &mut Context<Self>,
    ) -> impl IntoElement {
        let broadcast = self.mail_broadcast_mode;

        let target_tabs = TabBar::new("mail-target-tabs")
            .segmented()
            .selected_index(broadcast as usize)
            .on_click(cx.listener(|this, ix: &usize, _, cx| {
                this.mail_broadcast_mode = *ix == 1;
                cx.notify();
            }))
            .child(Tab::new().label("一个角色"))
            .child(Tab::new().label("全服"));

        let mut to_rows = vec![kit::row(
            "发给",
            if broadcast {
                "现有角色下次登录时收到，30 天内有效；之后新建的角色收不到"
            } else {
                ""
            },
            target_tabs,
            pal,
        )];
        if !broadcast {
            let (account, character) = self.render_char_picker(PickerSlot::Mail, pal);
            to_rows.push(kit::row(
                "账号",
                "不确定账号时保持“全部账号”，直接搜索角色",
                div().w(px(300.)).child(account),
                pal,
            ));
            to_rows.push(kit::row(
                "角色",
                "",
                div().w(px(300.)).child(character),
                pal,
            ));
        }

        let text_rows = vec![
            kit::input_row("标题", "", &self.mail_subject_input, 400., pal),
            v_flex()
                .px(px(20.))
                .py(px(14.))
                .gap(px(10.))
                .child(
                    div()
                        .text_size(px(14.))
                        .font_medium()
                        .text_color(pal.text)
                        .child("正文"),
                )
                .child(Textarea::new(&self.mail_content_input).h(px(84.)))
                .into_any_element(),
            kit::input_row(
                "发件人",
                "显示在邮件上的名字",
                &self.mail_sender_input,
                260.,
                pal,
            ),
        ];

        let mut give_rows: Vec<AnyElement> = self
            .mail_attachments
            .iter()
            .enumerate()
            .map(|(ix, att)| self.render_attachment(ix, att, pal, cx))
            .collect();
        if self.mail_attachments.len() < MAX_ATTACHMENTS {
            give_rows.push(self.render_attachment_picker(pal, cx));
        }
        give_rows.push(kit::row(
            "金币",
            "单位是金，0 表示不附带",
            div()
                .w(px(160.))
                .child(NumberInput::new(&self.mail_gold_input)),
            pal,
        ));

        kit::column_page(
            "mail-scroll",
            vec![
                kit::page_header("发邮件", div(), pal).into_any_element(),
                kit::group("收件人", to_rows, pal, cx).into_any_element(),
                kit::group(
                    format!(
                        "附件（{} / {MAX_ATTACHMENTS}）",
                        self.mail_attachments.len()
                    ),
                    give_rows,
                    pal,
                    cx,
                )
                .into_any_element(),
                kit::group("内容", text_rows, pal, cx).into_any_element(),
                h_flex()
                    .w_full()
                    .justify_end()
                    .child(
                        theme::action_button("btn-send-mail-now")
                            .primary()
                            .h(px(38.))
                            .px(px(26.))
                            .icon(LucideIcon::Send)
                            .label(if broadcast { "发给全服" } else { "发送" })
                            .loading(self.busy_task.is_some())
                            .on_click(cx.listener(|this, _, window, cx| {
                                this.request_send_mail(window, cx);
                            })),
                    )
                    .into_any_element(),
            ],
        )
    }

    fn render_attachment(
        &self,
        ix: usize,
        att: &MailAttachment,
        pal: Palette,
        cx: &mut Context<Self>,
    ) -> AnyElement {
        let item = self.item_by_id(att.item_id).cloned();
        let icon_index = item.as_ref().map(|it| it.icon_index).unwrap_or(-1);
        let color = item
            .as_ref()
            .map(|it| theme::rank_color(it.rank, self.dark_mode))
            .unwrap_or(pal.text);
        let place = item.as_ref().map(|it| it.bag_tab.label()).unwrap_or("");
        let sub = format!("放进 {place}");
        let useless = item
            .as_ref()
            .is_some_and(|it| it.guild_placeholder || it.removed_at_login);
        let can_enchant = item.as_ref().is_some_and(Self::can_enchant);

        let step = |id: &'static str, icon: LucideIcon, delta: i16, cx: &mut Context<Self>| {
            theme::row_button((id, ix))
                .outline()
                .w(px(30.))
                .px(px(0.))
                .icon(icon)
                .on_click(cx.listener(move |this, _, _, cx| {
                    if let Some(a) = this.mail_attachments.get_mut(ix) {
                        a.count = a.count.saturating_add(delta).clamp(1, a.max_count);
                        cx.notify();
                    }
                }))
        };

        // The steppers move by one; the number itself opens the usual stack sizes.
        let (count, max) = (att.count, att.max_count);
        let count_view = if max > 10 {
            let app = cx.entity();
            theme::row_button(("att-count", ix))
                .ghost()
                .px(px(4.))
                .min_w(px(44.))
                .label(count.to_string())
                .tooltip("选择数量")
                .dropdown_menu_with_anchor(Anchor::TopRight, move |mut menu, _, _| {
                    let mut choices: Vec<i16> =
                        [1, 10, 50, 100].into_iter().filter(|n| *n < max).collect();
                    choices.push(max);
                    for n in choices {
                        let app = app.clone();
                        let label = if n == max {
                            format!("{n}（最多）")
                        } else {
                            n.to_string()
                        };
                        menu = menu.item(PopupMenuItem::new(label).checked(n == count).on_click(
                            move |_, _, cx| {
                                app.update(cx, |this, cx| {
                                    if let Some(a) = this.mail_attachments.get_mut(ix) {
                                        a.count = n.min(a.max_count);
                                        cx.notify();
                                    }
                                });
                            },
                        ));
                    }
                    menu
                })
                .into_any_element()
        } else {
            div()
                .w(px(44.))
                .text_center()
                .text_size(px(13.5))
                .text_color(pal.text)
                .child(count.to_string())
                .into_any_element()
        };

        h_flex()
            .w_full()
            .px(px(20.))
            .py(px(12.))
            .gap(px(14.))
            .items_center()
            .child(self.render_icon(
                Some(&IconId::Item(icon_index)),
                LucideIcon::Package,
                38.,
                pal,
                cx,
            ))
            .child(kit::row_text(att.item_name.clone(), color, sub, pal))
            .when(useless, |d| d.child(kit::pill("没有用处", pal.status_warn)))
            .when(att.is_cash, |d| d.child(kit::pill("点券物品", pal.accent)))
            .when(can_enchant, |d| {
                d.child(
                    theme::row_button(("att-enh", ix))
                        .outline()
                        .label(format!("强化 +{}", att.enchant_level))
                        .tooltip("点击切换 +0 / +6 / +10 / +12 / +15")
                        .on_click(cx.listener(move |this, _, _, cx| {
                            if let Some(a) = this.mail_attachments.get_mut(ix) {
                                a.enchant_level = match a.enchant_level {
                                    0..6 => 6,
                                    6..10 => 10,
                                    10..12 => 12,
                                    12..15 => 15,
                                    _ => 0,
                                };
                                cx.notify();
                            }
                        })),
                )
            })
            .child(
                h_flex()
                    .flex_none()
                    .items_center()
                    .child(step("att-dec", LucideIcon::Minus, -1, cx))
                    .child(count_view)
                    .child(step("att-inc", LucideIcon::Plus, 1, cx)),
            )
            .child(
                theme::row_button(("att-del", ix))
                    .ghost()
                    .px(px(7.))
                    .icon(LucideIcon::X)
                    .tooltip("移除")
                    .on_click(cx.listener(move |this, _, _, cx| {
                        if ix < this.mail_attachments.len() {
                            this.mail_attachments.remove(ix);
                            cx.notify();
                        }
                    })),
            )
            .into_any_element()
    }

    /// Search box that adds an item straight from the mail form.
    fn render_attachment_picker(&self, pal: Palette, cx: &mut Context<Self>) -> AnyElement {
        let searching = !self.mail_item_input.read(cx).value().trim().is_empty();
        let hits: Vec<GameItem> = self
            .mail_item_hits
            .iter()
            .filter_map(|&ix| self.catalog.items.get(ix).cloned())
            .collect();

        v_flex()
            .w_full()
            .px(px(20.))
            .py(px(14.))
            .gap(px(8.))
            .child(
                Input::new(&self.mail_item_input).cleanable(true).prefix(
                    Icon::new(LucideIcon::Search)
                        .size(px(15.))
                        .text_color(pal.text_dimmed),
                ),
            )
            .when(searching && hits.is_empty(), |d| {
                d.child(
                    div()
                        .px(px(4.))
                        .text_size(px(12.5))
                        .text_color(pal.text_muted)
                        .child("没有找到这个物品"),
                )
            })
            .children(hits.into_iter().map(|it| {
                let color = theme::rank_color(it.rank, self.dark_mode);
                let sub = format!("{} · ID {}", it.bag_tab.label(), it.id);
                h_flex()
                    .id(("mail-hit", it.id as usize))
                    .role(Role::Button)
                    .aria_label(it.name.clone())
                    .w_full()
                    .px(px(8.))
                    .py(px(7.))
                    .gap(px(12.))
                    .items_center()
                    .rounded(px(8.))
                    .cursor_pointer()
                    .hover(move |s| s.bg(pal.hover_bg))
                    .child(self.render_icon(
                        Some(&IconId::Item(it.icon_index)),
                        LucideIcon::Package,
                        34.,
                        pal,
                        cx,
                    ))
                    .child(kit::row_text(it.name.clone(), color, sub, pal))
                    .child(
                        Icon::new(LucideIcon::Plus)
                            .size(px(16.))
                            .text_color(pal.accent),
                    )
                    .on_click(cx.listener(move |this, _, window, cx| {
                        this.add_item_to_mail(&it, MakeItemArgs::default(), window, cx);
                        this.mail_item_input
                            .update(cx, |s, cx| s.set_value("", window, cx));
                        this.update_mail_hits(cx);
                    }))
            }))
            .into_any_element()
    }
}
