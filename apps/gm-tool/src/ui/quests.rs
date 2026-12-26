//! Story and quests: the main story of a class in order, or any other quest, with a card per step
//! that shows where to go, the rewards, and the dialogue to read.

use super::gear_guide::text_tip;
use super::maps::{Exits, Guest, Pin, mark};
use super::{FontWeightExt, GmStudioApp, NavPage, kit};
use crate::icons::IconId;
use crate::models::{class_name, format_copper};
use crate::quests::{Book, Kind, LEVEL_CAP, Line, Quest, Reward, Scene, Step, Where};
use crate::theme::{self, Palette};
use gpui_kit::assets::IconName as LucideIcon;
use gpui_kit::component::{
    Icon, VirtualListScrollHandle, h_flex,
    input::Input,
    scroll::{ScrollableElement, ScrollbarAxis},
    tab::{Tab, TabBar},
    v_flex, v_virtual_list,
};
use gpui_kit::prelude::FluentBuilder as _;
use gpui_kit::*;
use std::cell::{Cell, RefCell};
use std::rc::Rc;

const LIST_W: f32 = 304.;
const PAD: f32 = 22.;
const HERO_H: f32 = 124.;
const CARD_GAP: f32 = 14.;
const CARD_MIN_W: f32 = 204.;
const CAPTION_H: f32 = 82.;
const HEAD_ROW_H: f32 = 34.;
const STORY_ROW_H: f32 = 40.;
const QUEST_ROW_H: f32 = 54.;
const BUBBLE_W: f32 = 560.;

const TABS: [(Kind, &str); 5] = [
    (Kind::Story, "主线"),
    (Kind::Side, "支线"),
    (Kind::Daily, "每日"),
    (Kind::Board, "委托"),
    (Kind::Other, "其他"),
];

/// What is open on the page.
pub struct QuestView {
    tab: usize,
    class: u8,
    /// Quest ID; `None` is the first one of the list.
    quest: Option<i32>,
    /// Shows the dialogue in place of the steps.
    talk: bool,
    scroll: VirtualListScrollHandle,
    /// The list has to scroll to the open quest.
    reveal: Cell<bool>,
    scenes: RefCell<Option<(i32, Rc<Vec<Scene>>)>>,
}

impl Default for QuestView {
    fn default() -> Self {
        Self {
            tab: 0,
            class: 1,
            quest: None,
            talk: false,
            scroll: VirtualListScrollHandle::new(),
            reveal: Cell::new(false),
            scenes: RefCell::default(),
        }
    }
}

impl QuestView {
    pub fn forget_scenes(&mut self) {
        self.scenes.take();
    }
}

#[derive(Clone)]
enum ListRow {
    Head(String),
    /// Index into `Book::quests`, and its number in the story.
    Quest(usize, Option<usize>),
}

fn number_badge(number: usize, color: Hsla) -> Div {
    h_flex()
        .size(px(20.))
        .flex_none()
        .items_center()
        .justify_center()
        .rounded_full()
        .bg(color)
        .text_size(px(11.5))
        .font_semibold()
        .text_color(white())
        .child(number.to_string())
}

impl GmStudioApp {
    fn open_quest(&mut self, id: i32) {
        let book = &self.catalog.book;
        let Some(ix) = book.find(id) else { return };
        let quest = &book.quests[ix];
        // The story of another class may be the only one with this quest.
        if quest.kind == Kind::Story && !book.stories[&self.quest_view.class].contains(&ix) {
            let class = book
                .classes()
                .into_iter()
                .find(|class| book.stories[class].contains(&ix));
            self.quest_view.class = class.unwrap_or(self.quest_view.class);
        }
        let kind = quest.kind;
        self.quest_view.tab = TABS.iter().position(|tab| tab.0 == kind).unwrap_or(0);
        self.quest_view.quest = Some(id);
    }

    pub fn render_quests(
        &self,
        pal: Palette,
        window: &mut Window,
        cx: &mut Context<Self>,
    ) -> AnyElement {
        let book = &self.catalog.book;
        if book.quests.is_empty() {
            let text = if self.catalog_loading {
                "正在读取任务数据…"
            } else {
                "没有找到任务数据，请在设置里选择 GameRes 或客户端目录"
            };
            return kit::empty_state(LucideIcon::ScrollText, text, None, pal).into_any_element();
        }
        let query = self
            .quest_search_input
            .read(cx)
            .value()
            .trim()
            .to_lowercase();
        let rows = self.quest_rows(book, &query);
        let view = &self.quest_view;
        let first = rows.iter().find_map(|row| match row {
            ListRow::Quest(ix, _) => Some(*ix),
            ListRow::Head(_) => None,
        });
        let current = view
            .quest
            .and_then(|id| book.find(id))
            .or(first)
            .unwrap_or(0);

        let viewport = window.viewport_size();
        let width =
            f32::from(viewport.width) - theme::NAV_RAIL_W - 3. * theme::GAP - LIST_W - 2. * PAD;
        let id = book.quests[current].id;
        h_flex()
            .size_full()
            .min_w_0()
            .min_h_0()
            .child(self.render_quest_list(rows, current, !query.is_empty(), pal, cx))
            .child(
                div()
                    // One scroll position per quest and tab.
                    .id(("quest-main", id as usize * 2 + usize::from(view.talk)))
                    .flex_1()
                    .h_full()
                    .min_w_0()
                    .overflow_y_scroll()
                    .p(px(PAD))
                    .child(self.render_quest(current, width, pal, cx)),
            )
            .into_any_element()
    }

    /// Lines of the list on the left. A search looks through all tabs.
    fn quest_rows(&self, book: &Book, query: &str) -> Vec<ListRow> {
        let mut rows = Vec::new();
        if !query.is_empty() {
            let found = book.quests.iter().enumerate();
            let found = found.filter(|(_, quest)| quest.haystack.contains(query));
            rows.extend(found.map(|(ix, _)| ListRow::Quest(ix, None)));
            return rows;
        }
        let kind = TABS[self.quest_view.tab].0;
        if kind == Kind::Story {
            let mut chapter = 0;
            for (no, &ix) in book.stories[&self.quest_view.class].iter().enumerate() {
                let quest = &book.quests[ix];
                if quest.chapter != chapter {
                    chapter = quest.chapter;
                    let name = book.chapters.get(&chapter).cloned().unwrap_or_default();
                    rows.push(ListRow::Head(name.replacen('.', " · ", 1)));
                }
                rows.push(ListRow::Quest(ix, Some(no + 1)));
            }
            return rows;
        }
        // Other quests stand together by the zone of the NPC, in the order of their levels.
        let mut zones: Vec<(Option<i32>, Vec<usize>)> = Vec::new();
        for (ix, quest) in book.quests.iter().enumerate() {
            if quest.kind != kind {
                continue;
            }
            let zone = quest.zone.filter(|_| kind != Kind::Other);
            match zones.iter_mut().find(|(known, _)| *known == zone) {
                Some((_, quests)) => quests.push(ix),
                None => zones.push((zone, vec![ix])),
            }
        }
        for (zone, quests) in zones {
            if let Some(zone) = zone {
                rows.push(ListRow::Head(self.catalog.world.zones[&zone].name.clone()));
            }
            rows.extend(quests.into_iter().map(|ix| ListRow::Quest(ix, None)));
        }
        rows
    }

    fn render_quest_list(
        &self,
        rows: Vec<ListRow>,
        current: usize,
        searching: bool,
        pal: Palette,
        cx: &mut Context<Self>,
    ) -> impl IntoElement + use<> {
        let tab = self.quest_view.tab;
        let story = TABS[tab].0 == Kind::Story && !searching;
        let mut tabs = TabBar::new("quest-kinds")
            .segmented()
            .selected_index(tab)
            .on_click(cx.listener(|this, ix: &usize, window, cx| {
                this.quest_view.tab = *ix;
                this.quest_view.quest = None;
                this.quest_view
                    .scroll
                    .scroll_to_item(0, ScrollStrategy::Top);
                this.quest_search_input
                    .update(cx, |input, cx| input.set_value("", window, cx));
                cx.notify();
            }));
        for (_, name) in TABS {
            tabs = tabs.child(Tab::new().label(name));
        }

        if self.quest_view.reveal.take() {
            let at = rows
                .iter()
                .position(|row| matches!(row, ListRow::Quest(ix, _) if *ix == current));
            if let Some(at) = at {
                self.quest_view
                    .scroll
                    .scroll_to_item(at, ScrollStrategy::Center);
            }
        }
        let sizes: Vec<Size<Pixels>> = rows
            .iter()
            .map(|row| {
                let height = match row {
                    ListRow::Head(_) => HEAD_ROW_H,
                    ListRow::Quest(_, Some(_)) => STORY_ROW_H,
                    ListRow::Quest(_, None) => QUEST_ROW_H,
                };
                size(px(LIST_W - 1.), px(height))
            })
            .collect();
        let empty = rows.is_empty();
        let rows = Rc::new(rows);

        v_flex()
            .w(px(LIST_W))
            .flex_none()
            .h_full()
            .min_h_0()
            .border_r_1()
            .border_color(pal.border)
            .bg(pal.card_surface)
            .child(
                v_flex()
                    .flex_none()
                    .px(px(14.))
                    .pt(px(18.))
                    .pb(px(10.))
                    .gap(px(10.))
                    .child(
                        Input::new(&self.quest_search_input).cleanable(true).prefix(
                            Icon::new(LucideIcon::Search)
                                .size(px(15.))
                                .text_color(pal.text_dimmed),
                        ),
                    )
                    .child(tabs)
                    .when(story, |d| {
                        d.child(self.render_class_picker("quest-class", 32., pal, cx))
                    }),
            )
            .child(if empty {
                div()
                    .py(px(40.))
                    .text_center()
                    .text_size(px(13.))
                    .text_color(pal.text_muted)
                    .child("没有找到")
                    .into_any_element()
            } else {
                div()
                    .id("quest-list")
                    .relative()
                    .flex_1()
                    .min_h_0()
                    .w_full()
                    .child(
                        v_virtual_list(
                            cx.entity(),
                            "quest-rows",
                            Rc::new(sizes),
                            move |this, range, _, cx| {
                                let pal = theme::palette(cx);
                                range
                                    .filter_map(|at| {
                                        Some(this.render_quest_row(rows.get(at)?, current, pal, cx))
                                    })
                                    .collect()
                            },
                        )
                        .track_scroll(&self.quest_view.scroll),
                    )
                    .scrollbar(&self.quest_view.scroll, ScrollbarAxis::Vertical)
                    .into_any_element()
            })
    }

    /// The base classes as a row of icons.
    fn render_class_picker(
        &self,
        id: &'static str,
        side: f32,
        pal: Palette,
        cx: &mut Context<Self>,
    ) -> Div {
        let mut icons: Vec<AnyElement> = Vec::new();
        for class in self.catalog.book.classes() {
            let active = self.quest_view.class == class;
            let jobs = &self.catalog.jobs;
            let icon = jobs
                .iter()
                .filter(|job| job.base_class == class)
                .find_map(|job| job.icon.clone());
            icons.push(
                h_flex()
                    .id((id, class as usize))
                    .role(Role::Button)
                    .aria_label(class_name(class))
                    .flex_none()
                    .p(px(2.))
                    .rounded(px(9.))
                    .border_2()
                    .border_color(if active {
                        pal.accent
                    } else {
                        transparent_black()
                    })
                    .when(!active, |d| d.opacity(0.55).hover(|s| s.opacity(1.)))
                    .cursor_pointer()
                    .tooltip(text_tip(class_name(class).to_string()))
                    .on_click(cx.listener(move |this, _, _, cx| {
                        this.pick_story_class(class);
                        cx.notify();
                    }))
                    .child(self.render_icon(icon.as_ref(), LucideIcon::User, side - 8., pal, cx))
                    .into_any_element(),
            );
        }
        h_flex()
            .flex_none()
            .items_center()
            .gap(px(4.))
            .children(icons)
    }

    /// Changes the class; a story quest that it does not have gives way to its first one.
    fn pick_story_class(&mut self, class: u8) {
        self.quest_view.class = class;
        let book = &self.catalog.book;
        let open = self.quest_view.quest.and_then(|id| book.find(id));
        if let Some(ix) = open
            && book.quests[ix].kind == Kind::Story
        {
            if !book.stories[&class].contains(&ix) {
                self.quest_view.quest = None;
            }
            self.quest_view.reveal.set(true);
        }
    }

    fn render_quest_row(
        &self,
        row: &ListRow,
        current: usize,
        pal: Palette,
        cx: &mut Context<Self>,
    ) -> AnyElement {
        let (ix, number) = match row {
            ListRow::Head(name) => {
                return div()
                    .w_full()
                    .h(px(HEAD_ROW_H))
                    .px(px(10.))
                    .pt(px(12.))
                    .child(kit::group_title(name.clone(), pal).truncate())
                    .into_any_element();
            }
            ListRow::Quest(ix, number) => (*ix, *number),
        };
        let quest = &self.catalog.book.quests[ix];
        let id = quest.id;
        let active = ix == current;
        let locked = quest.level > LEVEL_CAP;
        let ink = if active {
            pal.accent
        } else if locked {
            pal.text_dimmed
        } else {
            pal.text
        };
        let name = div()
            .flex_1()
            .min_w_0()
            .truncate()
            .text_size(px(13.5))
            .font_medium()
            .text_color(ink)
            .child(quest.name.clone());
        let level = div()
            .flex_none()
            .text_size(px(12.))
            .text_color(pal.text_dimmed)
            .child(format!("Lv.{}", quest.level));
        let body = match number {
            Some(number) => h_flex()
                .w_full()
                .h_full()
                .gap(px(9.))
                .items_center()
                .child(
                    div()
                        .w(px(24.))
                        .flex_none()
                        .text_right()
                        .text_size(px(12.))
                        .text_color(if active { pal.accent } else { pal.text_dimmed })
                        .child(number.to_string()),
                )
                .child(name)
                .child(level),
            None => {
                let npc = quest.giver.or_else(|| Some(quest.steps.first()?.npc));
                let sub = npc.map(|npc| self.npc_name(npc)).unwrap_or_default();
                h_flex()
                    .w_full()
                    .h_full()
                    .gap(px(10.))
                    .items_center()
                    .child(self.render_face(quest.steps.first(), npc, 36., pal, cx))
                    .child(
                        v_flex()
                            .flex_1()
                            .min_w_0()
                            .gap(px(2.))
                            .child(h_flex().w_full().child(name))
                            .child(
                                div()
                                    .w_full()
                                    .truncate()
                                    .text_size(px(12.))
                                    .text_color(pal.text_dimmed)
                                    .child(sub),
                            ),
                    )
                    .child(level)
            }
        };
        div()
            .w_full()
            .h_full()
            .px(px(8.))
            .py(px(1.))
            .child(
                div()
                    .id(("quest-row", id as usize))
                    .role(Role::Button)
                    .aria_label(quest.name.clone())
                    .size_full()
                    .px(px(8.))
                    .rounded(px(9.))
                    .cursor_pointer()
                    .when(active, |d| d.bg(pal.accent_soft))
                    .when(!active, |d| d.hover(move |s| s.bg(pal.hover_bg)))
                    .on_click(cx.listener(move |this, _, _, cx| {
                        this.open_quest(id);
                        cx.notify();
                    }))
                    .child(body),
            )
            .into_any_element()
    }

    fn npc_name(&self, id: i32) -> String {
        let npc = self.catalog.npcs.iter().find(|npc| npc.id == id);
        npc.map(|npc| npc.name.clone()).unwrap_or_default()
    }

    /// Portrait of an NPC, or the picture the journal has for the step.
    fn quest_face(&self, step: Option<&Step>, npc: Option<i32>) -> Option<IconId> {
        let icons = self.icons.borrow();
        let known = npc.and_then(|id| self.catalog.npcs.iter().find(|npc| npc.id == id));
        [
            known.map(|npc| npc.icon()),
            step.map(|step| IconId::Portrait(step.image.clone())),
        ]
        .into_iter()
        .flatten()
        .find(|icon| icons.has(icon))
    }

    fn render_face(
        &self,
        step: Option<&Step>,
        npc: Option<i32>,
        side: f32,
        pal: Palette,
        cx: &mut Context<Self>,
    ) -> AnyElement {
        let face = self.quest_face(step, npc);
        self.render_icon(face.as_ref(), LucideIcon::ScrollText, side, pal, cx)
    }

    fn render_quest(
        &self,
        current: usize,
        width: f32,
        pal: Palette,
        cx: &mut Context<Self>,
    ) -> AnyElement {
        let quest = &self.catalog.book.quests[current];
        let talk = self.quest_view.talk;
        let id = quest.id;
        let tabs = TabBar::new("quest-parts")
            .segmented()
            .selected_index(usize::from(talk))
            .on_click(cx.listener(|this, ix: &usize, _, cx| {
                this.quest_view.talk = *ix == 1;
                cx.notify();
            }))
            .child(Tab::new().label("流程"))
            .child(Tab::new().label("剧情对白"));
        let command =
            |key: &'static str, label: &'static str, command: String, cx: &mut Context<Self>| {
                let copy = command.clone();
                theme::tool_button(key)
                    .icon(Icon::new(LucideIcon::Terminal).size(px(14.)))
                    .label(label)
                    .tooltip(format!("复制 GM 指令 {command}"))
                    .on_click(cx.listener(move |this, _, window, cx| {
                        this.copy_text(copy.clone(), "GM 指令", window, cx);
                    }))
            };
        let bar = h_flex()
            .w_full()
            .items_center()
            .justify_between()
            .child(h_flex().child(tabs))
            .child(
                h_flex()
                    .gap(px(8.))
                    .child(command(
                        "quest-complete",
                        "直接完成",
                        format!("/completequest {id} 1 0 0"),
                        cx,
                    ))
                    .child(command(
                        "quest-delete",
                        "删除任务",
                        format!("/delquest {id}"),
                        cx,
                    )),
            );
        v_flex()
            .w_full()
            .gap(px(16.))
            .child(self.render_quest_hero(current, pal, cx))
            .children(self.render_quest_needs(quest, pal, cx))
            .child(bar)
            .map(|d| {
                if talk {
                    d.child(self.render_scenes(quest, pal, cx))
                } else {
                    d.child(self.render_quest_steps(quest, width, pal, cx))
                        .children(self.render_quest_rewards(quest, pal, cx))
                }
            })
            .into_any_element()
    }

    /// Picture of the dungeon the quest leads to; for the story the closest one around it.
    fn quest_art(&self, current: usize, number: Option<usize>) -> Option<IconId> {
        let book = &self.catalog.book;
        let art = |ix: usize| {
            book.quests[ix].steps.iter().find_map(|step| match step.at {
                Where::Place(place) => Some(self.catalog.world.places[place].image.clone()),
                _ => None,
            })
        };
        let mut found = art(current);
        if let (None, Some(number)) = (&found, number) {
            let story = &book.stories[&self.quest_view.class];
            let before = story[..number].iter().rev();
            found = story[number..].iter().chain(before).find_map(|&ix| art(ix));
        }
        found.map(IconId::Door)
    }

    fn render_quest_hero(
        &self,
        current: usize,
        pal: Palette,
        cx: &mut Context<Self>,
    ) -> impl IntoElement + use<> {
        let book = &self.catalog.book;
        let quest = &book.quests[current];
        let story = &book.stories[&self.quest_view.class];
        let number = (quest.kind == Kind::Story)
            .then(|| story.iter().position(|&ix| ix == current))
            .flatten();
        let art = self
            .quest_art(current, number)
            .and_then(|art| self.icon(&art, cx));
        let (ink, soft) = if art.is_none() {
            (pal.text, pal.text_muted)
        } else {
            (white(), white().opacity(0.85))
        };

        let mut marks = vec![mark(LucideIcon::Star, format!("Lv.{}", quest.level), soft)];
        if quest.level > LEVEL_CAP {
            let text = format!("超过 {LEVEL_CAP} 级上限");
            marks.push(mark(LucideIcon::Lock, text, soft));
        }
        if let Some(number) = number {
            let chapter = book.chapters.get(&quest.chapter).cloned();
            marks.push(mark(
                LucideIcon::BookOpen,
                chapter.unwrap_or_default().replacen('.', " · ", 1),
                soft,
            ));
            let text = format!("{} / {}", number + 1, story.len());
            marks.push(mark(LucideIcon::Flag, text, soft));
        } else if let Some(npc) = quest.giver.filter(|_| quest.zone.is_some()) {
            let zone = quest.zone.map(|zone| &self.catalog.world.zones[&zone].name);
            let zone = zone.cloned().unwrap_or_default();
            let text = format!("找 {} 接 · {zone}", self.npc_name(npc));
            marks.push(mark(LucideIcon::UserRound, text, soft));
        }
        if quest.repeatable {
            marks.push(mark(LucideIcon::Repeat, "可重复".to_string(), soft));
        }
        let all = book.classes();
        let limited = all.iter().any(|&class| !quest.open_to(class));
        if number.is_none() && limited {
            let open = all.into_iter().filter(|&class| quest.open_to(class));
            let names: Vec<&str> = open.map(class_name).collect();
            marks.push(mark(LucideIcon::Users, names.join("、"), soft));
        }

        let step = |key: &'static str,
                    icon: LucideIcon,
                    tip: &str,
                    to: Option<usize>,
                    cx: &mut Context<Self>| {
            let to = to.map(|ix| &book.quests[ix]);
            let id = to.map(|quest| quest.id);
            h_flex()
                .id(key)
                .role(Role::Button)
                .aria_label(tip.to_string())
                .size(px(32.))
                .items_center()
                .justify_center()
                .rounded_full()
                .bg(black().opacity(0.4))
                .child(Icon::new(icon).size(px(18.)).text_color(white()))
                .when(to.is_none(), |d| d.opacity(0.35))
                .when_some(to, |d, to| {
                    d.cursor_pointer()
                        .hover(|s| s.bg(black().opacity(0.65)))
                        .tooltip(text_tip(format!("{tip}：{}", to.name)))
                })
                .on_click(cx.listener(move |this, _, _, cx| {
                    if let Some(id) = id {
                        this.open_quest(id);
                        this.quest_view.reveal.set(true);
                        cx.notify();
                    }
                }))
        };
        let turns = number.map(|number| {
            let before = number.checked_sub(1).map(|at| story[at]);
            let after = story.get(number + 1).copied();
            h_flex()
                .absolute()
                .right(px(16.))
                .bottom(px(16.))
                .gap(px(8.))
                .child(step(
                    "quest-before",
                    LucideIcon::ChevronLeft,
                    "上一环",
                    before,
                    cx,
                ))
                .child(step(
                    "quest-after",
                    LucideIcon::ChevronRight,
                    "下一环",
                    after,
                    cx,
                ))
        });

        let face = art.is_none().then(|| {
            let npc = quest.giver.or_else(|| Some(quest.steps.first()?.npc));
            div()
                .absolute()
                .right(px(24.))
                .top(px((HERO_H - 84.) / 2.))
                .child(self.render_face(quest.steps.first(), npc, 84., pal, cx))
        });
        let shade = |alpha: f32| black().opacity(alpha);
        div()
            .relative()
            .w_full()
            .h(px(HERO_H))
            .flex_none()
            .overflow_hidden()
            .rounded(px(14.))
            .bg(pal.muted_surface)
            .when_some(art, |d, image| {
                d.child(
                    img(image)
                        .absolute()
                        .inset_0()
                        .size_full()
                        .rounded(px(14.))
                        .object_fit(ObjectFit::Cover),
                )
                .child(
                    div()
                        .absolute()
                        .inset_0()
                        .rounded(px(14.))
                        .bg(linear_gradient(
                            90.,
                            linear_color_stop(shade(0.75), 0.),
                            linear_color_stop(shade(0.12), 1.),
                        )),
                )
            })
            .child(
                v_flex()
                    .absolute()
                    .left(px(20.))
                    .right(px(100.))
                    .bottom(px(16.))
                    .gap(px(8.))
                    .child(
                        div()
                            .w_full()
                            .truncate()
                            .text_size(px(24.))
                            .line_height(px(30.))
                            .font_semibold()
                            .text_color(ink)
                            .child(quest.name.clone()),
                    )
                    .child(
                        h_flex()
                            .flex_wrap()
                            .gap_x(px(14.))
                            .gap_y(px(4.))
                            .children(marks),
                    ),
            )
            .children(face)
            .children(turns)
    }

    /// Quests to do first. The story needs no such hint: it is a single line.
    fn render_quest_needs(
        &self,
        quest: &Quest,
        pal: Palette,
        cx: &mut Context<Self>,
    ) -> Option<Div> {
        let book = &self.catalog.book;
        let needs: Vec<&Quest> = quest
            .needs
            .iter()
            .filter_map(|&id| Some(&book.quests[book.find(id)?]))
            .collect();
        if quest.kind == Kind::Story || needs.is_empty() {
            return None;
        }
        let chips = needs.into_iter().map(|need| {
            let id = need.id;
            h_flex()
                .id(("quest-need", id as usize))
                .role(Role::Button)
                .aria_label(need.name.clone())
                .flex_none()
                .px(px(10.))
                .py(px(4.))
                .gap(px(6.))
                .rounded_full()
                .bg(pal.accent_soft)
                .cursor_pointer()
                .hover(|s| s.opacity(0.8))
                .text_size(px(12.5))
                .text_color(pal.accent)
                .on_click(cx.listener(move |this, _, _, cx| {
                    this.open_quest(id);
                    this.quest_view.reveal.set(true);
                    cx.notify();
                }))
                .child(need.name.clone())
                .child(
                    div()
                        .text_color(pal.text_dimmed)
                        .child(format!("Lv.{}", need.level)),
                )
        });
        let chips: Vec<_> = chips.collect();
        Some(
            h_flex()
                .w_full()
                .flex_wrap()
                .items_center()
                .gap(px(8.))
                .child(
                    div()
                        .text_size(px(12.5))
                        .text_color(pal.text_muted)
                        .child("先完成"),
                )
                .children(chips),
        )
    }

    fn render_quest_steps(
        &self,
        quest: &Quest,
        width: f32,
        pal: Palette,
        cx: &mut Context<Self>,
    ) -> impl IntoElement + use<> {
        let fit = ((width + CARD_GAP) / (CARD_MIN_W + CARD_GAP)).floor() as usize;
        let per_row = fit.clamp(1, 4).min(quest.steps.len().max(2));
        let card_w = (width - CARD_GAP * (per_row - 1) as f32) / per_row as f32;
        let card_w = card_w.floor();
        let picture_h = (card_w * 0.72).clamp(150., 230.);
        let mut cards: Vec<AnyElement> = Vec::new();
        for (ix, step) in quest.steps.iter().enumerate() {
            cards.push(self.render_quest_step(quest, ix, step, (card_w, picture_h), pal, cx));
        }
        h_flex()
            .w_full()
            .flex_wrap()
            .items_start()
            .gap(px(CARD_GAP))
            .children(cards)
    }

    /// One step: what to do, and a picture of where.
    fn render_quest_step(
        &self,
        quest: &Quest,
        ix: usize,
        step: &Step,
        (width, height): (f32, f32),
        pal: Palette,
        cx: &mut Context<Self>,
    ) -> AnyElement {
        let world = &self.catalog.world;
        let frame = (width - 2., height);
        let npc = (step.npc > 0).then(|| self.npc_name(step.npc));
        // In a dungeon the marked NPC may only be the one to report to.
        let there = !matches!(step.at, Where::Place(_));
        let npc =
            npc.filter(|name| !name.is_empty() && (there || step.goal.contains(name.as_str())));

        let (icon, place) = match step.at {
            Where::Zone(zone, _) => (LucideIcon::MapPin, world.zones[&zone].name.clone()),
            Where::Place(place) => (LucideIcon::Swords, world.places[place].name.clone()),
            Where::Map(map) => (LucideIcon::MapPin, self.map_name(map)),
            Where::Unknown => (LucideIcon::MapPin, step.place.clone()),
        };
        let mut tip = vec![step.goal.clone()];
        tip.extend([&step.text, &step.place].map(String::clone));
        tip.retain(|line| !line.is_empty());

        let picture = match step.at {
            Where::Zone(id, at) => {
                let pin = Pin {
                    at,
                    icon: LucideIcon::MapPin,
                    face: self.quest_face(None, Some(step.npc)),
                    label: npc.clone().unwrap_or_else(|| step.goal.clone()),
                };
                let zone = &world.zones[&id];
                let map =
                    self.render_zone(zone, Some(pin.clone()), None, frame, Exits::Hidden, pal, cx);
                let back = quest.name.clone();
                div()
                    .id(("quest-zone", ix))
                    .role(Role::Button)
                    .aria_label(format!("放大 {}", zone.name))
                    .cursor_pointer()
                    .on_click(cx.listener(move |this, _, _, cx| {
                        this.map_view.visit(Guest {
                            zone: id,
                            pin: pin.clone(),
                            back: back.clone(),
                        });
                        this.active_page = NavPage::Maps;
                        cx.notify();
                    }))
                    .child(map)
                    .into_any_element()
            }
            Where::Place(place) => {
                let art = IconId::Door(world.places[place].image.clone());
                self.quest_picture(Some(art), frame, pal, cx)
                    .id(("quest-place", ix))
                    .role(Role::Button)
                    .aria_label(format!("{} 怎么走", world.places[place].name))
                    .cursor_pointer()
                    .on_click(cx.listener(move |this, _, _, cx| {
                        this.open_place(place);
                        this.active_page = NavPage::Maps;
                        cx.notify();
                    }))
                    .child(
                        h_flex()
                            .absolute()
                            .right(px(10.))
                            .bottom(px(10.))
                            .items_center()
                            .gap(px(4.))
                            .px(px(10.))
                            .py(px(4.))
                            .rounded_full()
                            .bg(black().opacity(0.6))
                            .text_size(px(12.5))
                            .text_color(white())
                            .child("怎么走")
                            .child(
                                Icon::new(LucideIcon::ChevronRight)
                                    .size(px(14.))
                                    .text_color(white()),
                            ),
                    )
                    .into_any_element()
            }
            Where::Map(_) | Where::Unknown => {
                let face = self.quest_face(Some(step), Some(step.npc));
                let face = face.map(|face| {
                    self.render_icon(Some(&face), LucideIcon::ScrollText, 84., pal, cx)
                });
                self.quest_picture(None, frame, pal, cx)
                    .child(
                        h_flex()
                            .size_full()
                            .items_center()
                            .justify_center()
                            .map(|d| match face {
                                Some(face) => d.child(face),
                                None => d.child(
                                    Icon::new(LucideIcon::Map)
                                        .size(px(34.))
                                        .text_color(pal.text_dimmed),
                                ),
                            }),
                    )
                    .into_any_element()
            }
        };

        theme::surface_card(pal, cx)
            .w(px(width))
            .flex_none()
            .overflow_hidden()
            .child(
                v_flex()
                    .id(("quest-step", ix))
                    .h(px(CAPTION_H))
                    .flex_none()
                    .w_full()
                    .px(px(12.))
                    .pt(px(11.))
                    .pb(px(9.))
                    .justify_between()
                    .tooltip(text_tip(tip.join("\n")))
                    .child(
                        h_flex()
                            .w_full()
                            .items_start()
                            .gap(px(8.))
                            .child(number_badge(ix + 1, pal.accent))
                            .child(
                                div()
                                    .flex_1()
                                    .min_w_0()
                                    .line_clamp(2)
                                    .text_size(px(13.5))
                                    .line_height(px(20.))
                                    .font_semibold()
                                    .text_color(pal.text)
                                    .child(step.goal.clone()),
                            ),
                    )
                    .child(
                        h_flex()
                            .w_full()
                            .items_center()
                            .gap(px(5.))
                            .text_size(px(12.))
                            .text_color(pal.text_muted)
                            .child(
                                Icon::new(icon)
                                    .size(px(13.))
                                    .flex_none()
                                    .text_color(pal.accent),
                            )
                            .child(div().min_w_0().truncate().child(match npc {
                                Some(npc) if !place.is_empty() => format!("{place} · {npc}"),
                                Some(npc) => npc,
                                None => place,
                            })),
                    ),
            )
            .child(picture)
            .into_any_element()
    }

    /// Lower part of a step card with a wide picture in it.
    fn quest_picture(
        &self,
        art: Option<IconId>,
        (width, height): (f32, f32),
        pal: Palette,
        cx: &mut Context<Self>,
    ) -> Div {
        let art = art.and_then(|art| self.icon(&art, cx));
        div()
            .relative()
            .w(px(width))
            .h(px(height))
            .flex_none()
            .overflow_hidden()
            .rounded_b(px(11.))
            .bg(pal.muted_surface)
            .when_some(art, |d, image| {
                d.child(
                    img(image)
                        .absolute()
                        .inset_0()
                        .size_full()
                        .rounded_b(px(11.))
                        .object_fit(ObjectFit::Cover),
                )
            })
    }

    fn map_name(&self, id: i32) -> String {
        let map = self.catalog.maps.iter().find(|map| map.id == id);
        map.map(|map| map.name.clone()).unwrap_or_default()
    }

    fn render_quest_rewards(
        &self,
        quest: &Quest,
        pal: Palette,
        cx: &mut Context<Self>,
    ) -> Option<impl IntoElement + use<>> {
        if quest.rewards.is_empty() {
            return None;
        }
        let rewards: Vec<&Reward> = quest.rewards_for(self.quest_view.class).collect();
        let cards: Vec<AnyElement> = rewards
            .into_iter()
            .enumerate()
            .map(|(ix, reward)| self.render_quest_reward(ix, reward, pal, cx))
            .collect();
        let pick = quest.kind != Kind::Story && quest.rewards_differ();
        Some(
            v_flex()
                .w_full()
                .gap(px(8.))
                .child(
                    h_flex()
                        .w_full()
                        .items_center()
                        .gap(px(12.))
                        .child(kit::group_title("奖励", pal))
                        .when(pick, |d| {
                            d.child(self.render_class_picker("reward-class", 30., pal, cx))
                        }),
                )
                .children(cards),
        )
    }

    fn render_quest_reward(
        &self,
        ix: usize,
        reward: &Reward,
        pal: Palette,
        cx: &mut Context<Self>,
    ) -> AnyElement {
        let mut parts: Vec<AnyElement> = Vec::new();
        for (at, &(id, count)) in reward.items.iter().enumerate() {
            let item = self.item_by_id(id);
            let name = item.map_or_else(|| format!("#{id}"), |item| item.name.clone());
            let icon = item.map(|item| IconId::Item(item.icon_index));
            parts.push(
                div()
                    .id(("quest-item", ix * 10 + at))
                    .relative()
                    .flex_none()
                    .tooltip(text_tip(format!("{name} ×{count}")))
                    .child(self.render_icon(icon.as_ref(), LucideIcon::Package, 42., pal, cx))
                    .when(count > 1, |d| {
                        d.child(
                            div()
                                .absolute()
                                .right(px(1.))
                                .bottom(px(1.))
                                .px(px(4.))
                                .rounded(px(5.))
                                .bg(black().opacity(0.7))
                                .text_size(px(11.))
                                .text_color(white())
                                .child(count.to_string()),
                        )
                    })
                    .into_any_element(),
            );
        }
        if let Some(pick) = reward.pick.filter(|_| reward.items.len() > 1) {
            parts.push(kit::pill(format!("任选 {pick} 件"), pal.accent).into_any_element());
        }
        let line = |icon: LucideIcon, text: String| {
            mark(icon, text, pal.text_muted)
                .text_size(px(13.))
                .into_any_element()
        };
        if reward.exp > 0 {
            let text = format!("经验 {}", grouped(reward.exp));
            parts.push(line(LucideIcon::Sparkles, text));
        }
        if reward.gold > 0 {
            let text = format_copper(i64::from(reward.gold));
            parts.push(line(LucideIcon::Coins, text));
        }
        theme::surface_card(pal, cx)
            .w_full()
            .flex()
            .flex_row()
            .flex_wrap()
            .items_center()
            .gap(px(14.))
            .px(px(14.))
            .py(px(10.))
            .children(parts)
            .into_any_element()
    }

    fn quest_scenes(&self, quest: &Quest) -> Rc<Vec<Scene>> {
        let mut cache = self.quest_view.scenes.borrow_mut();
        if let Some((id, scenes)) = cache.as_ref()
            && *id == quest.id
        {
            return scenes.clone();
        }
        let names = |kind: &str, id: i32| match kind {
            "item" => self.item_by_id(id).map(|item| item.name.clone()),
            "monster" => {
                let monsters = &self.catalog.monsters;
                let monster = monsters.iter().find(|monster| monster.id == id)?;
                Some(monster.name.clone())
            }
            "npc" => Some(self.npc_name(id)),
            _ => None,
        };
        let scenes = Rc::new(quest.scenes(&names));
        *cache = Some((quest.id, scenes.clone()));
        scenes
    }

    /// The dialogue like a chat: NPCs on the left, the player on the right.
    fn render_scenes(
        &self,
        quest: &Quest,
        pal: Palette,
        cx: &mut Context<Self>,
    ) -> impl IntoElement + use<> {
        let scenes = self.quest_scenes(quest);
        let mut parts: Vec<AnyElement> = Vec::new();
        for scene in scenes.iter() {
            let step = scene.step.checked_sub(1).and_then(|ix| quest.steps.get(ix));
            let goal = step.map_or_else(|| "接任务".to_string(), |step| step.goal.clone());
            let badge = match step {
                Some(_) => number_badge(scene.step, pal.accent).into_any_element(),
                None => Icon::new(LucideIcon::MessageCircle)
                    .size(px(20.))
                    .text_color(pal.accent)
                    .into_any_element(),
            };
            parts.push(
                h_flex()
                    .w_full()
                    .items_center()
                    .gap(px(8.))
                    .pt(px(8.))
                    .child(badge)
                    .child(
                        div()
                            .text_size(px(13.5))
                            .font_semibold()
                            .text_color(pal.text)
                            .child(goal),
                    )
                    .into_any_element(),
            );
            let mut before = None;
            for line in &scene.lines {
                let element = match line {
                    Line::Npc {
                        talk_file,
                        speaker,
                        text,
                    } => {
                        let again = before.as_ref() == Some(speaker);
                        before = Some(speaker.clone());
                        let face = if again {
                            div().w(px(38.)).flex_none().into_any_element()
                        } else {
                            let face = IconId::Npc(talk_file.clone());
                            self.render_icon(Some(&face), LucideIcon::User, 38., pal, cx)
                        };
                        h_flex()
                            .w_full()
                            .items_start()
                            .gap(px(10.))
                            .child(face)
                            .child(
                                v_flex()
                                    .min_w_0()
                                    .max_w(px(BUBBLE_W))
                                    .gap(px(4.))
                                    .when(!again && !speaker.is_empty(), |d| {
                                        d.child(
                                            div()
                                                .text_size(px(12.))
                                                .text_color(pal.text_muted)
                                                .child(speaker.clone()),
                                        )
                                    })
                                    .child(bubble(text, pal.card_surface, pal).border_1()),
                            )
                    }
                    Line::Me(answers) => {
                        before = None;
                        h_flex().w_full().justify_end().child(
                            v_flex()
                                .min_w_0()
                                .max_w(px(BUBBLE_W))
                                .items_end()
                                .gap(px(6.))
                                .children(
                                    answers
                                        .iter()
                                        .map(|text| bubble(text, pal.accent_soft, pal)),
                                ),
                        )
                    }
                };
                parts.push(element.into_any_element());
            }
        }
        if parts.is_empty() {
            parts.push(
                div()
                    .py(px(40.))
                    .w_full()
                    .text_center()
                    .text_size(px(13.))
                    .text_color(pal.text_muted)
                    .child("这个任务没有对白")
                    .into_any_element(),
            );
        }
        v_flex().w_full().gap(px(10.)).children(parts)
    }
}

fn bubble(text: &str, color: Hsla, pal: Palette) -> Div {
    div()
        .px(px(13.))
        .py(px(9.))
        .rounded(px(12.))
        .bg(color)
        .border_color(pal.border)
        .text_size(px(13.5))
        .line_height(px(22.))
        .text_color(pal.text)
        .children(text.lines().map(|line| div().child(line.to_string())))
}

/// `1234567` -> `1,234,567`.
fn grouped(number: i32) -> String {
    let digits = number.to_string();
    let mut out = String::new();
    for (ix, digit) in digits.chars().enumerate() {
        if ix > 0 && (digits.len() - ix).is_multiple_of(3) {
            out.push(',');
        }
        out.push(digit);
    }
    out
}
