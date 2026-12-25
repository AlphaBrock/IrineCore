//! Settings: server profiles and database, service ports, game files and appearance.

use super::{DbStatus, GmStudioApp, SettingsTab, kit};
use crate::config::{ServerProfile, ServiceEndpoint};
use crate::platform;
use crate::theme::{self, Palette};
use gpui_kit::assets::IconName as LucideIcon;
use gpui_kit::component::{
    Disableable, Icon,
    button::ButtonVariants,
    h_flex,
    input::{Input, InputState},
    menu::{DropdownMenu, PopupMenuItem},
    switch::Switch,
    tab::{Tab, TabBar},
    v_flex,
};
use gpui_kit::prelude::FluentBuilder as _;
use gpui_kit::*;

impl GmStudioApp {
    /// Copies the form into the active profile. `false` when the port is not a port number.
    fn apply_profile_inputs(&mut self, window: &mut Window, cx: &mut Context<Self>) -> bool {
        let name = self
            .cfg_profile_name_input
            .read(cx)
            .value()
            .trim()
            .to_string();
        let db_host = self.cfg_db_host_input.read(cx).value().trim().to_string();
        let Some(db_port) = self
            .cfg_db_port_input
            .read(cx)
            .value()
            .trim()
            .parse::<u16>()
            .ok()
            .filter(|p| *p > 0)
        else {
            Self::notify_err(window, cx, "数据库端口无效", "请输入 1 到 65535 的整数");
            return false;
        };
        let db_user = self.cfg_db_user_input.read(cx).value().trim().to_string();
        let db_pass = self.cfg_db_pass_input.read(cx).value().to_string();
        let srv_host = self
            .cfg_server_host_input
            .read(cx)
            .value()
            .trim()
            .to_string();
        let db_mem = self
            .cfg_db_membership_input
            .read(cx)
            .value()
            .trim()
            .to_string();
        let db_world = self.cfg_db_world_input.read(cx).value().trim().to_string();
        let db_log = self
            .cfg_db_serverlog_input
            .read(cx)
            .value()
            .trim()
            .to_string();
        let db_gsm = self.cfg_db_gsm_input.read(cx).value().trim().to_string();
        let db_stg = self
            .cfg_db_staging_input
            .read(cx)
            .value()
            .trim()
            .to_string();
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
        prof.db_port = db_port;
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
        true
    }

    fn create_new_profile(
        &mut self,
        duplicate_current: bool,
        window: &mut Window,
        cx: &mut Context<Self>,
    ) {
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
            p.name = format!("{} 副本", p.name);
            p
        } else {
            ServerProfile {
                id: new_id.clone(),
                name: format!("服务器 {}", idx),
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

    fn toggle_endpoint_enabled(&mut self, ep_id: String, enabled: bool, cx: &mut Context<Self>) {
        if let Some(ep) = self
            .config
            .active_profile_mut()
            .endpoints
            .iter_mut()
            .find(|e| e.id == ep_id)
        {
            ep.enabled = enabled;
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

        let is_mssql = ep_id == "mssql";
        {
            let prof = self.config.active_profile_mut();
            if let Some(ep) = prof.endpoints.iter_mut().find(|e| e.id == ep_id) {
                ep.name = name.clone();
                ep.role = role;
                ep.host = host.clone();
                ep.port = port;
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
        self.selected_endpoint_id = None;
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
        self.config
            .active_profile_mut()
            .endpoints
            .push(new_ep.clone());
        let _ = self.config.save();
        self.load_endpoint_into_editor(&new_ep, window, cx);
        cx.notify();
    }

    fn delete_selected_endpoint(&mut self, cx: &mut Context<Self>) {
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
        self.selected_endpoint_id = None;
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
        let msg = format!(
            "启用 {} 个映射端口，隐藏 {} 个容器内网端口",
            exposed, internal
        );
        self.push_audit("Docker", msg.clone(), true);
        Self::notify_ok(window, cx, "已解析 docker compose ps", msg);
        cx.notify();
    }

    fn import_workspace_ports(&mut self, window: &mut Window, cx: &mut Context<Self>) {
        let mut gameres = self.config.gameres_path.clone();
        if gameres.trim().is_empty()
            && let Some(near) = crate::game_files::gameres_near_tool()
        {
            gameres = near.display().to_string();
        }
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

    /// Fills in what the bundled Docker setup uses. Nothing is saved yet.
    fn fill_docker_defaults(&mut self, window: &mut Window, cx: &mut Context<Self>) {
        for (input, value) in [
            (&self.cfg_db_port_input, "1433"),
            (&self.cfg_db_user_input, "sa"),
            (&self.cfg_db_pass_input, "DnCap60!Local2026"),
        ] {
            input.update(cx, |s, cx| s.set_value(value, window, cx));
        }
        self.cfg_trust_cert = true;
        Self::notify_info(
            window,
            cx,
            "已填入 Docker 默认账号和密码",
            "点“保存并连接”后生效",
        );
        cx.notify();
    }

    fn apply_port_preset(&mut self, docker: bool, window: &mut Window, cx: &mut Context<Self>) {
        let prof = self.config.active_profile_mut();
        if docker {
            prof.apply_docker_lan_preset();
        } else {
            prof.apply_local_full_preset();
        }
        let _ = self.config.save();
        self.sync_settings_from_active_profile(window, cx);
        self.probe_ports(cx);
        Self::notify_ok(
            window,
            cx,
            "已套用",
            if docker {
                "只检查 Docker 对外开放的 5 个端口"
            } else {
                "检查全部 10 个端口"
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
        let tabs = TabBar::new("settings-sub-tabs")
            .segmented()
            .selected_index(match self.settings_tab {
                SettingsTab::Connection => 0,
                SettingsTab::Endpoints => 1,
                SettingsTab::Resources => 2,
            })
            .on_click(cx.listener(|this, ix: &usize, _, cx| {
                this.settings_tab = match *ix {
                    0 => SettingsTab::Connection,
                    1 => SettingsTab::Endpoints,
                    _ => SettingsTab::Resources,
                };
                cx.notify();
            }))
            .child(Tab::new().label("连接"))
            .child(Tab::new().label("服务端口"))
            .child(Tab::new().label("文件与外观"));

        let mut blocks = vec![kit::page_header("设置", tabs, pal).into_any_element()];
        blocks.extend(match self.settings_tab {
            SettingsTab::Connection => self.render_settings_connection(pal, cx),
            SettingsTab::Endpoints => self.render_settings_endpoints(pal, cx),
            SettingsTab::Resources => self.render_settings_resources(pal, cx),
        });
        kit::column_page("settings-scroll", blocks)
    }

    fn render_settings_connection(&self, pal: Palette, cx: &mut Context<Self>) -> Vec<AnyElement> {
        let app = cx.entity();
        let only_one = self.config.profiles.len() <= 1;
        let active_name = self.config.active_profile().name.clone();

        let profile_menu = theme::row_button("prof-menu")
            .ghost()
            .px(px(8.))
            .icon(LucideIcon::Ellipsis)
            .tooltip("新建、复制或删除方案")
            .dropdown_menu_with_anchor(Anchor::TopRight, move |menu, _, _| {
                let (add, dup, del) = (app.clone(), app.clone(), app.clone());
                let name = active_name.clone();
                menu.item(
                    PopupMenuItem::new("新建方案")
                        .icon(LucideIcon::Plus)
                        .on_click(move |_, window, cx| {
                            add.update(cx, |this, cx| this.create_new_profile(false, window, cx));
                        }),
                )
                .item(
                    PopupMenuItem::new("复制当前方案")
                        .icon(LucideIcon::Copy)
                        .on_click(move |_, window, cx| {
                            dup.update(cx, |this, cx| this.create_new_profile(true, window, cx));
                        }),
                )
                .separator()
                .item(
                    PopupMenuItem::new("删除当前方案")
                        .icon(LucideIcon::Trash)
                        .disabled(only_one)
                        .on_click(move |_, window, cx| {
                            let del = del.clone();
                            kit::confirm(
                                "删除这个方案？",
                                format!(
                                    "「{name}」的连接设置会从本机删除，服务器上的数据不受影响。"
                                ),
                                "删除",
                                true,
                                window,
                                cx,
                                move |window, cx| {
                                    del.update(cx, |this, cx| {
                                        this.delete_active_profile(window, cx)
                                    });
                                },
                            );
                        }),
                )
            });

        let profiles: Vec<AnyElement> = self
            .config
            .profiles
            .iter()
            .enumerate()
            .map(|(ix, p)| {
                let active = p.id == self.config.active_profile_id;
                let pid = p.id.clone();
                h_flex()
                    .id(("prof-row", ix))
                    .role(Role::Button)
                    .aria_label(p.name.clone())
                    .w_full()
                    .px(px(20.))
                    .py(px(12.))
                    .gap(px(14.))
                    .items_center()
                    .cursor_pointer()
                    .hover(move |s| s.bg(pal.hover_bg))
                    .on_click(cx.listener(move |this, _, window, cx| {
                        this.switch_profile(&pid, window, cx);
                    }))
                    .child(kit::row_text(
                        p.name.clone(),
                        pal.text,
                        format!("{}:{}", p.db_host, p.db_port),
                        pal,
                    ))
                    .when(active, |d| {
                        d.child(
                            Icon::new(LucideIcon::Check)
                                .size(px(17.))
                                .text_color(pal.accent),
                        )
                    })
                    .into_any_element()
            })
            .collect();

        let status = match &self.db_status {
            DbStatus::Connecting => kit::pill("连接中", pal.status_warn),
            DbStatus::Connected { latency_ms, .. } => {
                kit::pill(format!("已连接 · {latency_ms} ms"), pal.status_ok)
            }
            DbStatus::Disconnected(_) => kit::pill("未连接", pal.status_err),
        };

        let database = vec![
            kit::row("状态", "", status, pal),
            kit::input_row("方案名称", "", &self.cfg_profile_name_input, 280., pal),
            kit::input_row("地址", "IP 或域名", &self.cfg_db_host_input, 280., pal),
            kit::input_row("端口", "", &self.cfg_db_port_input, 120., pal),
            kit::input_row("账号", "", &self.cfg_db_user_input, 280., pal),
            kit::row(
                "密码",
                "",
                div()
                    .w(px(280.))
                    .child(Input::new(&self.cfg_db_pass_input).mask_toggle()),
                pal,
            ),
            kit::row(
                "信任自签名证书",
                "Docker 里的数据库需要打开",
                Switch::new("sw-trust-cert")
                    .checked(self.cfg_trust_cert)
                    .on_change(cx.listener(|this, checked: &bool, _, cx| {
                        this.cfg_trust_cert = *checked;
                        cx.notify();
                    })),
                pal,
            ),
        ];

        let open = self.show_db_names;
        let mut advanced = vec![
            h_flex()
                .id("db-names-toggle")
                .role(Role::Button)
                .aria_label("数据库名")
                .w_full()
                .px(px(20.))
                .py(px(14.))
                .gap(px(14.))
                .items_center()
                .cursor_pointer()
                .hover(move |s| s.bg(pal.hover_bg))
                .on_click(cx.listener(|this, _, _, cx| {
                    this.show_db_names = !this.show_db_names;
                    cx.notify();
                }))
                .child(kit::row_text(
                    "数据库名",
                    pal.text,
                    "没有改过名字就不用动",
                    pal,
                ))
                .child(
                    Icon::new(if open {
                        LucideIcon::ChevronDown
                    } else {
                        LucideIcon::ChevronRight
                    })
                    .size(px(16.))
                    .text_color(pal.text_dimmed),
                )
                .into_any_element(),
        ];
        if open {
            for (label, input) in [
                ("账号库", &self.cfg_db_membership_input),
                ("世界库", &self.cfg_db_world_input),
                ("日志库", &self.cfg_db_serverlog_input),
                ("管理库", &self.cfg_db_gsm_input),
                ("中转库", &self.cfg_db_staging_input),
            ] {
                advanced.push(kit::input_row(label, "", input, 280., pal));
            }
        }

        let docker = cx.entity();
        let actions = h_flex()
            .w_full()
            .justify_end()
            .gap(px(10.))
            .child(
                theme::action_button("btn-docker-menu")
                    .outline()
                    .label("从 Docker 填入")
                    .dropdown_caret(true)
                    .dropdown_menu(move |menu, _, _| {
                        let (paste, fill) = (docker.clone(), docker.clone());
                        menu.item(PopupMenuItem::new("填入默认账号和密码").on_click(
                            move |_, window, cx| {
                                fill.update(cx, |this, cx| this.fill_docker_defaults(window, cx));
                            },
                        ))
                        .item(
                            PopupMenuItem::new("粘贴 docker compose ps 的输出").on_click(
                                move |_, window, cx| {
                                    paste.update(cx, |this, cx| {
                                        this.import_docker_ps_from_clipboard(window, cx)
                                    });
                                },
                            ),
                        )
                    }),
            )
            .child(
                theme::action_button("btn-save-test-conn")
                    .primary()
                    .label("保存并连接")
                    .loading(self.busy_task.is_some())
                    .on_click(cx.listener(|this, _, window, cx| {
                        if !this.apply_profile_inputs(window, cx) {
                            return;
                        }
                        let _ = this.config.save();
                        this.sync_profile_select(window, cx);
                        this.probe_ports(cx);
                        this.connect_and_refresh_all(window, cx);
                    })),
            );

        let mut out = vec![
            v_flex()
                .w_full()
                .gap(px(6.))
                .child(
                    h_flex()
                        .w_full()
                        .items_center()
                        .justify_between()
                        .child(kit::group_title("服务器方案", pal))
                        .child(profile_menu),
                )
                .child(kit::group("", profiles, pal, cx))
                .into_any_element(),
        ];
        if let DbStatus::Disconnected(reason) = &self.db_status
            && !reason.is_empty()
        {
            out.push(kit::note(reason.clone(), pal.status_warn, pal).into_any_element());
        }
        out.push(kit::group("数据库", database, pal, cx).into_any_element());
        out.push(
            kit::group(
                "游戏服务器",
                vec![kit::input_row(
                    "地址",
                    "留空就用数据库的地址",
                    &self.cfg_server_host_input,
                    280.,
                    pal,
                )],
                pal,
                cx,
            )
            .into_any_element(),
        );
        out.push(kit::group("高级", advanced, pal, cx).into_any_element());
        out.push(actions.into_any_element());
        out
    }

    fn render_settings_endpoints(&self, pal: Palette, cx: &mut Context<Self>) -> Vec<AnyElement> {
        let app = cx.entity();
        let rows: Vec<AnyElement> = self
            .config
            .active_profile()
            .endpoints
            .iter()
            .enumerate()
            .map(|(ix, ep)| self.render_endpoint_row(ix, ep, pal, cx))
            .collect();

        let toolbar = h_flex()
            .w_full()
            .items_center()
            .justify_between()
            .gap(px(12.))
            .child(
                div()
                    .flex_1()
                    .min_w_0()
                    .px(px(4.))
                    .text_size(px(13.))
                    .line_height(px(20.))
                    .text_color(pal.text_muted)
                    .child("打开的服务会出现在概览页。点一行可以修改。"),
            )
            .child(
                theme::tool_button("ep-preset-menu")
                    .outline()
                    .label("快速设置")
                    .dropdown_caret(true)
                    .dropdown_menu_with_anchor(Anchor::TopRight, move |menu, _, _| {
                        let (a, b, c, d) = (app.clone(), app.clone(), app.clone(), app.clone());
                        menu.item(PopupMenuItem::new("Docker：只看对外的 5 个端口").on_click(
                            move |_, window, cx| {
                                a.update(cx, |this, cx| this.apply_port_preset(true, window, cx));
                            },
                        ))
                        .item(PopupMenuItem::new("本机：全部 10 个端口").on_click(
                            move |_, window, cx| {
                                b.update(cx, |this, cx| this.apply_port_preset(false, window, cx));
                            },
                        ))
                        .separator()
                        .item(
                            PopupMenuItem::new("粘贴 docker compose ps 的输出").on_click(
                                move |_, window, cx| {
                                    c.update(cx, |this, cx| {
                                        this.import_docker_ps_from_clipboard(window, cx)
                                    });
                                },
                            ),
                        )
                        .item(
                            PopupMenuItem::new("从 .env 和 INI 读取").on_click(
                                move |_, window, cx| {
                                    d.update(cx, |this, cx| {
                                        this.import_workspace_ports(window, cx)
                                    });
                                },
                            ),
                        )
                    }),
            )
            .child(
                theme::tool_button("ep-probe-all")
                    .outline()
                    .label("重新检测")
                    .on_click(cx.listener(|this, _, _, cx| {
                        this.probe_ports(cx);
                    })),
            )
            .child(
                theme::tool_button("ep-add")
                    .primary()
                    .icon(LucideIcon::Plus)
                    .label("添加端口")
                    .on_click(cx.listener(|this, _, window, cx| {
                        this.add_custom_endpoint(window, cx);
                    })),
            );

        vec![
            toolbar.into_any_element(),
            kit::group("", rows, pal, cx).into_any_element(),
        ]
    }

    /// One service; the selected one opens its editor right below the row.
    fn render_endpoint_row(
        &self,
        ix: usize,
        ep: &ServiceEndpoint,
        pal: Palette,
        cx: &mut Context<Self>,
    ) -> AnyElement {
        let prof = self.config.active_profile();
        let open = self.selected_endpoint_id.as_deref() == Some(ep.id.as_str());
        let status = self.port_statuses.iter().find(|s| s.id == ep.id);
        let online = status.is_some_and(|s| s.online);
        let address = format!(
            "{}:{}",
            prof.resolve_endpoint_host(ep),
            prof.resolve_endpoint_port(ep)
        );
        let (dot, state) = if !ep.enabled {
            (pal.text_dimmed.opacity(0.35), "不检查".to_string())
        } else if online {
            let ms = status.and_then(|s| s.latency_ms).unwrap_or(0);
            (pal.status_ok, format!("{ms} ms"))
        } else {
            (pal.status_err, "离线".to_string())
        };
        let ep_open = ep.clone();
        let ep_id = ep.id.clone();

        let row = h_flex()
            .id(("ep-row", ix))
            .role(Role::Button)
            .aria_label(ep.name.clone())
            .w_full()
            .px(px(20.))
            .py(px(11.))
            .gap(px(14.))
            .items_center()
            .cursor_pointer()
            .hover(move |s| s.bg(pal.hover_bg))
            .on_click(cx.listener(move |this, _, window, cx| {
                if this.selected_endpoint_id.as_deref() == Some(ep_open.id.as_str()) {
                    this.selected_endpoint_id = None;
                } else {
                    this.load_endpoint_into_editor(&ep_open, window, cx);
                }
                cx.notify();
            }))
            .child(div().size(px(8.)).flex_shrink_0().rounded_full().bg(dot))
            .child(kit::row_text(
                ep.name.clone(),
                if ep.enabled {
                    pal.text
                } else {
                    pal.text_dimmed
                },
                address,
                pal,
            ))
            .child(
                div()
                    .flex_none()
                    .text_size(px(12.5))
                    .text_color(pal.text_muted)
                    .child(state),
            )
            .child(
                // The switch must not also open the editor.
                div()
                    .id(("ep-switch-wrap", ix))
                    .occlude()
                    .on_click(|_, _, cx| cx.stop_propagation())
                    .child(
                        Switch::new(("sw-ep-row", ix))
                            .checked(ep.enabled)
                            .on_change(cx.listener(move |this, v: &bool, _, cx| {
                                this.toggle_endpoint_enabled(ep_id.clone(), *v, cx);
                            })),
                    ),
            );

        v_flex()
            .w_full()
            .child(row)
            .when(open, |d| d.child(self.render_endpoint_editor(ep, pal, cx)))
            .into_any_element()
    }

    fn render_endpoint_editor(
        &self,
        ep: &ServiceEndpoint,
        pal: Palette,
        cx: &mut Context<Self>,
    ) -> impl IntoElement + use<> {
        let is_mssql = ep.id == "mssql";
        let ep_test = ep.clone();
        let del_name = ep.name.clone();
        v_flex()
            .w_full()
            .px(px(20.))
            .pt(px(6.))
            .pb(px(18.))
            .gap(px(14.))
            .child(
                h_flex()
                    .w_full()
                    .gap(px(12.))
                    .child(kit::field("名称", Input::new(&self.ep_name_input), pal))
                    .child(kit::field(
                        "地址（留空用服务器地址）",
                        Input::new(&self.ep_host_input),
                        pal,
                    ))
                    .child(div().w(px(104.)).flex_none().child(kit::field(
                        "端口",
                        Input::new(&self.ep_port_input),
                        pal,
                    ))),
            )
            .child(
                h_flex()
                    .w_full()
                    .gap(px(10.))
                    .child(
                        theme::tool_button("btn-ep-save")
                            .primary()
                            .label("保存")
                            .on_click(cx.listener(|this, _, window, cx| {
                                this.save_selected_endpoint(window, cx);
                            })),
                    )
                    .child(
                        theme::tool_button("btn-ep-test")
                            .outline()
                            .label("测试")
                            .on_click(cx.listener(move |this, _, window, cx| {
                                let mut test_ep = ep_test.clone();
                                test_ep.host =
                                    this.ep_host_input.read(cx).value().trim().to_string();
                                if let Ok(p) =
                                    this.ep_port_input.read(cx).value().trim().parse::<u16>()
                                    && p > 0
                                {
                                    test_ep.port = p;
                                }
                                this.probe_single_port(test_ep, window, cx);
                            })),
                    )
                    .child(div().flex_1())
                    // The database port is part of the connection and cannot be removed.
                    .when(!is_mssql, |d| {
                        d.child(
                            theme::tool_button("btn-ep-del")
                                .ghost()
                                .text_color(pal.status_err)
                                .label("删除")
                                .on_click(cx.listener(move |_, _, window, cx| {
                                    let app = cx.entity();
                                    kit::confirm(
                                        "删除这个端口？",
                                        format!("「{del_name}」会从检查列表里移除。"),
                                        "删除",
                                        true,
                                        window,
                                        cx,
                                        move |_, cx| {
                                            app.update(cx, |this, cx| {
                                                this.delete_selected_endpoint(cx)
                                            });
                                        },
                                    );
                                })),
                        )
                    }),
            )
    }

    fn render_settings_resources(&self, pal: Palette, cx: &mut Context<Self>) -> Vec<AnyElement> {
        // Paths are long, so their inputs get the full width below the label.
        let path_row = |id: &'static str,
                        title: &'static str,
                        desc: String,
                        input: &Entity<InputState>,
                        cx: &mut Context<Self>| {
            let has_path = !input.read(cx).value().trim().is_empty();
            let input = input.clone();
            v_flex()
                .w_full()
                .px(px(20.))
                .py(px(14.))
                .gap(px(10.))
                .child(kit::row_text(title, pal.text, desc, pal).flex_none())
                .child(
                    h_flex()
                        .w_full()
                        .gap(px(10.))
                        .child(div().flex_1().min_w_0().child(Input::new(&input)))
                        .when(has_path, |d| {
                            d.child(
                                theme::tool_button((id, 0usize))
                                    .ghost()
                                    .label("改回自动")
                                    .on_click(cx.listener(move |this, _, window, cx| {
                                        input.update(cx, |s, cx| s.set_value("", window, cx));
                                        this.apply_data_dirs(window, cx);
                                    })),
                            )
                        })
                        .child(
                            theme::tool_button((id, 1usize))
                                .outline()
                                .label("选择…")
                                .on_click(cx.listener(|this, _, window, cx| {
                                    this.pick_data_dir(window, cx);
                                })),
                        ),
                )
                .into_any_element()
        };
        let files = vec![
            path_row(
                "dir-gameres",
                "GameRes 目录",
                format!(
                    "物品、任务等资料。没有 GameRes 时直接读游戏客户端。{}",
                    self.catalog_meta
                ),
                &self.cfg_gameres_input,
                cx,
            ),
            path_row(
                "dir-client",
                "游戏客户端目录",
                format!(
                    "用来显示物品、技能、职业图标和 NPC 头像。{}",
                    self.icon_meta
                ),
                &self.cfg_client_input,
                cx,
            ),
            kit::input_row("邮件默认发件人", "", &self.cfg_sender_input, 280., pal),
        ];
        let looks = vec![
            kit::row(
                "深色外观",
                "",
                Switch::new("sw-dark-mode")
                    .checked(self.dark_mode)
                    .on_change(cx.listener(|this, _, window, cx| {
                        this.toggle_theme(window, cx);
                    })),
                pal,
            ),
            kit::row(
                "毛玻璃背景",
                "需要 Windows 11 22H2 或更新的系统",
                Switch::new("sw-glass-mode")
                    .checked(self.glass_mode)
                    .disabled(!platform::supports_glass())
                    .on_change(cx.listener(|this, _, window, cx| {
                        this.toggle_glass(window, cx);
                    })),
                pal,
            ),
        ];

        vec![
            kit::group("文件", files, pal, cx).into_any_element(),
            h_flex()
                .w_full()
                .justify_end()
                .child(
                    theme::action_button("btn-save-reload-dnt")
                        .primary()
                        .label("保存并重新读取")
                        .loading(self.catalog_loading)
                        .on_click(cx.listener(|this, _, window, cx| {
                            if !this.apply_profile_inputs(window, cx) {
                                return;
                            }
                            let _ = this.config.save();
                            this.reload_gameres_catalog(window, cx);
                        })),
                )
                .into_any_element(),
            kit::group("外观", looks, pal, cx).into_any_element(),
        ]
    }
}
