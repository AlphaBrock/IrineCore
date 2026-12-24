//! Overview: connection problems first, then four figures, services and recent actions.

use super::{DbStatus, FontWeightExt, GmStudioApp, NavPage, SettingsTab, kit};
use crate::theme::{self, Palette};
use gpui_kit::component::{button::ButtonVariants, h_flex, v_flex};
use gpui_kit::prelude::FluentBuilder as _;
use gpui_kit::*;

fn figure(label: &'static str, value: String, sub: String, pal: Palette) -> Div {
    v_flex()
        .flex_1()
        .min_w_0()
        .px(px(20.))
        .py(px(18.))
        .gap(px(5.))
        .child(
            div()
                .text_size(px(12.5))
                .text_color(pal.text_muted)
                .child(label),
        )
        .child(
            div()
                .truncate()
                .text_size(px(24.))
                .line_height(px(31.))
                .font_semibold()
                .text_color(pal.text)
                .child(value),
        )
        .child(
            div()
                .truncate()
                .text_size(px(12.))
                .text_color(pal.text_dimmed)
                .child(sub),
        )
}

impl GmStudioApp {
    pub fn render_dashboard(
        &self,
        pal: Palette,
        _window: &mut Window,
        cx: &mut Context<Self>,
    ) -> impl IntoElement {
        let stats = &self.dashboard_stats;
        let prof = self.config.active_profile();
        let connected = matches!(self.db_status, DbStatus::Connected { .. });
        let online = self.port_statuses.iter().filter(|p| p.online).count();
        let total = self.port_statuses.len();

        // Without a connection a zero would read as real data.
        let show = |v: i64| if connected { v.to_string() } else { "–".to_string() };
        let sub = |text: String| if connected { text } else { "未连接".to_string() };

        let mut blocks = vec![
            kit::page_header(
                "概览",
                div()
                    .text_size(px(13.))
                    .text_color(pal.text_muted)
                    .child(format!("{} · {}", prof.name, prof.effective_server_host())),
                pal,
            )
            .into_any_element(),
        ];

        if matches!(self.db_status, DbStatus::Disconnected(_)) {
            blocks.push(
                h_flex()
                    .w_full()
                    .items_center()
                    .justify_between()
                    .gap(px(16.))
                    .px(px(18.))
                    .py(px(14.))
                    .rounded(px(12.))
                    .bg(pal.status_warn.opacity(0.10))
                    .child(kit::row_text(
                        "数据库没有连上",
                        pal.text,
                        "账号、角色、邮件和点券暂时不能用；查物品和指令不受影响",
                        pal,
                    ))
                    .child(
                        theme::tool_button("dash-goto-settings")
                            .primary()
                            .label("检查连接")
                            .on_click(cx.listener(|this, _, _, cx| {
                                this.active_page = NavPage::Settings;
                                this.settings_tab = SettingsTab::Connection;
                                cx.notify();
                            })),
                    )
                    .into_any_element(),
            );
        }

        blocks.push(
            theme::surface_card(pal, cx)
                .w_full()
                .overflow_hidden()
                .child(
                    h_flex()
                        .w_full()
                        .child(figure(
                            "账号",
                            show(stats.total_accounts),
                            sub(format!(
                                "GM {} · 封禁 {}",
                                stats.gm_accounts, stats.locked_accounts
                            )),
                            pal,
                        ))
                        .child(figure(
                            "角色",
                            show(stats.active_characters),
                            sub(format!("已删除 {}", stats.deleted_characters)),
                            pal,
                        ))
                        .child(figure(
                            "点券总量",
                            show(stats.total_cash_circulation),
                            sub("所有账号合计".to_string()),
                            pal,
                        ))
                        .child(figure(
                            "近 7 天邮件",
                            show(stats.recent_mails_7d),
                            sub("系统邮件".to_string()),
                            pal,
                        )),
                )
                .into_any_element(),
        );

        let services: Vec<AnyElement> = self
            .port_statuses
            .iter()
            .map(|p| {
                h_flex()
                    .w_full()
                    .px(px(20.))
                    .py(px(12.))
                    .gap(px(12.))
                    .items_center()
                    .child(
                        div()
                            .size(px(8.))
                            .flex_shrink_0()
                            .rounded_full()
                            .bg(if p.online { pal.status_ok } else { pal.status_err }),
                    )
                    .child(
                        div()
                            .flex_1()
                            .min_w_0()
                            .truncate()
                            .text_size(px(14.))
                            .text_color(pal.text)
                            .child(p.name.clone()),
                    )
                    .child(
                        div()
                            .text_size(px(12.5))
                            .text_color(pal.text_dimmed)
                            .child(format!("{}:{}", p.host, p.port)),
                    )
                    .child(
                        div()
                            .w(px(56.))
                            .text_right()
                            .text_size(px(12.5))
                            .text_color(if p.online { pal.text_muted } else { pal.status_err })
                            .child(match p.latency_ms {
                                Some(ms) if p.online => format!("{ms} ms"),
                                _ => "离线".to_string(),
                            }),
                    )
                    .into_any_element()
            })
            .collect();
        blocks.push(
            v_flex()
                .w_full()
                .gap(px(8.))
                .child(
                    h_flex()
                        .w_full()
                        .items_center()
                        .justify_between()
                        .child(kit::group_title(format!("服务（{online} / {total} 在线）"), pal))
                        .child(
                            theme::row_button("dash-edit-ports")
                                .link()
                                .h(px(22.))
                                .px(px(4.))
                                .label("管理服务端口")
                                .on_click(cx.listener(|this, _, _, cx| {
                                    this.active_page = NavPage::Settings;
                                    this.settings_tab = SettingsTab::Endpoints;
                                    cx.notify();
                                })),
                        ),
                )
                .child(kit::group("", services, pal, cx))
                .into_any_element(),
        );

        if !self.audit_logs.is_empty() {
            let logs: Vec<AnyElement> = self
                .audit_logs
                .iter()
                .take(8)
                .map(|log| {
                    h_flex()
                        .w_full()
                        .px(px(20.))
                        .py(px(11.))
                        .gap(px(14.))
                        .items_start()
                        .text_size(px(13.))
                        .child(
                            div()
                                .flex_1()
                                .min_w_0()
                                .line_height(px(20.))
                                .text_color(pal.text)
                                .child(log.summary.clone()),
                        )
                        .when(!log.success, |d| d.child(kit::pill("失败", pal.status_err)))
                        .child(
                            div()
                                .flex_none()
                                .line_height(px(20.))
                                .text_color(pal.text_dimmed)
                                .child(log.timestamp.clone()),
                        )
                        .into_any_element()
                })
                .collect();
            blocks.push(kit::group("最近操作", logs, pal, cx).into_any_element());
        }

        kit::column_page("dashboard-scroll", blocks)
    }
}
