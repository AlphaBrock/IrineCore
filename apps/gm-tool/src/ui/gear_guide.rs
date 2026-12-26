//! Gear guide: pick a job and a level range, see what to wear, and hand out any piece from the panel
//! on the right. The page itself shows pictures and short tags; longer texts sit in tooltips and in
//! the panel, which explains the open stage until a piece is picked.

use super::{FontWeightExt, GmStudioApp, kit};
use crate::gear_guide::{Choice, Entry, Group, Guide, Item, Job, SetWay, Stage, WayKind};
use crate::icons::IconId;
use crate::theme::{self, Palette};
use gpui_kit::assets::IconName as LucideIcon;
use gpui_kit::component::{
    Icon, Selectable, Sizable,
    button::{Button, ButtonVariants as _},
    h_flex,
    separator::Separator,
    tab::{Tab, TabBar},
    tooltip::Tooltip,
    v_flex,
};
use gpui_kit::prelude::FluentBuilder as _;
use gpui_kit::*;

/// From this window width on, the pieces stand as large tiles.
const LARGE_TILES_FROM: f32 = 1280.;
/// Dungeons shown per set before the rest moves into a "+n" tag.
const DUNGEONS_SHOWN: usize = 3;

/// What is open on the page.
#[derive(Default)]
pub struct GuideView {
    job: usize,
    stage: usize,
    /// Choice opened in each group; `None` is the one the guide recommends.
    choices: [Option<usize>; 3],
    item: Option<i32>,
    /// Advice folded open in the panel; `None` is the first one.
    advice: Option<usize>,
}

impl GuideView {
    fn open(&mut self, job: usize, stage: usize) {
        *self = Self {
            job,
            stage,
            ..Self::default()
        };
    }
}

fn way_icon(kind: WayKind) -> LucideIcon {
    match kind {
        WayKind::Dungeon => LucideIcon::Castle,
        WayKind::Field => LucideIcon::Skull,
        WayKind::Quest => LucideIcon::ScrollText,
        WayKind::Shop => LucideIcon::Coins,
        WayKind::Craft => LucideIcon::Hammer,
    }
}

/// Tooltip with wrapped lines.
pub(super) fn text_tip(text: String) -> impl Fn(&mut Window, &mut App) -> AnyView {
    move |window, cx| {
        let text = text.clone();
        Tooltip::element(move |_, _| {
            v_flex()
                .max_w(px(320.))
                .gap(px(4.))
                .py(px(3.))
                .text_size(px(12.5))
                .line_height(px(19.))
                .children(text.split('\n').map(|line| div().child(line.to_string())))
        })
        .build(window, cx)
    }
}

impl GmStudioApp {
    pub fn render_gear_guide(
        &self,
        pal: Palette,
        window: &mut Window,
        cx: &mut Context<Self>,
    ) -> impl IntoElement {
        let guide = Guide::get();
        let view = &self.guide_view;
        let job = &guide.jobs[view.job];
        let stage = &job.stages[view.stage];
        let large = window.viewport_size().width >= px(LARGE_TILES_FROM);

        let body = div()
            // One scroll position per job and stage.
            .id(("guide-scroll", view.job * 100 + view.stage))
            .flex_1()
            .min_h_0()
            .w_full()
            .overflow_y_scroll()
            .child(
                v_flex().w_full().gap(px(14.)).pb(px(12.)).children(
                    stage
                        .groups
                        .iter()
                        .enumerate()
                        .map(|(ix, group)| self.render_guide_group(ix, group, large, pal, cx)),
                ),
            );

        let left = v_flex()
            .size_full()
            .min_h_0()
            .gap(px(16.))
            .child(self.render_guide_jobs(guide, job, pal, cx))
            .child(self.render_guide_route(guide, job, pal, cx))
            .child(body);

        kit::split_page(
            left,
            self.render_guide_panel(guide, job, stage, pal, cx),
            pal,
        )
    }

    fn job_icon(&self, job: &Job) -> Option<IconId> {
        let row = self.catalog.jobs.iter().find(|j| j.id == job.id)?;
        row.icon.clone()
    }

    /// Classes as tabs, and the second jobs of the open class below them.
    fn render_guide_jobs(
        &self,
        guide: &'static Guide,
        current: &'static Job,
        pal: Palette,
        cx: &mut Context<Self>,
    ) -> impl IntoElement + use<> {
        let classes = guide.classes();
        let open = classes.iter().position(|c| *c == current.class);
        let mut tabs = TabBar::new("guide-classes")
            .segmented()
            .selected_index(open.unwrap_or(0))
            .on_click(cx.listener(|this, ix: &usize, _, cx| {
                let guide = Guide::get();
                let class = guide.classes().get(*ix).copied();
                if let Some(job) = guide.jobs.iter().position(|j| Some(&*j.class) == class) {
                    this.guide_view.open(job, this.guide_view.stage);
                    cx.notify();
                }
            }));
        for class in classes {
            tabs = tabs.child(Tab::new().label(class));
        }

        let mut jobs: Vec<AnyElement> = Vec::new();
        for (ix, job) in guide.jobs.iter().enumerate() {
            if job.class != current.class {
                continue;
            }
            let active = job.id == current.id;
            let icon = self.job_icon(job);
            jobs.push(
                h_flex()
                    .id(("guide-job", ix))
                    .role(Role::Button)
                    .aria_label(job.name.as_str())
                    .flex_1()
                    .min_w_0()
                    .h(px(42.))
                    .px(px(8.))
                    .gap(px(7.))
                    .items_center()
                    .justify_center()
                    .cursor_pointer()
                    .rounded(px(10.))
                    .border_1()
                    .border_color(if active { pal.accent } else { pal.border })
                    .bg(if active {
                        pal.accent_soft
                    } else {
                        pal.card_surface
                    })
                    .when(!active, |d| d.hover(move |s| s.bg(pal.hover_bg)))
                    .on_click(cx.listener(move |this, _, _, cx| {
                        this.guide_view.open(ix, this.guide_view.stage);
                        cx.notify();
                    }))
                    .child(self.render_icon(icon.as_ref(), LucideIcon::Shield, 26., pal, cx))
                    .child(
                        div()
                            .min_w_0()
                            .truncate()
                            .text_size(px(13.))
                            .font_medium()
                            .text_color(pal.text)
                            .child(job.name.as_str()),
                    )
                    .into_any_element(),
            );
        }

        v_flex()
            .w_full()
            .flex_none()
            .gap(px(12.))
            .child(h_flex().w_full().child(tabs))
            .child(h_flex().w_full().gap(px(8.)).children(jobs))
    }

    /// The whole way from level 1 to 60 as one line: each stop shows the weapon and the set.
    fn render_guide_route(
        &self,
        guide: &'static Guide,
        job: &'static Job,
        pal: Palette,
        cx: &mut Context<Self>,
    ) -> impl IntoElement + use<> {
        let last = guide.stages.len() - 1;
        let mut stops: Vec<AnyElement> = Vec::new();
        for (ix, name) in guide.stages.iter().enumerate() {
            let active = ix == self.guide_view.stage;
            let gear = &job.stages[ix].groups[0];
            let set = &gear.choices[gear.start];
            let title = set.short_title();
            let title = title.split(' ').next().unwrap_or_default().to_string();
            let icon = set
                .items
                .first()
                .and_then(|entry| self.guide_icon(entry.id, guide.items.get(&entry.id)?));
            let line = |shown: bool| div().flex_1().h(px(2.)).when(shown, |d| d.bg(pal.border));
            stops.push(
                v_flex()
                    .id(("guide-stage", ix))
                    .role(Role::Button)
                    .aria_label(name.as_str())
                    .flex_1()
                    .min_w_0()
                    .items_center()
                    .gap(px(5.))
                    .cursor_pointer()
                    .on_click(cx.listener(move |this, _, _, cx| {
                        this.guide_view.open(this.guide_view.job, ix);
                        cx.notify();
                    }))
                    .child(
                        h_flex()
                            .w_full()
                            .items_center()
                            .child(line(ix > 0))
                            .child(
                                div()
                                    .flex_none()
                                    .p(px(2.))
                                    .rounded(px(11.))
                                    .border_2()
                                    .border_color(if active {
                                        pal.accent
                                    } else {
                                        transparent_black()
                                    })
                                    .when(!active, |d| d.hover(move |s| s.border_color(pal.border)))
                                    .child(self.render_icon(
                                        icon.as_ref(),
                                        LucideIcon::Sword,
                                        36.,
                                        pal,
                                        cx,
                                    )),
                            )
                            .child(line(ix < last)),
                    )
                    .child(
                        div()
                            .text_size(px(12.5))
                            .font_semibold()
                            .text_color(if active { pal.accent } else { pal.text })
                            .child(name.as_str()),
                    )
                    .child(
                        div()
                            .max_w_full()
                            .truncate()
                            .text_size(px(11.5))
                            .text_color(pal.text_dimmed)
                            .child(title),
                    )
                    .into_any_element(),
            );
        }
        h_flex().w_full().flex_none().items_start().children(stops)
    }

    /// Card of gear, accessories or crests.
    fn render_guide_group(
        &self,
        ix: usize,
        group: &'static Group,
        large: bool,
        pal: Palette,
        cx: &mut Context<Self>,
    ) -> impl IntoElement + use<> {
        let open = self.guide_view.choices[ix].unwrap_or(group.start);
        let hint: Vec<&str> = [group.tip.as_str(), group.foot.as_str()]
            .into_iter()
            .filter(|text| !text.is_empty())
            .collect();
        let hint = hint.join("\n");

        let title = h_flex()
            .flex_none()
            .h(px(28.))
            .items_center()
            .gap(px(6.))
            .child(
                div()
                    .text_size(px(15.))
                    .font_semibold()
                    .text_color(pal.text)
                    .child(group.title.as_str()),
            )
            .when(!hint.is_empty(), |d| {
                d.child(
                    div()
                        .id(("guide-hint", ix))
                        .p(px(3.))
                        .tooltip(text_tip(hint))
                        .child(
                            Icon::new(LucideIcon::Info)
                                .size(px(14.))
                                .text_color(pal.text_dimmed),
                        ),
                )
            });

        let switch = h_flex()
            .flex_1()
            .min_w_0()
            .flex_wrap()
            .justify_end()
            .gap(px(6.))
            .children(group.choices.iter().enumerate().map(|(n, choice)| {
                theme::row_button(("guide-choice", ix * 100 + n))
                    .outline()
                    .selected(n == open)
                    .label(choice.short_title())
                    .on_click(cx.listener(move |this, _, _, cx| {
                        this.guide_view.choices[ix] = Some(n);
                        cx.notify();
                    }))
            }));

        let mut sets: Vec<AnyElement> = Vec::new();
        for (n, choice) in group.choices.iter().enumerate() {
            if !group.all && n != open {
                continue;
            }
            let split = !sets.is_empty();
            let named = group.all && group.choices.len() > 1;
            sets.push(
                h_flex()
                    .w_full()
                    .items_start()
                    .gap(px(12.))
                    .when(split, |d| {
                        d.pt(px(12.)).border_t_1().border_color(pal.subtle_border)
                    })
                    .when(named, |d| {
                        let name = choice.title.trim_end_matches("纹章");
                        d.child(
                            div()
                                .w(px(30.))
                                .flex_none()
                                .pt(px(8.))
                                .text_size(px(12.))
                                .line_height(px(17.))
                                .text_color(pal.text_dimmed)
                                .child(if name == "特殊技能" {
                                    "特殊"
                                } else {
                                    name
                                }),
                        )
                    })
                    .child(self.render_guide_set(ix * 100 + n, choice, large, pal, cx))
                    .into_any_element(),
            );
        }

        theme::surface_card(pal, cx)
            .w_full()
            .px(px(16.))
            .py(px(14.))
            .gap(px(12.))
            .child(
                h_flex()
                    .w_full()
                    .items_start()
                    .gap(px(16.))
                    .child(title)
                    .when(!group.all && group.choices.len() > 1, |d| d.child(switch)),
            )
            .children(sets)
    }

    /// One set: its pieces as tiles, where they come from, and what the set adds.
    fn render_guide_set(
        &self,
        key: usize,
        choice: &'static Choice,
        large: bool,
        pal: Palette,
        cx: &mut Context<Self>,
    ) -> impl IntoElement + use<> {
        let guide = Guide::get();
        let mut tiles: Vec<AnyElement> = Vec::new();
        for entry in &choice.items {
            if let Some(item) = guide.items.get(&entry.id) {
                tiles.push(self.render_guide_tile(entry, item, large, pal, cx));
            }
        }
        let effects = choice.effects.iter().map(|(pieces, text)| {
            h_flex()
                .items_center()
                .gap(px(6.))
                .text_size(px(12.))
                .child(
                    h_flex()
                        .size(px(17.))
                        .flex_none()
                        .items_center()
                        .justify_center()
                        .rounded_full()
                        .bg(pal.accent_soft)
                        .text_size(px(11.))
                        .font_semibold()
                        .text_color(pal.accent)
                        .child(pieces.to_string()),
                )
                .child(div().text_color(pal.text_muted).child(text.as_str()))
        });
        // A short row of tiles leaves room for the rest on its right.
        let beside = large && tiles.len() <= 4;
        let inset = if large { -7. } else { -2. };
        let pieces = h_flex()
            .flex_wrap()
            .items_start()
            .gap(px(6.))
            .mx(px(inset))
            .children(tiles);
        let about = v_flex()
            .gap(px(12.))
            .child(Self::render_ways(key, choice.ways(guide), pal))
            .when(!choice.effects.is_empty(), |d| {
                d.child(
                    h_flex()
                        .w_full()
                        .flex_wrap()
                        .gap_x(px(16.))
                        .gap_y(px(7.))
                        .children(effects),
                )
            });
        if beside {
            h_flex()
                .flex_1()
                .min_w_0()
                .items_start()
                .gap(px(28.))
                .child(pieces.w(px(4. * 80.)).flex_none())
                .child(about.flex_1().min_w_0().pt(px(8.)))
        } else {
            v_flex()
                .flex_1()
                .min_w_0()
                .gap(px(10.))
                .child(pieces)
                .child(about.w_full())
        }
    }

    /// Places as tags; a tag with more to say has a tooltip.
    fn render_ways(key: usize, ways: Vec<SetWay>, pal: Palette) -> impl IntoElement + use<> {
        let (mut dungeons, others): (Vec<_>, Vec<_>) = ways
            .into_iter()
            .partition(|way| way.kind == WayKind::Dungeon);
        let hidden = if dungeons.len() > DUNGEONS_SHOWN + 1 {
            dungeons.split_off(DUNGEONS_SHOWN)
        } else {
            Vec::new()
        };
        let tag = |n: usize, icon: Option<LucideIcon>, label: String, note: String| {
            h_flex()
                .id(("guide-way", key * 100 + n))
                .h(px(24.))
                .px(px(9.))
                .gap(px(5.))
                .items_center()
                .rounded(px(7.))
                .bg(pal.muted_surface)
                .text_size(px(12.))
                .text_color(pal.text_muted)
                .children(icon.map(|icon| {
                    Icon::new(icon)
                        .size(px(13.))
                        .flex_none()
                        .text_color(pal.text_dimmed)
                }))
                .child(label)
                .when(!note.is_empty(), |d| d.tooltip(text_tip(note)))
        };
        let more = (!hidden.is_empty()).then(|| {
            let lines: Vec<String> = hidden
                .iter()
                .map(|way| match way.note.is_empty() {
                    true => way.label.clone(),
                    false => format!("{}（{}）", way.label, way.note.replace('\n', "；")),
                })
                .collect();
            tag(99, None, format!("+{}", hidden.len()), lines.join("\n"))
        });
        let known =
            |(n, way): (usize, SetWay)| tag(n, Some(way_icon(way.kind)), way.label, way.note);
        h_flex()
            .w_full()
            .flex_wrap()
            .gap(px(6.))
            .children(dungeons.into_iter().enumerate().map(known))
            .children(more)
            .children((50..).zip(others).map(known))
    }

    fn guide_icon(&self, id: i32, item: &Item) -> Option<IconId> {
        item.skill_icon
            .map(IconId::Skill)
            .or_else(|| self.item_by_id(id).map(|it| IconId::Item(it.icon_index)))
    }

    /// One piece: picture with a border in its rank colour. Hover for a summary, click for the panel.
    fn render_guide_tile(
        &self,
        entry: &'static Entry,
        item: &'static Item,
        large: bool,
        pal: Palette,
        cx: &mut Context<Self>,
    ) -> AnyElement {
        let id = entry.id;
        let (width, side) = if large { (74., 52.) } else { (54., 42.) };
        let rank = self.item_by_id(id).map_or(pal.text_muted, |it| {
            theme::rank_color(it.rank, self.dark_mode)
        });
        let icon = self.guide_icon(id, item);
        let selected = self.guide_view.item == Some(id);
        let name = entry.short_name(item);
        let label = if entry.alt {
            format!("或 {name}")
        } else {
            name.to_string()
        };
        let picture = div()
            .relative()
            .p(px(2.))
            .rounded(px(11.))
            .border_2()
            .border_color(if selected {
                pal.accent
            } else {
                rank.opacity(0.45)
            })
            .child(self.render_icon(icon.as_ref(), LucideIcon::Package, side, pal, cx))
            .children(entry.count.map(|count| {
                div()
                    .absolute()
                    .right(px(-5.))
                    .bottom(px(-4.))
                    .px(px(5.))
                    .rounded_full()
                    .bg(pal.text)
                    .text_size(px(10.5))
                    .font_semibold()
                    .text_color(pal.card_surface)
                    .child(format!("×{count}"))
            }));
        v_flex()
            .id(("guide-item", id as usize))
            .role(Role::Button)
            .aria_label(item.name.as_str())
            .w(px(width))
            .flex_none()
            .py(px(4.))
            .gap(px(6.))
            .items_center()
            .cursor_pointer()
            .rounded(px(10.))
            .hover(move |s| s.bg(pal.hover_bg))
            .on_click(cx.listener(move |this, _, _, cx| {
                let view = &mut this.guide_view;
                view.item = (view.item != Some(id)).then_some(id);
                cx.notify();
            }))
            .tooltip(move |window, cx| {
                Tooltip::element(move |_, _| Self::guide_item_tip(item, rank, pal))
                    .build(window, cx)
            })
            .child(picture)
            .child(
                div()
                    .max_w_full()
                    .truncate()
                    .text_size(px(12.))
                    .text_color(if selected { pal.accent } else { pal.text_muted })
                    .child(label),
            )
            .into_any_element()
    }

    fn guide_item_tip(item: &'static Item, rank: Hsla, pal: Palette) -> Div {
        let ways = item.ways().into_iter().map(|way| {
            h_flex()
                .items_center()
                .gap(px(6.))
                .child(
                    Icon::new(way_icon(way.kind))
                        .size(px(13.))
                        .flex_none()
                        .text_color(pal.text_dimmed),
                )
                .child(if matches!(way.kind, WayKind::Quest | WayKind::Shop) {
                    way.detail
                } else {
                    way.label
                })
        });
        v_flex()
            .max_w(px(420.))
            .py(px(4.))
            .gap(px(5.))
            .text_size(px(12.5))
            .text_color(pal.text_muted)
            .child(
                div()
                    .text_size(px(13.5))
                    .font_semibold()
                    .text_color(rank)
                    .child(item.name.as_str()),
            )
            .when(!item.effect.is_empty(), |d| {
                d.child(div().text_color(pal.text).child(item.effect.as_str()))
            })
            .children(ways)
    }

    /// Right side: the picked piece, or what to know about the open stage.
    fn render_guide_panel(
        &self,
        guide: &'static Guide,
        job: &'static Job,
        stage: &'static Stage,
        pal: Palette,
        cx: &mut Context<Self>,
    ) -> AnyElement {
        let picked = self.guide_view.item;
        let Some((id, item)) = picked.and_then(|id| Some((id, guide.items.get(&id)?))) else {
            return self.render_guide_advice(job, stage, pal, cx);
        };
        let detail = match self.item_by_id(id).cloned() {
            Some(it) => self.render_item_detail(it, pal, cx),
            // Without game data the guide itself still works.
            None => kit::detail_body("guide-detail-scroll")
                .child(
                    div()
                        .text_size(px(16.))
                        .font_semibold()
                        .text_color(pal.text)
                        .child(item.name.as_str()),
                )
                .child(kit::fact("ID", id.to_string(), pal))
                .children(Self::render_item_source(id, pal))
                .into_any_element(),
        };
        v_flex()
            .size_full()
            .min_h_0()
            .child(
                h_flex().w_full().flex_none().px(px(12.)).pt(px(10.)).child(
                    Button::new("guide-back")
                        .ghost()
                        .small()
                        .icon(LucideIcon::ArrowLeft)
                        .label("阶段要点")
                        .on_click(cx.listener(|this, _, _, cx| {
                            this.guide_view.item = None;
                            cx.notify();
                        })),
                ),
            )
            .child(v_flex().flex_1().min_h_0().w_full().child(detail))
            .into_any_element()
    }

    /// Job in short, and the advice of the stage as a list that opens one entry at a time.
    fn render_guide_advice(
        &self,
        job: &'static Job,
        stage: &'static Stage,
        pal: Palette,
        cx: &mut Context<Self>,
    ) -> AnyElement {
        let icon = self.job_icon(job);
        let mut traits = vec![
            job.stat.clone(),
            if job.magic { "魔法" } else { "物理" }.to_string(),
        ];
        if !job.element.is_empty() {
            traits.push(format!("{}属性", job.element));
        }
        let open = self.guide_view.advice.unwrap_or(0);
        let mut facts: Vec<(&'static str, &'static str)> = stage
            .facts
            .iter()
            .map(|(name, text)| (name.as_str(), text.as_str()))
            .collect();
        if !job.note.is_empty() {
            facts.push(("职业提示", job.note.as_str()));
        }
        let rows = facts.into_iter().enumerate().map(|(ix, (name, text))| {
            let shown = ix == open;
            v_flex()
                .id(("guide-advice", ix))
                .role(Role::Button)
                .aria_label(name)
                .w_full()
                .py(px(12.))
                .gap(px(6.))
                .border_t_1()
                .border_color(pal.subtle_border)
                .cursor_pointer()
                .on_click(cx.listener(move |this, _, _, cx| {
                    // A number past the end leaves every entry folded.
                    this.guide_view.advice = Some(if shown { usize::MAX } else { ix });
                    cx.notify();
                }))
                .child(
                    h_flex()
                        .w_full()
                        .items_center()
                        .justify_between()
                        .child(
                            div()
                                .text_size(px(13.5))
                                .font_medium()
                                .text_color(pal.text)
                                .child(name),
                        )
                        .child(
                            Icon::new(if shown {
                                LucideIcon::ChevronDown
                            } else {
                                LucideIcon::ChevronRight
                            })
                            .size(px(15.))
                            .text_color(pal.text_dimmed),
                        ),
                )
                .when(shown, |d| {
                    d.child(
                        div()
                            .w_full()
                            .text_size(px(12.5))
                            .line_height(px(20.))
                            .text_color(pal.text_muted)
                            .child(text),
                    )
                })
                .into_any_element()
        });
        let rows: Vec<AnyElement> = rows.collect();

        kit::detail_body("guide-advice-scroll")
            .child(
                h_flex()
                    .w_full()
                    .items_center()
                    .gap(px(12.))
                    .child(self.render_icon(icon.as_ref(), LucideIcon::Shield, 46., pal, cx))
                    .child(kit::row_text(
                        job.name.as_str(),
                        pal.text,
                        format!("{} · {} + {}", job.first_job, job.weapon, job.sub),
                        pal,
                    )),
            )
            .child(
                h_flex()
                    .w_full()
                    .flex_wrap()
                    .gap(px(6.))
                    .children(traits.into_iter().map(|t| kit::pill(t, pal.accent))),
            )
            .child(
                v_flex()
                    .w_full()
                    .gap(px(3.))
                    .child(
                        div()
                            .text_size(px(12.))
                            .text_color(pal.text_dimmed)
                            .child(stage.level.as_str()),
                    )
                    .child(
                        div()
                            .text_size(px(16.))
                            .font_semibold()
                            .text_color(pal.text)
                            .child(stage.title.as_str()),
                    ),
            )
            .child(v_flex().w_full().children(rows))
            .into_any_element()
    }

    /// How players get an item, for items that the gear guide knows.
    pub(super) fn render_item_source(id: i32, pal: Palette) -> Option<Div> {
        let item = Guide::get().items.get(&id)?;
        let line = |text: &str| div().w_full().child(text.to_string());
        let block = |title: &'static str, lines: Vec<Div>| {
            v_flex()
                .w_full()
                .gap(px(6.))
                .child(kit::section_title(title, pal))
                .child(
                    v_flex()
                        .w_full()
                        .gap(px(4.))
                        .text_size(px(13.))
                        .line_height(px(20.))
                        .text_color(pal.text_muted)
                        .children(lines),
                )
        };
        Some(
            v_flex()
                .w_full()
                .gap(px(16.))
                .child(Separator::horizontal())
                .child(block("怎么拿", item.source.split('；').map(line).collect()))
                .when(!item.recipe.is_empty(), |d| {
                    d.child(block("制作材料", vec![line(&item.recipe)]))
                }),
        )
    }
}
