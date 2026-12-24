//! Clean, Plume-styled Connection, LAN Docker Compose & Custom Service Port Settings.

use super::{DbStatus, FontWeightExt, GmStudioApp, SettingsTab};
use crate::config::{ServerProfile, ServiceEndpoint};
use crate::platform;
use crate::theme::{self, Palette};
use gpui_kit::assets::IconName as LucideIcon;
use gpui_kit::component::{
    Disableable, Icon, Sizable,
    button::ButtonVariants,
    h_flex,
    input::Input,
    separator::Separator,
    switch::Switch,
    tab::{Tab, TabBar},
    tag::Tag,
    v_flex,
};
use gpui_kit::prelude::FluentBuilder as _;
use gpui_kit::*;

fn settings_row(title: &'static str, control: AnyElement, pal: Palette) -> AnyElement {
    h_flex()
        .w_full()
        .items_center()
        .justify_between()
        .gap(px(16.))
        .px(px(18.))
        .py(px(13.))
        .child(
            div()
                .text_size(px(13.5))
                .font_medium()
                .text_color(pal.text)
                .child(title),
        )
        .child(div().flex_shrink_0().child(control))
        .into_any_element()
}

fn field_col(label: &'static str, input: AnyElement, pal: Palette) -> Div {
    v_flex()
        .flex_1()
        .min_w_0()
        .gap(px(6.))
        .child(
            div()
                .text_size(px(12.))
                .font_medium()
                .text_color(pal.text_muted)
                .child(label),
        )
        .child(input)
}

impl GmStudioApp {
    fn apply_profile_inputs(&mut self, cx: &App) {
        let name = self.cfg_profile_name_input.read(cx).value().trim().to_string();
        let db_host = self.cfg_db_host_input.read(cx).value().trim().to_string();
        let db_port = self
            .cfg_db_port_input
            .read(cx)
            .value()
            .trim()
            .parse::<u16>()
            .unwrap_or(1433);
        let db_user = self.cfg_db_user_input.read(cx).value().trim().to_string();
        let db_pass = self.cfg_db_pass_input.read(cx).value().to_string();
        let srv_host = self.cfg_server_host_input.read(cx).value().trim().to_string();
        let db_mem = self.cfg_db_membership_input.read(cx).value().trim().to_string();
        let db_world = self.cfg_db_world_input.read(cx).value().trim().to_string();
        let db_log = self.cfg_db_serverlog_input.read(cx).value().trim().to_string();
        let db_gsm = self.cfg_db_gsm_input.read(cx).value().trim().to_string();
        let db_stg = self.cfg_db_staging_input.read(cx).value().trim().to_string();
        let sender = self.cfg_sender_input.read(cx).value().trim().to_string();
        let gameres = self.cfg_gameres_input.read(cx).value().trim().to_string();

        self.config.gameres_path = gameres;
        self.config.client_path = self.cfg_client_input.read(cx).value().trim().to_string();
        self.config.dark_mode = self.dark_mode;
        self.config.glass_mode = self.glass_mode;

        let trust = self.cfg_trust_cert;
        let prof = self.config.active_profile_mut();
        if !name.is_empty() {
            prof.name = name;
        }
        prof.db_host = if db_host.is_empty() {
            "127.0.0.1".to_string()
        } else {
            db_host
        };
        prof.db_port = db_port.max(1);
        prof.db_user = if db_user.is_empty() {
            "sa".to_string()
        } else {
            db_user
        };
        prof.db_password = db_pass;
        prof.trust_cert = trust;
        prof.server_host = srv_host;
        if !db_mem.is_empty() {
            prof.db_membership = db_mem;
        }
        if !db_world.is_empty() {
            prof.db_world = db_world;
        }
        if !db_log.is_empty() {
            prof.db_serverlog = db_log;
        }
        if !db_gsm.is_empty() {
            prof.db_gsm = db_gsm;
        }
        if !db_stg.is_empty() {
            prof.db_staging = db_stg;
        }
        prof.mail_sender = if sender.is_empty() {
            "[GM] IrineCore".to_string()
        } else {
            sender
        };
        prof.sync_mssql_endpoint();
    }

    fn create_new_profile(&mut self, duplicate_current: bool, window: &mut Window, cx: &mut Context<Self>) {
        let idx = self.config.profiles.len() + 1;
        let new_id = format!(
            "profile-{}",
            std::time::SystemTime::now()
                .duration_since(std::time::UNIX_EPOCH)
                .map(|d| d.as_millis())
                .unwrap_or(idx as u128)
        );
        let mut prof = if duplicate_current {
            let mut p = self.config.active_profile().clone();
            p.id = new_id.clone();
            p.name = format!("{} (副本)", p.name);
            p
        } else {
            ServerProfile {
                id: new_id.clone(),
                name: format!("局域网 Docker #{}", idx),
                ..ServerProfile::default()
            }
        };
        prof.sync_mssql_endpoint();
        let pname = prof.name.clone();
        self.config.profiles.push(prof);
        self.config.active_profile_id = new_id;
        let _ = self.config.save();
        self.selected_endpoint_id = None;
        self.sync_settings_from_active_profile(window, cx);
        self.sync_profile_select(window, cx);
        Self::notify_ok(window, cx, "已新建方案", pname);
        cx.notify();
    }

    fn delete_active_profile(&mut self, window: &mut Window, cx: &mut Context<Self>) {
        if self.config.profiles.len() <= 1 {
            return;
        }
        let active_id = self.config.active_profile_id.clone();
        self.config.profiles.retain(|p| p.id != active_id);
        self.config.active_profile_id = self.config.profiles[0].id.clone();
        let _ = self.config.save();
        self.selected_endpoint_id = None;
        self.sync_settings_from_active_profile(window, cx);
        self.sync_profile_select(window, cx);
        self.probe_ports(cx);
        self.connect_and_refresh_all(window, cx);
        Self::notify_info(window, cx, "已删除方案", "");
        cx.notify();
    }

    fn toggle_endpoint_enabled(
        &mut self,
        ep_id: String,
        enabled: bool,
        cx: &mut Context<Self>,
    ) {
        if let Some(ep) = self
            .config
            .active_profile_mut()
            .endpoints
            .iter_mut()
            .find(|e| e.id == ep_id)
        {
            ep.enabled = enabled;
        }
        if self.selected_endpoint_id.as_deref() == Some(ep_id.as_str()) {
            self.ep_enabled = enabled;
        }
        let _ = self.config.save();
        self.probe_ports(cx);
        cx.notify();
    }

    fn save_selected_endpoint(&mut self, window: &mut Window, cx: &mut Context<Self>) {
        let Some(ep_id) = self.selected_endpoint_id.clone() else {
            return;
        };
        let name = self.ep_name_input.read(cx).value().trim().to_string();
        let role = self.ep_role_input.read(cx).value().trim().to_string();
        let host = self.ep_host_input.read(cx).value().trim().to_string();
        let port = match self.ep_port_input.read(cx).value().trim().parse::<u16>() {
            Ok(p) if p > 0 => p,
            _ => {
                Self::notify_err(window, cx, "端口无效", "范围 1 ~ 65535");
                return;
            }
        };
        if name.is_empty() {
            Self::notify_err(window, cx, "名称不能为空", "");
            return;
        }

        let enabled = self.ep_enabled;
        let is_mssql = ep_id == "mssql";
        {
            let prof = self.config.active_profile_mut();
            if let Some(ep) = prof.endpoints.iter_mut().find(|e| e.id == ep_id) {
                ep.name = name.clone();
                ep.role = role;
                ep.host = host.clone();
                ep.port = port;
                ep.enabled = enabled;
            }
            if is_mssql {
                prof.db_port = port;
                if !host.is_empty() {
                    prof.db_host = host.clone();
                }
            }
        }
        if is_mssql {
            self.cfg_db_port_input
                .update(cx, |s, cx| s.set_value(port.to_string(), window, cx));
            if !host.is_empty() {
                self.cfg_db_host_input
                    .update(cx, |s, cx| s.set_value(host, window, cx));
            }
        }
        let _ = self.config.save();
        self.push_audit("端口", format!("{} -> :{}", name, port), true);
        Self::notify_ok(window, cx, "已保存", format!("{} :{}", name, port));
        self.probe_ports(cx);
        cx.notify();
    }

    fn add_custom_endpoint(&mut self, window: &mut Window, cx: &mut Context<Self>) {
        let uid = format!(
            "custom-{}",
            std::time::SystemTime::now()
                .duration_since(std::time::UNIX_EPOCH)
                .map(|d| d.as_millis())
                .unwrap_or(1)
        );
        let new_ep = ServiceEndpoint {
            id: uid,
            name: "自定义端口".to_string(),
            role: "TCP".to_string(),
            host: String::new(),
            port: 18443,
            enabled: true,
        };
        self.config.active_profile_mut().endpoints.push(new_ep.clone());
        let _ = self.config.save();
        self.load_endpoint_into_editor(&new_ep, window, cx);
        cx.notify();
    }

    fn delete_selected_endpoint(&mut self, window: &mut Window, cx: &mut Context<Self>) {
        let Some(ep_id) = self.selected_endpoint_id.clone() else {
            return;
        };
        if ep_id == "mssql" {
            return;
        }
        self.config
            .active_profile_mut()
            .endpoints
            .retain(|e| e.id != ep_id);
        let _ = self.config.save();
        if let Some(ep) = self.config.active_profile().endpoints.first().cloned() {
            self.load_endpoint_into_editor(&ep, window, cx);
        } else {
            self.selected_endpoint_id = None;
        }
        self.probe_ports(cx);
        cx.notify();
    }

    fn import_docker_ps_from_clipboard(&mut self, window: &mut Window, cx: &mut Context<Self>) {
        let Some(clip) = cx.read_from_clipboard().and_then(|c| c.text()) else {
            Self::notify_err(window, cx, "剪贴板为空", "请先复制 docker compose ps 输出");
            return;
        };
        let (exposed, internal) = self
            .config
            .active_profile_mut()
            .import_docker_compose_ps(&clip);
        if exposed == 0 && internal == 0 {
            Self::notify_err(
                window,
                cx,
                "未识别到 IrineCore 容器",
                "请先复制完整的 docker compose ps 表格输出",
            );
            return;
        }
        let _ = self.config.save();
        self.sync_settings_from_active_profile(window, cx);
        self.probe_ports(cx);
        let msg = format!("启用 {} 个映射端口，隐藏 {} 个容器内网端口", exposed, internal);
        self.push_audit("Docker", msg.clone(), true);
        Self::notify_ok(window, cx, "已解析 docker compose ps", msg);
        cx.notify();
    }

    fn import_workspace_ports(&mut self, window: &mut Window, cx: &mut Context<Self>) {
        let gameres = self.config.gameres_path.clone();
        let changed = self
            .config
            .active_profile_mut()
            .import_ports_from_workspace(&gameres);
        let _ = self.config.save();
        self.sync_settings_from_active_profile(window, cx);
        self.probe_ports(cx);
        Self::notify_info(
            window,
            cx,
            "端口同步",
            if changed > 0 {
                format!("已同步 {} 项端口", changed)
            } else {
                "当前端口已是最新".to_string()
            },
        );
        cx.notify();
    }

    pub fn render_settings(
        &self,
        pal: Palette,
        _window: &mut Window,
        cx: &mut Context<Self>,
    ) -> impl IntoElement {
        let tab_idx = match self.settings_tab {
            SettingsTab::Connection => 0,
            SettingsTab::Endpoints => 1,
            SettingsTab::Resources => 2,
        };

        let enabled_cnt = self
            .config
            .active_profile()
            .endpoints
            .iter()
            .filter(|e| e.enabled)
            .count();

        let tabs = TabBar::new("settings-sub-tabs")
            .segmented()
            .selected_index(tab_idx)
            .on_click(cx.listener(|this, ix: &usize, _, cx| {
                this.settings_tab = match *ix {
                    0 => SettingsTab::Connection,
                    1 => SettingsTab::Endpoints,
                    _ => SettingsTab::Resources,
                };
                cx.notify();
            }))
            .child(Tab::new().label("连接方案"))
            .child(Tab::new().label(format!("服务端口 ({})", enabled_cnt)))
            .child(Tab::new().label("资源与外观"));

        let body: AnyElement = match self.settings_tab {
            SettingsTab::Connection => self.render_settings_connection(pal, cx).into_any_element(),
            SettingsTab::Endpoints => self.render_settings_endpoints(pal, cx).into_any_element(),
            SettingsTab::Resources => self.render_settings_resources(pal, cx).into_any_element(),
        };

        v_flex()
            .id("settings-scroll")
            .size_full()
            .overflow_y_scroll()
            .px(px(28.))
            .py(px(22.))
            .gap(px(18.))
            .child(
                h_flex()
                    .w_full()
                    .max_w(px(1060.))
                    .mx_auto()
                    .items_center()
                    .justify_between()
                    .gap(px(16.))
                    .child(
                        div()
                            .text_size(px(22.))
                            .font_semibold()
                            .text_color(pal.text)
                            .child("连接设置"),
                    )
                    .child(tabs),
            )
            .child(div().w_full().max_w(px(1060.)).mx_auto().child(body))
    }

    fn render_settings_connection(&self, pal: Palette, cx: &mut Context<Self>) -> impl IntoElement {
        let (conn_dot, conn_badge) = match &self.db_status {
            DbStatus::Connecting => (pal.status_warn, "检测中".to_string()),
            DbStatus::Connected { latency_ms, .. } => (pal.status_ok, format!("已连接 · {}ms", latency_ms)),
            DbStatus::Disconnected(_) => (pal.status_err, "未连接".to_string()),
        };

        v_flex()
            .w_full()
            .gap(px(16.))
            // Profile bar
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
                                    .text_size(px(14.))
                                    .font_semibold()
                                    .text_color(pal.text)
                                    .child("服务器方案"),
                            )
                            .child(
                                h_flex()
                                    .gap(px(6.))
                                    .child(
                                        theme::row_button("prof-add")
                                            .outline()
                                            .icon(LucideIcon::Plus)
                                            .label("新建")
                                            .on_click(cx.listener(|this, _, window, cx| {
                                                this.create_new_profile(false, window, cx);
                                            })),
                                    )
                                    .child(
                                        theme::row_button("prof-dup")
                                            .outline()
                                            .icon(LucideIcon::Copy)
                                            .label("复制")
                                            .on_click(cx.listener(|this, _, window, cx| {
                                                this.create_new_profile(true, window, cx);
                                            })),
                                    )
                                    .child(
                                        theme::row_button("prof-del")
                                            .ghost()
                                            .icon(LucideIcon::Trash)
                                            .label("删除")
                                            .disabled(self.config.profiles.len() <= 1)
                                            .on_click(cx.listener(|this, _, window, cx| {
                                                this.delete_active_profile(window, cx);
                                            })),
                                    ),
                            ),
                    )
                    .child(h_flex().flex_wrap().gap(px(8.)).children(
                        self.config.profiles.iter().enumerate().map(|(ix, p)| {
                            let active = p.id == self.config.active_profile_id;
                            let pid = p.id.clone();
                            h_flex()
                                .id(("prof-chip", ix))
                                .cursor_pointer()
                                .px(px(12.))
                                .py(px(8.))
                                .gap(px(8.))
                                .rounded(px(8.))
                                .border_1()
                                .border_color(if active { pal.accent } else { pal.border })
                                .bg(if active { pal.accent_soft } else { pal.code_bg })
                                .hover(move |s| s.border_color(pal.accent.opacity(0.7)))
                                .on_click(cx.listener(move |this, _, window, cx| {
                                    this.switch_profile(&pid, window, cx);
                                }))
                                .child(
                                    div()
                                        .size(px(7.))
                                        .rounded_full()
                                        .bg(if active { pal.accent } else { pal.text_dimmed.opacity(0.4) }),
                                )
                                .child(
                                    v_flex()
                                        .child(
                                            div()
                                                .text_size(px(13.))
                                                .font_medium()
                                                .text_color(pal.text)
                                                .child(p.name.clone()),
                                        )
                                        .child(
                                            div()
                                                .font(theme::mono_font())
                                                .text_size(px(11.5))
                                                .text_color(pal.text_dimmed)
                                                .child(format!("{}:{}", p.db_host, p.db_port)),
                                        ),
                                )
                        }),
                    )),
            )
            // Main Connection Card
            .child(
                theme::surface_card(pal, cx)
                    .overflow_hidden()
                    .child(
                        h_flex()
                            .px(px(18.))
                            .py(px(12.))
                            .items_center()
                            .justify_between()
                            .child(
                                h_flex()
                                    .items_center()
                                    .gap(px(8.))
                                    .child(
                                        Icon::new(LucideIcon::Database)
                                            .size(px(15.5))
                                            .text_color(pal.accent),
                                    )
                                    .child(
                                        div()
                                            .text_size(px(14.))
                                            .font_semibold()
                                            .text_color(pal.text)
                                            .child("主机与 SQL Server"),
                                    ),
                            )
                            .child(
                                h_flex()
                                    .items_center()
                                    .gap(px(6.))
                                    .px(px(10.))
                                    .py(px(4.))
                                    .rounded_full()
                                    .bg(pal.muted_surface)
                                    .child(div().size(px(7.)).rounded_full().bg(conn_dot))
                                    .child(
                                        div()
                                            .text_size(px(12.))
                                            .font_medium()
                                            .text_color(pal.text)
                                            .child(conn_badge),
                                    ),
                            ),
                    )
                    .child(Separator::horizontal())
                    .child(
                        v_flex()
                            .p(px(18.))
                            .gap(px(12.))
                            .child(
                                h_flex()
                                    .gap(px(12.))
                                    .child(field_col(
                                        "方案名",
                                        Input::new(&self.cfg_profile_name_input).into_any_element(),
                                        pal,
                                    ))
                                    .child(field_col(
                                        "游戏服 IP (留空同数据库 IP)",
                                        Input::new(&self.cfg_server_host_input).into_any_element(),
                                        pal,
                                    )),
                            )
                            .child(
                                h_flex()
                                    .gap(px(12.))
                                    .child(field_col(
                                        "数据库 IP / 域名",
                                        Input::new(&self.cfg_db_host_input).into_any_element(),
                                        pal,
                                    ))
                                    .child(
                                        v_flex()
                                            .w(px(130.))
                                            .gap(px(6.))
                                            .child(
                                                div()
                                                    .text_size(px(12.))
                                                    .font_medium()
                                                    .text_color(pal.text_muted)
                                                    .child("SQL 端口"),
                                            )
                                            .child(Input::new(&self.cfg_db_port_input)),
                                    )
                                    .child(field_col(
                                        "账号",
                                        Input::new(&self.cfg_db_user_input).into_any_element(),
                                        pal,
                                    ))
                                    .child(field_col(
                                        "密码",
                                        Input::new(&self.cfg_db_pass_input)
                                            .mask_toggle()
                                            .into_any_element(),
                                        pal,
                                    )),
                            ),
                    )
                    .child(Separator::horizontal())
                    .child(settings_row(
                        "信任自签名证书 (TrustServerCertificate)",
                        Switch::new("sw-trust-cert")
                            .checked(self.cfg_trust_cert)
                            .on_change(cx.listener(|this, checked: &bool, _, cx| {
                                this.cfg_trust_cert = *checked;
                                cx.notify();
                            }))
                            .into_any_element(),
                        pal,
                    ))
                    .child(Separator::horizontal())
                    .child(
                        h_flex()
                            .px(px(18.))
                            .py(px(13.))
                            .gap(px(8.))
                            .items_center()
                            .child(
                                theme::action_button("btn-save-test-conn")
                                    .primary()
                                    .icon(LucideIcon::PlugZap)
                                    .label("保存并连接")
                                    .loading(self.busy_task.is_some())
                                    .on_click(cx.listener(|this, _, window, cx| {
                                        this.apply_profile_inputs(cx);
                                        let _ = this.config.save();
                                        this.sync_profile_select(window, cx);
                                        this.probe_ports(cx);
                                        this.connect_and_refresh_all(window, cx);
                                    })),
                            )
                            .child(
                                theme::tool_button("btn-clip-docker-ps")
                                    .outline()
                                    .icon(LucideIcon::ClipboardPaste)
                                    .label("粘贴 docker compose ps")
                                    .tooltip("复制终端里的 docker compose ps 输出后点此自动识别暴露端口")
                                    .on_click(cx.listener(|this, _, window, cx| {
                                        this.import_docker_ps_from_clipboard(window, cx);
                                    })),
                            )
                            .child(
                                theme::tool_button("btn-fill-docker-defaults")
                                    .outline()
                                    .label("Docker 默认凭据")
                                    .on_click(cx.listener(|this, _, window, cx| {
                                        this.cfg_db_port_input
                                            .update(cx, |s, cx| s.set_value("1433", window, cx));
                                        this.cfg_db_user_input
                                            .update(cx, |s, cx| s.set_value("sa", window, cx));
                                        this.cfg_db_pass_input
                                            .update(cx, |s, cx| s.set_value("DnCap60!Local2026", window, cx));
                                        this.cfg_trust_cert = true;
                                        Self::notify_info(window, cx, "已填入", "sa / DnCap60!Local2026");
                                        cx.notify();
                                    })),
                            ),
                    ),
            )
            // Compact 5 DB names card
            .child(
                theme::surface_card(pal, cx)
                    .p(px(16.))
                    .gap(px(10.))
                    .child(
                        div()
                            .text_size(px(13.5))
                            .font_semibold()
                            .text_color(pal.text)
                            .child("数据库名"),
                    )
                    .child(
                        h_flex()
                            .gap(px(10.))
                            .child(field_col(
                                "账号库",
                                Input::new(&self.cfg_db_membership_input).into_any_element(),
                                pal,
                            ))
                            .child(field_col(
                                "世界库",
                                Input::new(&self.cfg_db_world_input).into_any_element(),
                                pal,
                            ))
                            .child(field_col(
                                "日志库",
                                Input::new(&self.cfg_db_serverlog_input).into_any_element(),
                                pal,
                            ))
                            .child(field_col(
                                "管理库",
                                Input::new(&self.cfg_db_gsm_input).into_any_element(),
                                pal,
                            ))
                            .child(field_col(
                                "中转库",
                                Input::new(&self.cfg_db_staging_input).into_any_element(),
                                pal,
                            )),
                    ),
            )
    }

    fn render_settings_endpoints(&self, pal: Palette, cx: &mut Context<Self>) -> impl IntoElement {
        let prof = self.config.active_profile();
        let selected_ep = self
            .selected_endpoint_id
            .as_ref()
            .and_then(|id| prof.endpoints.iter().find(|e| &e.id == id))
            .cloned();

        v_flex()
            .w_full()
            .gap(px(12.))
            // Quick toolbar: LAN Docker vs Local vs Paste docker compose ps
            .child(
                h_flex()
                    .w_full()
                    .items_center()
                    .justify_between()
                    .gap(px(8.))
                    .child(
                        h_flex()
                            .gap(px(8.))
                            .child(
                                theme::tool_button("ep-preset-docker")
                                    .outline()
                                    .icon(LucideIcon::Server)
                                    .label("Docker 局域网 (5端口)")
                                    .on_click(cx.listener(|this, _, window, cx| {
                                        this.config.active_profile_mut().apply_docker_lan_preset();
                                        let _ = this.config.save();
                                        this.sync_settings_from_active_profile(window, cx);
                                        this.probe_ports(cx);
                                        Self::notify_ok(window, cx, "已切换 Docker 局域网模式", "仅探测对外暴露的 5 个端口");
                                        cx.notify();
                                    })),
                            )
                            .child(
                                theme::tool_button("ep-preset-local")
                                    .outline()
                                    .label("本机全进程 (10端口)")
                                    .on_click(cx.listener(|this, _, window, cx| {
                                        this.config.active_profile_mut().apply_local_full_preset();
                                        let _ = this.config.save();
                                        this.sync_settings_from_active_profile(window, cx);
                                        this.probe_ports(cx);
                                        Self::notify_info(window, cx, "已启用全部 10 端口", "");
                                        cx.notify();
                                    })),
                            )
                            .child(
                                theme::tool_button("ep-paste-docker-ps")
                                    .outline()
                                    .icon(LucideIcon::ClipboardPaste)
                                    .label("粘贴 docker compose ps")
                                    .on_click(cx.listener(|this, _, window, cx| {
                                        this.import_docker_ps_from_clipboard(window, cx);
                                    })),
                            )
                            .child(
                                theme::tool_button("ep-import-env")
                                    .outline()
                                    .icon(LucideIcon::FolderOpen)
                                    .label("读 .env/INI")
                                    .on_click(cx.listener(|this, _, window, cx| {
                                        this.import_workspace_ports(window, cx);
                                    })),
                            ),
                    )
                    .child(
                        h_flex()
                            .gap(px(8.))
                            .child(
                                theme::tool_button("ep-probe-all")
                                    .outline()
                                    .icon(LucideIcon::Radio)
                                    .label("全部测速")
                                    .on_click(cx.listener(|this, _, _, cx| {
                                        this.probe_ports(cx);
                                    })),
                            )
                            .child(
                                theme::action_button("ep-add")
                                    .primary()
                                    .icon(LucideIcon::Plus)
                                    .label("新增端口")
                                    .on_click(cx.listener(|this, _, window, cx| {
                                        this.add_custom_endpoint(window, cx);
                                    })),
                            ),
                    ),
            )
            // Split list + editor
            .child(
                h_flex()
                    .w_full()
                    .gap(px(14.))
                    .items_start()
                    // Left: Endpoints list with inline enable switch
                    .child(
                        theme::surface_card(pal, cx)
                            .flex_1()
                            .min_w_0()
                            .overflow_hidden()
                            .children(prof.endpoints.iter().enumerate().map(|(ix, ep)| {
                                let is_sel =
                                    self.selected_endpoint_id.as_deref() == Some(ep.id.as_str());
                                let eff_host = prof.resolve_endpoint_host(ep).to_string();
                                let eff_port = prof.resolve_endpoint_port(ep);
                                let status = self.port_statuses.iter().find(|s| s.id == ep.id);
                                let ep_clone = ep.clone();
                                let ep_id_toggle = ep.id.clone();
                                let dot_color = if !ep.enabled {
                                    pal.text_dimmed.opacity(0.3)
                                } else if status.is_some_and(|s| s.online) {
                                    pal.status_ok
                                } else {
                                    pal.status_err.opacity(0.75)
                                };

                                h_flex()
                                    .id(("ep-row", ix))
                                    .w_full()
                                    .h(px(46.))
                                    .px(px(16.))
                                    .items_center()
                                    .justify_between()
                                    .gap(px(10.))
                                    .cursor_pointer()
                                    .border_b_1()
                                    .border_color(pal.subtle_border)
                                    .bg(if is_sel { pal.accent_soft } else { transparent_black() })
                                    .hover(move |s| if is_sel { s } else { s.bg(pal.hover_bg) })
                                    .on_click(cx.listener(move |this, _, window, cx| {
                                        this.load_endpoint_into_editor(&ep_clone, window, cx);
                                        cx.notify();
                                    }))
                                    .child(
                                        h_flex()
                                            .items_center()
                                            .gap(px(10.))
                                            .min_w_0()
                                            .child(
                                                div()
                                                    .size(px(8.))
                                                    .rounded_full()
                                                    .flex_shrink_0()
                                                    .bg(dot_color),
                                            )
                                            .child(
                                                div()
                                                    .text_size(px(13.))
                                                    .font_medium()
                                                    .text_color(if ep.enabled {
                                                        pal.text
                                                    } else {
                                                        pal.text_dimmed
                                                    })
                                                    .truncate()
                                                    .child(ep.name.clone()),
                                            )
                                            .when(!ep.enabled, |d| {
                                                d.child(
                                                    Tag::custom(
                                                        pal.muted_surface,
                                                        pal.text_dimmed,
                                                        transparent_black(),
                                                    )
                                                    .xsmall()
                                                    .child("内网/停用"),
                                                )
                                            }),
                                    )
                                    .child(
                                        h_flex()
                                            .flex_shrink_0()
                                            .items_center()
                                            .gap(px(12.))
                                            .child(
                                                div()
                                                    .font(theme::mono_font())
                                                    .text_size(px(12.5))
                                                    .text_color(pal.text_muted)
                                                    .child(format!("{}:{}", eff_host, eff_port)),
                                            )
                                            .child(
                                                div().w(px(46.)).text_right().child(
                                                    if !ep.enabled {
                                                        div()
                                                            .text_size(px(11.5))
                                                            .text_color(pal.text_dimmed)
                                                            .child("—")
                                                    } else if let Some(ms) =
                                                        status.and_then(|s| s.latency_ms)
                                                    {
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
                                                    },
                                                ),
                                            )
                                            .child(
                                                Switch::new(("sw-ep-row", ix))
                                                    .checked(ep.enabled)
                                                    .on_change(cx.listener(
                                                        move |this, v: &bool, _, cx| {
                                                            this.toggle_endpoint_enabled(
                                                                ep_id_toggle.clone(),
                                                                *v,
                                                                cx,
                                                            );
                                                        },
                                                    )),
                                            ),
                                    )
                            })),
                    )
                    // Right: Selected endpoint editor
                    .child(
                        theme::surface_card(pal, cx)
                            .w(px(340.))
                            .flex_none()
                            .p(px(18.))
                            .gap(px(12.))
                            .child(
                                div()
                                    .text_size(px(14.))
                                    .font_semibold()
                                    .text_color(pal.text)
                                    .child("编辑端口"),
                            )
                            .when_some(selected_ep, |d, ep| {
                                let is_mssql = ep.id == "mssql";
                                d.child(field_col(
                                    "名称",
                                    Input::new(&self.ep_name_input).into_any_element(),
                                    pal,
                                ))
                                .child(
                                    h_flex()
                                        .gap(px(10.))
                                        .child(field_col(
                                            "独立 IP (留空继承)",
                                            Input::new(&self.ep_host_input).into_any_element(),
                                            pal,
                                        ))
                                        .child(
                                            v_flex()
                                                .w(px(108.))
                                                .gap(px(6.))
                                                .child(
                                                    div()
                                                        .text_size(px(12.))
                                                        .font_medium()
                                                        .text_color(pal.text_muted)
                                                        .child("端口"),
                                                )
                                                .child(Input::new(&self.ep_port_input)),
                                        ),
                                )
                                .child(
                                    h_flex()
                                        .items_center()
                                        .justify_between()
                                        .py(px(2.))
                                        .child(div().text_size(px(13.)).text_color(pal.text).child("启用探测"))
                                        .child(
                                            Switch::new("sw-ep-enabled")
                                                .checked(self.ep_enabled)
                                                .on_change(cx.listener(|this, v: &bool, _, cx| {
                                                    this.ep_enabled = *v;
                                                    cx.notify();
                                                })),
                                        ),
                                )
                                .child(Separator::horizontal())
                                .child(
                                    v_flex()
                                        .gap(px(8.))
                                        .child(
                                            theme::action_button("btn-ep-save")
                                                .primary()
                                                .w_full()
                                                .icon(LucideIcon::Save)
                                                .label("保存")
                                                .on_click(cx.listener(|this, _, window, cx| {
                                                    this.save_selected_endpoint(window, cx);
                                                })),
                                        )
                                        .child(
                                            h_flex()
                                                .gap(px(8.))
                                                .child({
                                                    let ep_test = ep.clone();
                                                    theme::tool_button("btn-ep-test")
                                                        .outline()
                                                        .flex_1()
                                                        .icon(LucideIcon::Radio)
                                                        .label("测速")
                                                        .on_click(cx.listener(
                                                            move |this, _, window, cx| {
                                                                let mut test_ep = ep_test.clone();
                                                                test_ep.host = this
                                                                    .ep_host_input
                                                                    .read(cx)
                                                                    .value()
                                                                    .trim()
                                                                    .to_string();
                                                                if let Ok(p) = this
                                                                    .ep_port_input
                                                                    .read(cx)
                                                                    .value()
                                                                    .trim()
                                                                    .parse::<u16>()
                                                                {
                                                                    if p > 0 {
                                                                        test_ep.port = p;
                                                                    }
                                                                }
                                                                this.probe_single_port(
                                                                    test_ep, window, cx,
                                                                );
                                                            },
                                                        ))
                                                })
                                                .child(
                                                    theme::tool_button("btn-ep-del")
                                                        .danger()
                                                        .icon(LucideIcon::Trash)
                                                        .label("删除")
                                                        .disabled(is_mssql)
                                                        .on_click(cx.listener(
                                                            |this, _, window, cx| {
                                                                this.delete_selected_endpoint(
                                                                    window, cx,
                                                                );
                                                            },
                                                        )),
                                                ),
                                        ),
                                )
                            }),
                    ),
            )
    }

    fn render_settings_resources(&self, pal: Palette, cx: &mut Context<Self>) -> impl IntoElement {
        v_flex()
            .w_full()
            .max_w(px(680.))
            .gap(px(16.))
            .child(
                theme::surface_card(pal, cx)
                    .p(px(18.))
                    .gap(px(12.))
                    .child(field_col(
                        "GameRes 路径",
                        Input::new(&self.cfg_gameres_input).into_any_element(),
                        pal,
                    ))
                    .child(field_col(
                        "游戏客户端目录（物品图标）",
                        v_flex()
                            .gap(px(5.))
                            .child(Input::new(&self.cfg_client_input))
                            .child(
                                div()
                                    .text_size(px(11.5))
                                    .text_color(pal.text_dimmed)
                                    .child(self.icon_meta.clone()),
                            )
                            .into_any_element(),
                        pal,
                    ))
                    .child(field_col(
                        "默认发件人",
                        Input::new(&self.cfg_sender_input).into_any_element(),
                        pal,
                    ))
                    .child(
                        h_flex().pt(px(4.)).child(
                            theme::action_button("btn-save-reload-dnt")
                                .primary()
                                .icon(LucideIcon::RefreshCw)
                                .label("保存并重载")
                                .loading(self.catalog_loading)
                                .on_click(cx.listener(|this, _, window, cx| {
                                    this.apply_profile_inputs(cx);
                                    let _ = this.config.save();
                                    this.reload_gameres_catalog(window, cx);
                                })),
                        ),
                    ),
            )
            .child(
                theme::surface_card(pal, cx)
                    .overflow_hidden()
                    .child(settings_row(
                        "深色外观",
                        Switch::new("sw-dark-mode")
                            .checked(self.dark_mode)
                            .on_change(cx.listener(|this, _, window, cx| {
                                this.toggle_theme(window, cx);
                            }))
                            .into_any_element(),
                        pal,
                    ))
                    .child(Separator::horizontal())
                    .child(settings_row(
                        "Windows 11 MicaAlt 毛玻璃",
                        Switch::new("sw-glass-mode")
                            .checked(self.glass_mode)
                            .disabled(!platform::supports_glass())
                            .on_change(cx.listener(|this, _, window, cx| {
                                this.toggle_glass(window, cx);
                            }))
                            .into_any_element(),
                        pal,
                    )),
            )
    }
}
