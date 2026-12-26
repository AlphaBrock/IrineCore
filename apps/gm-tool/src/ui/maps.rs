//! Dungeon maps: pick a dungeon, nest or raid on the left and see the way there as a row of zone
//! maps, one per loading screen, each with a pin on the gate or ticket seller to use.

use super::gear_guide::text_tip;
use super::{FontWeightExt, GmStudioApp, NavPage, kit};
use crate::icons::IconId;
use crate::theme::{self, Palette};
use crate::world::{Entrance, Exit, Hop, Kind, Place, Spot, Stage, TOWNS, Target, Way, Zone};
use gpui_kit::assets::IconName as LucideIcon;
use gpui_kit::component::{
    Icon, h_flex,
    input::Input,
    tab::{Tab, TabBar},
    v_flex,
};
use gpui_kit::prelude::FluentBuilder as _;
use gpui_kit::*;

const LIST_W: f32 = 292.;
const PAD: f32 = 22.;
const HERO_H: f32 = 124.;
/// Space between two steps, filled by an arrow.
const STEP_GAP: f32 = 26.;
const STEP_MIN_W: f32 = 176.;
const CAPTION_H: f32 = 62.;
const PIN: f32 = 30.;
/// Space a name next to a pin needs.
const LABEL_ROOM: f32 = 130.;

const TABS: [(Kind, &str); 4] = [
    (Kind::Nest, "巢穴"),
    (Kind::Raid, "龙穴"),
    (Kind::Dungeon, "副本"),
    (Kind::Other, "其他"),
];

/// The spot to go to on a zone map.
#[derive(Clone)]
pub(super) struct Pin {
    pub at: Option<Spot>,
    pub icon: LucideIcon,
    /// Portrait shown in place of the icon.
    pub face: Option<IconId>,
    pub label: String,
}

/// How much a zone map shows besides the pin.
#[derive(Clone, Copy, PartialEq, Eq)]
pub(super) enum Exits {
    Hidden,
    Dots,
    Named,
}

/// A zone map opened from another page.
pub(super) struct Guest {
    pub zone: i32,
    pub pin: Pin,
    /// What to go back to.
    pub back: String,
}

/// What is open on the page.
pub struct MapView {
    tab: usize,
    /// Index into `World::places`; `None` is the first one of the tab.
    place: Option<usize>,
    /// Index into `TOWNS`.
    town: usize,
    /// Index into `World::entrance_names`; `None` is the nearest entrance.
    entrance: Option<usize>,
    /// Zone shown on its own, in full size.
    zoom: Option<i32>,
    guest: Option<Guest>,
}

impl Default for MapView {
    fn default() -> Self {
        Self {
            tab: 0,
            place: None,
            // Saint Haven, where players of the level cap live.
            town: 3,
            entrance: None,
            zoom: None,
            guest: None,
        }
    }
}

impl MapView {
    fn open(&mut self, place: usize) {
        self.place = Some(place);
        self.entrance = None;
        self.zoom = None;
        self.guest = None;
    }

    pub(super) fn visit(&mut self, guest: Guest) {
        self.zoom = Some(guest.zone);
        self.guest = Some(guest);
    }
}

fn level_text(low: i32, top: i32) -> String {
    if top > low {
        format!("Lv.{low}–{top}")
    } else {
        format!("Lv.{low}")
    }
}

fn party_text(min: i32, max: i32) -> String {
    match (min, max) {
        (_, 1) => "单人".to_string(),
        (min, max) if min == max => format!("{max} 人"),
        (min, max) => format!("{min}–{max} 人"),
    }
}

fn exit_icon(exit: &Exit, target: Target) -> LucideIcon {
    match (&exit.way, target) {
        (Way::Npc(_), _) => LucideIcon::Ticket,
        (_, Target::Door(_)) => LucideIcon::Swords,
        _ => LucideIcon::DoorOpen,
    }
}

/// Small icon with a word next to it.
pub(super) fn mark(icon: LucideIcon, text: String, color: Hsla) -> Div {
    h_flex()
        .flex_none()
        .items_center()
        .gap(px(4.))
        .text_size(px(12.))
        .text_color(color)
        .child(Icon::new(icon).size(px(13.)).text_color(color))
        .child(text)
}

impl GmStudioApp {
    pub fn render_maps(
        &self,
        pal: Palette,
        window: &mut Window,
        cx: &mut Context<Self>,
    ) -> AnyElement {
        let places = &self.catalog.world.places;
        if places.is_empty() {
            let text = if self.catalog_loading {
                "正在读取地图数据…"
            } else {
                "没有找到地图数据，请在设置里选择 GameRes 或客户端目录"
            };
            return kit::empty_state(LucideIcon::MapPinned, text, None, pal).into_any_element();
        }

        let view = &self.map_view;
        let current = view
            .place
            .filter(|&ix| ix < places.len())
            .or_else(|| places.iter().position(|p| p.kind == TABS[view.tab].0))
            .unwrap_or(0);
        let place = &places[current];

        let viewport = window.viewport_size();
        let width =
            f32::from(viewport.width) - theme::NAV_RAIL_W - 3. * theme::GAP - LIST_W - 2. * PAD;
        let height = f32::from(viewport.height);

        let main = match view
            .zoom
            .filter(|id| self.catalog.world.zones.contains_key(id))
        {
            Some(zone) => self.render_zone_page(zone, current, width, height, pal, cx),
            None => self.render_place(current, place, width, height, pal, cx),
        };
        h_flex()
            .size_full()
            .min_w_0()
            .min_h_0()
            .child(self.render_place_list(current, pal, cx))
            .child(
                div()
                    // One scroll position per place.
                    .id(("map-main", current))
                    .flex_1()
                    .h_full()
                    .min_w_0()
                    .overflow_y_scroll()
                    .p(px(PAD))
                    .child(main),
            )
            .into_any_element()
    }

    fn render_place_list(
        &self,
        current: usize,
        pal: Palette,
        cx: &mut Context<Self>,
    ) -> impl IntoElement + use<> {
        let world = &self.catalog.world;
        let query = self.map_search_input.read(cx).value().trim().to_lowercase();
        let tab = self.map_view.tab;

        let mut tabs = TabBar::new("map-kinds")
            .segmented()
            .selected_index(tab)
            .on_click(cx.listener(|this, ix: &usize, window, cx| {
                this.map_view.tab = *ix;
                this.map_view.place = None;
                this.map_view.entrance = None;
                this.map_view.zoom = None;
                this.map_view.guest = None;
                this.map_search_input
                    .update(cx, |input, cx| input.set_value("", window, cx));
                cx.notify();
            }));
        for (_, name) in TABS {
            tabs = tabs.child(Tab::new().label(name));
        }

        // A search looks through all tabs.
        let mut shown: Vec<(usize, &Place)> = world
            .places
            .iter()
            .enumerate()
            .filter(|(_, place)| {
                if query.is_empty() {
                    place.kind == TABS[tab].0
                } else {
                    place.matches(&query)
                }
            })
            .collect();
        // Dungeons stand together by the zone their door is in, in the order of their levels.
        let headed = query.is_empty() && TABS[tab].0 == Kind::Dungeon;
        let zone_of = |place: &Place| place.entrances[0].zone;
        if headed {
            let mut order: Vec<i32> = Vec::new();
            for (_, place) in &shown {
                if !order.contains(&zone_of(place)) {
                    order.push(zone_of(place));
                }
            }
            shown.sort_by_key(|(_, place)| order.iter().position(|zone| *zone == zone_of(place)));
        }

        let mut rows: Vec<AnyElement> = Vec::new();
        let mut last_zone = None;
        for (ix, place) in shown {
            let zone = zone_of(place);
            if headed && last_zone != Some(zone) {
                last_zone = Some(zone);
                rows.push(
                    kit::group_title(world.zones[&zone].name.clone(), pal)
                        .pt(px(10.))
                        .pb(px(2.))
                        .into_any_element(),
                );
            }
            rows.push(self.render_place_row(ix, place, ix == current, pal, cx));
        }
        if rows.is_empty() {
            rows.push(
                div()
                    .py(px(40.))
                    .text_center()
                    .text_size(px(13.))
                    .text_color(pal.text_muted)
                    .child("没有找到")
                    .into_any_element(),
            );
        }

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
                        Input::new(&self.map_search_input).cleanable(true).prefix(
                            Icon::new(LucideIcon::Search)
                                .size(px(15.))
                                .text_color(pal.text_dimmed),
                        ),
                    )
                    .child(tabs),
            )
            .child(
                div()
                    .id(("map-list", tab))
                    .flex_1()
                    .min_h_0()
                    .w_full()
                    .overflow_y_scroll()
                    .child(
                        v_flex()
                            .w_full()
                            .px(px(8.))
                            .pb(px(12.))
                            .gap(px(2.))
                            .children(rows),
                    ),
            )
    }

    fn render_place_row(
        &self,
        ix: usize,
        place: &Place,
        active: bool,
        pal: Palette,
        cx: &mut Context<Self>,
    ) -> AnyElement {
        let thumb = self.icon(&IconId::DoorThumb(place.image.clone()), cx);
        h_flex()
            .id(("map-place", ix))
            .role(Role::Button)
            .aria_label(place.name.clone())
            .w_full()
            .flex_none()
            .p(px(6.))
            .gap(px(11.))
            .items_center()
            .rounded(px(10.))
            .cursor_pointer()
            .when(active, |d| d.bg(pal.accent_soft))
            .when(!active, |d| d.hover(move |s| s.bg(pal.hover_bg)))
            .on_click(cx.listener(move |this, _, _, cx| {
                this.map_view.open(ix);
                cx.notify();
            }))
            .child(
                h_flex()
                    .w(px(80.))
                    .h(px(45.))
                    .flex_none()
                    .items_center()
                    .justify_center()
                    .overflow_hidden()
                    .rounded(px(7.))
                    .bg(pal.muted_surface)
                    .map(|d| match thumb {
                        Some(image) => d.child(
                            img(image)
                                .size_full()
                                .rounded(px(7.))
                                .object_fit(ObjectFit::Cover),
                        ),
                        None => d.child(
                            Icon::new(LucideIcon::Castle)
                                .size(px(18.))
                                .text_color(pal.text_dimmed),
                        ),
                    }),
            )
            .child(
                v_flex()
                    .flex_1()
                    .min_w_0()
                    .gap(px(3.))
                    .child(
                        div()
                            .w_full()
                            .truncate()
                            .text_size(px(13.5))
                            .font_medium()
                            .text_color(if active { pal.accent } else { pal.text })
                            .child(place.name.clone()),
                    )
                    .child(
                        div()
                            .text_size(px(12.))
                            .text_color(pal.text_dimmed)
                            .child(level_text(place.level, place.level_top)),
                    ),
            )
            .into_any_element()
    }

    /// The entrance in use, and the way to it from the chosen town.
    fn map_route(&self, place: &Place) -> (Entrance, Vec<Hop>) {
        let world = &self.catalog.world;
        let town = TOWNS[self.map_view.town];
        let names = world.entrance_names(place);
        let picked = self.map_view.entrance.and_then(|ix| names.get(ix).copied());
        let entrance = world
            .nearest(town, place, picked)
            .unwrap_or(place.entrances[0]);
        (entrance, world.route(town, entrance).unwrap_or_default())
    }

    /// The page of one place: its picture, the way there, and its modes.
    fn render_place(
        &self,
        current: usize,
        place: &Place,
        width: f32,
        height: f32,
        pal: Palette,
        cx: &mut Context<Self>,
    ) -> AnyElement {
        let (entrance, hops) = self.map_route(place);

        let per_row = ((width + STEP_GAP) / (STEP_MIN_W + STEP_GAP)).floor() as usize;
        let per_row = hops.len().min(per_row).max(1);
        let step_w = (width - STEP_GAP * (per_row - 1) as f32) / per_row as f32;
        let step_w = step_w.floor();
        // The maps take the height that the rest of the page leaves.
        let rest = 36. + 2. * theme::GAP + 2. * PAD + HERO_H + 32. + CAPTION_H + 96. + 3. * 16.;
        let map_h = (height - rest).min(step_w - 2.).max(190.);

        let steps = hops.iter().enumerate().map(|(ix, hop)| {
            let card = self.render_step(ix, hop, step_w, map_h, pal, cx);
            let new_row = ix % per_row == 0;
            h_flex()
                .flex_none()
                .items_center()
                .when(!new_row, |d| {
                    d.child(
                        h_flex().w(px(STEP_GAP)).flex_none().justify_center().child(
                            Icon::new(LucideIcon::ChevronRight)
                                .size(px(20.))
                                .text_color(pal.text_dimmed),
                        ),
                    )
                })
                .child(card)
        });
        let steps: Vec<_> = steps.collect();

        v_flex()
            .w_full()
            .gap(px(16.))
            .child(self.render_hero(place, pal, cx))
            .child(self.render_way_bar(place, entrance, pal, cx))
            .child(
                h_flex()
                    .w_full()
                    .flex_wrap()
                    .items_start()
                    .gap_y(px(14.))
                    .children(steps),
            )
            .child(self.render_stages(current, place, entrance, pal, cx))
            .into_any_element()
    }

    fn render_hero(
        &self,
        place: &Place,
        pal: Palette,
        cx: &mut Context<Self>,
    ) -> impl IntoElement + use<> {
        let art = self.icon(&IconId::Door(place.image.clone()), cx);
        let plain = art.is_none();
        let (ink, soft) = if plain {
            (pal.text, pal.text_muted)
        } else {
            (white(), white().opacity(0.85))
        };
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
                            linear_color_stop(shade(0.72), 0.),
                            linear_color_stop(shade(0.08), 1.),
                        )),
                )
            })
            .child(
                v_flex()
                    .absolute()
                    .left(px(20.))
                    .bottom(px(16.))
                    .gap(px(8.))
                    .child(
                        div()
                            .text_size(px(24.))
                            .line_height(px(30.))
                            .font_semibold()
                            .text_color(ink)
                            .child(place.name.clone()),
                    )
                    .child(
                        h_flex()
                            .gap(px(14.))
                            .child(mark(
                                LucideIcon::Star,
                                level_text(place.level, place.level_top),
                                soft,
                            ))
                            .child(mark(
                                LucideIcon::Users,
                                if place.party == 1 {
                                    "单人".to_string()
                                } else {
                                    format!("最多 {} 人", place.party)
                                },
                                soft,
                            )),
                    ),
            )
    }

    /// Where to start, and which door to take if there are several.
    fn render_way_bar(
        &self,
        place: &Place,
        entrance: Entrance,
        pal: Palette,
        cx: &mut Context<Self>,
    ) -> impl IntoElement + use<> {
        let world = &self.catalog.world;
        let label = |text: &'static str| {
            div()
                .flex_none()
                .text_size(px(12.5))
                .text_color(pal.text_muted)
                .child(text)
        };
        let mut towns = TabBar::new("map-towns")
            .segmented()
            .selected_index(self.map_view.town)
            .on_click(cx.listener(|this, ix: &usize, _, cx| {
                this.map_view.town = *ix;
                this.map_view.entrance = None;
                cx.notify();
            }));
        for town in TOWNS {
            towns =
                towns.child(Tab::new().label(world.target_name(Target::Zone(town, 1)).to_string()));
        }
        let names = world.entrance_names(place);
        let used = world.target_name(Target::Zone(entrance.zone, 1));
        let chosen = names.iter().position(|name| *name == used);
        let mut doors = TabBar::new("map-doors")
            .segmented()
            .selected_index(chosen.unwrap_or(0))
            .on_click(cx.listener(|this, ix: &usize, _, cx| {
                this.map_view.entrance = Some(*ix);
                cx.notify();
            }));
        for name in &names {
            doors = doors.child(Tab::new().label(name.to_string()));
        }
        let tip = div()
            .id("map-tip")
            .p(px(3.))
            .tooltip(text_tip(
                "游戏里按 M 打开小地图，左键点传送门或 NPC 图标，可以直接到它旁边。\n\
                         售票员免费送人，但要先退队。"
                    .to_string(),
            ))
            .child(
                Icon::new(LucideIcon::Lightbulb)
                    .size(px(15.))
                    .text_color(pal.text_dimmed),
            );
        h_flex()
            .w_full()
            .flex_wrap()
            .items_center()
            .gap_x(px(20.))
            .gap_y(px(10.))
            .child(
                h_flex()
                    .gap(px(8.))
                    .items_center()
                    .child(label("出发"))
                    .child(towns)
                    .child(tip),
            )
            .when(names.len() > 1, |d| {
                d.child(
                    h_flex()
                        .gap(px(8.))
                        .items_center()
                        .child(label("入口"))
                        .child(doors),
                )
            })
    }

    /// One zone of the way: what to use there, and the map with a pin on it.
    fn render_step(
        &self,
        ix: usize,
        hop: &Hop,
        width: f32,
        map_h: f32,
        pal: Palette,
        cx: &mut Context<Self>,
    ) -> AnyElement {
        let world = &self.catalog.world;
        let zone = &world.zones[&hop.zone];
        let exit = &zone.exits[hop.exit];
        let id = hop.zone;
        let to = world.target_name(hop.target);
        let pin = Pin {
            at: exit.at,
            icon: exit_icon(exit, hop.target),
            face: None,
            label: to.to_string(),
        };
        let (verb, last) = match (&exit.way, hop.target) {
            (Way::Npc(npc), _) => (format!("找{npc}，去"), false),
            (_, Target::Door(_)) => ("进".to_string(), true),
            _ => ("走传送门，去".to_string(), false),
        };
        let mut tips = vec![format!("{verb}「{to}」")];
        if exit.targets.len() > 1 {
            tips.push(format!(
                "这个门通往 {} 个地方，选「{to}」",
                exit.targets.len()
            ));
        }
        if matches!(exit.way, Way::Npc(_)) {
            tips.push("免费，但要先退队".to_string());
        }
        if exit.level > 0 {
            tips.push(format!("{} 级开放", exit.level));
        }

        let caption = v_flex()
            .id(("map-caption", ix))
            .h(px(CAPTION_H))
            .flex_none()
            .w_full()
            .justify_center()
            .px(px(12.))
            .gap(px(5.))
            .tooltip(text_tip(tips.join("\n")))
            .child(
                h_flex()
                    .w_full()
                    .items_center()
                    .gap(px(8.))
                    .child(
                        h_flex()
                            .size(px(19.))
                            .flex_none()
                            .items_center()
                            .justify_center()
                            .rounded_full()
                            .bg(pal.accent)
                            .text_size(px(11.5))
                            .font_semibold()
                            .text_color(white())
                            .child((ix + 1).to_string()),
                    )
                    .child(
                        div()
                            .min_w_0()
                            .truncate()
                            .text_size(px(14.))
                            .font_semibold()
                            .text_color(pal.text)
                            .child(zone.name.clone()),
                    ),
            )
            .child(
                h_flex()
                    .w_full()
                    .items_center()
                    .gap(px(5.))
                    .text_size(px(12.5))
                    .child(
                        Icon::new(exit_icon(exit, hop.target))
                            .size(px(14.))
                            .flex_none()
                            .text_color(pal.accent),
                    )
                    .child(
                        h_flex()
                            .flex_1()
                            .min_w_0()
                            .child(div().flex_none().text_color(pal.text_muted).child(
                                match &exit.way {
                                    Way::Npc(_) => "找售票员去",
                                    Way::Gate(_) if last => "进门",
                                    Way::Gate(_) => "传送到",
                                },
                            ))
                            .child(
                                div()
                                    .min_w_0()
                                    .truncate()
                                    .pl(px(5.))
                                    .font_medium()
                                    .text_color(pal.text)
                                    .child(to.to_string()),
                            ),
                    ),
            );

        theme::surface_card(pal, cx)
            .w(px(width))
            .flex_none()
            .overflow_hidden()
            .child(caption)
            .child(
                div()
                    .id(("map-step", ix))
                    .role(Role::Button)
                    .aria_label(format!("放大 {}", zone.name))
                    .cursor_pointer()
                    .on_click(cx.listener(move |this, _, _, cx| {
                        this.map_view.zoom = Some(id);
                        cx.notify();
                    }))
                    .child(self.render_zone(
                        zone,
                        Some(pin),
                        hop.from,
                        (width - 2., map_h),
                        Exits::Dots,
                        pal,
                        cx,
                    )),
            )
            .into_any_element()
    }

    /// The picture of a zone with its exits and the pin.
    #[allow(clippy::too_many_arguments)]
    pub(super) fn render_zone(
        &self,
        zone: &Zone,
        goal: Option<Pin>,
        from: Option<Spot>,
        (width, height): (f32, f32),
        exits: Exits,
        pal: Palette,
        cx: &mut Context<Self>,
    ) -> AnyElement {
        let named = exits == Exits::Named;
        let world = &self.catalog.world;
        let image = self.icon(&IconId::Zone(zone.grid.clone()), cx);
        let crop = self.icons.borrow().zone_crop(&zone.grid);
        let side = width.min(height);
        let (left, top) = ((width - side) / 2., (height - side) / 2.);
        // Without a picture the gates still show the directions.
        let [crop_x, crop_y, crop_w, crop_h] = crop.unwrap_or([0., 0., 1., 1.]);
        let point = |spot: Spot| {
            let [u, v] = zone.share(spot);
            (
                left + (u - crop_x) / crop_w * side,
                top + (v - crop_y) / crop_h * side,
            )
        };

        let across = zone.exits.iter().filter_map(|exit| Some(point(exit.at?).0));
        let (first, last) = across.fold((f32::MAX, f32::MIN), |(a, b), x| (a.min(x), b.max(x)));
        // Near the edge of the frame there is only room on the inner side.
        let outward =
            |x: f32| x < LABEL_ROOM || (x >= (first + last) / 2. && width - x > LABEL_ROOM);

        let mut frame = div()
            .relative()
            .w(px(width))
            .h(px(height))
            .flex_none()
            .overflow_hidden()
            .rounded_b(px(11.))
            .when(named, |d| d.rounded(px(11.)))
            // The ground of the zone pictures is see-through black and needs a lighter backdrop.
            .bg(if theme::is_dark(cx) {
                hsla(0.61, 0.05, 0.36, 1.)
            } else {
                pal.muted_surface
            });
        if let Some(image) = image {
            frame = frame.child(
                img(image)
                    .absolute()
                    .left(px(left))
                    .top(px(top))
                    .size(px(side)),
            );
        }

        if let Some(spot) = from {
            let (x, y) = point(spot);
            frame = frame.child(
                div()
                    .id("map-from")
                    .absolute()
                    .left(px(x - 7.))
                    .top(px(y - 7.))
                    .size(px(14.))
                    .rounded_full()
                    .border_2()
                    .border_color(white())
                    .bg(pal.status_ok)
                    .shadow_sm()
                    .tooltip(text_tip("从这里进来".to_string())),
            );
        }

        let goal_spot = goal.as_ref().and_then(|pin| pin.at);
        let mut seen: Vec<Spot> = goal_spot.into_iter().collect();
        let shown = if exits == Exits::Hidden {
            &[]
        } else {
            zone.exits.as_slice()
        };
        for (ix, exit) in shown.iter().enumerate() {
            let Some(at) = exit.at else { continue };
            // A ticket seller is listed once per town.
            if seen.contains(&at) {
                continue;
            }
            seen.push(at);
            let (x, y) = point(at);
            let names: Vec<&str> = zone
                .exits
                .iter()
                .filter(|other| other.at == Some(at))
                .flat_map(|other| &other.targets)
                .map(|target| world.target_name(*target))
                .collect();
            let label = match &exit.way {
                Way::Npc(npc) => npc.clone(),
                Way::Gate(_) => names.join(" / "),
            };
            let tip = match &exit.way {
                Way::Npc(npc) => format!("{npc}\n{}", names.join("、")),
                Way::Gate(_) => names.join("\n"),
            };
            let target = exit.targets[0];
            let icon = exit_icon(exit, target);
            let ink = match target {
                Target::Door(_) => pal.status_err,
                Target::Zone(..) => pal.accent,
            };
            let size = if named { 24. } else { 14. };
            frame = frame.child(
                h_flex()
                    .id(("map-exit", ix))
                    .role(Role::Button)
                    .aria_label(label.clone())
                    .absolute()
                    .top(px(y - size / 2.))
                    // Names point away from the middle, where they would cover each other.
                    .map(|d| {
                        if outward(x) {
                            d.left(px(x - size / 2.))
                        } else {
                            d.right(px(width - x - size / 2.)).flex_row_reverse()
                        }
                    })
                    .items_center()
                    .gap(px(4.))
                    .cursor_pointer()
                    .tooltip(text_tip(tip))
                    .on_click(cx.listener(move |this, _, _, cx| {
                        cx.stop_propagation();
                        this.follow(target);
                        cx.notify();
                    }))
                    .child(
                        h_flex()
                            .size(px(size))
                            .flex_none()
                            .items_center()
                            .justify_center()
                            .rounded_full()
                            .border_1()
                            .border_color(if named { ink } else { pal.border })
                            .bg(pal.card_surface)
                            .shadow_sm()
                            .child(if named {
                                Icon::new(icon)
                                    .size(px(13.))
                                    .text_color(ink)
                                    .into_any_element()
                            } else {
                                div()
                                    .size(px(6.))
                                    .rounded_full()
                                    .bg(pal.text_dimmed)
                                    .into_any_element()
                            }),
                    )
                    .when(named, |d| {
                        d.child(
                            div()
                                .flex_none()
                                .max_w(px(170.))
                                .truncate()
                                .px(px(7.))
                                .py(px(2.))
                                .rounded(px(6.))
                                .bg(pal.card_surface)
                                .border_1()
                                .border_color(pal.border)
                                .text_size(px(12.))
                                .text_color(pal.text)
                                .child(label),
                        )
                    }),
            );
        }

        if let (Some(pin), Some(spot)) = (goal, goal_spot) {
            let face = pin.face.and_then(|face| self.icon(&face, cx));
            let (x, y) = point(spot);
            let ring = PIN + 16.;
            frame = frame.child(
                h_flex()
                    .id("map-goal")
                    .absolute()
                    .left(px(x - ring / 2.))
                    .top(px(y - ring / 2.))
                    .size(px(ring))
                    .items_center()
                    .justify_center()
                    .rounded_full()
                    .bg(pal.accent.opacity(0.25))
                    .tooltip(text_tip(pin.label.clone()))
                    .child(
                        h_flex()
                            .size(px(PIN))
                            .items_center()
                            .justify_center()
                            .rounded_full()
                            .border_2()
                            .border_color(white())
                            .bg(pal.accent)
                            .shadow_md()
                            .map(|d| match face {
                                Some(face) => d.child(img(face).size_full().rounded_full()),
                                None => {
                                    d.child(Icon::new(pin.icon).size(px(15.)).text_color(white()))
                                }
                            }),
                    ),
            );
            if named {
                frame = frame.child(
                    div()
                        .absolute()
                        .map(|d| {
                            if outward(x) {
                                d.left(px(x + PIN / 2. + 5.))
                            } else {
                                d.right(px(width - x + PIN / 2. + 5.))
                            }
                        })
                        .top(px(y - 13.))
                        .px(px(9.))
                        .py(px(3.))
                        .rounded(px(7.))
                        .bg(pal.accent)
                        .text_size(px(13.))
                        .font_medium()
                        .text_color(white())
                        .child(pin.label),
                );
            }
        }
        frame.into_any_element()
    }

    /// Opens what an exit leads to: the map of a zone, or the place behind a door.
    fn follow(&mut self, target: Target) {
        self.map_view.guest = None;
        match target {
            Target::Zone(id, _) => self.map_view.zoom = Some(id),
            Target::Door(door) => {
                let places = &self.catalog.world.places;
                let found = places
                    .iter()
                    .position(|p| p.entrances.iter().any(|entrance| entrance.door == door));
                if let Some(ix) = found {
                    self.open_place(ix);
                }
            }
        }
    }

    /// Shows the way to a place, with its tab open.
    pub(super) fn open_place(&mut self, place: usize) {
        let kind = self.catalog.world.places[place].kind;
        self.map_view.open(place);
        self.map_view.tab = TABS.iter().position(|tab| tab.0 == kind).unwrap_or(0);
    }

    /// One zone in full size with the names of all its exits.
    fn render_zone_page(
        &self,
        id: i32,
        current: usize,
        width: f32,
        height: f32,
        pal: Palette,
        cx: &mut Context<Self>,
    ) -> AnyElement {
        let place = &self.catalog.world.places[current];
        let zone = &self.catalog.world.zones[&id];
        let hop = self.map_route(place).1.into_iter().find(|h| h.zone == id);
        let guest = self.map_view.guest.as_ref();
        let goal = match (guest, hop) {
            (Some(guest), _) => Some(guest.pin.clone()),
            (None, Some(hop)) => Some(Pin {
                at: zone.exits[hop.exit].at,
                icon: exit_icon(&zone.exits[hop.exit], hop.target),
                face: None,
                label: self.catalog.world.target_name(hop.target).to_string(),
            }),
            (None, None) => None,
        };
        let from = hop.filter(|_| guest.is_none()).and_then(|hop| hop.from);
        let back = guest.map_or(&place.name, |guest| &guest.back).clone();
        let map_h = (height - 36. - 2. * theme::GAP - 2. * PAD - 32. - 14. - 6.).max(260.);
        v_flex()
            .w_full()
            .gap(px(14.))
            .child(
                h_flex()
                    .w_full()
                    .h(px(32.))
                    .items_center()
                    .gap(px(10.))
                    .child(
                        theme::tool_button("map-back")
                            .icon(Icon::new(LucideIcon::ArrowLeft))
                            .label(back)
                            .on_click(cx.listener(|this, _, _, cx| {
                                this.map_view.zoom = None;
                                if this.map_view.guest.take().is_some() {
                                    this.active_page = NavPage::Quests;
                                }
                                cx.notify();
                            })),
                    )
                    .child(
                        div()
                            .text_size(px(18.))
                            .font_semibold()
                            .text_color(pal.text)
                            .child(zone.name.clone()),
                    ),
            )
            .child(
                theme::surface_card(pal, cx)
                    .w_full()
                    .overflow_hidden()
                    .child(self.render_zone(
                        zone,
                        goal,
                        from,
                        (width - 2., map_h),
                        Exits::Named,
                        pal,
                        cx,
                    )),
            )
            .into_any_element()
    }

    /// The modes of a nest, or the dungeons that share the door.
    fn render_stages(
        &self,
        current: usize,
        place: &Place,
        entrance: Entrance,
        pal: Palette,
        cx: &mut Context<Self>,
    ) -> impl IntoElement + use<> {
        let world = &self.catalog.world;
        let shared = place.kind == Kind::Dungeon;
        let mut stages: Vec<&Stage> = if shared {
            world.doors[&entrance.door].stages.iter().collect()
        } else {
            world.stages(place, entrance.door).collect()
        };
        if matches!(place.kind, Kind::Nest | Kind::Raid) {
            stages.sort_by_key(|stage| stage.mode_rank());
        }
        let title = if shared {
            "同一个门里的副本"
        } else if stages.iter().any(|stage| stage.label(place) == stage.name) {
            "可选关卡"
        } else {
            "难度"
        };
        let mut cards: Vec<AnyElement> = Vec::new();
        for stage in stages {
            let own = place.has(stage.map);
            let other = (!own)
                .then(|| world.places.iter().position(|p| p.has(stage.map)))
                .flatten()
                .filter(|&ix| ix != current);
            cards.push(self.render_stage(stage, place, shared && own, other, pal, cx));
        }
        v_flex()
            .w_full()
            .gap(px(8.))
            .child(kit::group_title(title, pal))
            .child(h_flex().w_full().flex_wrap().gap(px(10.)).children(cards))
    }

    fn render_stage(
        &self,
        stage: &Stage,
        place: &Place,
        marked: bool,
        other: Option<usize>,
        pal: Palette,
        cx: &mut Context<Self>,
    ) -> AnyElement {
        let map = stage.map;
        let command = format!("/go {map}");
        let copy = command.clone();
        let mut marks: Vec<AnyElement> = vec![
            div()
                .flex_none()
                .text_size(px(12.))
                .text_color(pal.text_muted)
                .child(level_text(stage.level, stage.level_top))
                .into_any_element(),
            mark(
                LucideIcon::Users,
                party_text(stage.party_min, stage.party_max),
                pal.text_muted,
            )
            .into_any_element(),
        ];
        if stage.weekly > 0 {
            marks.push(
                mark(
                    LucideIcon::CalendarDays,
                    format!("每周 {} 次", stage.weekly),
                    pal.text_muted,
                )
                .into_any_element(),
            );
        }
        let ticket = stage.ticket.map(|(id, count)| {
            let item = self.item_by_id(id);
            let name = item.map_or_else(|| format!("#{id}"), |item| item.name.clone());
            let icon = item.map(|item| IconId::Item(item.icon_index));
            h_flex()
                .id(("map-ticket", map as usize))
                .flex_none()
                .items_center()
                .gap(px(3.))
                .tooltip(text_tip(format!("门票：{name} ×{count}")))
                .child(self.render_icon(icon.as_ref(), LucideIcon::Ticket, 26., pal, cx))
                .when(count > 1, |d| {
                    d.child(
                        div()
                            .text_size(px(12.))
                            .text_color(pal.text_muted)
                            .child(format!("×{count}")),
                    )
                })
        });

        h_flex()
            .id(("map-stage", map as usize))
            .flex_none()
            .items_center()
            .gap(px(12.))
            .pl(px(14.))
            .pr(px(8.))
            .h(px(54.))
            .rounded(px(11.))
            .border_1()
            .border_color(if marked { pal.accent } else { pal.border })
            .bg(if marked {
                pal.accent_soft
            } else {
                pal.card_surface
            })
            .when_some(other, |d, ix| {
                d.cursor_pointer()
                    .hover(move |s| s.bg(pal.hover_bg))
                    .on_click(cx.listener(move |this, _, _, cx| {
                        this.map_view.open(ix);
                        cx.notify();
                    }))
            })
            .child(
                v_flex()
                    .gap(px(4.))
                    .child(
                        h_flex()
                            .gap(px(6.))
                            .items_center()
                            .child(
                                div()
                                    .text_size(px(13.5))
                                    .font_semibold()
                                    .text_color(pal.text)
                                    .child(stage.label(place).to_string()),
                            )
                            .when(stage.mission, |d| {
                                d.child(kit::pill("需前置任务", pal.status_warn))
                            }),
                    )
                    .child(h_flex().gap(px(10.)).children(marks)),
            )
            .children(ticket)
            .child(
                theme::row_button(("map-go", map as usize))
                    .icon(Icon::new(LucideIcon::Terminal).size(px(14.)))
                    .tooltip(format!("复制 GM 指令 {command}"))
                    .on_click(cx.listener(move |this, _, window, cx| {
                        cx.stop_propagation();
                        this.copy_text(copy.clone(), "GM 指令", window, cx);
                    })),
            )
            .into_any_element()
    }
}
