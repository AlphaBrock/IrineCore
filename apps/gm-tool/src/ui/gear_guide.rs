//! Gear guide: pick a job and a level range, see what to wear, and hand out any piece from the panel
//! on the right.

use super::{FontWeightExt, GmStudioApp, kit};
use crate::gear_guide::{Choice, Entry, Group, Guide, Item, Job, Stage};
use crate::icons::IconId;
use crate::theme::{self, Palette};
use gpui_kit::assets::IconName as LucideIcon;
use gpui_kit::component::{
    Selectable, h_flex,
    separator::Separator,
    tab::{Tab, TabBar},
    v_flex,
};
use gpui_kit::prelude::FluentBuilder as _;
use gpui_kit::*;

/// From this window width on, pieces stand in two columns and jobs show their badge.
const TWO_COLUMNS_FROM: f32 = 1280.;

/// What is open on the page.
#[derive(Default)]
pub struct GuideView {
    job: usize,
    stage: usize,
    /// Choice opened in each group; `None` is the one the guide recommends.
    choices: [Option<usize>; 3],
    item: Option<i32>,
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
        let two_columns = window.viewport_size().width >= px(TWO_COLUMNS_FROM);

        let mut stages = TabBar::new("guide-stages")
            .segmented()
            .selected_index(view.stage)
            .on_click(cx.listener(|this, ix: &usize, _, cx| {
                this.guide_view.open(this.guide_view.job, *ix);
                cx.notify();
            }));
        for name in &guide.stages {
            stages = stages.child(Tab::new().label(name.as_str()));
        }

        let body = div()
            // One scroll position per job and stage.
            .id(("guide-scroll", view.job * 100 + view.stage))
            .flex_1()
            .min_h_0()
            .w_full()
            .overflow_y_scroll()
            .child(
                v_flex()
                    .w_full()
                    .gap(px(26.))
                    .pb(px(12.))
                    .child(Self::render_guide_summary(job, stage, pal, cx))
                    .children(stage.groups.iter().enumerate().map(|(ix, group)| {
                        self.render_guide_group(ix, group, two_columns, pal, cx)
                    })),
            );

        let left = v_flex()
            .size_full()
            .min_h_0()
            .gap(px(14.))
            .child(self.render_guide_jobs(guide, job, two_columns, pal, cx))
            .child(h_flex().w_full().child(stages))
            .child(body);

        kit::split_page(left, self.render_guide_detail(guide, pal, cx), pal)
    }

    /// Classes as tabs, and the second jobs of the open class below them.
    fn render_guide_jobs(
        &self,
        guide: &'static Guide,
        current: &'static Job,
        with_icons: bool,
        pal: Palette,
        cx: &mut Context<Self>,
    ) -> impl IntoElement + use<> {
        let classes = guide.classes();
        let mut tabs = TabBar::new("guide-classes")
            .segmented()
            .selected_index(
                classes
                    .iter()
                    .position(|c| *c == current.class)
                    .unwrap_or(0),
            )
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

        let jobs: Vec<AnyElement> =
            guide
                .jobs
                .iter()
                .enumerate()
                .filter(|(_, job)| job.class == current.class)
                .map(|(ix, job)| {
                    let active = job.id == current.id;
                    let icon = self
                        .catalog
                        .jobs
                        .iter()
                        .find(|j| j.id == job.id)
                        .and_then(|j| j.icon.clone());
                    h_flex()
                        .id(("guide-job", ix))
                        .role(Role::Button)
                        .aria_label(job.name.as_str())
                        .flex_1()
                        .min_w_0()
                        .h(px(54.))
                        .px(px(10.))
                        .gap(px(10.))
                        .items_center()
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
                        .children(with_icons.then(|| {
                            self.render_icon(icon.as_ref(), LucideIcon::Shield, 30., pal, cx)
                        }))
                        .child(kit::row_text(
                            job.name.as_str(),
                            pal.text,
                            job.first_job.as_str(),
                            pal,
                        ))
                        .into_any_element()
                })
                .collect();

        v_flex()
            .w_full()
            .flex_none()
            .gap(px(12.))
            .child(h_flex().w_full().child(tabs))
            .child(h_flex().w_full().gap(px(10.)).children(jobs))
    }

    /// Goal of the stage and the points worth knowing.
    fn render_guide_summary(
        job: &'static Job,
        stage: &'static Stage,
        pal: Palette,
        cx: &App,
    ) -> impl IntoElement + use<> {
        let damage = if job.magic { "魔法" } else { "物理" };
        let mut line = format!(
            "{} + {} · 主属性{} · {damage}伤害",
            job.weapon, job.sub, job.stat
        );
        if !job.element.is_empty() {
            line.push_str(&format!(" · {}属性", job.element));
        }
        let facts = stage
            .facts
            .iter()
            .map(|(name, text)| Self::guide_fact(name.as_str(), text.as_str(), pal))
            .collect();
        v_flex()
            .w_full()
            .gap(px(14.))
            .child(
                v_flex()
                    .px(px(4.))
                    .gap(px(5.))
                    .child(
                        div()
                            .text_size(px(20.))
                            .font_semibold()
                            .text_color(pal.text)
                            .child(format!("{}　{}", stage.level, stage.title)),
                    )
                    .child(
                        div()
                            .text_size(px(12.5))
                            .line_height(px(19.))
                            .text_color(pal.text_muted)
                            .child(line),
                    )
                    .child(
                        div()
                            .text_size(px(12.5))
                            .line_height(px(19.))
                            .text_color(pal.text_muted)
                            .child(job.note.as_str()),
                    ),
            )
            .child(kit::group("", facts, pal, cx))
    }

    /// Short name on the left, a text that may wrap on the right.
    fn guide_fact(name: &'static str, text: &'static str, pal: Palette) -> AnyElement {
        h_flex()
            .w_full()
            .items_start()
            .gap(px(14.))
            .px(px(18.))
            .py(px(11.))
            .text_size(px(13.))
            .line_height(px(20.))
            .child(
                div()
                    .w(px(76.))
                    .flex_none()
                    .font_medium()
                    .text_color(pal.text)
                    .child(name),
            )
            .child(
                div()
                    .flex_1()
                    .min_w_0()
                    .text_color(pal.text_muted)
                    .child(text),
            )
            .into_any_element()
    }

    fn render_guide_group(
        &self,
        ix: usize,
        group: &'static Group,
        two_columns: bool,
        pal: Palette,
        cx: &mut Context<Self>,
    ) -> impl IntoElement + use<> {
        let open = self.guide_view.choices[ix].unwrap_or(group.start);
        let quiet = |text: &'static str| {
            div()
                .px(px(4.))
                .text_size(px(12.5))
                .line_height(px(19.))
                .text_color(pal.text_muted)
                .child(text)
        };

        let chips = h_flex().w_full().flex_wrap().gap(px(8.)).children(
            group.choices.iter().enumerate().map(|(n, choice)| {
                theme::tool_button(("guide-choice", ix * 100 + n))
                    .outline()
                    .selected(n == open)
                    .label(choice.title.as_str())
                    .on_click(cx.listener(move |this, _, _, cx| {
                        this.guide_view.choices[ix] = Some(n);
                        cx.notify();
                    }))
            }),
        );

        let shown = group
            .choices
            .iter()
            .enumerate()
            .filter(|(n, _)| group.all || *n == open);
        let cards: Vec<AnyElement> = shown
            .map(|(_, choice)| {
                v_flex()
                    .w_full()
                    .gap(px(8.))
                    .when(group.all, |d| {
                        d.child(kit::group_title(choice.title.as_str(), pal))
                    })
                    .child(self.render_guide_choice(choice, two_columns, pal, cx))
                    .into_any_element()
            })
            .collect();

        v_flex()
            .w_full()
            .gap(px(12.))
            .child(
                div()
                    .px(px(4.))
                    .text_size(px(16.))
                    .font_semibold()
                    .text_color(pal.text)
                    .child(group.title.as_str()),
            )
            .when(!group.tip.is_empty(), |d| d.child(quiet(&group.tip)))
            .when(!group.all && group.choices.len() > 1, |d| d.child(chips))
            .children(cards)
            .when(!group.foot.is_empty(), |d| d.child(quiet(&group.foot)))
    }

    /// One set: its pieces, what the set adds, and where the pieces come from.
    fn render_guide_choice(
        &self,
        choice: &'static Choice,
        two_columns: bool,
        pal: Palette,
        cx: &mut Context<Self>,
    ) -> impl IntoElement + use<> {
        let guide = Guide::get();
        let mut rows: Vec<AnyElement> = choice
            .items
            .iter()
            .filter_map(|entry| Some((entry, guide.items.get(&entry.id)?)))
            .map(|(entry, item)| {
                div()
                    .w(relative(if two_columns { 0.5 } else { 1. }))
                    .child(self.render_guide_item(entry, item, pal, cx))
                    .into_any_element()
            })
            .collect();
        if two_columns && rows.len() % 2 == 1 {
            // Carries the hairline of the last row to the right edge.
            let blank = div()
                .w(relative(0.5))
                .h(px(kit::ROW_H))
                .border_b_1()
                .border_color(pal.subtle_border);
            rows.push(blank.into_any_element());
        }
        let mut notes: Vec<AnyElement> = choice
            .sources(guide)
            .into_iter()
            .map(|(names, source)| {
                let names = if names.is_empty() {
                    "怎么拿".to_string()
                } else {
                    names
                };
                Self::guide_note(names, source.to_string(), pal)
            })
            .collect();
        if !choice.effects.is_empty() {
            let effects = choice
                .effects
                .iter()
                .map(|(pieces, text)| format!("{pieces} 件：{text}"))
                .collect::<Vec<_>>()
                .join("\n");
            notes.push(Self::guide_note("套装效果".to_string(), effects, pal));
        }

        theme::surface_card(pal, cx)
            .w_full()
            .overflow_hidden()
            .child(h_flex().w_full().flex_wrap().items_start().children(rows))
            .child(
                v_flex()
                    .w_full()
                    .px(px(18.))
                    .py(px(13.))
                    .gap(px(9.))
                    .children(notes),
            )
    }

    fn guide_note(name: String, text: String, pal: Palette) -> AnyElement {
        h_flex()
            .w_full()
            .items_start()
            .gap(px(14.))
            .text_size(px(12.5))
            .line_height(px(19.))
            .child(
                div()
                    .w(px(124.))
                    .flex_none()
                    .text_color(pal.text)
                    .child(name),
            )
            .child(
                v_flex()
                    .flex_1()
                    .min_w_0()
                    .text_color(pal.text_muted)
                    .children(
                        text.split('\n')
                            .map(|line| div().w_full().child(line.to_string()))
                            .collect::<Vec<_>>(),
                    ),
            )
            .into_any_element()
    }

    fn guide_icon(&self, id: i32, item: &Item) -> Option<IconId> {
        item.skill_icon
            .map(IconId::Skill)
            .or_else(|| self.item_by_id(id).map(|it| IconId::Item(it.icon_index)))
    }

    fn render_guide_item(
        &self,
        entry: &'static Entry,
        item: &'static Item,
        pal: Palette,
        cx: &mut Context<Self>,
    ) -> impl IntoElement + use<> {
        let id = entry.id;
        let mut name = entry.label.clone().unwrap_or_else(|| item.name.clone());
        if let Some(count) = entry.count {
            name.push_str(&format!(" ×{count}"));
        }
        let sub = match (item.effect.is_empty(), entry.alt) {
            (false, _) => item.effect.clone(),
            (true, true) => format!("{}（另一种武器）", item.part),
            (true, false) => item.part.clone(),
        };
        let color = self
            .item_by_id(id)
            .map_or(pal.text, |it| theme::rank_color(it.rank, self.dark_mode));
        let icon = self.guide_icon(id, item);
        let selected = self.guide_view.item == Some(id);
        kit::list_row(("guide-item", id as usize), name.clone(), selected, pal)
            .on_click(cx.listener(move |this, _, _, cx| {
                this.guide_view.item = Some(id);
                cx.notify();
            }))
            .child(self.render_icon(icon.as_ref(), LucideIcon::Package, 38., pal, cx))
            .child(kit::row_text(name, color, sub, pal))
    }

    fn render_guide_detail(
        &self,
        guide: &'static Guide,
        pal: Palette,
        cx: &mut Context<Self>,
    ) -> AnyElement {
        let picked = self
            .guide_view
            .item
            .and_then(|id| Some((id, guide.items.get(&id)?)));
        let Some((id, item)) = picked else {
            return kit::empty_state(
                LucideIcon::MousePointerClick,
                "点一件装备，看怎么拿，也可以直接发放",
                None,
                pal,
            )
            .into_any_element();
        };
        match self.item_by_id(id).cloned() {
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
        }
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
