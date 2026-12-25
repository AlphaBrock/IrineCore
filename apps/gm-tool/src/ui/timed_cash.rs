//! Timed cash: the automatic payout rule, a manual payout, and the recent log.

use super::{DbStatus, FontWeightExt, GmStudioApp, kit};
use crate::db;
use crate::theme::{self, Palette};
use gpui_kit::component::{button::ButtonVariants, h_flex, input::NumberInput, switch::Switch};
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
        let parsed = [
            &self.tc_hours_input,
            &self.tc_seconds_input,
            &self.tc_amount_input,
        ]
        .map(|input| {
            input
                .read(cx)
                .value()
                .trim()
                .parse::<i32>()
                .ok()
                .filter(|v| *v >= 0)
        });
        let [Some(hours), Some(secs), Some(amount)] = parsed else {
            Self::notify_err(
                window,
                cx,
                "数值无效",
                "小时、秒和点券都要填不小于 0 的整数",
            );
            return;
        };
        // The table rejects anything shorter than ten seconds.
        if i64::from(hours) * 3600 + i64::from(secs) < 10 {
            Self::notify_err(window, cx, "间隔太短", "两次发放至少要隔 10 秒");
            return;
        }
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
                        Self::notify_ok(window, cx, "已保存", "从下一次发放开始按新设置执行");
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
                        let msg =
                            format!("本次已向 {} 个账号发放共计 {} 点券", rewarded, total_cash);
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
        let cfg = &self.timed_cash_cfg;
        let connected = matches!(self.db_status, DbStatus::Connected { .. });
        let state = if !connected {
            kit::pill("未连接", pal.text_muted)
        } else if !cfg.table_exists {
            kit::pill("数据库缺少配置表", pal.status_warn)
        } else if cfg.enabled {
            kit::pill("运行中", pal.status_ok)
        } else {
            kit::pill("已暂停", pal.text_muted)
        };

        let preset = |id: &'static str,
                      label: &'static str,
                      values: [&'static str; 3],
                      cx: &mut Context<Self>| {
            theme::row_button(id)
                .outline()
                .label(label)
                .on_click(cx.listener(move |this, _, window, cx| {
                    let inputs = [
                        this.tc_hours_input.clone(),
                        this.tc_seconds_input.clone(),
                        this.tc_amount_input.clone(),
                    ];
                    for (input, value) in inputs.iter().zip(values) {
                        input.update(cx, |s, cx| s.set_value(value, window, cx));
                    }
                }))
        };
        let unit = |text: &'static str| {
            div()
                .text_size(px(13.))
                .text_color(pal.text_muted)
                .child(text)
        };

        let rules = vec![
            kit::row(
                "自动发放",
                if cfg.last_run_at.is_empty() {
                    "还没有发放过".to_string()
                } else {
                    format!("上次发放：{}", cfg.last_run_at)
                },
                h_flex().items_center().gap(px(12.)).child(state).child(
                    Switch::new("sw-tc-enabled")
                        .checked(self.tc_enabled)
                        .on_change(cx.listener(|this, v: &bool, _, cx| {
                            this.tc_enabled = *v;
                            cx.notify();
                        })),
                ),
                pal,
            ),
            kit::row(
                "只发给在线账号",
                "关闭后，所有注册账号都会收到",
                Switch::new("sw-tc-online")
                    .checked(self.tc_online_only)
                    .on_change(cx.listener(|this, v: &bool, _, cx| {
                        this.tc_online_only = *v;
                        cx.notify();
                    })),
                pal,
            ),
            kit::row(
                "每隔多久",
                "",
                h_flex()
                    .items_center()
                    .gap(px(8.))
                    .child(
                        div()
                            .w(px(116.))
                            .child(NumberInput::new(&self.tc_hours_input)),
                    )
                    .child(unit("小时"))
                    .child(
                        div()
                            .w(px(116.))
                            .child(NumberInput::new(&self.tc_seconds_input)),
                    )
                    .child(unit("秒")),
                pal,
            ),
            kit::row(
                "每次发多少点券",
                "",
                div()
                    .w(px(160.))
                    .child(NumberInput::new(&self.tc_amount_input)),
                pal,
            ),
            kit::row(
                "常用设置",
                "点一下填入上面的数值，保存后才生效",
                h_flex()
                    .gap(px(8.))
                    .child(preset("tc-p1", "1 小时 1000", ["1", "0", "1000"], cx))
                    .child(preset("tc-p2", "15 分钟 500", ["0", "900", "500"], cx))
                    .child(preset("tc-p3", "30 秒 250", ["0", "30", "250"], cx)),
                pal,
            ),
        ];

        let logs: Vec<AnyElement> = if self.timed_cash_logs.is_empty() {
            vec![
                div()
                    .w_full()
                    .py(px(28.))
                    .text_center()
                    .text_size(px(13.))
                    .text_color(pal.text_muted)
                    .child(if connected {
                        "还没有发放记录"
                    } else {
                        "连接数据库后才能看到发放记录"
                    })
                    .into_any_element(),
            ]
        } else {
            self.timed_cash_logs
                .iter()
                .take(20)
                .map(|log| {
                    let who = if log.online_only {
                        "在线账号"
                    } else {
                        "所有账号"
                    };
                    let mut desc = format!(
                        "{who} · {} 个 × {} 点券",
                        log.accounts_rewarded, log.cash_amount
                    );
                    if !log.note.is_empty() {
                        desc.push_str(" · ");
                        desc.push_str(&log.note);
                    }
                    kit::row(
                        log.run_at.clone(),
                        desc,
                        div()
                            .text_size(px(14.))
                            .font_medium()
                            .text_color(pal.text)
                            .child(format!("+{}", log.total_cash_distributed)),
                        pal,
                    )
                })
                .collect()
        };

        kit::column_page(
            "timed-cash-scroll",
            vec![
                kit::page_header("定时点券", div(), pal).into_any_element(),
                kit::group("发放规则", rules, pal, cx).into_any_element(),
                h_flex()
                    .w_full()
                    .justify_end()
                    .gap(px(10.))
                    .child(
                        theme::action_button("btn-tc-force")
                            .outline()
                            .label("立即发放一次")
                            .on_click(cx.listener(|this, _, window, cx| {
                                let cfg = &this.timed_cash_cfg;
                                let who = if cfg.online_only {
                                    "当前在线的账号"
                                } else {
                                    "所有注册账号"
                                };
                                let message = format!(
                                    "按已保存的规则，给{who}各发 {} 点券。发出后无法撤回。",
                                    cfg.cash_amount
                                );
                                let app = cx.entity();
                                kit::confirm(
                                    "立即发放一次？",
                                    message,
                                    "发放",
                                    true,
                                    window,
                                    cx,
                                    move |window, cx| {
                                        app.update(cx, |this, cx| {
                                            this.trigger_timed_cash_payout(window, cx)
                                        });
                                    },
                                );
                            })),
                    )
                    .child(
                        theme::action_button("btn-tc-save")
                            .primary()
                            .px(px(24.))
                            .label("保存")
                            .loading(self.busy_task.is_some())
                            .on_click(cx.listener(|this, _, window, cx| {
                                this.save_timed_cash_config(window, cx);
                            })),
                    )
                    .into_any_element(),
                kit::group("最近发放", logs, pal, cx).into_any_element(),
            ],
        )
    }
}
