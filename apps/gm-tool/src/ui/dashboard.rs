//! Minimal, Plume-styled Operations Dashboard: clean KPIs, exposed cluster port monitor, and audit feed.

use super::{DbStatus, FontWeightExt, GmStudioApp, NavPage, SettingsTab};
use crate::theme::{self, Palette};
use gpui_kit::assets::IconName as LucideIcon;
use gpui_kit::component::{
    Icon, Sizable,
    button::ButtonVariants,
    h_flex,
    separator::Separator,
    tag::Tag,
    v_flex,
};
use gpui_kit::*;

impl GmStudioApp {
    fn kpi_card(
        &self,
        title: &'static str,
        value: String,
        subtitle: String,
        icon: LucideIcon,
        pal: Palette,
        cx: &App,
    ) -> impl IntoElement {
        theme::surface_card(pal, cx)
            .flex_1()
            .min_w(px(180.))
            .p(px(16.))
            .gap(px(6.))
            .child(
                h_flex()
                    .items_center()
                    .justify_between()
                    .child(
                        div()
                            .text_size(px(12.5))
                            .font_medium()
                            .text_color(pal.text_muted)
                            .child(title),
                    )
                    .child(
                        div()
                            .p(px(6.))
                            .rounded(px(8.))
                            .bg(pal.accent_soft)
                            .child(Icon::new(icon).size(px(14.5)).text_color(pal.accent)),
                    ),
            )
            .child(
                div()
                    .font(theme::mono_font())
                    .text_size(px(24.))
                    .font_semibold()
                    .text_color(pal.text)
                    .child(value),
            )
            .child(
                div()
                    .text_size(px(12.))
                    .text_color(pal.text_dimmed)
                    .truncate()
                    .child(subtitle),
            )
    }

    pub fn render_dashboard(
        &self,
        pal: Palette,
        _window: &mut Window,
        cx: &mut Context<Self>,
    ) -> impl IntoElement {
        let stats = &self.dashboard_stats;
        let prof = self.config.active_profile();
        let online_ports = self.port_statuses.iter().filter(|p| p.online).count();
        let total_ports = self.port_statuses.len();
        let db_disconnected = matches!(self.db_status, DbStatus::Disconnected(_));

        v_flex()
            .id("dashboard-scroll")
            .size_full()
            .overflow_y_scroll()
            .px(px(28.))
            .py(px(22.))
            .gap(px(18.))
            // Header
            .child(
                h_flex()
                    .items_center()
                    .justify_between()
                    .child(
                        h_flex()
                            .items_center()
                            .gap(px(10.))
                            .child(
                                div()
                                    .text_size(px(22.))
                                    .font_semibold()
                                    .text_color(pal.text)
                                    .child("仪表盘"),
                            )
                            .child(
                                Tag::custom(pal.muted_surface, pal.text_muted, transparent_black())
                                    .small()
                                    .rounded_full()
                                    .child(format!("{} · {}", prof.name, prof.effective_server_host())),
                            ),
                    )
                    .child(
                        h_flex()
                            .gap(px(8.))
                            .child(
                                theme::tool_button("dash-edit-ports")
                                    .outline()
                                    .icon(LucideIcon::SlidersHorizontal)
                                    .label("端口设置")
                                    .on_click(cx.listener(|this, _, _, cx| {
                                        this.active_page = NavPage::Settings;
                                        this.settings_tab = SettingsTab::Endpoints;
                                        cx.notify();
                                    })),
                            )
                            .child(
                                theme::tool_button("dash-probe")
                                    .outline()
                                    .icon(LucideIcon::Radio)
                                    .label("测速")
                                    .on_click(cx.listener(|this, _, _, cx| {
                                        this.probe_ports(cx);
                                    })),
                            )
                            .child(
                                theme::action_button("dash-refresh")
                                    .primary()
                                    .icon(LucideIcon::RefreshCw)
                                    .label("刷新")
                                    .loading(self.busy_task.is_some())
                                    .on_click(cx.listener(|this, _, window, cx| {
                                        this.probe_ports(cx);
                                        this.connect_and_refresh_all(window, cx);
                                    })),
                            ),
                    ),
            )
            // Compact 1-line offline strip
            .children(db_disconnected.then(|| {
                h_flex()
                    .px(px(14.))
                    .py(px(9.))
                    .gap(px(10.))
                    .items_center()
                    .justify_between()
                    .rounded(px(10.))
                    .border_1()
                    .border_color(pal.status_warn.opacity(0.35))
                    .bg(pal.status_warn.opacity(0.08))
                    .child(
                        h_flex()
                            .items_center()
                            .gap(px(8.))
                            .child(
                                Icon::new(LucideIcon::TriangleAlert)
                                    .size(px(15.))
                                    .text_color(pal.status_warn),
                            )
                            .child(
                                div()
                                    .text_size(px(13.))
                                    .font_medium()
                                    .text_color(pal.text)
                                    .child(format!(
                                        "SQL Server ({}:{}) 未连接 · 离线查表可用",
                                        prof.db_host, prof.db_port
                                    )),
                            ),
                    )
                    .child(
                        theme::row_button("dash-goto-settings")
                            .outline()
                            .label("配置连接")
                            .on_click(cx.listener(|this, _, _, cx| {
                                this.active_page = NavPage::Settings;
                                this.settings_tab = SettingsTab::Connection;
                                cx.notify();
                            })),
                    )
            }))
            // KPI Row
            .child(
                h_flex()
                    .flex_wrap()
                    .gap(px(12.))
                    .w_full()
                    .child(self.kpi_card(
                        "账号",
                        stats.total_accounts.to_string(),
                        format!("GM {} · 封禁 {}", stats.gm_accounts, stats.locked_accounts),
                        LucideIcon::Users,
                        pal,
                        cx,
                    ))
                    .child(self.kpi_card(
                        "角色",
                        stats.active_characters.to_string(),
                        format!("已删 {}", stats.deleted_characters),
                        LucideIcon::UserCheck,
                        pal,
                        cx,
                    ))
                    .child(self.kpi_card(
                        "点券流通",
                        format!("{}", stats.total_cash_circulation),
                        format!("7日邮件 {}", stats.recent_mails_7d),
                        LucideIcon::Coins,
                        pal,
                        cx,
                    ))
                    .child(self.kpi_card(
                        "在线端口",
                        format!("{} / {}", online_ports, total_ports),
                        format!("道具 {} 项", self.catalog.items.len()),
                        LucideIcon::Server,
                        pal,
                        cx,
                    )),
            )
            // Main 2-column grid
            .child(
                h_flex()
                    .gap(px(14.))
                    .w_full()
                    .items_start()
                    // Left: Active Cluster Endpoints
                    .child(
                        theme::surface_card(pal, cx)
                            .flex_1()
                            .min_w_0()
                            .overflow_hidden()
                            .child(
                                h_flex()
                                    .px(px(16.))
                                    .py(px(12.))
                                    .items_center()
                                    .justify_between()
                                    .child(
                                        div()
                                            .text_size(px(14.))
                                            .font_semibold()
                                            .text_color(pal.text)
                                            .child("服务端口状态"),
                                    )
                                    .child(if online_ports == total_ports && total_ports > 0 {
                                        Tag::custom(
                                            pal.status_ok.opacity(0.14),
                                            pal.status_ok,
                                            transparent_black(),
                                        )
                                        .small()
                                        .rounded_full()
                                        .child("全部在线")
                                    } else {
                                        Tag::custom(
                                            pal.muted_surface,
                                            pal.text_muted,
                                            transparent_black(),
                                        )
                                        .small()
                                        .rounded_full()
                                        .child(format!("{}/{} 在线", online_ports, total_ports))
                                    }),
                            )
                            .child(Separator::horizontal())
                            .child(
                                v_flex()
                                    .p(px(12.))
                                    .gap(px(8.))
                                    .children(self.port_statuses.chunks(2).map(|pair| {
                                        h_flex().w_full().gap(px(8.)).children(pair.iter().map(|p| {
                                            h_flex()
                                                .flex_1()
                                                .min_w_0()
                                                .px(px(12.))
                                                .py(px(10.))
                                                .rounded(px(9.))
                                                .border_1()
                                                .border_color(pal.subtle_border)
                                                .bg(pal.code_bg)
                                                .items_center()
                                                .justify_between()
                                                .gap(px(8.))
                                                .child(
                                                    h_flex()
                                                        .items_center()
                                                        .gap(px(9.))
                                                        .min_w_0()
                                                        .child(
                                                            div()
                                                                .size(px(8.))
                                                                .flex_shrink_0()
                                                                .rounded_full()
                                                                .bg(if p.online {
                                                                    pal.status_ok
                                                                } else {
                                                                    pal.text_dimmed.opacity(0.35)
                                                                }),
                                                        )
                                                        .child(
                                                            div()
                                                                .text_size(px(13.))
                                                                .font_medium()
                                                                .text_color(pal.text)
                                                                .truncate()
                                                                .child(p.name.clone()),
                                                        ),
                                                )
                                                .child(
                                                    h_flex()
                                                        .items_center()
                                                        .gap(px(8.))
                                                        .flex_shrink_0()
                                                        .child(
                                                            div()
                                                                .font(theme::mono_font())
                                                                .text_size(px(12.))
                                                                .text_color(pal.text_muted)
                                                                .child(format!("{}:{}", p.host, p.port)),
                                                        )
                                                        .child(if let Some(ms) = p.latency_ms {
                                                            div()
                                                                .font(theme::mono_font())
                                                                .text_size(px(11.5))
                                                                .text_color(pal.status_ok)
                                                                .child(format!("{}ms", ms))
                                                        } else {
                                                            div()
                                                                .text_size(px(11.5))
                                                                .text_color(pal.text_dimmed)
                                                                .child("离线")
                                                        }),
                                                )
                                        }))
                                    })),
                            ),
                    )
                    // Right: Clean Audit Log
                    .child(
                        theme::surface_card(pal, cx)
                            .w(px(360.))
                            .flex_shrink_0()
                            .overflow_hidden()
                            .child(
                                h_flex()
                                    .px(px(16.))
                                    .py(px(12.))
                                    .items_center()
                                    .justify_between()
                                    .child(
                                        div()
                                            .text_size(px(14.))
                                            .font_semibold()
                                            .text_color(pal.text)
                                            .child("操作日志"),
                                    )
                                    .child(
                                        div()
                                            .text_size(px(11.5))
                                            .text_color(pal.text_dimmed)
                                            .child(format!("{}", self.audit_logs.len())),
                                    ),
                            )
                            .child(Separator::horizontal())
                            .child(
                                v_flex()
                                    .p(px(10.))
                                    .gap(px(4.))
                                    .max_h(px(360.))
                                    .overflow_hidden()
                                    .children(self.audit_logs.iter().take(12).map(|log| {
                                        h_flex()
                                            .w_full()
                                            .px(px(8.))
                                            .py(px(6.))
                                            .gap(px(8.))
                                            .rounded(px(7.))
                                            .items_start()
                                            .child(
                                                div()
                                                    .size(px(6.))
                                                    .mt(px(5.))
                                                    .flex_shrink_0()
                                                    .rounded_full()
                                                    .bg(if log.success {
                                                        pal.status_ok
                                                    } else {
                                                        pal.status_err
                                                    }),
                                            )
                                            .child(
                                                div()
                                                    .flex_shrink_0()
                                                    .font(theme::mono_font())
                                                    .text_size(px(11.5))
                                                    .text_color(pal.text_dimmed)
                                                    .child(log.timestamp.clone()),
                                            )
                                            .child(
                                                div()
                                                    .flex_1()
                                                    .min_w_0()
                                                    .text_size(px(12.))
                                                    .text_color(pal.text_muted)
                                                    .truncate()
                                                    .child(log.summary.clone()),
                                            )
                                    })),
                            ),
                    ),
            )
    }
}
