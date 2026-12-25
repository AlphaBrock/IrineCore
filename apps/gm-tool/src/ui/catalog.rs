//! Game data browser: one search box, optional filters, a quiet list, and a detail panel
//! that holds everything you can do with the selected entry.

use super::{CatalogTab, FontWeightExt, GmStudioApp, NavPage, SettingsTab, kit};
use crate::icons::{self, IconId};
use crate::models::{
    BagTab, GameItem, MakeItemArgs, class_name, element_name, job_tier_name, makeitem_command,
    map_type_name, quest_type_name, rank_short,
};
use crate::theme::{self, Palette};
use gpui_kit::assets::IconName as LucideIcon;
use gpui_kit::component::{
    Icon, Selectable, Sizable, WindowExt,
    button::ButtonVariants,
    h_flex,
    input::{Input, InputState, NumberInput},
    scroll::{ScrollableElement, ScrollbarAxis},
    select::Select,
    separator::Separator,
    switch::Switch,
    tab::{Tab, TabBar},
    tooltip::Tooltip,
    v_flex, v_virtual_list,
};
use gpui_kit::prelude::FluentBuilder as _;
use gpui_kit::*;

/// What the detail panel shows for any entry that is not an item.
struct EntityDetail {
    title: String,
    subtitle: String,
    id: i32,
    /// What each command does, and the command itself.
    commands: Vec<(&'static str, String)>,
    /// Limits worth knowing before running them.
    note: &'static str,
    stats: Vec<(String, String)>,
    description: String,
    facts: Vec<(&'static str, String)>,
}

impl GmStudioApp {
    fn number(input: &Entity<InputState>, default: i32, cx: &App) -> i32 {
        input
            .read(cx)
            .value()
            .trim()
            .parse::<i32>()
            .unwrap_or(default)
    }

    /// Weapons and armour are the only items for which the enhancement level matters.
    pub(super) fn can_enchant(item: &GameItem) -> bool {
        item.bag_tab == BagTab::Normal && matches!(item.item_type, 0 | 1)
    }

    /// Values from the fields that are on screen for this item; hidden fields never leak in.
    fn makeitem_args(&self, item: &GameItem, cx: &App) -> MakeItemArgs {
        let mut args = MakeItemArgs {
            count: Self::number(&self.mk_count_input, 1, cx),
            ..MakeItemArgs::default()
        };
        match item.bag_tab {
            BagTab::Quest => {}
            BagTab::Cash(_) | BagTab::Companion => {
                args.cash_days = Self::number(&self.mk_days_input, 0, cx);
            }
            BagTab::Normal => {
                if Self::can_enchant(item) {
                    args.enchant = Self::number(&self.mk_enchant_input, 0, cx);
                }
                if self.show_more_params {
                    args.potential = Self::number(&self.mk_pot_input, 0, cx);
                    args.option = Self::number(&self.mk_opt_input, 0, cx);
                }
            }
        }
        args
    }

    fn active_filter_count(&self, cx: &App) -> usize {
        use crate::models::ItemSubSlot;
        let has_level = [&self.q_lv_min_input, &self.q_lv_max_input]
            .iter()
            .any(|i| !i.read(cx).value().trim().is_empty());
        match self.catalog_tab {
            CatalogTab::Items => [
                self.f_job != -1,
                self.f_slot != ItemSubSlot::Any,
                self.f_rank.is_some(),
                self.f_cash_mode != 0,
                !self.f_table.is_empty(),
                !self.f_date_filter.is_empty(),
                has_level,
            ]
            .into_iter()
            .filter(|on| *on)
            .count(),
            CatalogTab::Monsters | CatalogTab::Titles | CatalogTab::Quests => has_level as usize,
            _ => 0,
        }
    }

    pub fn render_catalog(
        &self,
        pal: Palette,
        _window: &mut Window,
        cx: &mut Context<Self>,
    ) -> impl IntoElement {
        let is_items = self.catalog_tab == CatalogTab::Items;
        let has_filters = matches!(
            self.catalog_tab,
            CatalogTab::Items | CatalogTab::Monsters | CatalogTab::Titles | CatalogTab::Quests
        );
        let active = self.active_filter_count(cx);

        let mut tabs = TabBar::new("catalog-entity-tabs")
            .segmented()
            .selected_index(self.catalog_tab.index())
            .on_click(cx.listener(|this, ix: &usize, _, cx| {
                let next = CatalogTab::from_index(*ix);
                if this.catalog_tab != next {
                    this.catalog_tab = next;
                    this.show_item_more = false;
                    this.rebuild_catalog_filter(cx);
                }
            }));
        for &tab in CatalogTab::ALL {
            tabs = tabs.child(Tab::new().label(tab.label()));
        }

        let search_bar = h_flex()
            .w_full()
            .gap(px(10.))
            .items_center()
            .child(
                div().flex_1().min_w_0().child(
                    Input::new(&self.q_name_input).cleanable(true).prefix(
                        Icon::new(LucideIcon::Search)
                            .size(px(15.))
                            .text_color(pal.text_dimmed),
                    ),
                ),
            )
            .when(is_items, |d| {
                d.child(
                    div().w(px(158.)).flex_none().child(
                        Select::new(&self.q_cat_select)
                            .search_placeholder("搜索分类")
                            .menu_width(px(230.))
                            .menu_max_h(px(380.)),
                    ),
                )
            })
            .when(self.catalog_tab == CatalogTab::Maps, |d| {
                d.child(
                    div()
                        .w(px(170.))
                        .flex_none()
                        .child(Select::new(&self.q_map_type_select).menu_width(px(190.))),
                )
            })
            .when(has_filters, |d| {
                d.child(
                    theme::tool_button("cat-toggle-filters")
                        .outline()
                        .selected(self.show_filters)
                        .icon(LucideIcon::ListFilter)
                        .label(if active > 0 {
                            format!("筛选 {active}")
                        } else {
                            "筛选".to_string()
                        })
                        .on_click(cx.listener(|this, _, _, cx| {
                            this.show_filters = !this.show_filters;
                            cx.notify();
                        })),
                )
            });

        let left = v_flex()
            .size_full()
            .min_h_0()
            .gap(px(14.))
            .child(h_flex().w_full().child(tabs))
            .child(search_bar)
            .when(has_filters && self.show_filters, |d| {
                d.child(self.render_filter_panel(pal, cx))
            })
            .child(self.render_result_line(active, pal, cx))
            .child(kit::list_card(pal, cx).child(self.render_catalog_list(pal, cx)));

        kit::split_page(left, self.render_catalog_detail(pal, cx), pal)
    }

    fn render_filter_panel(&self, pal: Palette, cx: &mut Context<Self>) -> impl IntoElement {
        let level = kit::field(
            "等级",
            h_flex()
                .gap(px(6.))
                .items_center()
                .child(div().flex_1().child(Input::new(&self.q_lv_min_input)))
                .child(div().text_color(pal.text_dimmed).child("–"))
                .child(div().flex_1().child(Input::new(&self.q_lv_max_input))),
            pal,
        );
        let blank = || div().flex_1().min_w_0();
        let line = || h_flex().w_full().gap(px(14.)).items_start();

        let card = theme::surface_card(pal, cx)
            .w_full()
            .flex_none()
            .p(px(18.))
            .gap(px(14.));
        if self.catalog_tab != CatalogTab::Items {
            return card.child(line().child(level).child(blank()).child(blank()));
        }
        card.child(
            line()
                .child(kit::field(
                    "职业",
                    Select::new(&self.q_job_select)
                        .search_placeholder("搜索职业")
                        .menu_width(px(210.)),
                    pal,
                ))
                .child(kit::field(
                    "部位 / 武器",
                    Select::new(&self.q_slot_select)
                        .search_placeholder("搜索部位或武器")
                        .menu_width(px(210.))
                        .menu_max_h(px(340.)),
                    pal,
                ))
                .child(kit::field(
                    "品质",
                    Select::new(&self.q_rank_select).menu_width(px(150.)),
                    pal,
                )),
        )
        .child(
            line()
                .child(level)
                .child(kit::field(
                    "来源",
                    Select::new(&self.q_source_select).menu_width(px(150.)),
                    pal,
                ))
                .child(kit::field(
                    "上架时间",
                    Select::new(&self.q_date_select).menu_width(px(180.)),
                    pal,
                )),
        )
        .child(
            line()
                .child(kit::field(
                    "数据表",
                    Select::new(&self.q_table_select)
                        .search_placeholder("搜索 itemtable")
                        .menu_width(px(250.))
                        .menu_max_h(px(320.)),
                    pal,
                ))
                .child(kit::field(
                    "排序",
                    Select::new(&self.q_sort_select).menu_width(px(170.)),
                    pal,
                ))
                .child(blank()),
        )
    }

    /// Number of hits, plus the one-click ways out of a narrowed list.
    fn render_result_line(
        &self,
        active: usize,
        pal: Palette,
        cx: &mut Context<Self>,
    ) -> impl IntoElement {
        use crate::models::ItemFineCategory;
        let narrowed = active > 0
            || self.f_cat != ItemFineCategory::All
            || self.f_map_type.is_some()
            || !self.q_name_input.read(cx).value().trim().is_empty();
        let is_items = self.catalog_tab == CatalogTab::Items;

        h_flex()
            .w_full()
            .h(px(24.))
            .px(px(4.))
            .items_center()
            .justify_between()
            .text_size(px(12.5))
            .text_color(pal.text_muted)
            .child(
                h_flex()
                    .items_center()
                    .gap(px(6.))
                    .child(if self.catalog_loading {
                        "正在读取数据表…".to_string()
                    } else {
                        format!("共 {} 条", self.filtered_indices.len())
                    })
                    .when(narrowed, |d| {
                        d.child(
                            theme::row_button("cat-reset-filters")
                                .link()
                                .h(px(24.))
                                .px(px(6.))
                                .label("清除条件")
                                .on_click(cx.listener(|this, _, window, cx| {
                                    this.reset_catalog_filters(window, cx);
                                })),
                        )
                    }),
            )
            .when(
                is_items && !self.show_guild_placeholders && self.hidden_placeholders > 0,
                |d| {
                    d.child(
                        h_flex()
                            .items_center()
                            .child(format!(
                                "已隐藏 {} 件公会说明用物品",
                                self.hidden_placeholders
                            ))
                            .child(self.placeholder_toggle(
                                "cat-show-placeholders",
                                "显示",
                                true,
                                cx,
                            )),
                    )
                },
            )
            .when(is_items && self.show_guild_placeholders, |d| {
                d.child(
                    h_flex()
                        .items_center()
                        .child("正在显示公会说明用物品")
                        .child(self.placeholder_toggle("cat-hide-placeholders", "隐藏", false, cx)),
                )
            })
    }

    fn placeholder_toggle(
        &self,
        id: &'static str,
        label: &'static str,
        show: bool,
        cx: &mut Context<Self>,
    ) -> impl IntoElement + use<> {
        theme::row_button(id)
            .link()
            .h(px(24.))
            .px(px(6.))
            .label(label)
            .on_click(cx.listener(move |this, _, _, cx| {
                this.show_guild_placeholders = show;
                this.rebuild_catalog_filter(cx);
            }))
    }

    fn render_catalog_list(&self, pal: Palette, cx: &mut Context<Self>) -> AnyElement {
        if self.filtered_indices.is_empty() {
            let is_items = self.catalog_tab == CatalogTab::Items;
            let (text, action) = if self.catalog_loading {
                ("正在读取数据表…".to_string(), None)
            } else if self.catalog.items.is_empty() {
                (
                    "还没有读到游戏数据，请先设置 GameRes 目录".to_string(),
                    Some(
                        theme::tool_button("cat-goto-resources")
                            .outline()
                            .label("去设置")
                            .on_click(cx.listener(|this, _, _, cx| {
                                this.active_page = NavPage::Settings;
                                this.settings_tab = SettingsTab::Resources;
                                cx.notify();
                            }))
                            .into_any_element(),
                    ),
                )
            } else if is_items && self.hidden_placeholders > 0 && !self.show_guild_placeholders {
                (
                    format!(
                        "有 {} 件匹配，但都是公会说明用物品，默认不显示",
                        self.hidden_placeholders
                    ),
                    None,
                )
            } else {
                ("没有找到，换个关键词或清除条件试试".to_string(), None)
            };
            return kit::empty_state(LucideIcon::PackageSearch, text, action, pal)
                .into_any_element();
        }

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
    }

    fn render_catalog_row(
        &self,
        entity_ix: usize,
        pal: Palette,
        cx: &mut Context<Self>,
    ) -> Option<AnyElement> {
        let selected = self.selected_entity_idx == Some(entity_ix);
        let mut color = pal.text;
        let mut icon = None;
        let mut extra = String::new();
        let cat = &self.catalog;

        let (id, title, sub) = match self.catalog_tab {
            CatalogTab::Items => {
                let it = cat.items.get(entity_ix)?;
                let icon_index = it.icon_index;
                color = theme::rank_color(it.rank, self.dark_mode);
                // Show the value the list is sorted by.
                extra = match self.f_sort {
                    1 | 2 => it.release_date.clone(),
                    4 if it.cash_price > 0 => format!("{} 点", it.cash_price),
                    _ => String::new(),
                };
                let row = (it.id, it.name.clone(), Self::item_subtitle(it));
                icon = Some((Some(IconId::Item(icon_index)), LucideIcon::Package));
                row
            }
            CatalogTab::Monsters => {
                let m = cat.monsters.get(entity_ix)?;
                (
                    m.id,
                    m.name.clone(),
                    format!("Lv.{} · 生命 {}", m.level, m.hp),
                )
            }
            CatalogTab::Maps => {
                let m = cat.maps.get(entity_ix)?;
                (
                    m.id,
                    m.name.clone(),
                    Self::join([map_type_name(m.map_type), &m.tool_name]),
                )
            }
            CatalogTab::Skills => {
                let s = cat.skills.get(entity_ix)?;
                icon = Some((s.icon.clone(), LucideIcon::Zap));
                (
                    s.id,
                    s.name.clone(),
                    Self::join([
                        s.job_display.as_str(),
                        if (0..=3).contains(&s.element) {
                            element_name(s.element)
                        } else {
                            ""
                        },
                    ]),
                )
            }
            CatalogTab::Npcs => {
                let n = cat.npcs.get(entity_ix)?;
                icon = Some((Some(n.icon()), LucideIcon::User));
                (n.id, n.name.clone(), n.function_desc.clone())
            }
            CatalogTab::Jobs => {
                let j = cat.jobs.get(entity_ix)?;
                icon = Some((j.icon.clone(), LucideIcon::Shield));
                let state = if j.service { "" } else { "未开放" };
                (
                    j.id,
                    j.name.clone(),
                    Self::join([class_name(j.base_class), job_tier_name(j.job_tier), state]),
                )
            }
            CatalogTab::Titles => {
                let t = cat.titles.get(entity_ix)?;
                let desc = t.description.replace('\n', " ");
                (t.id, t.name.clone(), Self::join([&t.stats_summary, &desc]))
            }
            CatalogTab::Quests => {
                let q = cat.quests.get(entity_ix)?;
                (
                    q.id,
                    q.name.clone(),
                    format!("Lv.{} · {}", q.level, quest_type_name(q.quest_type)),
                )
            }
        };

        Some(
            kit::list_row(("cat-row", entity_ix), title.clone(), selected, pal)
                .on_click(cx.listener(move |this, _, _, cx| {
                    this.selected_entity_idx = Some(entity_ix);
                    cx.notify();
                }))
                .children(
                    icon.map(|(icon, blank)| self.render_icon(icon.as_ref(), blank, 38., pal, cx)),
                )
                .child(kit::row_text(title, color, sub, pal))
                .child(
                    v_flex()
                        .flex_none()
                        .items_end()
                        .gap(px(3.))
                        .text_size(px(12.))
                        .text_color(pal.text_dimmed)
                        .when(!extra.is_empty(), |d| {
                            d.child(div().text_color(pal.text_muted).child(extra))
                        })
                        .child(div().font(theme::mono_font()).child(id.to_string())),
                )
                .into_any_element(),
        )
    }

    fn join<const N: usize>(parts: [&str; N]) -> String {
        parts
            .into_iter()
            .filter(|p| !p.is_empty())
            .collect::<Vec<_>>()
            .join(" · ")
    }

    fn item_subtitle(it: &GameItem) -> String {
        let cat = it.fine_category.label();
        let slot = it
            .sub_slot
            .map(|s| s.label())
            .filter(|s| *s != cat)
            .unwrap_or("");
        let level = if it.level_limit > 1 {
            format!("Lv.{}", it.level_limit)
        } else {
            String::new()
        };
        Self::join([cat, slot, &level, &it.job_display])
    }

    /// Client icon in a fixed box; a neutral glyph stands in while loading or when there is none.
    /// The picture from the game client, or a quiet `blank` symbol when the game has none.
    pub(super) fn render_icon(
        &self,
        icon: Option<&IconId>,
        blank: LucideIcon,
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
            .rounded(px(7.))
            .bg(pal.muted_surface);
        match icon.and_then(|icon| self.icon(icon, cx)) {
            Some(image) => cell.child(img(image).size_full()),
            None => cell.child(
                Icon::new(blank)
                    .size(px(side * 0.45))
                    .text_color(pal.text_dimmed),
            ),
        }
        .into_any_element()
    }

    /// Picture of the detail panel: a click enlarges it.
    fn render_zoomable_icon(
        &self,
        icon: IconId,
        side: f32,
        title: &str,
        pal: Palette,
        cx: &mut Context<Self>,
    ) -> AnyElement {
        let title = title.to_string();
        let can_zoom = self.icon(&icon, cx).is_some();
        div()
            .id("detail-icon")
            .flex_shrink_0()
            .child(self.render_icon(Some(&icon), LucideIcon::Package, side, pal, cx))
            .when(can_zoom, |d| {
                d.cursor_pointer()
                    .tooltip(|window, cx| Tooltip::new("点击放大").build(window, cx))
                    .on_click(cx.listener(move |this, _, window, cx| {
                        this.open_icon_viewer(&icon, title.clone(), window, cx);
                    }))
            })
            .into_any_element()
    }

    /// Shows one picture as large as the window allows.
    fn open_icon_viewer(
        &mut self,
        icon: &IconId,
        title: String,
        window: &mut Window,
        cx: &mut Context<Self>,
    ) {
        /// Enough pixels for the largest view on a high-DPI screen.
        const ENLARGED_PX: u32 = 800;
        let Some(icon) = self.icon(icon, cx) else {
            return;
        };
        let native = u32::from(icon.size(0).width).max(1);
        let factor = (ENLARGED_PX / native).max(4);
        let (Some(smooth), Some(sharp)) = (
            icons::enlarge(&icon, factor, false),
            icons::enlarge(&icon, factor, true),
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
            let times = (f32::from(room) / native as f32)
                .floor()
                .clamp(4., factor as f32);
            let side = px(native as f32 * times);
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
                                    img(if is_sharp {
                                        sharp.clone()
                                    } else {
                                        smooth.clone()
                                    })
                                    .size_full(),
                                ),
                        )
                        .child(
                            h_flex()
                                .w_full()
                                .justify_between()
                                .text_size(px(12.))
                                .text_color(pal.text_muted)
                                .child(format!("游戏原图 {native}×{native}，已放大 {times:.0} 倍"))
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

    fn render_catalog_detail(&self, pal: Palette, cx: &mut Context<Self>) -> AnyElement {
        let Some(ix) = self.selected_entity_idx else {
            return kit::empty_state(LucideIcon::MousePointerClick, "选中一条查看详情", None, pal)
                .into_any_element();
        };
        if self.catalog_tab == CatalogTab::Items {
            return match self.catalog.items.get(ix).cloned() {
                Some(it) => self.render_item_detail(it, pal, cx),
                None => div().into_any_element(),
            };
        }
        match self.entity_detail(ix, cx) {
            Some(detail) => self.render_entity_detail(detail, pal, cx),
            None => div().into_any_element(),
        }
    }

    /// Name, one quiet line, and the ID that copies itself on click.
    fn detail_heading(
        &self,
        icon: Option<AnyElement>,
        title: String,
        title_color: Hsla,
        subtitle: String,
        id: i32,
        pal: Palette,
        cx: &mut Context<Self>,
    ) -> impl IntoElement + use<> {
        h_flex()
            .w_full()
            .items_start()
            .gap(px(14.))
            .children(icon)
            .child(
                v_flex()
                    .flex_1()
                    .min_w_0()
                    .gap(px(4.))
                    .child(
                        div()
                            .w_full()
                            .text_size(px(16.))
                            .line_height(px(23.))
                            .font_semibold()
                            .text_color(title_color)
                            .child(title),
                    )
                    .when(!subtitle.is_empty(), |d| {
                        d.child(
                            div()
                                .w_full()
                                .text_size(px(12.5))
                                .line_height(px(18.))
                                .text_color(pal.text_muted)
                                .child(subtitle),
                        )
                    })
                    .child(
                        h_flex()
                            .id("detail-copy-id")
                            .role(Role::Button)
                            .aria_label("复制 ID")
                            .items_center()
                            .gap(px(5.))
                            .cursor_pointer()
                            .text_size(px(12.5))
                            .text_color(pal.text_dimmed)
                            .hover(move |s| s.text_color(pal.accent))
                            .tooltip(|window, cx| Tooltip::new("点击复制 ID").build(window, cx))
                            .on_click(cx.listener(move |this, _, window, cx| {
                                this.copy_text(id.to_string(), "ID", window, cx);
                            }))
                            .child(div().font(theme::mono_font()).child(format!("ID {id}")))
                            .child(Icon::new(LucideIcon::Copy).size(px(12.))),
                    ),
            )
    }

    fn render_item_detail(&self, it: GameItem, pal: Palette, cx: &mut Context<Self>) -> AnyElement {
        let icon = self.render_zoomable_icon(IconId::Item(it.icon_index), 54., &it.name, pal, cx);

        let args = self.makeitem_args(&it, cx);
        let options = self.catalog.option_count(&it);
        let option_label = match options {
            0 => "选项（这件没有）".to_string(),
            n => format!("选项（1–{n}）"),
        };
        // `CmdMakeItem` stops rolling the option as soon as one of the other values is given.
        let option_note = if options == 0 || args.option > 0 {
            None
        } else if !self.catalog.option_is_random(&it) {
            Some("这件装备不会自动带附加属性，想要就在“潜能和选项”里填一个选项。")
        } else if args.enchant > 0 || args.potential > 0 {
            Some("填了强化或潜能，指令就不再随机附加属性，请同时填一个选项。加入邮件不受影响。")
        } else {
            None
        };
        let command = makeitem_command(&it, args);
        let is_cash = matches!(it.bag_tab, BagTab::Cash(_) | BagTab::Companion);
        let can_enchant = Self::can_enchant(&it);
        let is_normal = it.bag_tab == BagTab::Normal;
        let for_mail = it.clone();

        // `/makeitem` hands out cash items as full stacks.
        let count_label = if is_cash && it.overlap_count > 1 {
            format!("数量（每份 {} 个）", it.overlap_count)
        } else {
            "数量".to_string()
        };

        let give = v_flex()
            .w_full()
            .gap(px(14.))
            .child(
                h_flex()
                    .w_full()
                    .items_center()
                    .justify_between()
                    .child(kit::section_title("发放", pal))
                    .child(
                        h_flex()
                            .items_center()
                            .gap(px(6.))
                            .text_size(px(12.5))
                            .text_color(pal.text_muted)
                            .child("放进背包")
                            .child(kit::pill(it.bag_tab.label(), pal.accent)),
                    ),
            )
            .child(
                h_flex()
                    .w_full()
                    .gap(px(12.))
                    .child(kit::field(
                        count_label,
                        NumberInput::new(&self.mk_count_input),
                        pal,
                    ))
                    .when(is_cash, |d| {
                        d.child(kit::field(
                            "天数（0 为永久）",
                            NumberInput::new(&self.mk_days_input),
                            pal,
                        ))
                    })
                    .when(can_enchant, |d| {
                        d.child(kit::field(
                            "强化",
                            NumberInput::new(&self.mk_enchant_input),
                            pal,
                        ))
                    }),
            )
            .when(is_normal && self.show_more_params, |d| {
                d.child(
                    h_flex()
                        .w_full()
                        .gap(px(12.))
                        .child(kit::field(
                            "潜能",
                            NumberInput::new(&self.mk_pot_input),
                            pal,
                        ))
                        .child(kit::field(
                            option_label,
                            NumberInput::new(&self.mk_opt_input),
                            pal,
                        )),
                )
            })
            .when_some(option_note, |d, text| {
                d.child(kit::note(text, pal.status_warn, pal))
            })
            .when(is_normal, |d| {
                d.child(
                    h_flex().child(
                        theme::row_button("give-more-params")
                            .link()
                            .h(px(22.))
                            .px(px(0.))
                            .label(if self.show_more_params {
                                "收起潜能和选项"
                            } else {
                                "设置潜能和选项"
                            })
                            .on_click(cx.listener(|this, _, _, cx| {
                                this.show_more_params = !this.show_more_params;
                                cx.notify();
                            })),
                    ),
                )
            })
            .child(kit::command_line(command.clone(), pal))
            .child(
                h_flex()
                    .w_full()
                    .gap(px(10.))
                    .child(
                        theme::action_button("detail-copy-cmd")
                            .primary()
                            .flex_1()
                            .icon(LucideIcon::Copy)
                            .label("复制指令")
                            .on_click(cx.listener(move |this, _, window, cx| {
                                this.copy_text(command.clone(), "刷物指令", window, cx);
                            })),
                    )
                    .child(
                        theme::action_button("detail-add-mail")
                            .outline()
                            .flex_1()
                            .icon(LucideIcon::Mail)
                            .label("加入邮件")
                            .on_click(cx.listener(move |this, _, window, cx| {
                                let args = this.makeitem_args(&for_mail, cx);
                                this.add_item_to_mail(&for_mail, args, window, cx);
                            })),
                    ),
            );

        kit::detail_body("item-detail-scroll")
            .child(self.detail_heading(
                Some(icon),
                it.name.clone(),
                theme::rank_color(it.rank, self.dark_mode),
                Self::item_subtitle(&it),
                it.id,
                pal,
                cx,
            ))
            .when(it.guild_placeholder, |d| {
                d.child(kit::note(
                    "这是公会技能的说明用物品，发到背包里没有任何效果。",
                    pal.status_warn,
                    pal,
                ))
            })
            .when(it.removed_at_login, |d| {
                d.child(kit::note(
                    "这是临时物品，角色重新登录后会被服务器删除。",
                    pal.status_warn,
                    pal,
                ))
            })
            .child(give)
            .when(!it.stats.is_empty(), |d| {
                d.child(Separator::horizontal())
                    .child(Self::render_stats("属性", &it.stats, pal))
            })
            .when(!it.description.is_empty(), |d| {
                d.child(Separator::horizontal()).child(Self::render_text(
                    "说明",
                    "copy-item-desc",
                    &it.description,
                    pal,
                    cx,
                ))
            })
            .child(Separator::horizontal())
            .child(self.render_item_more(&it, pal, cx))
            .into_any_element()
    }

    /// Shop record and table facts; folded away because they are rarely needed.
    fn render_item_more(
        &self,
        it: &GameItem,
        pal: Palette,
        cx: &mut Context<Self>,
    ) -> impl IntoElement + use<> {
        let open = self.show_item_more;
        let mut facts: Vec<(&'static str, String)> = vec![
            ("品质", rank_short(it.rank).to_string()),
            ("等级", format!("Lv.{}", it.level_limit)),
            ("职业", it.job_display.clone()),
            ("堆叠上限", it.overlap_count.to_string()),
        ];
        if it.is_cash {
            let state = if it.cash_on_sale {
                "在售"
            } else {
                "未在售"
            };
            facts.push(("商城", Self::join([state, &it.cash_tag])));
            let period = match it.cash_period {
                p if p > 0 => format!("{p} 天"),
                _ => "永久".to_string(),
            };
            if it.cash_price > 0 {
                facts.push(("售价", format!("{} 点券 / {period}", it.cash_price)));
            }
            facts.push((
                "上架日期",
                if it.release_date.is_empty() {
                    "未记录".to_string()
                } else {
                    it.release_date.clone()
                },
            ));
            if !it.limit_sale_window.is_empty() {
                facts.push(("限时售卖", it.limit_sale_window.clone()));
            }
            if it.cash_sn > 0 {
                facts.push(("商品 SN", it.cash_sn.to_string()));
            }
        }
        facts.push(("类型编号", it.item_type.to_string()));
        facts.push(("数据表", it.source_table.clone()));

        let info = it.cash_info.clone();
        v_flex()
            .w_full()
            .gap(px(12.))
            .child(
                h_flex()
                    .id("item-more-toggle")
                    .role(Role::Button)
                    .aria_label("更多信息")
                    .w_full()
                    .items_center()
                    .justify_between()
                    .cursor_pointer()
                    .on_click(cx.listener(|this, _, _, cx| {
                        this.show_item_more = !this.show_item_more;
                        cx.notify();
                    }))
                    .child(kit::section_title("更多信息", pal))
                    .child(
                        Icon::new(if open {
                            LucideIcon::ChevronDown
                        } else {
                            LucideIcon::ChevronRight
                        })
                        .size(px(16.))
                        .text_color(pal.text_dimmed),
                    ),
            )
            .when(open, |d| {
                d.children(facts.into_iter().map(|(k, v)| kit::fact(k, v, pal)))
                    .when(!info.is_empty(), |d| {
                        d.child(Self::render_text(
                            "商城说明",
                            "copy-cash-info",
                            &info,
                            pal,
                            cx,
                        ))
                    })
            })
    }

    fn render_stats(title: &'static str, stats: &[(String, String)], pal: Palette) -> Div {
        v_flex()
            .w_full()
            .gap(px(9.))
            .child(kit::section_title(title, pal))
            .children(
                stats
                    .iter()
                    .map(|(k, v)| kit::fact(k.clone(), v.clone(), pal)),
            )
    }

    fn render_text(
        title: &'static str,
        copy_id: &'static str,
        text: &str,
        pal: Palette,
        cx: &mut Context<Self>,
    ) -> Div {
        let payload = text.to_string();
        v_flex()
            .w_full()
            .gap(px(8.))
            .child(
                h_flex()
                    .items_center()
                    .justify_between()
                    .child(kit::section_title(title, pal))
                    .child(
                        theme::row_button(copy_id)
                            .ghost()
                            .h(px(24.))
                            .px(px(5.))
                            .icon(LucideIcon::Copy)
                            .tooltip("复制")
                            .on_click(cx.listener(move |this, _, window, cx| {
                                this.copy_text(payload.clone(), title, window, cx);
                            })),
                    ),
            )
            .child(
                v_flex()
                    .w_full()
                    .gap(px(4.))
                    .text_size(px(13.))
                    .line_height(px(20.))
                    .text_color(pal.text_muted)
                    .children(text.split('\n').map(|line| {
                        if line.trim().is_empty() {
                            div().h(px(4.))
                        } else {
                            div().w_full().child(line.to_string())
                        }
                    })),
            )
    }

    fn entity_detail(&self, ix: usize, cx: &App) -> Option<EntityDetail> {
        let cat = &self.catalog;
        let blank = EntityDetail {
            title: String::new(),
            subtitle: String::new(),
            id: 0,
            commands: Vec::new(),
            note: "",
            stats: Vec::new(),
            description: String::new(),
            facts: Vec::new(),
        };
        Some(match self.catalog_tab {
            CatalogTab::Items => return None,
            CatalogTab::Monsters => {
                let m = cat.monsters.get(ix)?;
                let count = Self::number(&self.mk_mob_count_input, 1, cx).max(1);
                EntityDetail {
                    title: m.name.clone(),
                    subtitle: format!("Lv.{}", m.level),
                    id: m.id,
                    commands: vec![("召唤", format!("/summonmob {} {count}", m.id))],
                    note: "只能在副本里用。",
                    facts: vec![
                        ("生命", m.hp.to_string()),
                        ("物理攻击", m.atk_phys.to_string()),
                        ("魔法攻击", m.atk_magic.to_string()),
                        ("物理防御", m.def_phys.to_string()),
                        ("魔法防御", m.def_magic.to_string()),
                        (
                            "AI 脚本",
                            if m.custom_ai.is_empty() {
                                "默认".to_string()
                            } else {
                                m.custom_ai.clone()
                            },
                        ),
                        ("数据表", m.source_table.clone()),
                    ],
                    ..blank
                }
            }
            CatalogTab::Maps => {
                let m = cat.maps.get(ix)?;
                EntityDetail {
                    title: m.name.clone(),
                    subtitle: map_type_name(m.map_type).to_string(),
                    id: m.id,
                    commands: vec![("传送", format!("/go {}", m.id))],
                    facts: vec![
                        ("子类型", m.map_sub_type.to_string()),
                        ("场景标识", m.tool_name.clone()),
                    ],
                    ..blank
                }
            }
            CatalogTab::Skills => {
                let s = cat.skills.get(ix)?;
                let player_skill = s.source_table.starts_with("skilltable_character");
                EntityDetail {
                    title: s.name.clone(),
                    subtitle: s.job_display.clone(),
                    id: s.id,
                    commands: if player_skill {
                        vec![("学会技能", format!("/addskill {}", s.id))]
                    } else {
                        Vec::new()
                    },
                    note: if player_skill {
                        "账号权限要 99 级，在主城里用。"
                    } else {
                        ""
                    },
                    facts: vec![
                        ("最高等级", s.max_level.to_string()),
                        ("元素", element_name(s.element).to_string()),
                        ("标识", s.static_name.clone()),
                        ("数据表", s.source_table.clone()),
                    ],
                    ..blank
                }
            }
            CatalogTab::Npcs => {
                let n = cat.npcs.get(ix)?;
                EntityDetail {
                    title: n.name.clone(),
                    subtitle: n.function_desc.clone(),
                    id: n.id,
                    facts: vec![
                        ("对话文件", n.talk_file.clone()),
                        ("脚本文件", n.script_file.clone()),
                    ],
                    ..blank
                }
            }
            CatalogTab::Jobs => {
                let j = cat.jobs.get(ix)?;
                EntityDetail {
                    title: j.name.clone(),
                    subtitle: j.english_name.clone(),
                    id: j.id,
                    commands: if j.parent_job > 0 {
                        vec![("转职", format!("/setjob {}", j.id))]
                    } else {
                        Vec::new()
                    },
                    note: "账号权限要 99 级。只能从当前职业往前转一阶，技能会重置。",
                    facts: vec![
                        ("基础职业", class_name(j.base_class).to_string()),
                        ("阶段", job_tier_name(j.job_tier).to_string()),
                        (
                            "前置职业",
                            cat.jobs
                                .iter()
                                .find(|p| p.id == j.parent_job)
                                .map(|p| format!("{}（{}）", p.name, p.id))
                                .unwrap_or_default(),
                        ),
                        (
                            "状态",
                            if j.service { "已开放" } else { "未开放" }.to_string(),
                        ),
                    ],
                    ..blank
                }
            }
            CatalogTab::Titles => {
                let t = cat.titles.get(ix)?;
                EntityDetail {
                    title: t.name.clone(),
                    subtitle: format!("需要 Lv.{}", t.level_limit),
                    id: t.id,
                    commands: vec![("获得称号", format!("/settitle {}", t.id))],
                    note: "账号权限要 99 级。",
                    stats: t.stats.clone(),
                    description: t.description.clone(),
                    ..blank
                }
            }
            CatalogTab::Quests => {
                let q = cat.quests.get(ix)?;
                EntityDetail {
                    title: q.name.clone(),
                    subtitle: format!("Lv.{} · {}", q.level, quest_type_name(q.quest_type)),
                    id: q.id,
                    commands: vec![
                        (
                            "完成任务（99 级）",
                            format!("/completequest {} 1 0 0", q.id),
                        ),
                        (
                            "完成任务（10、20、30 级）",
                            format!("/setquest {} 1 0", q.id),
                        ),
                        (
                            "删除进行中任务",
                            format!("/delquest {}", q.id),
                        ),
                    ],
                    facts: vec![
                        ("可重复", if q.repeatable { "是" } else { "否" }.to_string()),
                        ("地图 ID", q.map_id.to_string()),
                        ("脚本文件", q.talk_file.clone()),
                    ],
                    ..blank
                }
            }
        })
    }

    fn render_entity_detail(
        &self,
        d: EntityDetail,
        pal: Palette,
        cx: &mut Context<Self>,
    ) -> AnyElement {
        let is_monster = self.catalog_tab == CatalogTab::Monsters;
        let entry = self.selected_entity_idx.unwrap_or(usize::MAX);
        let (icon, side) = match self.catalog_tab {
            CatalogTab::Skills => (
                self.catalog.skills.get(entry).and_then(|s| s.icon.clone()),
                54.,
            ),
            CatalogTab::Jobs => (
                self.catalog.jobs.get(entry).and_then(|j| j.icon.clone()),
                54.,
            ),
            CatalogTab::Npcs => (self.catalog.npcs.get(entry).map(|n| n.icon()), 84.),
            _ => (None, 0.),
        };
        // The list already shows the blank symbol; here only a real picture earns its space.
        let icon = icon
            .filter(|icon| self.icon(icon, cx).is_some())
            .map(|icon| self.render_zoomable_icon(icon, side, &d.title, pal, cx));
        kit::detail_body("entity-detail-scroll")
            .child(self.detail_heading(icon, d.title, pal.text, d.subtitle, d.id, pal, cx))
            .when(!d.commands.is_empty(), |body| {
                let several = d.commands.len() > 1;
                body.child(
                    v_flex()
                        .w_full()
                        .gap(px(14.))
                        .when(is_monster, |v| {
                            v.child(h_flex().w_full().child(kit::field(
                                "数量",
                                NumberInput::new(&self.mk_mob_count_input),
                                pal,
                            )))
                        })
                        .children(d.commands.into_iter().enumerate().map(
                            |(ix, (label, command))| {
                                v_flex()
                                    .w_full()
                                    .gap(px(10.))
                                    .when(several, |v| v.child(kit::section_title(label, pal)))
                                    .child(kit::command_line(command.clone(), pal))
                                    .child(
                                        theme::action_button(("entity-copy-cmd", ix))
                                            .map(
                                                |b| if ix == 0 { b.primary() } else { b.outline() },
                                            )
                                            .w_full()
                                            .icon(LucideIcon::Copy)
                                            .label("复制指令")
                                            .on_click(cx.listener(move |this, _, window, cx| {
                                                this.copy_text(command.clone(), label, window, cx);
                                            })),
                                    )
                            },
                        ))
                        .when(!d.note.is_empty(), |v| {
                            v.child(
                                div()
                                    .text_size(px(12.5))
                                    .line_height(px(19.))
                                    .text_color(pal.text_muted)
                                    .child(d.note),
                            )
                        }),
                )
            })
            .when(!d.stats.is_empty(), |body| {
                body.child(Separator::horizontal())
                    .child(Self::render_stats("属性", &d.stats, pal))
            })
            .when(!d.description.is_empty(), |body| {
                body.child(Separator::horizontal()).child(Self::render_text(
                    "说明",
                    "copy-entity-desc",
                    &d.description,
                    pal,
                    cx,
                ))
            })
            .when(!d.facts.is_empty(), |body| {
                body.child(Separator::horizontal()).child(
                    v_flex().w_full().gap(px(10.)).children(
                        d.facts
                            .into_iter()
                            .filter(|(_, v)| !v.is_empty())
                            .map(|(k, v)| kit::fact(k, v, pal)),
                    ),
                )
            })
            .into_any_element()
    }
}
