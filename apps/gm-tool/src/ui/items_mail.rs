//! Multi-tab Dragon Nest Cap 60 Game Data Explorer (Items / Monsters / Maps / Skills / NPCs / Jobs / Titles / Quests)
//! with granular multi-facet filtering, live GM command builder, and collapsible System Mail Composer drawer.

use super::{CatalogRightPanel, CatalogTab, FontWeightExt, GmStudioApp};
use crate::db;
use crate::icons;
use crate::models::{
    MakeItemArgs, class_name, element_name, job_tier_name, makeitem_command, map_type_name, quest_type_name, rank_short,
};
use crate::theme::{self, Palette};
use gpui_kit::assets::IconName as LucideIcon;
use gpui_kit::component::{
    Disableable, Icon, Sizable, WindowExt,
    button::ButtonVariants,
    h_flex,
    input::{Input, InputState},
    scroll::{ScrollableElement, ScrollbarAxis},
    select::Select,
    separator::Separator,
    switch::Switch,
    tab::{Tab, TabBar},
    tag::Tag,
    tooltip::Tooltip,
    v_flex, v_virtual_list,
};
use gpui_kit::prelude::FluentBuilder as _;
use gpui_kit::*;

impl GmStudioApp {
    fn submit_mail(&mut self, window: &mut Window, cx: &mut Context<Self>) {
        let prof = self.config.active_profile().clone();
        let broadcast = self.mail_broadcast_mode;
        let receiver = self.mail_receiver_input.read(cx).value().trim().to_string();
        let sender = self.mail_sender_input.read(cx).value().trim().to_string();
        let subject = self.mail_subject_input.read(cx).value().trim().to_string();
        let content = self.mail_content_input.read(cx).value().trim().to_string();
        let gold = self
            .mail_gold_input
            .read(cx)
            .value()
            .trim()
            .parse::<i64>()
            .unwrap_or(0)
            .max(0);
        let attachments = self.mail_attachments.clone();

        if !broadcast && receiver.is_empty() {
            Self::notify_err(
                window,
                cx,
                "缺少收件角色",
                "请输入精确角色名，或开启全服广播模式",
            );
            return;
        }
        if attachments.is_empty() && gold == 0 && subject.is_empty() {
            Self::notify_err(
                window,
                cx,
                "邮件内容为空",
                "请至少填写标题、金币或添加附件道具",
            );
            return;
        }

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
                            format!("已投递全服定时邮件（附件 {} 件, 金币 {} 金）", att_count, gold)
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

    fn current_tab_total(&self) -> usize {
        match self.catalog_tab {
            CatalogTab::Items => self.catalog.items.len(),
            CatalogTab::Monsters => self.catalog.monsters.len(),
            CatalogTab::Maps => self.catalog.maps.len(),
            CatalogTab::Skills => self.catalog.skills.len(),
            CatalogTab::Npcs => self.catalog.npcs.len(),
            CatalogTab::Jobs => self.catalog.jobs.len(),
            CatalogTab::Titles => self.catalog.titles.len(),
            CatalogTab::Quests => self.catalog.quests.len(),
        }
    }

    fn makeitem_args(&self, cx: &App) -> MakeItemArgs {
        let num = |input: &Entity<InputState>, default: i32| {
            input.read(cx).value().trim().parse::<i32>().unwrap_or(default)
        };
        MakeItemArgs {
            count: num(&self.mk_count_input, 1),
            enchant: num(&self.mk_enchant_input, 0),
            potential: num(&self.mk_pot_input, 0),
            option: num(&self.mk_opt_input, 0),
            cash_days: num(&self.mk_days_input, 0),
        }
    }

    fn build_makeitem_cmd(&self, item_id: i32, cx: &App) -> String {
        self.catalog
            .items
            .iter()
            .find(|it| it.id == item_id)
            .map(|it| makeitem_command(it, self.makeitem_args(cx)))
            .unwrap_or_else(|| format!("/makeitem {item_id} 1"))
    }

    fn selected_command_preview(&self, cx: &App) -> (String, Option<i32>) {
        let Some(idx) = self.selected_entity_idx else {
            return (
                match self.catalog_tab {
                    CatalogTab::Items => "/makeitem <ItemID> 数量 强化 潜能 选项 天数".to_string(),
                    CatalogTab::Monsters => "/summonmob <MonsterID> 1".to_string(),
                    CatalogTab::Maps => "/go <MapID> 0".to_string(),
                    CatalogTab::Jobs => "/changejob <JobID>".to_string(),
                    CatalogTab::Quests => "/setquest <QuestID> 1".to_string(),
                    _ => "选中任意行以生成快捷指令或复制 ID".to_string(),
                },
                None,
            );
        };
        match self.catalog_tab {
            CatalogTab::Items => {
                if let Some(it) = self.catalog.items.get(idx) {
                    (self.build_makeitem_cmd(it.id, cx), Some(it.id))
                } else {
                    ("/makeitem <ItemID> 1".to_string(), None)
                }
            }
            CatalogTab::Monsters => self
                .catalog
                .monsters
                .get(idx)
                .map(|m| (format!("/summonmob {} 1", m.id), Some(m.id)))
                .unwrap_or_else(|| ("/summonmob <MonsterID> 1".to_string(), None)),
            CatalogTab::Maps => self
                .catalog
                .maps
                .get(idx)
                .map(|m| (format!("/go {}", m.id), Some(m.id)))
                .unwrap_or_else(|| ("/go <MapID>".to_string(), None)),
            CatalogTab::Skills => self
                .catalog
                .skills
                .get(idx)
                .map(|s| (format!("{}", s.id), Some(s.id)))
                .unwrap_or_else(|| ("SkillID".to_string(), None)),
            CatalogTab::Npcs => self
                .catalog
                .npcs
                .get(idx)
                .map(|n| (format!("{}", n.id), Some(n.id)))
                .unwrap_or_else(|| ("NpcID".to_string(), None)),
            CatalogTab::Jobs => self
                .catalog
                .jobs
                .get(idx)
                .map(|j| (format!("/changejob {}", j.id), Some(j.id)))
                .unwrap_or_else(|| ("/changejob <JobID>".to_string(), None)),
            CatalogTab::Titles => self
                .catalog
                .titles
                .get(idx)
                .map(|t| (format!("{}", t.id), Some(t.id)))
                .unwrap_or_else(|| ("AppellationID".to_string(), None)),
            CatalogTab::Quests => self
                .catalog
                .quests
                .get(idx)
                .map(|q| (format!("/setquest {} 1", q.id), Some(q.id)))
                .unwrap_or_else(|| ("/setquest <QuestID> 1".to_string(), None)),
        }
    }

    pub fn render_items_mail(
        &self,
        pal: Palette,
        _window: &mut Window,
        cx: &mut Context<Self>,
    ) -> impl IntoElement {
        let total = self.current_tab_total();
        let matched = self.filtered_indices.len();
        let is_items = self.catalog_tab == CatalogTab::Items;
        let is_maps = self.catalog_tab == CatalogTab::Maps;
        let has_level_filter = matches!(
            self.catalog_tab,
            CatalogTab::Items | CatalogTab::Monsters | CatalogTab::Titles | CatalogTab::Quests
        );

        let (cmd_preview, selected_id) = self.selected_command_preview(cx);
        let selected_item_for_bar = if is_items {
            self.selected_entity_idx
                .and_then(|ix| self.catalog.items.get(ix))
                .cloned()
        } else {
            None
        };

        // Entity TabBar (default 32px Medium height)
        let mut entity_tabs = TabBar::new("catalog-entity-tabs")
            .segmented()
            .selected_index(self.catalog_tab.index())
            .on_click(cx.listener(|this, ix: &usize, _, cx| {
                let next = CatalogTab::from_index(*ix);
                if this.catalog_tab != next {
                    this.catalog_tab = next;
                    this.rebuild_catalog_filter(cx);
                }
            }));
        for &tab in CatalogTab::ALL {
            entity_tabs = entity_tabs.child(Tab::new().label(tab.label()));
        }

        h_flex()
            .size_full()
            .min_w_0()
            .min_h_0()
            .child(
                // Left / Main Query Workspace
                v_flex()
                    .flex_1()
                    .h_full()
                    .min_w_0()
                    .min_h_0()
                    .px(px(22.))
                    .pt(px(16.))
                    .pb(px(14.))
                    .gap(px(10.))
                    // 1. Header Row: Title + Entity Tabs + Mail Drawer Toggle
                    .child(
                        h_flex()
                            .w_full()
                            .items_center()
                            .justify_between()
                            .gap(px(12.))
                            .child(
                                h_flex()
                                    .items_center()
                                    .gap(px(10.))
                                    .child(
                                        div()
                                            .text_size(px(22.))
                                            .font_semibold()
                                            .text_color(pal.text)
                                            .child("数据查询"),
                                    )
                                    .child(
                                        Tag::custom(pal.muted_surface, pal.text_muted, transparent_black())
                                            .small()
                                            .rounded_full()
                                            .child(format!("{} / {}", matched, total)),
                                    ),
                            )
                            .child(
                                h_flex()
                                    .items_center()
                                    .gap(px(8.))
                                    .child(
                                        theme::tool_button("cat-reload-dnt")
                                            .outline()
                                            .icon(LucideIcon::RefreshCw)
                                            .label("重载")
                                            .loading(self.catalog_loading)
                                            .on_click(cx.listener(|this, _, window, cx| {
                                                this.reload_gameres_catalog(window, cx);
                                            })),
                                    )
                                    .child(
                                        theme::tool_button("cat-toggle-detail-panel")
                                            .with_variant(
                                                if self.right_panel_open
                                                    && self.right_panel_mode
                                                        == CatalogRightPanel::Detail
                                                {
                                                    gpui_kit::component::button::ButtonVariant::Primary
                                                } else {
                                                    gpui_kit::component::button::ButtonVariant::Secondary
                                                },
                                            )
                                            .icon(LucideIcon::FileText)
                                            .label("属性详情")
                                            .on_click(cx.listener(|this, _, _, cx| {
                                                if this.right_panel_open
                                                    && this.right_panel_mode
                                                        == CatalogRightPanel::Detail
                                                {
                                                    this.right_panel_open = false;
                                                } else {
                                                    this.right_panel_open = true;
                                                    this.right_panel_mode =
                                                        CatalogRightPanel::Detail;
                                                }
                                                cx.notify();
                                            })),
                                    )
                                    .child(
                                        theme::tool_button("cat-toggle-mail-drawer")
                                            .with_variant(
                                                if self.right_panel_open
                                                    && self.right_panel_mode
                                                        == CatalogRightPanel::Mail
                                                {
                                                    gpui_kit::component::button::ButtonVariant::Primary
                                                } else {
                                                    gpui_kit::component::button::ButtonVariant::Secondary
                                                },
                                            )
                                            .icon(LucideIcon::Mail)
                                            .label(if self.mail_attachments.is_empty() {
                                                "发邮件".to_string()
                                            } else {
                                                format!("邮件 ({}/5)", self.mail_attachments.len())
                                            })
                                            .on_click(cx.listener(|this, _, _, cx| {
                                                if this.right_panel_open
                                                    && this.right_panel_mode
                                                        == CatalogRightPanel::Mail
                                                {
                                                    this.right_panel_open = false;
                                                } else {
                                                    this.right_panel_open = true;
                                                    this.right_panel_mode = CatalogRightPanel::Mail;
                                                }
                                                cx.notify();
                                            })),
                                    ),
                            ),
                    )
                    // 2. Entity TabBar
                    .child(h_flex().w_full().child(entity_tabs))
                    // 3. Filter Panel Card (Plume card surface with structured TOM-style multi-facets)
                    .child(
                        theme::surface_card(pal, cx)
                            .p(px(12.))
                            .gap(px(9.))
                            // Filter Row 1: ID + Name/Desc + Level Range + Reset
                            .child(
                                h_flex()
                                    .w_full()
                                    .items_center()
                                    .gap(px(8.))
                                    .child(
                                        h_flex()
                                            .w(px(164.))
                                            .items_center()
                                            .gap(px(6.))
                                            .child(
                                                div()
                                                    .text_size(px(12.5))
                                                    .font_medium()
                                                    .text_color(pal.text_muted)
                                                    .child("ID"),
                                            )
                                            .child(
                                                div()
                                                    .flex_1()
                                                    .child(Input::new(&self.q_id_input).cleanable(true)),
                                            ),
                                    )
                                    .child(
                                        div().flex_1().min_w(px(180.)).child(
                                            Input::new(&self.q_name_input).cleanable(true).prefix(
                                                Icon::new(LucideIcon::Search)
                                                    .size(px(14.))
                                                    .text_color(pal.text_dimmed),
                                            ),
                                        ),
                                    )
                                    .when(has_level_filter, |d| {
                                        d.child(
                                            h_flex()
                                                .items_center()
                                                .gap(px(5.))
                                                .child(
                                                    div()
                                                        .text_size(px(12.5))
                                                        .text_color(pal.text_muted)
                                                        .child("Lv"),
                                                )
                                                .child(
                                                    div()
                                                        .w(px(66.))
                                                        .child(Input::new(&self.q_lv_min_input)),
                                                )
                                                .child(
                                                    div()
                                                        .text_size(px(12.))
                                                        .text_color(pal.text_dimmed)
                                                        .child("~"),
                                                )
                                                .child(
                                                    div()
                                                        .w(px(66.))
                                                        .child(Input::new(&self.q_lv_max_input)),
                                                ),
                                        )
                                    })
                                    .when(is_maps, |d| {
                                        d.child(
                                            div().w(px(164.)).child(
                                                Select::new(&self.q_map_type_select)
                                                    .menu_width(px(180.)),
                                            ),
                                        )
                                    })
                                    .child(
                                        theme::tool_button("cat-reset-filters")
                                            .outline()
                                            .icon(LucideIcon::RotateCcw)
                                            .label("重置")
                                            .on_click(cx.listener(|this, _, window, cx| {
                                                this.reset_catalog_filters(window, cx);
                                            })),
                                    ),
                            )
                            // Filter Row 2 (Items tab): two balanced 4-column filter rows (including release date & sort)
                            .when(is_items, |d| {
                                d.child(
                                    h_flex()
                                        .w_full()
                                        .items_center()
                                        .gap(px(8.))
                                        .child(
                                            div().flex_1().min_w(px(120.)).child(
                                                Select::new(&self.q_job_select)
                                                    .search_placeholder("搜职业...")
                                                    .menu_width(px(210.)),
                                            ),
                                        )
                                        .child(
                                            div().flex_1().min_w(px(138.)).child(
                                                Select::new(&self.q_cat_select)
                                                    .search_placeholder("搜分类 (翅膀/纹章/坐骑)...")
                                                    .menu_width(px(230.))
                                                    .menu_max_h(px(360.)),
                                            ),
                                        )
                                        .child(
                                            div().flex_1().min_w(px(130.)).child(
                                                Select::new(&self.q_slot_select)
                                                    .search_placeholder("搜部位或武器子类...")
                                                    .menu_width(px(210.))
                                                    .menu_max_h(px(340.)),
                                            ),
                                        )
                                        .child(
                                            div().w(px(132.)).child(
                                                Select::new(&self.q_rank_select)
                                                    .menu_width(px(150.)),
                                            ),
                                        ),
                                )
                                .child(
                                    h_flex()
                                        .w_full()
                                        .items_center()
                                        .gap(px(8.))
                                        .child(
                                            div().w(px(132.)).child(
                                                Select::new(&self.q_source_select)
                                                    .menu_width(px(150.)),
                                            ),
                                        )
                                        .child(
                                            div().flex_1().min_w(px(138.)).child(
                                                Select::new(&self.q_date_select)
                                                    .menu_width(px(180.)),
                                            ),
                                        )
                                        .child(
                                            div().flex_1().min_w(px(148.)).child(
                                                Select::new(&self.q_table_select)
                                                    .search_placeholder("搜 itemtable*.dnt...")
                                                    .menu_width(px(250.))
                                                    .menu_max_h(px(320.)),
                                            ),
                                        )
                                        .child(
                                            div().w(px(148.)).child(
                                                Select::new(&self.q_sort_select)
                                                    .menu_width(px(170.)),
                                            ),
                                        ),
                                )
                            })
                            // Row 3: Live Command Builder Bar
                            .child(
                                h_flex()
                                    .w_full()
                                    .px(px(10.))
                                    .py(px(6.))
                                    .rounded(px(8.))
                                    .bg(pal.code_bg)
                                    .border_1()
                                    .border_color(pal.code_border)
                                    .items_center()
                                    .justify_between()
                                    .gap(px(10.))
                                    .child(
                                        h_flex()
                                            .flex_1()
                                            .min_w_0()
                                            .items_center()
                                            .gap(px(8.))
                                            .child(
                                                Icon::new(LucideIcon::Terminal)
                                                    .size(px(14.))
                                                    .text_color(pal.accent),
                                            )
                                            .child(
                                                div()
                                                    .font(theme::mono_font())
                                                    .text_size(px(12.5))
                                                    .font_medium()
                                                    .text_color(pal.text)
                                                    .truncate()
                                                    .child(cmd_preview.clone()),
                                            ),
                                    )
                                    .when(is_items, |d| {
                                        d.child(
                                            h_flex()
                                                .flex_shrink_0()
                                                .items_center()
                                                .gap(px(5.))
                                                .child(
                                                    div()
                                                        .text_size(px(12.))
                                                        .text_color(pal.text_dimmed)
                                                        .child("数"),
                                                )
                                                .child(
                                                    div()
                                                        .w(px(52.))
                                                        .child(Input::new(&self.mk_count_input).h(px(28.))),
                                                )
                                                .child(
                                                    div()
                                                        .text_size(px(12.))
                                                        .text_color(pal.text_dimmed)
                                                        .child("强"),
                                                )
                                                .child(
                                                    div()
                                                        .w(px(48.))
                                                        .child(Input::new(&self.mk_enchant_input).h(px(28.))),
                                                )
                                                .child(
                                                    div()
                                                        .text_size(px(12.))
                                                        .text_color(pal.text_dimmed)
                                                        .child("潜"),
                                                )
                                                .child(
                                                    div()
                                                        .w(px(48.))
                                                        .child(Input::new(&self.mk_pot_input).h(px(28.))),
                                                )
                                                .child(
                                                    div()
                                                        .text_size(px(12.))
                                                        .text_color(pal.text_dimmed)
                                                        .child("天"),
                                                )
                                                .child(
                                                    div()
                                                        .w(px(48.))
                                                        .child(Input::new(&self.mk_days_input).h(px(28.))),
                                                ),
                                        )
                                    })
                                    .child(
                                        h_flex()
                                            .flex_shrink_0()
                                            .gap(px(6.))
                                            .child({
                                                let to_copy = cmd_preview.clone();
                                                theme::row_button("btn-copy-preview-cmd")
                                                    .outline()
                                                    .icon(LucideIcon::Copy)
                                                    .label("复制")
                                                    .disabled(selected_id.is_none())
                                                    .on_click(cx.listener(move |this, _, window, cx| {
                                                        this.copy_text(to_copy.clone(), "指令", window, cx);
                                                    }))
                                            })
                                            .when_some(selected_item_for_bar, |d, item| {
                                                d.child(
                                                    theme::row_button("btn-add-selected-mail")
                                                        .primary()
                                                        .icon(LucideIcon::Plus)
                                                        .label("邮件")
                                                        .on_click(cx.listener(move |this, _, window, cx| {
                                                            let cnt = this
                                                                .mk_count_input
                                                                .read(cx)
                                                                .value()
                                                                .trim()
                                                                .parse::<i16>()
                                                                .unwrap_or(1);
                                                            let enh = this
                                                                .mk_enchant_input
                                                                .read(cx)
                                                                .value()
                                                                .trim()
                                                                .parse::<u8>()
                                                                .unwrap_or(0);
                                                            this.add_item_to_mail(&item, cnt, enh, window, cx);
                                                        })),
                                                )
                                            }),
                                    ),
                            ),
                    )
                    // 4. Virtualized Data Table Card
                    .child(
                        theme::surface_card(pal, cx)
                            .flex_1()
                            .min_h_0()
                            .overflow_hidden()
                            .child(self.render_table_header(pal))
                            .child(
                                div()
                                    .relative()
                                    .flex_1()
                                    .min_h_0()
                                    .w_full()
                                    .child(if self.filtered_indices.is_empty() {
                                        v_flex()
                                            .size_full()
                                            .items_center()
                                            .justify_center()
                                            .gap(px(8.))
                                            .child(
                                                Icon::new(LucideIcon::PackageSearch)
                                                    .size(px(28.))
                                                    .text_color(pal.text_dimmed),
                                            )
                                            .child(
                                                div()
                                                    .text_size(px(13.))
                                                    .text_color(pal.text_muted)
                                                    .child(if self.catalog_loading {
                                                        "正在解析 GameRes 全量 .dnt 数据表..."
                                                    } else if total == 0 {
                                                        "未加载到 GameRes，请到“服务端连接与端口 -> GameRes 与外观”检查路径"
                                                    } else {
                                                        "没有匹配的记录，请调整筛选条件或点击“重置”"
                                                    }),
                                            )
                                            .into_any_element()
                                    } else {
                                        v_flex()
                                            .id("catalog-vlist-wrap")
                                            .relative()
                                            .size_full()
                                            .child(
                                                v_virtual_list(
                                                    cx.entity(),
                                                    "catalog-virtual-list",
                                                    self.catalog_row_sizes.clone(),
                                                    move |this, visible_range, _, cx| {
                                                        let pal = theme::palette(cx);
                                                        visible_range
                                                            .filter_map(|row_ix| {
                                                                let entity_ix = *this.filtered_indices.get(row_ix)?;
                                                                this.render_catalog_row(entity_ix, pal, cx)
                                                            })
                                                            .collect()
                                                    },
                                                )
                                                .track_scroll(&self.catalog_scroll_handle),
                                            )
                                            .scrollbar(&self.catalog_scroll_handle, ScrollbarAxis::Vertical)
                                            .into_any_element()
                                    }),
                            ),
                    ),
            )
            // Dedicated Right-Side Detail Inspector / Mail Composer Panel
            .when(self.right_panel_open, |d| {
                d.child(Separator::vertical())
                    .child(self.render_right_panel(pal, cx))
            })
    }

    fn render_table_header(&self, pal: Palette) -> impl IntoElement {
        let base = h_flex()
            .w_full()
            .h(px(32.))
            .px(px(14.))
            .items_center()
            .gap(px(10.))
            .border_b_1()
            .border_color(pal.border)
            .bg(pal.muted_surface)
            .text_size(px(11.5))
            .font_semibold()
            .text_color(pal.text_muted);

        match self.catalog_tab {
            CatalogTab::Items => base
                .child(div().w(px(90.)).child("ID"))
                .child(div().w(px(36.)).child("图标"))
                .child(div().flex_1().min_w_0().child("道具名称"))
                .child(div().w(px(128.)).child("分类 / 部位"))
                .child(div().w(px(88.)).child("等级 / 职业"))
                .child(div().w(px(98.)).child("上架时间"))
                .child(div().w(px(116.)).text_right().child("操作")),
            CatalogTab::Monsters => base
                .child(div().w(px(86.)).child("ID"))
                .child(div().w(px(220.)).child("怪物名称"))
                .child(div().w(px(64.)).child("等级"))
                .child(div().w(px(110.)).child("HP"))
                .child(div().w(px(130.)).child("物攻 / 魔攻"))
                .child(div().flex_1().min_w_0().child("AI 脚本 / 所在表"))
                .child(div().w(px(96.)).text_right().child("操作")),
            CatalogTab::Maps => base
                .child(div().w(px(80.)).child("MapID"))
                .child(div().w(px(230.)).child("地图名称"))
                .child(div().w(px(110.)).child("地图类型"))
                .child(div().flex_1().min_w_0().child("场景标识 (ToolName)"))
                .child(div().w(px(96.)).text_right().child("操作")),
            CatalogTab::Skills => base
                .child(div().w(px(82.)).child("SkillID"))
                .child(div().w(px(220.)).child("技能名称"))
                .child(div().w(px(110.)).child("所属职业"))
                .child(div().w(px(84.)).child("上限 / 属性"))
                .child(div().flex_1().min_w_0().child("静态标识 / 所在表"))
                .child(div().w(px(86.)).text_right().child("操作")),
            CatalogTab::Npcs => base
                .child(div().w(px(82.)).child("NpcID"))
                .child(div().w(px(200.)).child("NPC 名称"))
                .child(div().w(px(160.)).child("职能说明"))
                .child(div().flex_1().min_w_0().child("对话 / 脚本文件"))
                .child(div().w(px(86.)).text_right().child("操作")),
            CatalogTab::Jobs => base
                .child(div().w(px(74.)).child("JobID"))
                .child(div().w(px(160.)).child("职业名称"))
                .child(div().w(px(160.)).child("英文标识"))
                .child(div().w(px(90.)).child("基础系"))
                .child(div().flex_1().min_w_0().child("转职阶段"))
                .child(div().w(px(108.)).text_right().child("操作")),
            CatalogTab::Titles => base
                .child(div().w(px(82.)).child("TitleID"))
                .child(div().w(px(210.)).child("称号名称"))
                .child(div().w(px(62.)).child("等级"))
                .child(div().flex_1().min_w_0().child("称号属性 / 获取说明"))
                .child(div().w(px(86.)).text_right().child("操作")),
            CatalogTab::Quests => base
                .child(div().w(px(82.)).child("QuestID"))
                .child(div().w(px(240.)).child("任务名称"))
                .child(div().w(px(64.)).child("等级"))
                .child(div().w(px(100.)).child("类型"))
                .child(div().flex_1().min_w_0().child("脚本文件"))
                .child(div().w(px(108.)).text_right().child("操作")),
        }
    }

    /// Client icon in a fixed box; a neutral glyph stands in while loading or when there is none.
    fn render_item_icon(
        &self,
        icon_index: i32,
        side: f32,
        pal: Palette,
        cx: &mut Context<Self>,
    ) -> AnyElement {
        let cell = h_flex()
            .size(px(side))
            .flex_shrink_0()
            .items_center()
            .justify_center()
            .overflow_hidden()
            .rounded(px(6.))
            .bg(pal.muted_surface)
            .border_1()
            .border_color(pal.subtle_border);
        match self.item_icon(icon_index, cx) {
            Some(image) => cell.child(img(image).size_full()),
            None => cell.child(
                Icon::new(LucideIcon::Package)
                    .size(px(side * 0.45))
                    .text_color(pal.text_dimmed),
            ),
        }
        .into_any_element()
    }

    /// Shows one item icon as large as the window allows.
    fn open_icon_viewer(
        &mut self,
        icon_index: i32,
        title: String,
        window: &mut Window,
        cx: &mut Context<Self>,
    ) {
        /// Enough pixels for the largest view on a high-DPI screen.
        const FACTOR: u32 = 16;
        let Some(icon) = self.item_icon(icon_index, cx) else {
            return;
        };
        let (Some(smooth), Some(sharp)) = (
            icons::enlarge(&icon, FACTOR, false),
            icons::enlarge(&icon, FACTOR, true),
        ) else {
            return;
        };
        for old in std::mem::replace(&mut self.zoomed_icon, vec![smooth.clone(), sharp.clone()]) {
            cx.drop_image(old, None);
        }

        let app = cx.entity();
        window.open_dialog(cx, move |dialog, window, cx| {
            let pal = theme::palette(cx);
            let is_sharp = app.read(cx).zoom_sharp;
            let view = window.viewport_size();
            let room = (view.height - px(220.)).min(view.width - px(120.));
            let native = icons::ICON_PX as f32;
            let times = (f32::from(room) / native).floor().clamp(4., FACTOR as f32);
            let side = px(native * times);
            let app = app.clone();
            dialog
                .title(title.clone())
                .centered()
                .w(side + px(34.))
                .child(
                    v_flex()
                        .gap(px(10.))
                        .items_center()
                        .child(
                            div()
                                .size(side)
                                .flex_shrink_0()
                                .rounded(px(8.))
                                .overflow_hidden()
                                .bg(pal.muted_surface)
                                .child(
                                    img(if is_sharp { sharp.clone() } else { smooth.clone() })
                                        .size_full(),
                                ),
                        )
                        .child(
                            h_flex()
                                .w_full()
                                .justify_between()
                                .text_size(px(12.))
                                .text_color(pal.text_muted)
                                .child(format!("游戏原图 50×50，已放大 {times:.0} 倍"))
                                .child(
                                    Switch::new("icon-zoom-sharp")
                                        .small()
                                        .label("显示原始像素")
                                        .checked(is_sharp)
                                        .on_click(move |on, window, cx| {
                                            app.update(cx, |this, _| this.zoom_sharp = *on);
                                            window.refresh();
                                        }),
                                ),
                        ),
                )
        });
    }

    fn render_catalog_row(
        &self,
        entity_ix: usize,
        pal: Palette,
        cx: &mut Context<Self>,
    ) -> Option<AnyElement> {
        let is_sel = self.selected_entity_idx == Some(entity_ix);
        let dark = self.dark_mode;

        let item_icon = match self.catalog_tab {
            CatalogTab::Items => {
                let icon_index = self.catalog.items.get(entity_ix)?.icon_index;
                Some(self.render_item_icon(icon_index, 36., pal, cx))
            }
            _ => None,
        };

        let row_shell = |id_tag: (&'static str, usize), h: Pixels| {
            h_flex()
                .id(id_tag)
                .h(h)
                .w_full()
                .px(px(14.))
                .items_center()
                .gap(px(10.))
                .cursor_pointer()
                .border_b_1()
                .border_color(pal.subtle_border)
                .bg(if is_sel {
                    pal.accent_soft
                } else {
                    transparent_black()
                })
                .hover(move |s| {
                    if is_sel {
                        s
                    } else {
                        s.bg(pal.hover_bg)
                    }
                })
                .on_click(cx.listener(move |this, _, _, cx| {
                    this.selected_entity_idx = Some(entity_ix);
                    cx.notify();
                }))
        };

        match self.catalog_tab {
            CatalogTab::Items => {
                let it = self.catalog.items.get(entity_ix)?.clone();
                let id = it.id;
                let name_color = theme::rank_color(it.rank, dark);
                let cat_lbl = it.fine_category.label();
                let slot_lbl = it.sub_slot.map(|s| s.label()).unwrap_or("");
                let cat_text = if slot_lbl.is_empty() || slot_lbl == cat_lbl {
                    cat_lbl.to_string()
                } else {
                    format!("{} · {}", cat_lbl, slot_lbl)
                };
                let has_limit = !it.limit_sale_window.is_empty();
                let it_for_mail = it.clone();

                Some(
                    row_shell(("cat-it", entity_ix), px(46.))
                        .child(
                            div()
                                .w(px(90.))
                                .font(theme::mono_font())
                                .text_size(px(12.))
                                .text_color(pal.text_muted)
                                .child(format!("{}", id)),
                        )
                        .children(item_icon)
                        .child(
                            v_flex()
                                .flex_1()
                                .min_w_0()
                                .gap(px(2.))
                                .child(
                                    div()
                                        .w_full()
                                        .truncate()
                                        .text_size(px(13.))
                                        .font_medium()
                                        .text_color(name_color)
                                        .child(it.name.clone()),
                                )
                                .child(
                                    h_flex()
                                        .items_center()
                                        .gap(px(5.))
                                        .text_size(px(11.))
                                        .text_color(pal.text_dimmed)
                                        .child(rank_short(it.rank))
                                        .when(it.is_cash, |d| {
                                            d.child("·").child(
                                                div()
                                                    .text_color(pal.accent)
                                                    .child(if it.cash_on_sale {
                                                        "在售"
                                                    } else {
                                                        "商城"
                                                    }),
                                            )
                                        })
                                        .when(it.cash_price > 0, |d| {
                                            d.child(format!("· {}点", it.cash_price))
                                        })
                                        .when(it.overlap_count > 1, |d| {
                                            d.child(format!("· 堆叠{}", it.overlap_count))
                                        })
                                        .when(!it.stats.is_empty(), |d| {
                                            d.child(format!("· {}条属性", it.stats.len()))
                                        }),
                                ),
                        )
                        .child(
                            div()
                                .w(px(128.))
                                .truncate()
                                .text_size(px(12.))
                                .text_color(pal.text)
                                .child(cat_text),
                        )
                        .child(
                            v_flex()
                                .w(px(88.))
                                .min_w_0()
                                .child(
                                    div()
                                        .text_size(px(12.))
                                        .text_color(pal.text)
                                        .child(format!("Lv.{}", it.level_limit)),
                                )
                                .child(
                                    div()
                                        .text_size(px(11.))
                                        .text_color(pal.text_dimmed)
                                        .truncate()
                                        .child(it.job_display.clone()),
                                ),
                        )
                        .child(
                            v_flex()
                                .w(px(98.))
                                .min_w_0()
                                .gap(px(1.))
                                .child(if !it.release_date.is_empty() {
                                    div()
                                        .font(theme::mono_font())
                                        .text_size(px(11.5))
                                        .font_medium()
                                        .text_color(pal.text)
                                        .child(it.release_date.clone())
                                } else {
                                    div()
                                        .text_size(px(11.5))
                                        .text_color(pal.text_dimmed)
                                        .child("—")
                                })
                                .when(has_limit, |d| {
                                    d.child(
                                        div()
                                            .text_size(px(10.5))
                                            .text_color(pal.status_warn)
                                            .child("限时上架"),
                                    )
                                }),
                        )
                        .child(
                            h_flex()
                                .w(px(116.))
                                .justify_end()
                                .gap(px(5.))
                                .flex_shrink_0()
                                .child(
                                    theme::row_button(("row-cp", entity_ix))
                                        .ghost()
                                        .px(px(6.))
                                        .icon(LucideIcon::Copy)
                                        .tooltip("复制 /makeitem")
                                        .on_click(cx.listener(move |this, _, window, cx| {
                                            let cmd = this.build_makeitem_cmd(id, cx);
                                            this.copy_text(cmd, "刷物指令", window, cx);
                                        })),
                                )
                                .child(
                                    theme::row_button(("row-mail", entity_ix))
                                        .outline()
                                        .icon(LucideIcon::Plus)
                                        .label("邮件")
                                        .on_click(cx.listener(move |this, _, window, cx| {
                                            let cnt = this
                                                .mk_count_input
                                                .read(cx)
                                                .value()
                                                .trim()
                                                .parse::<i16>()
                                                .unwrap_or(1);
                                            let enh = this
                                                .mk_enchant_input
                                                .read(cx)
                                                .value()
                                                .trim()
                                                .parse::<u8>()
                                                .unwrap_or(0);
                                            this.add_item_to_mail(&it_for_mail, cnt, enh, window, cx);
                                        })),
                                ),
                        )
                        .into_any_element(),
                )
            }
            CatalogTab::Monsters => {
                let m = self.catalog.monsters.get(entity_ix)?.clone();
                let id = m.id;
                Some(
                    row_shell(("cat-mob", entity_ix), px(40.))
                        .child(
                            div()
                                .w(px(86.))
                                .font(theme::mono_font())
                                .text_size(px(12.))
                                .text_color(pal.text_muted)
                                .child(format!("{}", id)),
                        )
                        .child(
                            div()
                                .w(px(220.))
                                .truncate()
                                .text_size(px(13.))
                                .font_medium()
                                .text_color(pal.text)
                                .child(m.name),
                        )
                        .child(
                            div()
                                .w(px(64.))
                                .text_size(px(12.))
                                .child(format!("Lv.{}", m.level)),
                        )
                        .child(
                            div()
                                .w(px(110.))
                                .font(theme::mono_font())
                                .text_size(px(12.))
                                .text_color(pal.text_muted)
                                .child(format!("{}", m.hp)),
                        )
                        .child(
                            div()
                                .w(px(130.))
                                .font(theme::mono_font())
                                .text_size(px(11.5))
                                .text_color(pal.text_muted)
                                .child(format!("{} / {}", m.atk_phys, m.atk_magic)),
                        )
                        .child(
                            div()
                                .flex_1()
                                .min_w_0()
                                .truncate()
                                .font(theme::mono_font())
                                .text_size(px(11.5))
                                .text_color(pal.text_dimmed)
                                .child(if m.custom_ai.is_empty() {
                                    m.source_table
                                } else {
                                    format!("{} · {}", m.custom_ai, m.source_table)
                                }),
                        )
                        .child(
                            h_flex().w(px(96.)).justify_end().child(
                                theme::row_button(("mob-cp", entity_ix))
                                    .outline()
                                    .icon(LucideIcon::Copy)
                                    .label("召唤")
                                    .on_click(cx.listener(move |this, _, window, cx| {
                                        this.copy_text(
                                            format!("/summonmob {} 1", id),
                                            "召唤怪物",
                                            window,
                                            cx,
                                        );
                                    })),
                            ),
                        )
                        .into_any_element(),
                )
            }
            CatalogTab::Maps => {
                let m = self.catalog.maps.get(entity_ix)?.clone();
                let id = m.id;
                Some(
                    row_shell(("cat-map", entity_ix), px(40.))
                        .child(
                            div()
                                .w(px(80.))
                                .font(theme::mono_font())
                                .text_size(px(12.))
                                .text_color(pal.text_muted)
                                .child(format!("{}", id)),
                        )
                        .child(
                            div()
                                .w(px(230.))
                                .truncate()
                                .text_size(px(13.))
                                .font_medium()
                                .text_color(pal.text)
                                .child(m.name),
                        )
                        .child(
                            div().w(px(110.)).child(
                                Tag::custom(pal.muted_surface, pal.text_muted, transparent_black())
                                    .xsmall()
                                    .child(map_type_name(m.map_type)),
                            ),
                        )
                        .child(
                            div()
                                .flex_1()
                                .min_w_0()
                                .truncate()
                                .font(theme::mono_font())
                                .text_size(px(12.))
                                .text_color(pal.text_dimmed)
                                .child(m.tool_name),
                        )
                        .child(
                            h_flex().w(px(96.)).justify_end().child(
                                theme::row_button(("map-cp", entity_ix))
                                    .outline()
                                    .icon(LucideIcon::Copy)
                                    .label("传送")
                                    .on_click(cx.listener(move |this, _, window, cx| {
                                        this.copy_text(format!("/go {}", id), "传送指令", window, cx);
                                    })),
                            ),
                        )
                        .into_any_element(),
                )
            }
            CatalogTab::Skills => {
                let s = self.catalog.skills.get(entity_ix)?.clone();
                let id = s.id;
                Some(
                    row_shell(("cat-sk", entity_ix), px(40.))
                        .child(
                            div()
                                .w(px(82.))
                                .font(theme::mono_font())
                                .text_size(px(12.))
                                .text_color(pal.text_muted)
                                .child(format!("{}", id)),
                        )
                        .child(
                            div()
                                .w(px(220.))
                                .truncate()
                                .text_size(px(13.))
                                .font_medium()
                                .text_color(pal.text)
                                .child(s.name),
                        )
                        .child(
                            div()
                                .w(px(110.))
                                .truncate()
                                .text_size(px(12.))
                                .text_color(pal.text_muted)
                                .child(s.job_display),
                        )
                        .child(
                            div()
                                .w(px(84.))
                                .text_size(px(12.))
                                .text_color(pal.text_muted)
                                .child(format!("Lv.{} · {}", s.max_level, element_name(s.element))),
                        )
                        .child(
                            div()
                                .flex_1()
                                .min_w_0()
                                .truncate()
                                .font(theme::mono_font())
                                .text_size(px(11.5))
                                .text_color(pal.text_dimmed)
                                .child(format!("{} · {}", s.static_name, s.source_table)),
                        )
                        .child(
                            h_flex().w(px(86.)).justify_end().child(
                                theme::row_button(("sk-cp", entity_ix))
                                    .outline()
                                    .icon(LucideIcon::Copy)
                                    .label("ID")
                                    .on_click(cx.listener(move |this, _, window, cx| {
                                        this.copy_text(id.to_string(), "SkillID", window, cx);
                                    })),
                            ),
                        )
                        .into_any_element(),
                )
            }
            CatalogTab::Npcs => {
                let n = self.catalog.npcs.get(entity_ix)?.clone();
                let id = n.id;
                Some(
                    row_shell(("cat-npc", entity_ix), px(40.))
                        .child(
                            div()
                                .w(px(82.))
                                .font(theme::mono_font())
                                .text_size(px(12.))
                                .text_color(pal.text_muted)
                                .child(format!("{}", id)),
                        )
                        .child(
                            div()
                                .w(px(200.))
                                .truncate()
                                .text_size(px(13.))
                                .font_medium()
                                .text_color(pal.text)
                                .child(n.name),
                        )
                        .child(
                            div()
                                .w(px(160.))
                                .truncate()
                                .text_size(px(12.))
                                .text_color(pal.text_muted)
                                .child(if n.function_desc.is_empty() {
                                    "—".to_string()
                                } else {
                                    n.function_desc
                                }),
                        )
                        .child(
                            div()
                                .flex_1()
                                .min_w_0()
                                .truncate()
                                .font(theme::mono_font())
                                .text_size(px(11.5))
                                .text_color(pal.text_dimmed)
                                .child(format!("{} {}", n.talk_file, n.script_file)),
                        )
                        .child(
                            h_flex().w(px(86.)).justify_end().child(
                                theme::row_button(("npc-cp", entity_ix))
                                    .outline()
                                    .icon(LucideIcon::Copy)
                                    .label("ID")
                                    .on_click(cx.listener(move |this, _, window, cx| {
                                        this.copy_text(id.to_string(), "NpcID", window, cx);
                                    })),
                            ),
                        )
                        .into_any_element(),
                )
            }
            CatalogTab::Jobs => {
                let j = self.catalog.jobs.get(entity_ix)?.clone();
                let id = j.id;
                Some(
                    row_shell(("cat-job", entity_ix), px(40.))
                        .child(
                            div()
                                .w(px(74.))
                                .font(theme::mono_font())
                                .text_size(px(12.))
                                .text_color(pal.text_muted)
                                .child(format!("{}", id)),
                        )
                        .child(
                            div()
                                .w(px(160.))
                                .truncate()
                                .text_size(px(13.))
                                .font_medium()
                                .text_color(pal.text)
                                .child(j.name),
                        )
                        .child(
                            div()
                                .w(px(160.))
                                .truncate()
                                .font(theme::mono_font())
                                .text_size(px(12.))
                                .text_color(pal.text_dimmed)
                                .child(j.english_name),
                        )
                        .child(
                            div()
                                .w(px(90.))
                                .text_size(px(12.))
                                .text_color(pal.text_muted)
                                .child(class_name(j.base_class)),
                        )
                        .child(
                            div()
                                .flex_1()
                                .min_w_0()
                                .text_size(px(12.))
                                .text_color(pal.text_muted)
                                .child(if j.service {
                                    job_tier_name(j.job_tier).to_string()
                                } else {
                                    format!("{} (未开放)", job_tier_name(j.job_tier))
                                }),
                        )
                        .child(
                            h_flex().w(px(108.)).justify_end().child(
                                theme::row_button(("job-cp", entity_ix))
                                    .outline()
                                    .icon(LucideIcon::Copy)
                                    .label("转职")
                                    .on_click(cx.listener(move |this, _, window, cx| {
                                        this.copy_text(
                                            format!("/changejob {}", id),
                                            "转职指令",
                                            window,
                                            cx,
                                        );
                                    })),
                            ),
                        )
                        .into_any_element(),
                )
            }
            CatalogTab::Titles => {
                let t = self.catalog.titles.get(entity_ix)?.clone();
                let id = t.id;
                let flat_desc = t.description.replace('\n', " ");
                let detail = if !t.stats_summary.is_empty() {
                    format!("{}  ·  {}", t.stats_summary, flat_desc)
                } else {
                    flat_desc
                };
                Some(
                    row_shell(("cat-title", entity_ix), px(40.))
                        .child(
                            div()
                                .w(px(82.))
                                .font(theme::mono_font())
                                .text_size(px(12.))
                                .text_color(pal.text_muted)
                                .child(format!("{}", id)),
                        )
                        .child(
                            div()
                                .w(px(210.))
                                .truncate()
                                .text_size(px(13.))
                                .font_medium()
                                .text_color(pal.text)
                                .child(t.name),
                        )
                        .child(
                            div()
                                .w(px(62.))
                                .text_size(px(12.))
                                .text_color(pal.text_muted)
                                .child(format!("Lv.{}", t.level_limit)),
                        )
                        .child(
                            div()
                                .flex_1()
                                .min_w_0()
                                .truncate()
                                .text_size(px(12.))
                                .text_color(pal.text_muted)
                                .child(detail),
                        )
                        .child(
                            h_flex().w(px(86.)).justify_end().child(
                                theme::row_button(("title-cp", entity_ix))
                                    .outline()
                                    .icon(LucideIcon::Copy)
                                    .label("ID")
                                    .on_click(cx.listener(move |this, _, window, cx| {
                                        this.copy_text(id.to_string(), "TitleID", window, cx);
                                    })),
                            ),
                        )
                        .into_any_element(),
                )
            }
            CatalogTab::Quests => {
                let q = self.catalog.quests.get(entity_ix)?.clone();
                let id = q.id;
                Some(
                    row_shell(("cat-q", entity_ix), px(40.))
                        .child(
                            div()
                                .w(px(82.))
                                .font(theme::mono_font())
                                .text_size(px(12.))
                                .text_color(pal.text_muted)
                                .child(format!("{}", id)),
                        )
                        .child(
                            div()
                                .w(px(240.))
                                .truncate()
                                .text_size(px(13.))
                                .font_medium()
                                .text_color(pal.text)
                                .child(q.name),
                        )
                        .child(
                            div()
                                .w(px(64.))
                                .text_size(px(12.))
                                .text_color(pal.text_muted)
                                .child(format!("Lv.{}", q.level)),
                        )
                        .child(
                            div()
                                .w(px(100.))
                                .text_size(px(12.))
                                .text_color(pal.text_muted)
                                .child(if q.repeatable {
                                    format!("{} · 可重复", quest_type_name(q.quest_type))
                                } else {
                                    quest_type_name(q.quest_type).to_string()
                                }),
                        )
                        .child(
                            div()
                                .flex_1()
                                .min_w_0()
                                .truncate()
                                .font(theme::mono_font())
                                .text_size(px(11.5))
                                .text_color(pal.text_dimmed)
                                .child(q.talk_file),
                        )
                        .child(
                            h_flex().w(px(108.)).justify_end().child(
                                theme::row_button(("q-cp", entity_ix))
                                    .outline()
                                    .icon(LucideIcon::Copy)
                                    .label("完成")
                                    .on_click(cx.listener(move |this, _, window, cx| {
                                        this.copy_text(
                                            format!("/setquest {} 1", id),
                                            "完成任务指令",
                                            window,
                                            cx,
                                        );
                                    })),
                            ),
                        )
                        .into_any_element(),
                )
            }
        }
    }

    fn render_right_panel(&self, pal: Palette, cx: &mut Context<Self>) -> impl IntoElement {
        let mail_tab_label = if self.mail_attachments.is_empty() {
            "系统邮件".to_string()
        } else {
            format!("系统邮件 ({}/5)", self.mail_attachments.len())
        };

        let mode_tabs = TabBar::new("catalog-right-panel-tabs")
            .segmented()
            .selected_index(match self.right_panel_mode {
                CatalogRightPanel::Detail => 0,
                CatalogRightPanel::Mail => 1,
            })
            .on_click(cx.listener(|this, ix: &usize, _, cx| {
                this.right_panel_mode = if *ix == 0 {
                    CatalogRightPanel::Detail
                } else {
                    CatalogRightPanel::Mail
                };
                cx.notify();
            }))
            .child(Tab::new().label("属性详情"))
            .child(Tab::new().label(mail_tab_label));

        v_flex()
            .w(px(376.))
            .flex_none()
            .h_full()
            .bg(pal.card_surface)
            .child(
                h_flex()
                    .w_full()
                    .px(px(14.))
                    .py(px(12.))
                    .items_center()
                    .justify_between()
                    .gap(px(8.))
                    .border_b_1()
                    .border_color(pal.border)
                    .child(div().flex_1().min_w_0().child(mode_tabs))
                    .child(
                        theme::row_button("btn-close-right-panel")
                            .ghost()
                            .px(px(6.))
                            .icon(LucideIcon::X)
                            .tooltip("收起右侧面板")
                            .on_click(cx.listener(|this, _, _, cx| {
                                this.right_panel_open = false;
                                cx.notify();
                            })),
                    ),
            )
            .child(match self.right_panel_mode {
                CatalogRightPanel::Detail => {
                    self.render_detail_inspector(pal, cx).into_any_element()
                }
                CatalogRightPanel::Mail => {
                    self.render_mail_composer_body(pal, cx).into_any_element()
                }
            })
    }

    fn render_kv_row(label: &'static str, value: String, mono: bool, pal: Palette) -> AnyElement {
        h_flex()
            .w_full()
            .items_start()
            .justify_between()
            .gap(px(10.))
            .child(
                div()
                    .flex_shrink_0()
                    .text_size(px(12.))
                    .text_color(pal.text_dimmed)
                    .child(label),
            )
            .child(
                div()
                    .flex_1()
                    .min_w_0()
                    .text_right()
                    .when(mono, |d| d.font(theme::mono_font()))
                    .text_size(px(12.))
                    .font_medium()
                    .text_color(pal.text)
                    .child(value),
            )
            .into_any_element()
    }

    fn render_paragraph_box(
        title: &'static str,
        copy_id: &'static str,
        text: &str,
        pal: Palette,
        cx: &mut Context<Self>,
    ) -> AnyElement {
        let copy_payload = text.to_string();
        let paragraphs: Vec<String> = text.split('\n').map(|s| s.to_string()).collect();

        v_flex()
            .w_full()
            .p(px(12.))
            .gap(px(8.))
            .rounded(px(10.))
            .bg(pal.code_bg)
            .border_1()
            .border_color(pal.border)
            .child(
                h_flex()
                    .items_center()
                    .justify_between()
                    .child(
                        div()
                            .text_size(px(12.))
                            .font_semibold()
                            .text_color(pal.text_muted)
                            .child(title),
                    )
                    .child(
                        theme::row_button(copy_id)
                            .ghost()
                            .px(px(6.))
                            .icon(LucideIcon::Copy)
                            .label("复制")
                            .on_click(cx.listener(move |this, _, window, cx| {
                                this.copy_text(copy_payload.clone(), title, window, cx);
                            })),
                    ),
            )
            .child(
                v_flex()
                    .w_full()
                    .gap(px(5.))
                    .children(paragraphs.into_iter().map(|line| {
                        if line.is_empty() {
                            div().h(px(4.)).into_any_element()
                        } else {
                            div()
                                .w_full()
                                .text_size(px(12.5))
                                .line_height(px(19.5))
                                .text_color(pal.text)
                                .child(line)
                                .into_any_element()
                        }
                    })),
            )
            .into_any_element()
    }

    fn render_detail_inspector(&self, pal: Palette, cx: &mut Context<Self>) -> impl IntoElement {
        let Some(idx) = self.selected_entity_idx else {
            return v_flex()
                .flex_1()
                .size_full()
                .items_center()
                .justify_center()
                .p(px(24.))
                .gap(px(8.))
                .child(
                    Icon::new(LucideIcon::FileText)
                        .size(px(28.))
                        .text_color(pal.text_dimmed),
                )
                .child(
                    div()
                        .text_size(px(13.))
                        .text_color(pal.text_muted)
                        .child("点击左侧列表任意条目查看属性详情"),
                )
                .into_any_element();
        };

        let dark = self.dark_mode;
        let body = v_flex()
            .id("detail-inspector-scroll")
            .flex_1()
            .min_h_0()
            .w_full()
            .overflow_y_scroll()
            .p(px(16.))
            .gap(px(12.));

        match self.catalog_tab {
            CatalogTab::Items => {
                let Some(it) = self.catalog.items.get(idx).cloned() else {
                    return body.into_any_element();
                };
                let name_color = theme::rank_color(it.rank, dark);
                let id = it.id;
                let slot_lbl = it.sub_slot.map(|s| s.label()).unwrap_or("");
                let has_cash_record =
                    it.cash_sn > 0 || !it.release_date.is_empty() || !it.limit_sale_window.is_empty();
                let period_text = match it.cash_period {
                    p if p > 0 => format!("{} 天", p),
                    p if p < 0 => "永久".to_string(),
                    _ => {
                        if has_cash_record {
                            "永久".to_string()
                        } else {
                            "—".to_string()
                        }
                    }
                };
                let release_text = if !it.release_date.is_empty() {
                    it.release_date.clone()
                } else if it.is_cash {
                    "未记录上架日期".to_string()
                } else {
                    "常规游戏道具".to_string()
                };
                let it_for_mail = it.clone();
                let icon_index = it.icon_index;
                let icon_title = it.name.clone();
                let can_zoom = self.item_icon(icon_index, cx).is_some();
                let detail_icon = div()
                    .id("detail-item-icon")
                    .relative()
                    .flex_shrink_0()
                    .child(self.render_item_icon(icon_index, 58., pal, cx))
                    .when(can_zoom, |d| {
                        d.cursor_pointer()
                            .tooltip(|window, cx| Tooltip::new("点击放大").build(window, cx))
                            .on_click(cx.listener(move |this, _, window, cx| {
                                this.open_icon_viewer(icon_index, icon_title.clone(), window, cx);
                            }))
                            .child(
                                h_flex()
                                    .absolute()
                                    .right(px(-4.))
                                    .bottom(px(-4.))
                                    .size(px(18.))
                                    .items_center()
                                    .justify_center()
                                    .rounded_full()
                                    .bg(pal.card_surface)
                                    .border_1()
                                    .border_color(pal.border)
                                    .child(
                                        Icon::new(LucideIcon::ZoomIn)
                                            .size(px(11.))
                                            .text_color(pal.text_muted),
                                    ),
                            )
                    });

                body
                    // 1. Identity Card
                    .child(
                        h_flex()
                            .w_full()
                            .p(px(13.))
                            .gap(px(12.))
                            .items_start()
                            .rounded(px(10.))
                            .bg(pal.muted_surface)
                            .border_1()
                            .border_color(pal.border)
                            .child(detail_icon)
                            .child(
                                v_flex()
                                    .flex_1()
                                    .min_w_0()
                                    .gap(px(8.))
                                    .child(
                                        div()
                                            .w_full()
                                            .text_size(px(15.5))
                                            .line_height(px(22.))
                                            .font_semibold()
                                            .text_color(name_color)
                                            .child(it.name.clone()),
                                    )
                                    .child(
                                        h_flex()
                                            .w_full()
                                            .flex_wrap()
                                            .items_center()
                                            .gap(px(5.))
                                            .child(
                                                Tag::custom(pal.card_surface, pal.text, pal.border)
                                                    .small()
                                                    .child(format!("ID {}", id)),
                                            )
                                            .child(
                                                Tag::custom(
                                                    name_color.opacity(0.14),
                                                    name_color,
                                                    transparent_black(),
                                                )
                                                .small()
                                                .child(rank_short(it.rank)),
                                            )
                                            .child(
                                                Tag::custom(pal.accent_soft, pal.accent, transparent_black())
                                                    .small()
                                                    .child(it.fine_category.label()),
                                            )
                                            .when(
                                                !slot_lbl.is_empty()
                                                    && slot_lbl != it.fine_category.label(),
                                                |d| {
                                                    d.child(
                                                        Tag::custom(
                                                            pal.card_surface,
                                                            pal.text_muted,
                                                            pal.border,
                                                        )
                                                        .small()
                                                        .child(slot_lbl),
                                                    )
                                                },
                                            )
                                            .when(it.is_cash, |d| {
                                                d.child(
                                                    Tag::custom(
                                                        if it.cash_on_sale {
                                                            pal.status_ok.opacity(0.14)
                                                        } else {
                                                            pal.accent_soft
                                                        },
                                                        if it.cash_on_sale {
                                                            pal.status_ok
                                                        } else {
                                                            pal.accent
                                                        },
                                                        transparent_black(),
                                                    )
                                                    .small()
                                                    .child(if it.cash_on_sale {
                                                        "商城在售"
                                                    } else {
                                                        "点券商城"
                                                    }),
                                                )
                                            })
                                            .when(!it.cash_tag.is_empty(), |d| {
                                                d.child(
                                                    Tag::custom(
                                                        pal.status_warn.opacity(0.16),
                                                        pal.status_warn,
                                                        transparent_black(),
                                                    )
                                                    .small()
                                                    .child(it.cash_tag.clone()),
                                                )
                                            }),
                                    ),
                            ),
                    )
                    // 2. Release Date & Shop Metadata Card
                    .child(
                        v_flex()
                            .w_full()
                            .p(px(12.))
                            .gap(px(7.))
                            .rounded(px(10.))
                            .bg(pal.code_bg)
                            .border_1()
                            .border_color(pal.border)
                            .child(
                                h_flex()
                                    .items_center()
                                    .gap(px(6.))
                                    .child(
                                        Icon::new(LucideIcon::Calendar)
                                            .size(px(13.5))
                                            .text_color(pal.accent),
                                    )
                                    .child(
                                        div()
                                            .text_size(px(12.))
                                            .font_semibold()
                                            .text_color(pal.text_muted)
                                            .child("上架时间与基础信息"),
                                    ),
                            )
                            .child(Self::render_kv_row(
                                "发放后进入",
                                it.bag_tab.label().to_string(),
                                false,
                                pal,
                            ))
                            .child(Self::render_kv_row(
                                "上架日期",
                                release_text,
                                !it.release_date.is_empty(),
                                pal,
                            ))
                            .when(!it.limit_sale_window.is_empty(), |d| {
                                d.child(Self::render_kv_row(
                                    "限时售卖",
                                    it.limit_sale_window.clone(),
                                    true,
                                    pal,
                                ))
                            })
                            .when(has_cash_record, |d| {
                                d.child(Self::render_kv_row(
                                    "商城售价",
                                    if it.cash_price > 0 {
                                        format!("{} 点券 ({})", it.cash_price, period_text)
                                    } else {
                                        period_text.clone()
                                    },
                                    false,
                                    pal,
                                ))
                                .when(it.cash_sn > 0, |d| {
                                    d.child(Self::render_kv_row(
                                        "商品 SN",
                                        it.cash_sn.to_string(),
                                        true,
                                        pal,
                                    ))
                                })
                            })
                            .child(Separator::horizontal())
                            .child(Self::render_kv_row(
                                "等级 / 职业",
                                format!("Lv.{} · {}", it.level_limit, it.job_display),
                                false,
                                pal,
                            ))
                            .child(Self::render_kv_row(
                                "堆叠 / 类型",
                                format!("{} 件 · Type {}", it.overlap_count, it.item_type),
                                true,
                                pal,
                            ))
                            .child(Self::render_kv_row(
                                "来源数据表",
                                it.source_table.clone(),
                                true,
                                pal,
                            )),
                    )
                    // 3. Structured Stats Card
                    .when(!it.stats.is_empty(), |d| {
                        d.child(
                            v_flex()
                                .w_full()
                                .p(px(12.))
                                .gap(px(7.))
                                .rounded(px(10.))
                                .bg(pal.code_bg)
                                .border_1()
                                .border_color(pal.border)
                                .child(
                                    h_flex()
                                        .items_center()
                                        .justify_between()
                                        .child(
                                            div()
                                                .text_size(px(12.))
                                                .font_semibold()
                                                .text_color(pal.text_muted)
                                                .child("基础属性"),
                                        )
                                        .child(
                                            div()
                                                .font(theme::mono_font())
                                                .text_size(px(11.))
                                                .text_color(pal.text_dimmed)
                                                .child(format!("{} 项", it.stats.len())),
                                        ),
                                )
                                .children(it.stats.iter().map(|(k, v)| {
                                    h_flex()
                                        .w_full()
                                        .items_center()
                                        .justify_between()
                                        .px(px(8.))
                                        .py(px(5.))
                                        .rounded(px(6.))
                                        .bg(pal.card_surface)
                                        .child(
                                            div()
                                                .text_size(px(12.5))
                                                .text_color(pal.text_muted)
                                                .child(k.clone()),
                                        )
                                        .child(
                                            div()
                                                .font(theme::mono_font())
                                                .text_size(px(12.5))
                                                .font_semibold()
                                                .text_color(pal.accent)
                                                .child(v.clone()),
                                        )
                                })),
                        )
                    })
                    // 4. Full Multi-line Description Card
                    .child(if !it.description.is_empty() {
                        Self::render_paragraph_box(
                            "道具说明",
                            "btn-copy-item-desc",
                            &it.description,
                            pal,
                            cx,
                        )
                    } else {
                        v_flex()
                            .w_full()
                            .p(px(12.))
                            .rounded(px(10.))
                            .bg(pal.code_bg)
                            .border_1()
                            .border_color(pal.border)
                            .text_size(px(12.))
                            .text_color(pal.text_dimmed)
                            .child("该道具在 uistring.xml 中无附加说明")
                            .into_any_element()
                    })
                    // 5. Optional Extra Cash Goods Info Card
                    .when(!it.cash_info.is_empty(), |d| {
                        d.child(Self::render_paragraph_box(
                            "商城补充说明",
                            "btn-copy-cash-info",
                            &it.cash_info,
                            pal,
                            cx,
                        ))
                    })
                    // 6. Quick Actions
                    .child(
                        h_flex()
                            .w_full()
                            .gap(px(8.))
                            .child(
                                theme::action_button("detail-copy-cmd")
                                    .outline()
                                    .flex_1()
                                    .icon(LucideIcon::Copy)
                                    .label("复制刷物指令")
                                    .on_click(cx.listener(move |this, _, window, cx| {
                                        let cmd = this.build_makeitem_cmd(id, cx);
                                        this.copy_text(cmd, "刷物指令", window, cx);
                                    })),
                            )
                            .child(
                                theme::action_button("detail-add-mail")
                                    .primary()
                                    .flex_1()
                                    .icon(LucideIcon::Plus)
                                    .label("加入邮件")
                                    .on_click(cx.listener(move |this, _, window, cx| {
                                        let cnt = this
                                            .mk_count_input
                                            .read(cx)
                                            .value()
                                            .trim()
                                            .parse::<i16>()
                                            .unwrap_or(1);
                                        let enh = this
                                            .mk_enchant_input
                                            .read(cx)
                                            .value()
                                            .trim()
                                            .parse::<u8>()
                                            .unwrap_or(0);
                                        this.add_item_to_mail(&it_for_mail, cnt, enh, window, cx);
                                    })),
                            ),
                    )
                    .into_any_element()
            }
            CatalogTab::Monsters => {
                let Some(m) = self.catalog.monsters.get(idx).cloned() else {
                    return body.into_any_element();
                };
                let id = m.id;
                body.child(
                    v_flex()
                        .w_full()
                        .p(px(13.))
                        .gap(px(6.))
                        .rounded(px(10.))
                        .bg(pal.muted_surface)
                        .border_1()
                        .border_color(pal.border)
                        .child(
                            div()
                                .text_size(px(15.5))
                                .font_semibold()
                                .text_color(pal.text)
                                .child(m.name),
                        )
                        .child(
                            div()
                                .font(theme::mono_font())
                                .text_size(px(12.))
                                .text_color(pal.text_muted)
                                .child(format!("MonsterID {} · Lv.{}", id, m.level)),
                        ),
                )
                .child(
                    v_flex()
                        .w_full()
                        .p(px(12.))
                        .gap(px(7.))
                        .rounded(px(10.))
                        .bg(pal.code_bg)
                        .border_1()
                        .border_color(pal.border)
                        .child(Self::render_kv_row("生命值 HP", m.hp.to_string(), true, pal))
                        .child(Self::render_kv_row(
                            "物理 / 魔法攻击",
                            format!("{} / {}", m.atk_phys, m.atk_magic),
                            true,
                            pal,
                        ))
                        .child(Self::render_kv_row(
                            "物理 / 魔法防御",
                            format!("{} / {}", m.def_phys, m.def_magic),
                            true,
                            pal,
                        ))
                        .child(Self::render_kv_row(
                            "AI 脚本",
                            if m.custom_ai.is_empty() {
                                "默认".to_string()
                            } else {
                                m.custom_ai
                            },
                            true,
                            pal,
                        ))
                        .child(Self::render_kv_row("来源数据表", m.source_table, true, pal)),
                )
                .child(
                    theme::action_button("detail-mob-cmd")
                        .primary()
                        .w_full()
                        .icon(LucideIcon::Copy)
                        .label("复制 /summonmob 指令")
                        .on_click(cx.listener(move |this, _, window, cx| {
                            this.copy_text(format!("/summonmob {} 1", id), "召唤怪物", window, cx);
                        })),
                )
                .into_any_element()
            }
            CatalogTab::Titles => {
                let Some(t) = self.catalog.titles.get(idx).cloned() else {
                    return body.into_any_element();
                };
                let id = t.id;
                body.child(
                    v_flex()
                        .w_full()
                        .p(px(13.))
                        .gap(px(6.))
                        .rounded(px(10.))
                        .bg(pal.muted_surface)
                        .border_1()
                        .border_color(pal.border)
                        .child(
                            div()
                                .text_size(px(15.5))
                                .font_semibold()
                                .text_color(pal.text)
                                .child(t.name),
                        )
                        .child(
                            div()
                                .font(theme::mono_font())
                                .text_size(px(12.))
                                .text_color(pal.text_muted)
                                .child(format!("TitleID {} · 需求 Lv.{}", id, t.level_limit)),
                        ),
                )
                .when(!t.stats.is_empty(), |d| {
                    d.child(
                        v_flex()
                            .w_full()
                            .p(px(12.))
                            .gap(px(6.))
                            .rounded(px(10.))
                            .bg(pal.code_bg)
                            .border_1()
                            .border_color(pal.border)
                            .child(
                                div()
                                    .text_size(px(12.))
                                    .font_semibold()
                                    .text_color(pal.text_muted)
                                    .child("称号属性"),
                            )
                            .children(t.stats.iter().map(|(k, v)| {
                                h_flex()
                                    .w_full()
                                    .items_center()
                                    .justify_between()
                                    .px(px(8.))
                                    .py(px(5.))
                                    .rounded(px(6.))
                                    .bg(pal.card_surface)
                                    .child(
                                        div()
                                            .text_size(px(12.5))
                                            .text_color(pal.text_muted)
                                            .child(k.clone()),
                                    )
                                    .child(
                                        div()
                                            .font(theme::mono_font())
                                            .text_size(px(12.5))
                                            .font_semibold()
                                            .text_color(pal.accent)
                                            .child(v.clone()),
                                    )
                            })),
                    )
                })
                .when(!t.description.is_empty(), |d| {
                    d.child(Self::render_paragraph_box(
                        "称号说明与获取方式",
                        "btn-copy-title-desc",
                        &t.description,
                        pal,
                        cx,
                    ))
                })
                .child(
                    theme::action_button("detail-title-id")
                        .outline()
                        .w_full()
                        .icon(LucideIcon::Copy)
                        .label("复制 TitleID")
                        .on_click(cx.listener(move |this, _, window, cx| {
                            this.copy_text(id.to_string(), "TitleID", window, cx);
                        })),
                )
                .into_any_element()
            }
            CatalogTab::Maps => {
                let Some(m) = self.catalog.maps.get(idx).cloned() else {
                    return body.into_any_element();
                };
                let id = m.id;
                body.child(
                    v_flex()
                        .w_full()
                        .p(px(13.))
                        .gap(px(6.))
                        .rounded(px(10.))
                        .bg(pal.muted_surface)
                        .border_1()
                        .border_color(pal.border)
                        .child(
                            div()
                                .text_size(px(15.5))
                                .font_semibold()
                                .text_color(pal.text)
                                .child(m.name),
                        )
                        .child(
                            div()
                                .font(theme::mono_font())
                                .text_size(px(12.))
                                .text_color(pal.text_muted)
                                .child(format!("MapID {} · {}", id, map_type_name(m.map_type))),
                        ),
                )
                .child(
                    v_flex()
                        .w_full()
                        .p(px(12.))
                        .gap(px(7.))
                        .rounded(px(10.))
                        .bg(pal.code_bg)
                        .border_1()
                        .border_color(pal.border)
                        .child(Self::render_kv_row("地图类型", map_type_name(m.map_type).to_string(), false, pal))
                        .child(Self::render_kv_row("子类型", m.map_sub_type.to_string(), true, pal))
                        .child(Self::render_kv_row("场景标识", m.tool_name, true, pal)),
                )
                .child(
                    theme::action_button("detail-map-cmd")
                        .primary()
                        .w_full()
                        .icon(LucideIcon::Copy)
                        .label("复制 /go 传送指令")
                        .on_click(cx.listener(move |this, _, window, cx| {
                            this.copy_text(format!("/go {}", id), "传送指令", window, cx);
                        })),
                )
                .into_any_element()
            }
            CatalogTab::Skills => {
                let Some(s) = self.catalog.skills.get(idx).cloned() else {
                    return body.into_any_element();
                };
                let id = s.id;
                body.child(
                    v_flex()
                        .w_full()
                        .p(px(13.))
                        .gap(px(6.))
                        .rounded(px(10.))
                        .bg(pal.muted_surface)
                        .border_1()
                        .border_color(pal.border)
                        .child(
                            div()
                                .text_size(px(15.5))
                                .font_semibold()
                                .text_color(pal.text)
                                .child(s.name),
                        )
                        .child(
                            div()
                                .font(theme::mono_font())
                                .text_size(px(12.))
                                .text_color(pal.text_muted)
                                .child(format!("SkillID {}", id)),
                        ),
                )
                .child(
                    v_flex()
                        .w_full()
                        .p(px(12.))
                        .gap(px(7.))
                        .rounded(px(10.))
                        .bg(pal.code_bg)
                        .border_1()
                        .border_color(pal.border)
                        .child(Self::render_kv_row("所属职业", s.job_display, false, pal))
                        .child(Self::render_kv_row("等级上限", format!("Lv.{}", s.max_level), true, pal))
                        .child(Self::render_kv_row("元素属性", element_name(s.element).to_string(), false, pal))
                        .child(Self::render_kv_row("静态标识", s.static_name, true, pal))
                        .child(Self::render_kv_row("来源数据表", s.source_table, true, pal)),
                )
                .into_any_element()
            }
            CatalogTab::Npcs => {
                let Some(n) = self.catalog.npcs.get(idx).cloned() else {
                    return body.into_any_element();
                };
                body.child(
                    v_flex()
                        .w_full()
                        .p(px(13.))
                        .gap(px(6.))
                        .rounded(px(10.))
                        .bg(pal.muted_surface)
                        .border_1()
                        .border_color(pal.border)
                        .child(
                            div()
                                .text_size(px(15.5))
                                .font_semibold()
                                .text_color(pal.text)
                                .child(n.name),
                        )
                        .child(
                            div()
                                .font(theme::mono_font())
                                .text_size(px(12.))
                                .text_color(pal.text_muted)
                                .child(format!("NpcID {}", n.id)),
                        ),
                )
                .child(
                    v_flex()
                        .w_full()
                        .p(px(12.))
                        .gap(px(7.))
                        .rounded(px(10.))
                        .bg(pal.code_bg)
                        .border_1()
                        .border_color(pal.border)
                        .child(Self::render_kv_row(
                            "职能",
                            if n.function_desc.is_empty() {
                                "—".to_string()
                            } else {
                                n.function_desc
                            },
                            false,
                            pal,
                        ))
                        .child(Self::render_kv_row("对话文件", n.talk_file, true, pal))
                        .child(Self::render_kv_row("脚本文件", n.script_file, true, pal)),
                )
                .into_any_element()
            }
            CatalogTab::Jobs => {
                let Some(j) = self.catalog.jobs.get(idx).cloned() else {
                    return body.into_any_element();
                };
                let id = j.id;
                body.child(
                    v_flex()
                        .w_full()
                        .p(px(13.))
                        .gap(px(6.))
                        .rounded(px(10.))
                        .bg(pal.muted_surface)
                        .border_1()
                        .border_color(pal.border)
                        .child(
                            div()
                                .text_size(px(15.5))
                                .font_semibold()
                                .text_color(pal.text)
                                .child(j.name),
                        )
                        .child(
                            div()
                                .font(theme::mono_font())
                                .text_size(px(12.))
                                .text_color(pal.text_muted)
                                .child(format!("JobID {} · {}", id, j.english_name)),
                        ),
                )
                .child(
                    v_flex()
                        .w_full()
                        .p(px(12.))
                        .gap(px(7.))
                        .rounded(px(10.))
                        .bg(pal.code_bg)
                        .border_1()
                        .border_color(pal.border)
                        .child(Self::render_kv_row("基础职业系", class_name(j.base_class).to_string(), false, pal))
                        .child(Self::render_kv_row("转职阶段", job_tier_name(j.job_tier).to_string(), false, pal))
                        .child(Self::render_kv_row("前置职业 ID", j.parent_job.to_string(), true, pal))
                        .child(Self::render_kv_row("开放状态", if j.service { "已开放" } else { "未开放" }.to_string(), false, pal)),
                )
                .child(
                    theme::action_button("detail-job-cmd")
                        .primary()
                        .w_full()
                        .icon(LucideIcon::Copy)
                        .label("复制 /changejob 指令")
                        .on_click(cx.listener(move |this, _, window, cx| {
                            this.copy_text(format!("/changejob {}", id), "转职指令", window, cx);
                        })),
                )
                .into_any_element()
            }
            CatalogTab::Quests => {
                let Some(q) = self.catalog.quests.get(idx).cloned() else {
                    return body.into_any_element();
                };
                let id = q.id;
                body.child(
                    v_flex()
                        .w_full()
                        .p(px(13.))
                        .gap(px(6.))
                        .rounded(px(10.))
                        .bg(pal.muted_surface)
                        .border_1()
                        .border_color(pal.border)
                        .child(
                            div()
                                .text_size(px(15.5))
                                .font_semibold()
                                .text_color(pal.text)
                                .child(q.name),
                        )
                        .child(
                            div()
                                .font(theme::mono_font())
                                .text_size(px(12.))
                                .text_color(pal.text_muted)
                                .child(format!("QuestID {} · Lv.{}", id, q.level)),
                        ),
                )
                .child(
                    v_flex()
                        .w_full()
                        .p(px(12.))
                        .gap(px(7.))
                        .rounded(px(10.))
                        .bg(pal.code_bg)
                        .border_1()
                        .border_color(pal.border)
                        .child(Self::render_kv_row("任务类型", quest_type_name(q.quest_type).to_string(), false, pal))
                        .child(Self::render_kv_row("可重复", if q.repeatable { "是" } else { "否" }.to_string(), false, pal))
                        .child(Self::render_kv_row("关联 MapID", q.map_id.to_string(), true, pal))
                        .child(Self::render_kv_row("脚本文件", q.talk_file, true, pal)),
                )
                .child(
                    theme::action_button("detail-quest-cmd")
                        .primary()
                        .w_full()
                        .icon(LucideIcon::Copy)
                        .label("复制 /setquest 完成指令")
                        .on_click(cx.listener(move |this, _, window, cx| {
                            this.copy_text(format!("/setquest {} 1", id), "完成任务指令", window, cx);
                        })),
                )
                .into_any_element()
            }
        }
    }

    fn render_mail_composer_body(&self, pal: Palette, cx: &mut Context<Self>) -> impl IntoElement {
        v_flex()
            .id("mail-drawer-scroll")
            .flex_1()
            .min_h_0()
            .w_full()
            .overflow_y_scroll()
            .p(px(16.))
            .gap(px(12.))
            .child(
                h_flex()
                    .items_center()
                    .justify_between()
                    .px(px(10.))
                    .py(px(8.))
                    .rounded(px(8.))
                    .bg(pal.muted_surface)
                    .child(
                        div()
                            .text_size(px(12.5))
                            .font_medium()
                            .text_color(pal.text)
                            .child("全服广播"),
                    )
                    .child(
                        Switch::new("sw-mail-broadcast")
                            .checked(self.mail_broadcast_mode)
                            .on_change(cx.listener(|this, checked: &bool, _, cx| {
                                this.mail_broadcast_mode = *checked;
                                cx.notify();
                            })),
                    ),
            )
            .when(!self.mail_broadcast_mode, |s| {
                s.child(
                    v_flex()
                        .gap(px(5.))
                        .child(
                            div()
                                .text_size(px(12.))
                                .font_medium()
                                .text_color(pal.text_muted)
                                .child("收件角色"),
                        )
                        .child(Input::new(&self.mail_receiver_input)),
                )
            })
            .child(
                h_flex()
                    .gap(px(8.))
                    .child(
                        v_flex()
                            .flex_1()
                            .gap(px(5.))
                            .child(
                                div()
                                    .text_size(px(12.))
                                    .font_medium()
                                    .text_color(pal.text_muted)
                                    .child("发件人"),
                            )
                            .child(Input::new(&self.mail_sender_input)),
                    )
                    .child(
                        v_flex()
                            .w(px(108.))
                            .gap(px(5.))
                            .child(
                                div()
                                    .text_size(px(12.))
                                    .font_medium()
                                    .text_color(pal.text_muted)
                                    .child("金币 (金)"),
                            )
                            .child(Input::new(&self.mail_gold_input)),
                    ),
            )
            .child(
                v_flex()
                    .gap(px(5.))
                    .child(
                        div()
                            .text_size(px(12.))
                            .font_medium()
                            .text_color(pal.text_muted)
                            .child("标题"),
                    )
                    .child(Input::new(&self.mail_subject_input)),
            )
            .child(
                v_flex()
                    .gap(px(5.))
                    .child(
                        div()
                            .text_size(px(12.))
                            .font_medium()
                            .text_color(pal.text_muted)
                            .child("正文"),
                    )
                    .child(Input::new(&self.mail_content_input)),
            )
            .child(Separator::horizontal())
            // Attachments queue
            .child(
                v_flex()
                    .gap(px(8.))
                    .child(
                        h_flex()
                            .items_center()
                            .justify_between()
                            .child(
                                div()
                                    .text_size(px(12.5))
                                    .font_semibold()
                                    .text_color(pal.text)
                                    .child(format!("附件槽 ({}/5)", self.mail_attachments.len())),
                            )
                            .when(!self.mail_attachments.is_empty(), |s| {
                                s.child(
                                    theme::row_button("mail-clear-att")
                                        .ghost()
                                        .label("清空")
                                        .on_click(cx.listener(|this, _, _, cx| {
                                            this.mail_attachments.clear();
                                            cx.notify();
                                        })),
                                )
                            }),
                    )
                    .when(self.mail_attachments.is_empty(), |s| {
                        s.child(
                            div()
                                .p(px(12.))
                                .rounded(px(8.))
                                .border_1()
                                .border_color(pal.border)
                                .bg(pal.code_bg)
                                .text_size(px(12.))
                                .text_color(pal.text_dimmed)
                                .child("点击左侧“+ 邮件”添加附件（最多 5 件）"),
                        )
                    })
                    .children(self.mail_attachments.iter().enumerate().map(|(ix, att)| {
                        v_flex()
                            .p(px(10.))
                            .gap(px(6.))
                            .rounded(px(8.))
                            .border_1()
                            .border_color(pal.border)
                            .bg(pal.code_bg)
                            .child(
                                h_flex()
                                    .items_center()
                                    .justify_between()
                                    .gap(px(6.))
                                    .child(
                                        div()
                                            .flex_1()
                                            .min_w_0()
                                            .truncate()
                                            .text_size(px(12.5))
                                            .font_medium()
                                            .text_color(pal.text)
                                            .child(format!("{} (#{})", att.item_name, att.item_id)),
                                    )
                                    .child(
                                        theme::row_button(("att-del", ix))
                                            .ghost()
                                            .px(px(6.))
                                            .icon(LucideIcon::X)
                                            .on_click(cx.listener(move |this, _, _, cx| {
                                                if ix < this.mail_attachments.len() {
                                                    this.mail_attachments.remove(ix);
                                                    cx.notify();
                                                }
                                            })),
                                    ),
                            )
                            .child(
                                h_flex()
                                    .items_center()
                                    .justify_between()
                                    .child(
                                        h_flex()
                                            .items_center()
                                            .gap(px(4.))
                                            .child(
                                                div()
                                                    .text_size(px(11.5))
                                                    .text_color(pal.text_dimmed)
                                                    .child("数量"),
                                            )
                                            .child(
                                                theme::row_button(("att-dec", ix))
                                                    .outline()
                                                    .px(px(8.))
                                                    .label("-")
                                                    .on_click(cx.listener(move |this, _, _, cx| {
                                                        if let Some(a) = this.mail_attachments.get_mut(ix) {
                                                            a.count = (a.count - 1).max(1);
                                                            cx.notify();
                                                        }
                                                    })),
                                            )
                                            .child(
                                                div()
                                                    .font(theme::mono_font())
                                                    .text_size(px(12.5))
                                                    .font_semibold()
                                                    .px(px(4.))
                                                    .child(format!("{}", att.count)),
                                            )
                                            .child(
                                                theme::row_button(("att-inc", ix))
                                                    .outline()
                                                    .px(px(8.))
                                                    .label("+")
                                                    .on_click(cx.listener(move |this, _, _, cx| {
                                                        if let Some(a) = this.mail_attachments.get_mut(ix) {
                                                            a.count = (a.count + 1).min(999);
                                                            cx.notify();
                                                        }
                                                    })),
                                            )
                                            .child(
                                                theme::row_button(("att-inc10", ix))
                                                    .outline()
                                                    .px(px(8.))
                                                    .label("+10")
                                                    .on_click(cx.listener(move |this, _, _, cx| {
                                                        if let Some(a) = this.mail_attachments.get_mut(ix) {
                                                            a.count = (a.count + 10).min(999);
                                                            cx.notify();
                                                        }
                                                    })),
                                            ),
                                    )
                                    .child(
                                        theme::row_button(("att-enh", ix))
                                            .outline()
                                            .label(format!("+{}", att.enchant_level))
                                            .tooltip("切换强化 (+0/+6/+10/+12/+15)")
                                            .on_click(cx.listener(move |this, _, _, cx| {
                                                if let Some(a) = this.mail_attachments.get_mut(ix) {
                                                    a.enchant_level = match a.enchant_level {
                                                        0 => 6,
                                                        6 => 10,
                                                        10 => 12,
                                                        12 => 15,
                                                        _ => 0,
                                                    };
                                                    cx.notify();
                                                }
                                            })),
                                    ),
                            )
                    })),
            )
            .child(
                theme::action_button("btn-send-mail-now")
                    .primary()
                    .w_full()
                    .icon(LucideIcon::Send)
                    .label(if self.mail_broadcast_mode {
                        "投递全服定时邮件"
                    } else {
                        "立即发送系统邮件"
                    })
                    .loading(self.busy_task.is_some())
                    .on_click(cx.listener(|this, _, window, cx| {
                        this.submit_mail(window, cx);
                    })),
            )
    }
}
