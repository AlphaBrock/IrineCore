//! Plume-styled Timed Cash Reward Controller (`TimedCashRewardConfig` & `TimedCashRewardLog`).

use super::{FontWeightExt, GmStudioApp};
use crate::db;
use crate::theme::{self, Palette};
use gpui_kit::assets::IconName as LucideIcon;
use gpui_kit::component::{
    Sizable,
    button::ButtonVariants,
    h_flex,
    input::Input,
    separator::Separator,
    switch::Switch,
    tag::Tag,
    v_flex,
};
use gpui_kit::prelude::FluentBuilder as _;
use gpui_kit::*;

impl GmStudioApp {
    fn refresh_timed_cash(&mut self, window: &mut Window, cx: &mut Context<Self>) {
        let prof = self.config.active_profile().clone();
        self.busy_task = Some("读取定时点券配置...".to_string());
        cx.notify();

        let task = cx
            .background_executor()
            .spawn(async move { db::runtime().block_on(db::fetch_timed_cash(&prof)) });
        cx.spawn_in(window, async move |this, cx| {
            let res = task.await;
            let _ = this.update_in(cx, |app, window, cx| {
                app.busy_task = None;
                match res {
                    Ok((tc, logs)) => {
                        app.timed_cash_cfg = tc.clone();
                        app.timed_cash_logs = logs;
                        app.sync_timed_cash_inputs(&tc, window, cx);
                    }
                    Err(e) => Self::notify_err(window, cx, "读取定时点券失败", format!("{:#}", e)),
                }
                cx.notify();
            });
        })
        .detach();
    }

    fn save_timed_cash_config(&mut self, window: &mut Window, cx: &mut Context<Self>) {
        let hours = self
            .tc_hours_input
            .read(cx)
            .value()
            .trim()
            .parse::<i32>()
            .unwrap_or(0)
            .max(0);
        let secs = self
            .tc_seconds_input
            .read(cx)
            .value()
            .trim()
            .parse::<i32>()
            .unwrap_or(0)
            .max(0);
        let amount = self
            .tc_amount_input
            .read(cx)
            .value()
            .trim()
            .parse::<i32>()
            .unwrap_or(1000)
            .max(0);
        let enabled = self.tc_enabled;
        let online_only = self.tc_online_only;
        let prof = self.config.active_profile().clone();

        self.busy_task = Some("保存定时点券配置...".to_string());
        cx.notify();

        let task = cx.background_executor().spawn(async move {
            db::runtime().block_on(db::save_timed_cash(
                &prof,
                enabled,
                hours,
                secs,
                amount,
                online_only,
            ))
        });
        cx.spawn_in(window, async move |this, cx| {
            let res = task.await;
            let _ = this.update_in(cx, |app, window, cx| {
                app.busy_task = None;
                match res {
                    Ok(()) => {
                        app.push_audit(
                            "定时点券",
                            format!(
                                "更新配置: 启用={}, 周期={}h{}s, 每次={}点券, 仅在线={}",
                                enabled, hours, secs, amount, online_only
                            ),
                            true,
                        );
                        Self::notify_ok(
                            window,
                            cx,
                            "定时点券配置已保存",
                            "SQL Server Agent 将按最新间隔自动执行",
                        );
                        app.refresh_timed_cash(window, cx);
                    }
                    Err(e) => Self::notify_err(window, cx, "保存配置失败", format!("{:#}", e)),
                }
                cx.notify();
            });
        })
        .detach();
    }

    fn trigger_timed_cash_payout(&mut self, window: &mut Window, cx: &mut Context<Self>) {
        let prof = self.config.active_profile().clone();
        self.busy_task = Some("立即触发全服点券发放...".to_string());
        cx.notify();

        let task = cx
            .background_executor()
            .spawn(async move { db::runtime().block_on(db::trigger_timed_cash_now(&prof)) });
        cx.spawn_in(window, async move |this, cx| {
            let res = task.await;
            let _ = this.update_in(cx, |app, window, cx| {
                app.busy_task = None;
                match res {
                    Ok((rewarded, total_cash)) => {
                        let msg = format!("本次已向 {} 个账号发放共计 {} 点券", rewarded, total_cash);
                        app.push_audit("定时点券", msg.clone(), true);
                        Self::notify_ok(window, cx, "立即发放完成", msg);
                        app.refresh_timed_cash(window, cx);
                    }
                    Err(e) => Self::notify_err(window, cx, "手动发放失败", format!("{:#}", e)),
                }
                cx.notify();
            });
        })
        .detach();
    }

    pub fn render_timed_cash(
        &self,
        pal: Palette,
        _window: &mut Window,
        cx: &mut Context<Self>,
    ) -> impl IntoElement {
        v_flex()
            .id("timed-cash-scroll")
            .size_full()
            .overflow_y_scroll()
            .px(px(28.))
            .py(px(22.))
            .gap(px(18.))
            .child(
                h_flex()
                    .items_center()
                    .justify_between()
                    .child(
                        div()
                            .text_size(px(22.))
                            .font_semibold()
                            .text_color(pal.text)
                            .child("定时点券"),
                    )
                    .child(
                        theme::tool_button("tc-refresh")
                            .outline()
                            .icon(LucideIcon::RefreshCw)
                            .label("刷新")
                            .on_click(cx.listener(|this, _, window, cx| {
                                this.refresh_timed_cash(window, cx);
                            })),
                    ),
            )
            .child(
                h_flex()
                    .gap(px(16.))
                    .items_start()
                    // Left: Policy card
                    .child(
                        theme::surface_card(pal, cx)
                            .w(px(396.))
                            .flex_none()
                            .overflow_hidden()
                            .child(
                                h_flex()
                                    .px(px(18.))
                                    .py(px(13.))
                                    .items_center()
                                    .justify_between()
                                    .child(
                                        div()
                                            .text_size(px(14.))
                                            .font_semibold()
                                            .text_color(pal.text)
                                            .child("发放策略配置"),
                                    )
                                    .child(if !self.timed_cash_cfg.table_exists {
                                        Tag::custom(pal.status_warn.opacity(0.14), pal.status_warn, transparent_black())
                                            .small()
                                            .child("未检测到配置表")
                                    } else if self.timed_cash_cfg.enabled {
                                        Tag::custom(pal.status_ok.opacity(0.14), pal.status_ok, transparent_black())
                                            .small()
                                            .child("运行中")
                                    } else {
                                        Tag::custom(pal.muted_surface, pal.text_muted, transparent_black())
                                            .small()
                                            .child("已暂停")
                                    }),
                            )
                            .child(Separator::horizontal())
                            .child(
                                v_flex()
                                    .p(px(18.))
                                    .gap(px(12.))
                                    .child(
                                        h_flex()
                                            .items_center()
                                            .justify_between()
                                            .child(div().text_size(px(13.5)).text_color(pal.text).child("启用定时自动发放"))
                                            .child(
                                                Switch::new("sw-tc-enabled")
                                                    .checked(self.tc_enabled)
                                                    .on_change(cx.listener(|this, v: &bool, _, cx| {
                                                        this.tc_enabled = *v;
                                                        cx.notify();
                                                    })),
                                            ),
                                    )
                                    .child(
                                        h_flex()
                                            .items_center()
                                            .justify_between()
                                            .child(
                                                v_flex()
                                                    .child(div().text_size(px(13.5)).text_color(pal.text).child("仅发放在线账号"))
                                                    .child(
                                                        div()
                                                            .text_size(px(11.5))
                                                            .text_color(pal.text_dimmed)
                                                            .child("关闭则向全服所有注册账号发放"),
                                                    ),
                                            )
                                            .child(
                                                Switch::new("sw-tc-online")
                                                    .checked(self.tc_online_only)
                                                    .on_change(cx.listener(|this, v: &bool, _, cx| {
                                                        this.tc_online_only = *v;
                                                        cx.notify();
                                                    })),
                                            ),
                                    )
                                    .child(Separator::horizontal())
                                    .child(
                                        h_flex()
                                            .gap(px(6.))
                                            .child(
                                                theme::row_button("tc-p1")
                                                    .outline()
                                                    .label("1小时/1000")
                                                    .on_click(cx.listener(|this, _, window, cx| {
                                                        this.tc_hours_input.update(cx, |s, cx| s.set_value("1", window, cx));
                                                        this.tc_seconds_input.update(cx, |s, cx| s.set_value("0", window, cx));
                                                        this.tc_amount_input.update(cx, |s, cx| s.set_value("1000", window, cx));
                                                    })),
                                            )
                                            .child(
                                                theme::row_button("tc-p2")
                                                    .outline()
                                                    .label("15分/500")
                                                    .on_click(cx.listener(|this, _, window, cx| {
                                                        this.tc_hours_input.update(cx, |s, cx| s.set_value("0", window, cx));
                                                        this.tc_seconds_input.update(cx, |s, cx| s.set_value("900", window, cx));
                                                        this.tc_amount_input.update(cx, |s, cx| s.set_value("500", window, cx));
                                                    })),
                                            )
                                            .child(
                                                theme::row_button("tc-p3")
                                                    .outline()
                                                    .label("30秒/250")
                                                    .on_click(cx.listener(|this, _, window, cx| {
                                                        this.tc_hours_input.update(cx, |s, cx| s.set_value("0", window, cx));
                                                        this.tc_seconds_input.update(cx, |s, cx| s.set_value("30", window, cx));
                                                        this.tc_amount_input.update(cx, |s, cx| s.set_value("250", window, cx));
                                                    })),
                                            ),
                                    )
                                    .child(
                                        h_flex()
                                            .gap(px(8.))
                                            .child(
                                                v_flex()
                                                    .flex_1()
                                                    .gap(px(5.))
                                                    .child(div().text_size(px(12.)).font_medium().text_color(pal.text_muted).child("小时"))
                                                    .child(Input::new(&self.tc_hours_input)),
                                            )
                                            .child(
                                                v_flex()
                                                    .flex_1()
                                                    .gap(px(5.))
                                                    .child(div().text_size(px(12.)).font_medium().text_color(pal.text_muted).child("秒"))
                                                    .child(Input::new(&self.tc_seconds_input)),
                                            )
                                            .child(
                                                v_flex()
                                                    .flex_1()
                                                    .gap(px(5.))
                                                    .child(div().text_size(px(12.)).font_medium().text_color(pal.text_muted).child("点券"))
                                                    .child(Input::new(&self.tc_amount_input)),
                                            ),
                                    )
                                    .child(
                                        div()
                                            .font(theme::mono_font())
                                            .text_size(px(11.5))
                                            .text_color(pal.text_dimmed)
                                            .child(format!(
                                                "上次执行 {}",
                                                self.timed_cash_cfg.last_run_at
                                            )),
                                    )
                                    .child(
                                        h_flex()
                                            .gap(px(8.))
                                            .pt(px(4.))
                                            .child(
                                                theme::action_button("btn-tc-save")
                                                    .primary()
                                                    .flex_1()
                                                    .icon(LucideIcon::Save)
                                                    .label("保存")
                                                    .loading(self.busy_task.is_some())
                                                    .on_click(cx.listener(|this, _, window, cx| {
                                                        this.save_timed_cash_config(window, cx);
                                                    })),
                                            )
                                            .child(
                                                theme::action_button("btn-tc-force")
                                                    .outline()
                                                    .icon(LucideIcon::Zap)
                                                    .label("立即发放")
                                                    .on_click(cx.listener(|this, _, window, cx| {
                                                        this.trigger_timed_cash_payout(window, cx);
                                                    })),
                                            ),
                                    ),
                            ),
                    )
                    // Right: Execution logs
                    .child(
                        theme::surface_card(pal, cx)
                            .flex_1()
                            .min_w_0()
                            .overflow_hidden()
                            .child(
                                h_flex()
                                    .px(px(18.))
                                    .py(px(13.))
                                    .items_center()
                                    .justify_between()
                                    .child(
                                        div()
                                            .text_size(px(14.))
                                            .font_semibold()
                                            .text_color(pal.text)
                                            .child("最近发放记录 (TimedCashRewardLog)"),
                                    )
                                    .child(
                                        div()
                                            .text_size(px(11.5))
                                            .text_color(pal.text_dimmed)
                                            .child(format!("共 {} 条", self.timed_cash_logs.len())),
                                    ),
                            )
                            .child(Separator::horizontal())
                            .child(
                                v_flex()
                                    .p(px(10.))
                                    .gap(px(4.))
                                    .when(self.timed_cash_logs.is_empty(), |s| {
                                        s.py(px(36.)).items_center().child(
                                            div()
                                                .text_size(px(12.5))
                                                .text_color(pal.text_muted)
                                                .child("暂无定时点券发放日志（或尚未连接数据库）"),
                                        )
                                    })
                                    .children(self.timed_cash_logs.iter().take(25).map(|row| {
                                        h_flex()
                                            .px(px(12.))
                                            .py(px(8.))
                                            .rounded(px(8.))
                                            .border_b_1()
                                            .border_color(pal.subtle_border)
                                            .items_center()
                                            .justify_between()
                                            .child(
                                                h_flex()
                                                    .gap(px(8.))
                                                    .items_center()
                                                    .child(
                                                        div()
                                                            .font(theme::mono_font())
                                                            .text_size(px(11.5))
                                                            .text_color(pal.text_dimmed)
                                                            .child(format!("#{}", row.log_id)),
                                                    )
                                                    .child(
                                                        div()
                                                            .font(theme::mono_font())
                                                            .text_size(px(12.))
                                                            .text_color(pal.text)
                                                            .child(row.run_at.clone()),
                                                    )
                                                    .child(
                                                        Tag::custom(
                                                            pal.muted_surface,
                                                            pal.text_muted,
                                                            transparent_black(),
                                                        )
                                                        .xsmall()
                                                        .child(if row.online_only { "仅在线" } else { "全服" }),
                                                    ),
                                            )
                                            .child(
                                                h_flex()
                                                    .gap(px(10.))
                                                    .items_center()
                                                    .child(
                                                        div()
                                                            .text_size(px(12.))
                                                            .text_color(pal.text_muted)
                                                            .child(if row.note.is_empty() {
                                                                format!(
                                                                    "{} 账号 × {} 点券",
                                                                    row.accounts_rewarded, row.cash_amount
                                                                )
                                                            } else {
                                                                format!(
                                                                    "{} 账号 × {} 点券 · {}",
                                                                    row.accounts_rewarded,
                                                                    row.cash_amount,
                                                                    row.note
                                                                )
                                                            }),
                                                    )
                                                    .child(
                                                        div()
                                                            .font(theme::mono_font())
                                                            .text_size(px(12.))
                                                            .font_semibold()
                                                            .text_color(pal.accent)
                                                            .child(format!("+{}", row.total_cash_distributed)),
                                                    ),
                                            )
                                    })),
                            ),
                    ),
            )
    }
}
