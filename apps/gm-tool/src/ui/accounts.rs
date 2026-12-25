//! Accounts: search, recharge, privilege level, ban and delete.

use super::{AccountFilter, DbStatus, FontWeightExt, GmStudioApp, NavPage, kit};
use crate::db;
use crate::models::{AccountRow, account_level_label};
use crate::theme::{self, Palette};
use gpui_kit::assets::IconName as LucideIcon;
use gpui_kit::component::{
    Icon,
    button::ButtonVariants,
    h_flex,
    input::{Input, NumberInput},
    menu::{DropdownMenu, PopupMenuItem},
    separator::Separator,
    tab::{Tab, TabBar},
    v_flex,
};
use gpui_kit::prelude::FluentBuilder as _;
use gpui_kit::*;

impl GmStudioApp {
    fn submit_create_account(&mut self, window: &mut Window, cx: &mut Context<Self>) {
        let prof = self.config.active_profile().clone();
        let name = self.new_acc_name_input.read(cx).value().trim().to_string();
        let pass = self.new_acc_pass_input.read(cx).value().to_string();
        let level = self.new_acc_level;

        self.busy_task = Some(format!("创建账号 {}...", name));
        cx.notify();

        let name_log = name.clone();
        let task = cx.background_executor().spawn(async move {
            db::runtime().block_on(db::create_account(&prof, &name, &pass, level))
        });

        cx.spawn_in(window, async move |this, cx| {
            let res = task.await;
            let _ = this.update_in(cx, |app, window, cx| {
                app.busy_task = None;
                match res {
                    Ok(aid) => {
                        app.new_acc_name_input
                            .update(cx, |s, cx| s.set_value("", window, cx));
                        app.new_acc_pass_input
                            .update(cx, |s, cx| s.set_value("", window, cx));
                        app.show_create_account = false;
                        app.selected_account_id = Some(aid);
                        app.push_audit(
                            "账号",
                            format!(
                                "创建账号 '{}' 成功 (AccountID={}, 权限={})",
                                name_log, aid, level
                            ),
                            true,
                        );
                        Self::notify_ok(
                            window,
                            cx,
                            "账号创建成功",
                            format!(
                                "账号 {} (ID: {}) 已通过 P_AddAccount 建号完成",
                                name_log, aid
                            ),
                        );
                        app.fetch_accounts(window, cx);
                    }
                    Err(e) => {
                        let msg = format!("{:#}", e);
                        app.push_audit("账号", format!("创建账号失败: {}", msg), false);
                        Self::notify_err(window, cx, "创建账号失败", msg);
                    }
                }
                cx.notify();
            });
        })
        .detach();
    }

    fn apply_account_level(
        &mut self,
        account_id: i32,
        account_name: String,
        new_level: u8,
        window: &mut Window,
        cx: &mut Context<Self>,
    ) {
        let prof = self.config.active_profile().clone();
        self.busy_task = Some(format!("更新 {} 权限为 {}...", account_name, new_level));
        cx.notify();

        let task = cx.background_executor().spawn(async move {
            db::runtime().block_on(db::set_account_level(&prof, account_id, new_level))
        });
        cx.spawn_in(window, async move |this, cx| {
            let res = task.await;
            let _ = this.update_in(cx, |app, window, cx| {
                app.busy_task = None;
                match res {
                    Ok(()) => {
                        app.push_audit(
                            "权限",
                            format!(
                                "已将 {} (ID:{}) 权限更新为 {}（重登生效）",
                                account_name,
                                account_id,
                                account_level_label(new_level)
                            ),
                            true,
                        );
                        Self::notify_ok(
                            window,
                            cx,
                            "权限已更新",
                            format!(
                                "{} -> {}（角色重新登录后生效）",
                                account_name,
                                account_level_label(new_level)
                            ),
                        );
                        app.fetch_accounts(window, cx);
                    }
                    Err(e) => Self::notify_err(window, cx, "更新权限失败", format!("{:#}", e)),
                }
                cx.notify();
            });
        })
        .detach();
    }

    fn apply_account_lock(
        &mut self,
        account_id: i32,
        account_name: String,
        locked: bool,
        window: &mut Window,
        cx: &mut Context<Self>,
    ) {
        let prof = self.config.active_profile().clone();
        self.busy_task = Some(format!(
            "{} 账号 {}...",
            if locked { "封禁" } else { "解封" },
            account_name
        ));
        cx.notify();

        let task = cx.background_executor().spawn(async move {
            db::runtime().block_on(db::set_account_lock(&prof, account_id, locked))
        });
        cx.spawn_in(window, async move |this, cx| {
            let res = task.await;
            let _ = this.update_in(cx, |app, window, cx| {
                app.busy_task = None;
                match res {
                    Ok(()) => {
                        let act = if locked { "封禁" } else { "解封" };
                        app.push_audit(
                            "账号",
                            format!("已{}账号 {} (ID:{})", act, account_name, account_id),
                            true,
                        );
                        Self::notify_ok(
                            window,
                            cx,
                            "状态已变更",
                            format!("已{}账号 {}", act, account_name),
                        );
                        app.fetch_accounts(window, cx);
                    }
                    Err(e) => Self::notify_err(window, cx, "操作失败", format!("{:#}", e)),
                }
                cx.notify();
            });
        })
        .detach();
    }

    fn apply_delete_account(
        &mut self,
        account_id: i32,
        account_name: String,
        window: &mut Window,
        cx: &mut Context<Self>,
    ) {
        let prof = self.config.active_profile().clone();
        self.busy_task = Some(format!("删除账号 {} (#{})...", account_name, account_id));
        cx.notify();

        let task = cx
            .background_executor()
            .spawn(async move { db::runtime().block_on(db::delete_account(&prof, account_id)) });
        cx.spawn_in(window, async move |this, cx| {
            let res = task.await;
            let _ = this.update_in(cx, |app, window, cx| {
                app.busy_task = None;
                match res {
                    Ok(deleted_chars) => {
                        if app.selected_account_id == Some(account_id) {
                            app.selected_account_id = None;
                        }
                        let msg = if deleted_chars > 0 {
                            format!(
                                "已永久删除账号 {} (ID:{})，同步清理 {} 个角色与相关流水",
                                account_name, account_id, deleted_chars
                            )
                        } else {
                            format!("已永久删除账号 {} (ID:{})", account_name, account_id)
                        };
                        app.push_audit("账号", msg.clone(), true);
                        Self::notify_ok(window, cx, "账号已删除", msg);
                        app.fetch_accounts(window, cx);
                        app.fetch_characters(window, cx);
                        app.connect_and_refresh_all(window, cx);
                    }
                    Err(e) => {
                        let msg = format!("{:#}", e);
                        app.push_audit(
                            "账号",
                            format!(
                                "删除账号 {} (ID:{}) 失败: {}",
                                account_name, account_id, msg
                            ),
                            false,
                        );
                        Self::notify_err(window, cx, "删除账号失败", msg);
                    }
                }
                cx.notify();
            });
        })
        .detach();
    }

    fn apply_add_cash(
        &mut self,
        account_name: String,
        amount: i32,
        window: &mut Window,
        cx: &mut Context<Self>,
    ) {
        let prof = self.config.active_profile().clone();
        self.busy_task = Some(format!("为 {} 充值 {} 点券...", account_name, amount));
        cx.notify();

        let acc_clone = account_name.clone();
        let task = cx
            .background_executor()
            .spawn(async move { db::runtime().block_on(db::add_cash(&prof, &acc_clone, amount)) });
        cx.spawn_in(window, async move |this, cx| {
            let res = task.await;
            let _ = this.update_in(cx, |app, window, cx| {
                app.busy_task = None;
                match res {
                    Ok(()) => {
                        app.push_audit(
                            "充值",
                            format!("为 {} 充值 {} 点券", account_name, amount),
                            true,
                        );
                        Self::notify_ok(
                            window,
                            cx,
                            "点券充值成功",
                            format!("{} +{} 点券", account_name, amount),
                        );
                        app.fetch_accounts(window, cx);
                    }
                    Err(e) => Self::notify_err(window, cx, "点券充值失败", format!("{:#}", e)),
                }
                cx.notify();
            });
        })
        .detach();
    }

    fn apply_add_petal(
        &mut self,
        account_id: i32,
        account_name: String,
        amount: i32,
        window: &mut Window,
        cx: &mut Context<Self>,
    ) {
        let prof = self.config.active_profile().clone();
        self.busy_task = Some(format!("为 {} 充值 {} 龙币...", account_name, amount));
        cx.notify();

        let task = cx
            .background_executor()
            .spawn(async move { db::runtime().block_on(db::add_petal(&prof, account_id, amount)) });
        cx.spawn_in(window, async move |this, cx| {
            let res = task.await;
            let _ = this.update_in(cx, |app, window, cx| {
                app.busy_task = None;
                match res {
                    Ok(()) => {
                        app.push_audit(
                            "充值",
                            format!("为 {} 充值 {} 龙币(Petal)", account_name, amount),
                            true,
                        );
                        Self::notify_ok(
                            window,
                            cx,
                            "龙币充值成功",
                            format!("{} +{} 龙币", account_name, amount),
                        );
                        app.fetch_accounts(window, cx);
                    }
                    Err(e) => Self::notify_err(window, cx, "龙币充值失败", format!("{:#}", e)),
                }
                cx.notify();
            });
        })
        .detach();
    }

    fn level_name(code: u8) -> String {
        match code {
            0 => "普通".to_string(),
            99 => "QA 99".to_string(),
            100 => "开发 100".to_string(),
            c => format!("GM {c}"),
        }
    }

    pub fn render_accounts(
        &self,
        pal: Palette,
        _window: &mut Window,
        cx: &mut Context<Self>,
    ) -> impl IntoElement {
        let filter_tabs = TabBar::new("acc-filter-tabs")
            .segmented()
            .selected_index(match self.account_filter {
                AccountFilter::All => 0,
                AccountFilter::GmOnly => 1,
                AccountFilter::LockedOnly => 2,
            })
            .on_click(cx.listener(|this, ix: &usize, window, cx| {
                this.account_filter = match *ix {
                    1 => AccountFilter::GmOnly,
                    2 => AccountFilter::LockedOnly,
                    _ => AccountFilter::All,
                };
                this.fetch_accounts(window, cx);
            }))
            .child(Tab::new().label("全部"))
            .child(Tab::new().label("GM"))
            .child(Tab::new().label("封禁"));

        let rows: Vec<AnyElement> = self
            .accounts
            .iter()
            .map(|acc| self.render_account_row(acc, pal, cx))
            .collect();

        let list = v_flex()
            .size_full()
            .min_h_0()
            .gap(px(16.))
            .child(kit::page_header(
                "账号",
                theme::action_button("acc-create-toggle")
                    .primary()
                    .icon(LucideIcon::UserPlus)
                    .label("新建账号")
                    .on_click(cx.listener(|this, _, _, cx| {
                        this.show_create_account = true;
                        cx.notify();
                    })),
                pal,
            ))
            .child(
                h_flex()
                    .w_full()
                    .gap(px(12.))
                    .items_center()
                    .child(
                        div().flex_1().min_w_0().child(
                            Input::new(&self.acc_search_input).cleanable(true).prefix(
                                Icon::new(LucideIcon::Search)
                                    .size(px(15.))
                                    .text_color(pal.text_dimmed),
                            ),
                        ),
                    )
                    .child(div().flex_none().child(filter_tabs)),
            )
            .child(kit::list_card(pal, cx).child(if rows.is_empty() {
                kit::empty_state(LucideIcon::Users, self.no_rows_text("账号"), None, pal)
                    .into_any_element()
            } else {
                div()
                    .id("accounts-list-scroll")
                    .flex()
                    .flex_col()
                    .size_full()
                    .overflow_y_scroll()
                    .children(rows)
                    .into_any_element()
            }));

        let selected = self
            .selected_account_id
            .and_then(|id| self.accounts.iter().find(|a| a.account_id == id))
            .cloned();
        let detail = if self.show_create_account {
            self.render_create_account(pal, cx)
        } else if let Some(acc) = selected {
            self.render_account_detail(acc, pal, cx)
        } else {
            kit::empty_state(
                LucideIcon::MousePointerClick,
                "选中一个账号，可以充值、改权限或封禁",
                None,
                pal,
            )
            .into_any_element()
        };

        kit::split_page(list, detail, pal)
    }

    /// Text for an empty list, depending on whether there is a connection at all.
    pub(super) fn no_rows_text(&self, what: &str) -> String {
        match self.db_status {
            DbStatus::Connected { .. } => format!("没有找到{what}"),
            DbStatus::Connecting => "正在连接数据库…".to_string(),
            DbStatus::Disconnected(_) => format!("连接数据库后才能看到{what}"),
        }
    }

    fn render_account_row(
        &self,
        acc: &AccountRow,
        pal: Palette,
        cx: &mut Context<Self>,
    ) -> AnyElement {
        let aid = acc.account_id;
        let selected = self.selected_account_id == Some(aid) && !self.show_create_account;
        kit::list_row(
            ("acc-row", aid as usize),
            acc.account_name.clone(),
            selected,
            pal,
        )
        .on_click(cx.listener(move |this, _, _, cx| {
            this.selected_account_id = Some(aid);
            this.show_create_account = false;
            cx.notify();
        }))
        .child(kit::row_text(
            acc.account_name.clone(),
            pal.text,
            format!("编号 {} · {} 个角色", aid, acc.char_count),
            pal,
        ))
        // Only what stands out gets a pill.
        .when(acc.lock_flag, |d| {
            d.child(kit::pill("已封禁", pal.status_err))
        })
        .when(acc.account_level_code > 0, |d| {
            d.child(kit::pill(
                Self::level_name(acc.account_level_code),
                pal.accent,
            ))
        })
        .child(
            div()
                .flex_none()
                .min_w(px(96.))
                .text_right()
                .text_size(px(13.))
                .text_color(pal.text_muted)
                .child(format!("{} 点券", acc.cash_balance)),
        )
        .into_any_element()
    }

    fn render_create_account(&self, pal: Palette, cx: &mut Context<Self>) -> AnyElement {
        const LEVELS: [u8; 4] = [0, 30, 99, 100];
        let mut levels = TabBar::new("new-acc-level")
            .segmented()
            .selected_index(
                LEVELS
                    .iter()
                    .position(|l| *l == self.new_acc_level)
                    .unwrap_or(0),
            )
            .on_click(cx.listener(|this, ix: &usize, _, cx| {
                this.new_acc_level = LEVELS.get(*ix).copied().unwrap_or(0);
                cx.notify();
            }));
        for level in LEVELS {
            levels = levels.child(Tab::new().label(Self::level_name(level)));
        }

        kit::detail_body("acc-create-scroll")
            .child(
                h_flex()
                    .w_full()
                    .items_center()
                    .justify_between()
                    .child(
                        div()
                            .text_size(px(16.))
                            .font_semibold()
                            .text_color(pal.text)
                            .child("新建账号"),
                    )
                    .child(
                        theme::row_button("acc-cancel-create")
                            .ghost()
                            .px(px(6.))
                            .icon(LucideIcon::X)
                            .tooltip("取消")
                            .on_click(cx.listener(|this, _, _, cx| {
                                this.show_create_account = false;
                                cx.notify();
                            })),
                    ),
            )
            .child(
                v_flex()
                    .w_full()
                    .gap(px(16.))
                    .child(
                        kit::field("账号名", Input::new(&self.new_acc_name_input), pal).flex_none(),
                    )
                    .child(
                        kit::field(
                            "密码",
                            Input::new(&self.new_acc_pass_input).mask_toggle(),
                            pal,
                        )
                        .flex_none(),
                    )
                    .child(kit::field("权限", levels, pal).flex_none()),
            )
            .child(
                theme::action_button("btn-submit-new-acc")
                    .primary()
                    .w_full()
                    .label("创建账号")
                    .loading(self.busy_task.is_some())
                    .on_click(cx.listener(|this, _, window, cx| {
                        this.submit_create_account(window, cx);
                    })),
            )
            .into_any_element()
    }

    fn render_account_detail(
        &self,
        acc: AccountRow,
        pal: Palette,
        cx: &mut Context<Self>,
    ) -> AnyElement {
        let aid = acc.account_id;
        let level = acc.account_level_code;
        let locked = acc.lock_flag;
        let char_count = acc.char_count;
        let app = cx.entity();

        let level_menu = {
            let name = acc.account_name.clone();
            theme::tool_button("acc-level-menu")
                .outline()
                .label(Self::level_name(level))
                .dropdown_caret(true)
                .dropdown_menu_with_anchor(Anchor::TopRight, move |mut menu, _, _| {
                    for code in [0u8, 20, 30, 99, 100] {
                        let app = app.clone();
                        let name = name.clone();
                        menu = menu.item(
                            PopupMenuItem::new(Self::level_name(code))
                                .checked(code == level)
                                .on_click(move |_, window, cx| {
                                    if code == level {
                                        return;
                                    }
                                    let app = app.clone();
                                    let name = name.clone();
                                    kit::confirm(
                                        "修改权限？",
                                        format!(
                                            "账号「{name}」：{} → {}。角色重新登录后生效。",
                                            Self::level_name(level),
                                            Self::level_name(code)
                                        ),
                                        "修改",
                                        false,
                                        window,
                                        cx,
                                        move |window, cx| {
                                            app.update(cx, |this, cx| {
                                                this.apply_account_level(
                                                    aid,
                                                    name.clone(),
                                                    code,
                                                    window,
                                                    cx,
                                                )
                                            });
                                        },
                                    );
                                }),
                        );
                    }
                    menu
                })
        };

        let cash_name = acc.account_name.clone();
        let petal_name = acc.account_name.clone();
        let chars_name = acc.account_name.clone();
        let lock_name = acc.account_name.clone();
        let del_name = acc.account_name.clone();

        kit::detail_body("acc-detail-scroll")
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
                                    .child(acc.account_name.clone()),
                            )
                            .when(locked, |d| d.child(kit::pill("已封禁", pal.status_err))),
                    )
                    .child(
                        div()
                            .text_size(px(12.5))
                            .text_color(pal.text_muted)
                            .child(format!("编号 {aid} · 注册于 {}", acc.register_date)),
                    ),
            )
            .child(
                v_flex()
                    .w_full()
                    .gap(px(10.))
                    .child(kit::fact("点券", acc.cash_balance.to_string(), pal))
                    .child(kit::fact("龙币", acc.petal_balance.to_string(), pal))
                    .child(kit::fact("角色", format!("{char_count} 个"), pal))
                    .child(kit::fact("上次登录", acc.last_login_date.clone(), pal)),
            )
            .child(
                theme::tool_button("acc-view-chars")
                    .outline()
                    .w_full()
                    .label("查看角色")
                    .on_click(cx.listener(move |this, _, window, cx| {
                        this.char_search_input
                            .update(cx, |s, cx| s.set_value(chars_name.clone(), window, cx));
                        this.active_page = NavPage::Characters;
                        this.fetch_characters(window, cx);
                        cx.notify();
                    })),
            )
            .child(Separator::horizontal())
            .child(
                v_flex()
                    .w_full()
                    .gap(px(14.))
                    .child(kit::section_title("充值", pal))
                    .child(
                        h_flex()
                            .w_full()
                            .items_end()
                            .gap(px(10.))
                            .child(kit::field("点券", NumberInput::new(&self.cash_amount_input), pal))
                            .child(
                                theme::tool_button("btn-do-cash")
                                    .primary()
                                    .label("充值")
                                    .on_click(cx.listener(move |this, _, window, cx| {
                                        match this.cash_amount_input.read(cx).value().trim().parse::<i32>() {
                                            Ok(v) if v > 0 => {
                                                this.apply_add_cash(cash_name.clone(), v, window, cx)
                                            }
                                            _ => Self::notify_err(window, cx, "数值无效", "请输入正整数"),
                                        }
                                    })),
                            ),
                    )
                    .child(
                        h_flex()
                            .w_full()
                            .items_end()
                            .gap(px(10.))
                            .child(kit::field("龙币", NumberInput::new(&self.petal_amount_input), pal))
                            .child(
                                theme::tool_button("btn-do-petal")
                                    .primary()
                                    .label("充值")
                                    .on_click(cx.listener(move |this, _, window, cx| {
                                        match this.petal_amount_input.read(cx).value().trim().parse::<i32>() {
                                            Ok(v) if v > 0 => this.apply_add_petal(
                                                aid,
                                                petal_name.clone(),
                                                v,
                                                window,
                                                cx,
                                            ),
                                            _ => Self::notify_err(window, cx, "数值无效", "请输入正整数"),
                                        }
                                    })),
                            ),
                    ),
            )
            .child(Separator::horizontal())
            .child(
                v_flex()
                    .w_full()
                    .gap(px(14.))
                    .child(kit::section_title("管理", pal))
                    .child(
                        h_flex()
                            .w_full()
                            .items_center()
                            .justify_between()
                            .text_size(px(13.))
                            .text_color(pal.text_muted)
                            .child("权限")
                            .child(level_menu),
                    )
                    .child(
                        h_flex()
                            .w_full()
                            .gap(px(10.))
                            .child(
                                theme::tool_button("acc-lock")
                                    .outline()
                                    .flex_1()
                                    .label(if locked { "解除封禁" } else { "封禁账号" })
                                    .on_click(cx.listener(move |this, _, window, cx| {
                                        let name = lock_name.clone();
                                        if locked {
                                            this.apply_account_lock(aid, name, false, window, cx);
                                            return;
                                        }
                                        let app = cx.entity();
                                        kit::confirm(
                                            "封禁这个账号？",
                                            format!("账号「{name}」将无法登录，之后可以随时解除。"),
                                            "封禁",
                                            true,
                                            window,
                                            cx,
                                            move |window, cx| {
                                                app.update(cx, |this, cx| {
                                                    this.apply_account_lock(
                                                        aid,
                                                        name.clone(),
                                                        true,
                                                        window,
                                                        cx,
                                                    )
                                                });
                                            },
                                        );
                                    })),
                            )
                            .child(
                                theme::tool_button("acc-delete")
                                    .outline()
                                    .flex_1()
                                    .text_color(pal.status_err)
                                    .label("删除账号")
                                    .on_click(cx.listener(move |_, _, window, cx| {
                                        let name = del_name.clone();
                                        let app = cx.entity();
                                        kit::confirm(
                                            "永久删除这个账号？",
                                            format!(
                                                "账号「{name}」（编号 {aid}）和它的 {char_count} 个角色、点券流水都会被删除，无法恢复。请先确认账号已下线。"
                                            ),
                                            "永久删除",
                                            true,
                                            window,
                                            cx,
                                            move |window, cx| {
                                                app.update(cx, |this, cx| {
                                                    this.apply_delete_account(
                                                        aid,
                                                        name.clone(),
                                                        window,
                                                        cx,
                                                    )
                                                });
                                            },
                                        );
                                    })),
                            ),
                    ),
            )
            .into_any_element()
    }
}
