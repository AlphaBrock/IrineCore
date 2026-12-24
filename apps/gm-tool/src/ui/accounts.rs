//! Plume-styled Account & Economy Manager (`P_AddAccount`, GM privilege levels, lock/unlock, Cash & Petal recharge).

use super::{AccountFilter, FontWeightExt, GmStudioApp, NavPage};
use crate::db;
use crate::models::account_level_label;
use crate::theme::{self, Palette};
use gpui_kit::assets::IconName as LucideIcon;
use gpui_kit::component::{
    Icon, Selectable, Sizable,
    button::ButtonVariants,
    h_flex,
    input::Input,
    separator::Separator,
    tab::{Tab, TabBar},
    tag::Tag,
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
                            format!("创建账号 '{}' 成功 (AccountID={}, 权限={})", name_log, aid, level),
                            true,
                        );
                        Self::notify_ok(
                            window,
                            cx,
                            "账号创建成功",
                            format!("账号 {} (ID: {}) 已通过 P_AddAccount 建号完成", name_log, aid),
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
                            format!("{} -> {}（角色重新登录后生效）", account_name, account_level_label(new_level)),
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
                        app.push_audit("账号", format!("已{}账号 {} (ID:{})", act, account_name, account_id), true);
                        Self::notify_ok(window, cx, "状态已变更", format!("已{}账号 {}", act, account_name));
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
        self.confirm_delete_account_id = None;
        self.busy_task = Some(format!("删除账号 {} (#{})...", account_name, account_id));
        cx.notify();

        let task = cx.background_executor().spawn(async move {
            db::runtime().block_on(db::delete_account(&prof, account_id))
        });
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
                            format!("删除账号 {} (ID:{}) 失败: {}", account_name, account_id, msg),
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
        let task = cx.background_executor().spawn(async move {
            db::runtime().block_on(db::add_cash(&prof, &acc_clone, amount))
        });
        cx.spawn_in(window, async move |this, cx| {
            let res = task.await;
            let _ = this.update_in(cx, |app, window, cx| {
                app.busy_task = None;
                match res {
                    Ok(()) => {
                        app.push_audit("充值", format!("为 {} 充值 {} 点券", account_name, amount), true);
                        Self::notify_ok(window, cx, "点券充值成功", format!("{} +{} 点券", account_name, amount));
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

        let task = cx.background_executor().spawn(async move {
            db::runtime().block_on(db::add_petal(&prof, account_id, amount))
        });
        cx.spawn_in(window, async move |this, cx| {
            let res = task.await;
            let _ = this.update_in(cx, |app, window, cx| {
                app.busy_task = None;
                match res {
                    Ok(()) => {
                        app.push_audit("充值", format!("为 {} 充值 {} 龙币(Petal)", account_name, amount), true);
                        Self::notify_ok(window, cx, "龙币充值成功", format!("{} +{} 龙币", account_name, amount));
                        app.fetch_accounts(window, cx);
                    }
                    Err(e) => Self::notify_err(window, cx, "龙币充值失败", format!("{:#}", e)),
                }
                cx.notify();
            });
        })
        .detach();
    }

    fn level_pill(code: u8, pal: Palette) -> Tag {
        match code {
            0 => Tag::custom(pal.muted_surface, pal.text_dimmed, transparent_black())
                .xsmall()
                .child("普通"),
            99 => Tag::custom(pal.accent_soft, pal.accent, transparent_black())
                .xsmall()
                .child("QA-99"),
            100 => Tag::custom(pal.status_err.opacity(0.14), pal.status_err, transparent_black())
                .xsmall()
                .child("Dev-100"),
            c => Tag::custom(pal.accent_soft, pal.accent, transparent_black())
                .xsmall()
                .child(format!("GM-{}", c)),
        }
    }

    pub fn render_accounts(
        &self,
        pal: Palette,
        _window: &mut Window,
        cx: &mut Context<Self>,
    ) -> impl IntoElement {
        let selected = self
            .selected_account_id
            .and_then(|id| self.accounts.iter().find(|a| a.account_id == id))
            .cloned();

        let filter_ix = match self.account_filter {
            AccountFilter::All => 0,
            AccountFilter::GmOnly => 1,
            AccountFilter::LockedOnly => 2,
        };

        h_flex()
            .size_full()
            .gap(px(16.))
            .px(px(24.))
            .py(px(20.))
            // Left: Account table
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
                                    .child("账号"),
                            )
                            .child(
                                h_flex()
                                    .gap(px(8.))
                                    .child(
                                        theme::action_button("acc-create-toggle")
                                            .primary()
                                            .icon(LucideIcon::UserPlus)
                                            .label("新建账号")
                                            .on_click(cx.listener(|this, _, _, cx| {
                                                this.show_create_account = true;
                                                cx.notify();
                                            })),
                                    )
                                    .child(
                                        theme::tool_button("acc-refresh")
                                            .outline()
                                            .icon(LucideIcon::RefreshCw)
                                            .label("刷新")
                                            .on_click(cx.listener(|this, _, window, cx| {
                                                this.fetch_accounts(window, cx);
                                            })),
                                    ),
                            ),
                    )
                    // Search & Segmented filter
                    .child(
                        h_flex()
                            .gap(px(10.))
                            .items_center()
                            .child(
                                div().flex_1().child(
                                    Input::new(&self.acc_search_input).cleanable(true).prefix(
                                        Icon::new(LucideIcon::Search)
                                            .size(px(14.))
                                            .text_color(pal.text_dimmed),
                                    ),
                                ),
                            )
                            .child(
                                theme::tool_button("acc-search-go")
                                    .outline()
                                    .label("查询")
                                    .on_click(cx.listener(|this, _, window, cx| {
                                        this.fetch_accounts(window, cx);
                                    })),
                            )
                            .child(
                                TabBar::new("acc-filter-tabs")
                                    .segmented()
                                    .selected_index(filter_ix)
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
                                    .child(Tab::new().label("封禁")),
                            ),
                    )
                    // Table card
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
                                    .child(div().w(px(64.)).child("ID"))
                                    .child(div().flex_1().child("账号名"))
                                    .child(div().w(px(86.)).child("权限"))
                                    .child(div().w(px(96.)).child("点券余额"))
                                    .child(div().w(px(88.)).child("龙币余额"))
                                    .child(div().w(px(56.)).child("角色"))
                                    .child(div().w(px(62.)).child("状态")),
                            )
                            .child(
                                v_flex()
                                    .id("accounts-list-scroll")
                                    .flex_1()
                                    .overflow_y_scroll()
                                    .when(self.accounts.is_empty(), |s| {
                                        s.items_center().justify_center().p_8().child(
                                            div()
                                                .text_size(px(13.))
                                                .text_color(pal.text_muted)
                                                .child("暂无账号数据（连接数据库后点击“刷新”，或点击右上角“新建账号”）"),
                                        )
                                    })
                                    .children(self.accounts.iter().map(|acc| {
                                        let aid = acc.account_id;
                                        let is_sel = self.selected_account_id == Some(aid)
                                            && !self.show_create_account;
                                        h_flex()
                                            .id(("acc-row", aid as usize))
                                            .cursor_pointer()
                                            .h(px(40.))
                                            .px(px(14.))
                                            .items_center()
                                            .border_b_1()
                                            .border_color(pal.subtle_border)
                                            .bg(if is_sel { pal.accent_soft } else { transparent_black() })
                                            .hover(move |s| if is_sel { s } else { s.bg(pal.hover_bg) })
                                            .on_click(cx.listener(move |this, _, _, cx| {
                                                this.selected_account_id = Some(aid);
                                                this.show_create_account = false;
                                                if this.confirm_delete_account_id != Some(aid) {
                                                    this.confirm_delete_account_id = None;
                                                }
                                                cx.notify();
                                            }))
                                            .child(
                                                div()
                                                    .w(px(64.))
                                                    .font(theme::mono_font())
                                                    .text_size(px(12.))
                                                    .text_color(pal.text_dimmed)
                                                    .child(format!("#{}", acc.account_id)),
                                            )
                                            .child(
                                                div()
                                                    .flex_1()
                                                    .text_size(px(13.))
                                                    .font_medium()
                                                    .text_color(pal.text)
                                                    .child(acc.account_name.clone()),
                                            )
                                            .child(div().w(px(86.)).child(Self::level_pill(acc.account_level_code, pal)))
                                            .child(
                                                div()
                                                    .w(px(96.))
                                                    .font(theme::mono_font())
                                                    .text_size(px(12.))
                                                    .text_color(pal.text)
                                                    .child(format!("{}", acc.cash_balance)),
                                            )
                                            .child(
                                                div()
                                                    .w(px(88.))
                                                    .font(theme::mono_font())
                                                    .text_size(px(12.))
                                                    .text_color(pal.text_muted)
                                                    .child(format!("{}", acc.petal_balance)),
                                            )
                                            .child(
                                                div()
                                                    .w(px(56.))
                                                    .text_size(px(12.))
                                                    .text_color(pal.text_dimmed)
                                                    .child(format!("{}个", acc.char_count)),
                                            )
                                            .child(div().w(px(62.)).child(if acc.lock_flag {
                                                Tag::custom(pal.status_err.opacity(0.14), pal.status_err, transparent_black())
                                                    .xsmall()
                                                    .child("封禁")
                                            } else {
                                                Tag::custom(pal.status_ok.opacity(0.14), pal.status_ok, transparent_black())
                                                    .xsmall()
                                                    .child("正常")
                                            }))
                                    })),
                            ),
                    ),
            )
            // Right: Inspector or Create Account panel
            .child(
                v_flex()
                    .id("acc-inspector-scroll")
                    .w(px(364.))
                    .flex_none()
                    .h_full()
                    .overflow_y_scroll()
                    .gap(px(12.))
                    .child(if self.show_create_account {
                        self.render_create_account_card(pal, cx).into_any_element()
                    } else if let Some(acc) = selected {
                        self.render_account_inspector_card(acc, pal, cx).into_any_element()
                    } else {
                        theme::surface_card(pal, cx)
                            .items_center()
                            .justify_center()
                            .p(px(28.))
                            .gap(px(10.))
                            .child(
                                Icon::new(LucideIcon::UserCog)
                                    .size(px(28.))
                                    .text_color(pal.text_dimmed),
                            )
                            .child(
                                div()
                                    .text_size(px(13.))
                                    .text_color(pal.text_muted)
                                    .child("点击左侧账号查看详情、改 GM 权限或充值"),
                            )
                            .child(
                                theme::action_button("acc-empty-new")
                                    .primary()
                                    .icon(LucideIcon::UserPlus)
                                    .label("新建一个账号")
                                    .on_click(cx.listener(|this, _, _, cx| {
                                        this.show_create_account = true;
                                        cx.notify();
                                    })),
                            )
                            .into_any_element()
                    }),
            )
    }

    fn render_create_account_card(&self, pal: Palette, cx: &mut Context<Self>) -> impl IntoElement {
        let level_btn = |id: &'static str, lbl: &'static str, code: u8, active: bool| {
            theme::row_button(id)
                .outline()
                .selected(active)
                .label(lbl)
                .on_click(cx.listener(move |this, _, _, cx| {
                    this.new_acc_level = code;
                    cx.notify();
                }))
        };

        theme::surface_card(pal, cx)
            .p(px(18.))
            .gap(px(12.))
            .child(
                h_flex()
                    .items_center()
                    .justify_between()
                    .child(
                        h_flex()
                            .items_center()
                            .gap(px(8.))
                            .child(Icon::new(LucideIcon::UserPlus).size(px(15.5)).text_color(pal.accent))
                            .child(div().text_size(px(14.)).font_semibold().child("新建账号")),
                    )
                    .child(
                        theme::row_button("acc-cancel-create")
                            .ghost()
                            .px(px(6.))
                            .icon(LucideIcon::X)
                            .on_click(cx.listener(|this, _, _, cx| {
                                this.show_create_account = false;
                                cx.notify();
                            })),
                    ),
            )
            .child(
                v_flex()
                    .gap(px(5.))
                    .child(div().text_size(px(12.)).font_medium().text_color(pal.text_muted).child("账号名"))
                    .child(Input::new(&self.new_acc_name_input)),
            )
            .child(
                v_flex()
                    .gap(px(5.))
                    .child(div().text_size(px(12.)).font_medium().text_color(pal.text_muted).child("密码 (≤ 12 位)"))
                    .child(Input::new(&self.new_acc_pass_input).mask_toggle()),
            )
            .child(
                v_flex()
                    .gap(px(6.))
                    .child(div().text_size(px(12.)).font_medium().text_color(pal.text_muted).child("权限"))
                    .child(
                        h_flex()
                            .flex_wrap()
                            .gap(px(6.))
                            .child(level_btn("nl-0", "普通", 0, self.new_acc_level == 0))
                            .child(level_btn("nl-30", "GM(30)", 30, self.new_acc_level == 30))
                            .child(level_btn("nl-99", "QA(99)", 99, self.new_acc_level == 99))
                            .child(level_btn("nl-100", "Dev(100)", 100, self.new_acc_level == 100)),
                    ),
            )
            .child(
                theme::action_button("btn-submit-new-acc")
                    .primary()
                    .w_full()
                    .icon(LucideIcon::Check)
                    .label("创建")
                    .loading(self.busy_task.is_some())
                    .on_click(cx.listener(|this, _, window, cx| {
                        this.submit_create_account(window, cx);
                    })),
            )
    }

    fn render_account_inspector_card(
        &self,
        acc: crate::models::AccountRow,
        pal: Palette,
        cx: &mut Context<Self>,
    ) -> impl IntoElement {
        let aid = acc.account_id;
        let aname = acc.account_name.clone();
        let locked = acc.lock_flag;
        let char_count = acc.char_count;
        let confirming_delete = self.confirm_delete_account_id == Some(aid);

        let mk_lv_btn = |id: &'static str, lbl: &'static str, lv: u8| {
            let nm = aname.clone();
            theme::row_button(id)
                .outline()
                .selected(acc.account_level_code == lv)
                .label(lbl)
                .on_click(cx.listener(move |this, _, window, cx| {
                    this.apply_account_level(aid, nm.clone(), lv, window, cx);
                }))
        };

        let mk_cash_preset = |id: &'static str, amt: i32| {
            theme::row_button(id)
                .outline()
                .label(format!("+{}", amt))
                .on_click(cx.listener(move |this, _, window, cx| {
                    this.cash_amount_input
                        .update(cx, |s, cx| s.set_value(amt.to_string(), window, cx));
                }))
        };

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
                                            .child(acc.account_name.clone()),
                                    )
                                    .child(
                                        div()
                                            .font(theme::mono_font())
                                            .text_size(px(11.5))
                                            .text_color(pal.text_dimmed)
                                            .child(format!("ID #{} · 注册 {}", acc.account_id, acc.register_date)),
                                    ),
                            )
                            .child(Self::level_pill(acc.account_level_code, pal)),
                    )
                    .child(
                        h_flex()
                            .gap(px(8.))
                            .child(
                                v_flex()
                                    .flex_1()
                                    .p(px(10.))
                                    .rounded(px(8.))
                                    .bg(pal.code_bg)
                                    .border_1()
                                    .border_color(pal.subtle_border)
                                    .child(div().text_size(px(11.5)).text_color(pal.text_dimmed).child("点券余额"))
                                    .child(
                                        div()
                                            .font(theme::mono_font())
                                            .text_size(px(16.))
                                            .font_semibold()
                                            .text_color(pal.text)
                                            .child(format!("{}", acc.cash_balance)),
                                    ),
                            )
                            .child(
                                v_flex()
                                    .flex_1()
                                    .p(px(10.))
                                    .rounded(px(8.))
                                    .bg(pal.code_bg)
                                    .border_1()
                                    .border_color(pal.subtle_border)
                                    .child(div().text_size(px(11.5)).text_color(pal.text_dimmed).child("龙币余额"))
                                    .child(
                                        div()
                                            .font(theme::mono_font())
                                            .text_size(px(16.))
                                            .font_semibold()
                                            .text_color(pal.text)
                                            .child(format!("{}", acc.petal_balance)),
                                    ),
                            ),
                    )
                    .child(
                        div()
                            .text_size(px(11.5))
                            .text_color(pal.text_dimmed)
                            .child(format!("上次登录: {} · 角色数: {}", acc.last_login_date, acc.char_count)),
                    )
                    .child(
                        h_flex()
                            .gap(px(8.))
                            .child({
                                let nm = aname.clone();
                                theme::tool_button("acc-view-chars")
                                    .outline()
                                    .flex_1()
                                    .icon(LucideIcon::UserCheck)
                                    .label("查看角色")
                                    .on_click(cx.listener(move |this, _, window, cx| {
                                        this.char_search_input
                                            .update(cx, |s, cx| s.set_value(nm.clone(), window, cx));
                                        this.active_page = NavPage::Characters;
                                        this.fetch_characters(window, cx);
                                        cx.notify();
                                    }))
                            })
                            .child({
                                let nm = aname.clone();
                                if locked {
                                    theme::tool_button("acc-unlock")
                                        .primary()
                                        .icon(LucideIcon::LockOpen)
                                        .label("解封")
                                        .on_click(cx.listener(move |this, _, window, cx| {
                                            this.apply_account_lock(aid, nm.clone(), false, window, cx);
                                        }))
                                } else {
                                    theme::tool_button("acc-lock")
                                        .outline()
                                        .icon(LucideIcon::Lock)
                                        .label("封禁")
                                        .on_click(cx.listener(move |this, _, window, cx| {
                                            this.apply_account_lock(aid, nm.clone(), true, window, cx);
                                        }))
                                }
                            })
                            .child(
                                theme::tool_button("acc-arm-delete")
                                    .danger()
                                    .icon(LucideIcon::Trash)
                                    .label("删除")
                                    .on_click(cx.listener(move |this, _, _, cx| {
                                        this.confirm_delete_account_id = if confirming_delete {
                                            None
                                        } else {
                                            Some(aid)
                                        };
                                        cx.notify();
                                    })),
                            ),
                    )
                    .when(confirming_delete, |d| {
                        let nm = aname.clone();
                        d.child(
                            v_flex()
                                .p(px(12.))
                                .gap(px(10.))
                                .rounded(px(8.))
                                .bg(pal.status_err.opacity(0.08))
                                .border_1()
                                .border_color(pal.status_err.opacity(0.35))
                                .child(
                                    div()
                                        .text_size(px(12.))
                                        .line_height(px(18.))
                                        .text_color(pal.status_err)
                                        .child(if char_count > 0 {
                                            format!(
                                                "将永久删除账号「{}」(#{}) 及其 {} 个角色与点券流水（请先确保账号已离线），无法恢复。",
                                                nm, aid, char_count
                                            )
                                        } else {
                                            format!(
                                                "将永久删除账号「{}」(#{}) 及相关点券流水（请先确保账号已离线），无法恢复。",
                                                nm, aid
                                            )
                                        }),
                                )
                                .child(
                                    h_flex()
                                        .gap(px(8.))
                                        .child(
                                            theme::tool_button("acc-confirm-delete")
                                                .danger()
                                                .flex_1()
                                                .icon(LucideIcon::Trash)
                                                .label("确认永久删除")
                                                .loading(self.busy_task.is_some())
                                                .on_click(cx.listener(move |this, _, window, cx| {
                                                    this.apply_delete_account(
                                                        aid,
                                                        nm.clone(),
                                                        window,
                                                        cx,
                                                    );
                                                })),
                                        )
                                        .child(
                                            theme::tool_button("acc-cancel-delete")
                                                .outline()
                                                .label("取消")
                                                .on_click(cx.listener(|this, _, _, cx| {
                                                    this.confirm_delete_account_id = None;
                                                    cx.notify();
                                                })),
                                        ),
                                ),
                        )
                    }),
            )
            .child(
                theme::surface_card(pal, cx)
                    .p(px(16.))
                    .gap(px(10.))
                    .child(
                        div()
                            .text_size(px(13.5))
                            .font_semibold()
                            .text_color(pal.text)
                            .child("GM 权限"),
                    )
                    .child(
                        h_flex()
                            .flex_wrap()
                            .gap(px(6.))
                            .child(mk_lv_btn("set-lv-0", "普通", 0))
                            .child(mk_lv_btn("set-lv-20", "GM20", 20))
                            .child(mk_lv_btn("set-lv-30", "GM30", 30))
                            .child(mk_lv_btn("set-lv-99", "QA99", 99))
                            .child(mk_lv_btn("set-lv-100", "Dev100", 100)),
                    ),
            )
            .child(
                theme::surface_card(pal, cx)
                    .p(px(16.))
                    .gap(px(12.))
                    .child(
                        div()
                            .text_size(px(13.5))
                            .font_semibold()
                            .text_color(pal.text)
                            .child("点券 & 龙币"),
                    )
                    .child(
                        v_flex()
                            .gap(px(6.))
                            .child(
                                h_flex()
                                    .gap(px(6.))
                                    .child(mk_cash_preset("cp-1k", 1000))
                                    .child(mk_cash_preset("cp-10k", 10000))
                                    .child(mk_cash_preset("cp-100k", 100000)),
                            )
                            .child(
                                h_flex()
                                    .gap(px(8.))
                                    .child(div().flex_1().child(Input::new(&self.cash_amount_input)))
                                    .child({
                                        let nm = aname.clone();
                                        theme::tool_button("btn-do-cash")
                                            .primary()
                                            .icon(LucideIcon::Coins)
                                            .label("充点券")
                                            .on_click(cx.listener(move |this, _, window, cx| {
                                                match this.cash_amount_input.read(cx).value().trim().parse::<i32>() {
                                                    Ok(v) if v > 0 => this.apply_add_cash(nm.clone(), v, window, cx),
                                                    _ => Self::notify_err(window, cx, "数值无效", "请输入正整数"),
                                                }
                                            }))
                                    }),
                            ),
                    )
                    .child(Separator::horizontal())
                    .child(
                        h_flex()
                            .gap(px(8.))
                            .child(div().flex_1().child(Input::new(&self.petal_amount_input)))
                            .child({
                                let nm = aname.clone();
                                theme::tool_button("btn-do-petal")
                                    .outline()
                                    .icon(LucideIcon::Sparkles)
                                    .label("充龙币")
                                    .on_click(cx.listener(move |this, _, window, cx| {
                                        match this.petal_amount_input.read(cx).value().trim().parse::<i32>() {
                                            Ok(v) if v > 0 => this.apply_add_petal(aid, nm.clone(), v, window, cx),
                                            _ => Self::notify_err(window, cx, "数值无效", "请输入正整数"),
                                        }
                                    }))
                            }),
                    ),
            )
    }
}
