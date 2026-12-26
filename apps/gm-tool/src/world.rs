//! Zones, their gates, and the way from a town to every dungeon, nest and raid.
//!
//! `maptable.dnt` names the targets of each gate the way `CDNGameDataManager` reads them:
//! `_GateN_MapIndex_txt` is a `;` list, and an ID that is no map is a row of `stagesettable.dnt`,
//! the door that offers up to five dungeons. Where a gate stands comes from the event areas of the
//! zone (`CEtWorldEventArea::Load`), like the gate icons of the zone map in the client.

use crate::dnt::{self, Row};
use crate::game_files::GameData;
use crate::models::{GameMap, GameNpc};
use std::collections::{BTreeMap, HashMap, HashSet};
use std::sync::Arc;

const GATES: usize = 15;
const DOOR_DUNGEONS: usize = 5;
/// Dummy bytes and signal data behind the head of an event area.
const AREA_TAIL: usize = 508 + 1024;
/// A loading screen counts as much as walking this far.
const HOP_COST: f32 = 15_000.;

/// Ticket sellers: from town, NPC, to town, level the dialogue asks for.
/// Source: `script/talk_npc/n069_*`, `n070_*` and `n366_*` to `n369_*`; the ride is free.
const TICKETS: &[(i32, i32, i32, i32)] = &[
    (1, 366, 5, 9),
    (1, 366, 8, 9),
    (1, 366, 11, 24),
    (1, 366, 15, 40),
    (5, 367, 1, 9),
    (5, 367, 8, 9),
    (5, 367, 11, 24),
    (5, 367, 15, 40),
    (8, 368, 1, 0),
    (8, 368, 5, 0),
    (8, 69, 11, 24),
    (8, 69, 15, 40),
    (11, 70, 1, 0),
    (11, 70, 5, 0),
    (11, 70, 8, 0),
    (11, 70, 15, 40),
    (15, 369, 1, 0),
    (15, 369, 5, 0),
    (15, 369, 8, 0),
    (15, 369, 11, 0),
];
/// Towns with a ticket seller, in level order.
pub const TOWNS: [i32; 5] = [1, 5, 8, 11, 15];

/// Place inside a zone, in world units from the lower left corner.
pub type Spot = [f32; 2];

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Target {
    /// Zone, and the start position the player arrives at.
    Zone(i32, i32),
    Door(i32),
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub enum Way {
    Gate(i32),
    /// Name of the ticket seller.
    Npc(String),
}

/// Something in a zone that leads elsewhere.
#[derive(Debug, Clone)]
pub struct Exit {
    pub way: Way,
    pub at: Option<Spot>,
    pub targets: Vec<Target>,
    pub level: i32,
}

#[derive(Debug, Clone)]
pub struct Zone {
    pub name: String,
    /// Folder below `mapdata/grid`, lower case.
    pub grid: Arc<str>,
    size: Spot,
    starts: HashMap<i32, Spot>,
    pub npcs: HashMap<i32, Spot>,
    pub exits: Vec<Exit>,
}

impl Zone {
    /// Share of the zone picture from its left and upper edge.
    pub fn share(&self, spot: Spot) -> Spot {
        [spot[0] / self.size[0], 1. - spot[1] / self.size[1]]
    }

    /// Turns a position counted from the middle of the zone into a spot.
    pub fn spot_from_middle(&self, [x, z]: Spot) -> Spot {
        [x + self.size[0] / 2., z + self.size[1] / 2.]
    }

    pub fn start(&self, index: i32) -> Option<Spot> {
        self.starts
            .get(&index)
            .or_else(|| self.starts.get(&1))
            .copied()
    }
}

#[derive(Debug, Clone)]
pub struct Door {
    pub name: String,
    /// File stem of its picture below `dungeonimage`, lower case.
    pub image: Arc<str>,
    pub stages: Vec<Stage>,
}

/// One dungeon, or one difficulty of a nest.
#[derive(Debug, Clone)]
pub struct Stage {
    pub map: i32,
    pub name: String,
    sub_type: i32,
    pub level: i32,
    /// Highest recommended level.
    pub level_top: i32,
    pub party_min: i32,
    pub party_max: i32,
    /// Entry ticket: item and count.
    pub ticket: Option<(i32, i32)>,
    /// Clears per week, 0 without a limit.
    pub weekly: i32,
    /// An earlier mission must be done.
    pub mission: bool,
}

impl Stage {
    /// What to call the stage within `place`: its difficulty, or its name if the place mixes several.
    pub fn label(&self, place: &Place) -> &str {
        match split_mode(&self.name) {
            (base, _) if base != place.name => &self.name,
            (_, "") if matches!(place.kind, Kind::Nest | Kind::Raid) => "普通",
            (_, "") => &self.name,
            (_, mode) => mode.strip_suffix("模式").unwrap_or(mode),
        }
    }

    /// Order of the modes from the easiest to the hardest.
    pub fn mode_rank(&self) -> i32 {
        match split_mode(&self.name).1 {
            "练习模式" => 0,
            "" => 1,
            "英雄模式" => 2,
            _ => 3,
        }
    }
}

/// `name` split into the nest and its mode in full-width brackets.
fn split_mode(name: &str) -> (&str, &str) {
    match name.split_once('（') {
        Some((base, mode)) if !base.is_empty() => (base.trim_end(), mode.trim_end_matches('）')),
        _ => (name, ""),
    }
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, PartialOrd, Ord)]
pub enum Kind {
    Nest,
    Raid,
    Dungeon,
    Other,
}

/// A door as it stands in one zone.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct Entrance {
    pub zone: i32,
    pub exit: usize,
    pub door: i32,
}

/// What the player looks for: a nest with all its modes, or a single dungeon.
#[derive(Debug, Clone)]
pub struct Place {
    pub kind: Kind,
    pub name: String,
    pub image: Arc<str>,
    pub level: i32,
    pub level_top: i32,
    /// Largest party.
    pub party: i32,
    /// Best stocked door first.
    pub entrances: Vec<Entrance>,
    /// Maps of this place.
    maps: Vec<i32>,
    haystack: String,
}

impl Place {
    pub fn matches(&self, query: &str) -> bool {
        self.haystack.contains(query)
    }

    pub fn has(&self, map: i32) -> bool {
        self.maps.contains(&map)
    }
}

/// One zone of a route and what to use there.
#[derive(Debug, Clone, Copy, PartialEq)]
pub struct Hop {
    pub zone: i32,
    /// Where the player comes in.
    pub from: Option<Spot>,
    pub exit: usize,
    pub target: Target,
}

#[derive(Debug, Clone, Default)]
pub struct World {
    pub zones: BTreeMap<i32, Zone>,
    pub doors: BTreeMap<i32, Door>,
    pub places: Vec<Place>,
}

impl World {
    pub fn load(
        data: &GameData,
        maps: &[GameMap],
        npcs: &[GameNpc],
        text: impl Fn(i32) -> String,
    ) -> Self {
        let rows = |file: &str, cols: &[String]| -> Vec<Row> {
            let cols: Vec<&str> = cols.iter().map(String::as_str).collect();
            data.file(file)
                .and_then(|file| dnt::read_rows(file, &cols).ok())
                .unwrap_or_default()
        };

        let maps: HashMap<i32, &GameMap> = maps.iter().map(|map| (map.id, map)).collect();
        let mut cols = vec!["_EnterConditionTableID".into(), "_MaxClearCount".into()];
        for gate in 1..=GATES {
            cols.push(format!("_Gate{gate}_MapIndex_txt"));
            cols.push(format!("_Gate{gate}_StartGate_txt"));
        }
        let map_rows: HashMap<i32, Row> = rows("ext/maptable.dnt", &cols)
            .into_iter()
            .map(|row| (row.id, row))
            .collect();

        let conditions: HashMap<i32, Row> = rows(
            "ext/stageentertable.dnt",
            &[
                "_LvlMin",
                "_PartyOneNumMin",
                "_PartyOneNumMax",
                "_NeedItemID",
                "_NeedItemCount",
                "_NeedMission",
                "_RecommendEasyLevel",
                "_RecommendNormalLevel",
                "_RecommendHardLevel",
                "_RecommendVeryHardLevel",
                "_RecommendNightmareLevel",
            ]
            .map(String::from),
        )
        .into_iter()
        .map(|row| (row.id, row))
        .collect();
        let stage = |map: i32| -> Option<Stage> {
            let info = maps.get(&map)?;
            let row = map_rows.get(&map)?;
            let none = Row {
                id: 0,
                nums: vec![0; 11],
                texts: Vec::new(),
            };
            let need = &conditions.get(&row.nums[0]).unwrap_or(&none).nums;
            let level = need[0].max(1);
            Some(Stage {
                map,
                name: info.name.clone(),
                sub_type: info.map_sub_type,
                level,
                level_top: need[6..].iter().copied().max().unwrap_or(0).max(level),
                party_min: need[1].max(1),
                party_max: need[2].max(1),
                ticket: (need[3] > 0).then(|| (need[3], need[4].max(1))),
                weekly: row.nums[1].max(0),
                mission: need[5] > 0,
            })
        };

        let mut cols = vec!["_Title".to_string(), "_GateEnterImage".into()];
        cols.extend((1..=DOOR_DUNGEONS).map(|n| format!("_MapIndex{n}")));
        let doors: BTreeMap<i32, Door> = rows("ext/stagesettable.dnt", &cols)
            .into_iter()
            .map(|row| {
                let image = row.texts[1].to_ascii_lowercase();
                let door = Door {
                    name: text(row.nums[0]),
                    image: image.trim_end_matches(".dds").into(),
                    stages: row.nums[2..].iter().filter_map(|&map| stage(map)).collect(),
                };
                (row.id, door)
            })
            .collect();

        let gate_levels: HashMap<(i32, i32), i32> = rows(
            "ext/mapgatetable.dnt",
            &["_MapIndex", "_GateIndex", "_PermitPlayerLevel"].map(String::from),
        )
        .iter()
        .map(|row| ((row.nums[0], row.nums[1]), row.nums[2]))
        .collect();

        // Only zones that can be reached from a town matter: the tables still hold old and test maps.
        let mut zones = BTreeMap::new();
        let mut open: Vec<i32> = TOWNS.to_vec();
        while let Some(id) = open.pop() {
            if zones.contains_key(&id) {
                continue;
            }
            let (Some(info), Some(row)) = (maps.get(&id), map_rows.get(&id)) else {
                continue;
            };
            let grid = info.tool_name.to_ascii_lowercase();
            let areas = data
                .grid_file(&grid, "0_0/eventareainfo.ini")
                .and_then(|file| read_areas(&file));
            let mut exits = Vec::new();
            for gate in 1..=GATES {
                let at = areas
                    .as_ref()
                    .and_then(|areas| areas.gates.get(&(gate as i32)));
                if areas.is_some() && at.is_none() {
                    // The table knows a gate that was never built.
                    continue;
                }
                let starts = numbers(&row.texts[gate * 2 + 1]);
                let targets: Vec<Target> = numbers(&row.texts[gate * 2])
                    .into_iter()
                    .enumerate()
                    .filter_map(|(ix, to)| {
                        if doors.contains_key(&to) && !maps.contains_key(&to) {
                            return Some(Target::Door(to));
                        }
                        let start = starts.get(ix).copied().unwrap_or(1);
                        (maps.get(&to)?.map_type < 3).then_some(Target::Zone(to, start))
                    })
                    .collect();
                if targets.is_empty() {
                    continue;
                }
                exits.push(Exit {
                    way: Way::Gate(gate as i32),
                    at: at.copied(),
                    targets,
                    level: gate_levels.get(&(id, gate as i32)).copied().unwrap_or(0),
                });
            }
            for &(_, npc, to, level) in TICKETS.iter().filter(|ticket| ticket.0 == id) {
                let name = npcs
                    .iter()
                    .find(|n| n.id == npc)
                    .map_or_else(|| "售票员".to_string(), |n| n.name.clone());
                exits.push(Exit {
                    way: Way::Npc(name),
                    at: areas
                        .as_ref()
                        .and_then(|areas| areas.npcs.get(&npc).copied()),
                    targets: vec![Target::Zone(to, 1)],
                    level,
                });
            }
            open.extend(exits.iter().flat_map(|exit| &exit.targets).filter_map(
                |target| match target {
                    Target::Zone(to, _) => Some(*to),
                    Target::Door(_) => None,
                },
            ));
            let size = data
                .grid_file(&grid, "gridinfo.ini")
                .and_then(|file| read_size(&file))
                .unwrap_or([20_000.; 2]);
            let Areas { starts, npcs, .. } = areas.unwrap_or_default();
            zones.insert(
                id,
                Zone {
                    name: info.name.clone(),
                    grid: grid.into(),
                    size,
                    starts,
                    npcs,
                    exits,
                },
            );
        }

        let places = find_places(&zones, &doors);
        Self {
            zones,
            doors,
            places,
        }
    }

    /// Cheapest way from a town to an entrance: few loading screens first, then little walking.
    pub fn route(&self, town: i32, to: Entrance) -> Option<Vec<Hop>> {
        Some(self.route_with_cost(town, to)?.0)
    }

    /// Zones with an entrance to the place, each name once: some zones exist once per continent.
    pub fn entrance_names<'a>(&'a self, place: &Place) -> Vec<&'a str> {
        let mut names = Vec::new();
        for entrance in &place.entrances {
            let name = self.target_name(Target::Zone(entrance.zone, 1));
            if !names.contains(&name) {
                names.push(name);
            }
        }
        names
    }

    /// The entrance that is the quickest to reach from a town, in any zone or in those of one name.
    pub fn nearest(&self, town: i32, place: &Place, zone_name: Option<&str>) -> Option<Entrance> {
        place
            .entrances
            .iter()
            .filter(|e| {
                zone_name.is_none_or(|name| self.target_name(Target::Zone(e.zone, 1)) == name)
            })
            .filter_map(|to| Some((*to, self.route_with_cost(town, *to)?.1)))
            .min_by(|a, b| a.1.total_cmp(&b.1))
            .map(|(to, _)| to)
    }

    fn route_with_cost(&self, town: i32, to: Entrance) -> Option<(Vec<Hop>, f32)> {
        type Node = (i32, i32);
        let mut cost: HashMap<Node, f32> = HashMap::from([((town, 1), 0.)]);
        let mut came: HashMap<Node, (Node, Hop)> = HashMap::new();
        let mut done: HashSet<Node> = HashSet::new();
        let walk = |from: Option<Spot>, to: Option<Spot>| match (from, to) {
            (Some(a), Some(b)) => (a[0] - b[0]).hypot(a[1] - b[1]),
            _ => 0.,
        };
        let mut best: Option<(Node, Hop, f32)> = None;
        // The graph has a few dozen nodes, so a plain scan replaces the queue.
        while let Some((&node, &so_far)) = cost
            .iter()
            .filter(|(node, _)| !done.contains(*node))
            .min_by(|a, b| a.1.total_cmp(b.1).then(a.0.cmp(b.0)))
        {
            done.insert(node);
            let Some(zone) = self.zones.get(&node.0) else {
                continue;
            };
            let from = zone.start(node.1);
            if node.0 == to.zone
                && let Some(exit) = zone.exits.get(to.exit)
            {
                let total = so_far + walk(from, exit.at);
                if best.as_ref().is_none_or(|best| total < best.2) {
                    let hop = Hop {
                        zone: node.0,
                        from,
                        exit: to.exit,
                        target: Target::Door(to.door),
                    };
                    best = Some((node, hop, total));
                }
            }
            for (ix, exit) in zone.exits.iter().enumerate() {
                for &target in &exit.targets {
                    let Target::Zone(next, start) = target else {
                        continue;
                    };
                    let total = so_far + HOP_COST + walk(from, exit.at);
                    let next = (next, start);
                    if cost.get(&next).is_none_or(|old| total < *old) {
                        cost.insert(next, total);
                        let hop = Hop {
                            zone: node.0,
                            from,
                            exit: ix,
                            target,
                        };
                        came.insert(next, (node, hop));
                    }
                }
            }
        }
        let (mut node, last, total) = best?;
        let mut hops = vec![last];
        while let Some((before, hop)) = came.get(&node) {
            hops.push(*hop);
            node = *before;
        }
        hops.reverse();
        Some((hops, total))
    }

    /// First zone an NPC stands in.
    pub fn zone_of_npc(&self, npc: i32) -> Option<i32> {
        let mut zones = self.zones.iter();
        zones.find_map(|(id, zone)| zone.npcs.contains_key(&npc).then_some(*id))
    }

    pub fn target_name(&self, target: Target) -> &str {
        match target {
            Target::Zone(id, _) => self.zones.get(&id).map(|zone| zone.name.as_str()),
            Target::Door(id) => self.doors.get(&id).map(|door| door.name.as_str()),
        }
        .unwrap_or_default()
    }

    /// The stages behind one entrance that belong to the place.
    pub fn stages<'a>(&'a self, place: &'a Place, door: i32) -> impl Iterator<Item = &'a Stage> {
        self.doors
            .get(&door)
            .into_iter()
            .flat_map(|door| &door.stages)
            .filter(|stage| place.has(stage.map))
    }
}

/// Splits the `;` lists of the gate columns.
fn numbers(text: &str) -> Vec<i32> {
    text.split(';')
        .filter_map(|part| part.trim().parse().ok())
        .filter(|&n| n > 0)
        .collect()
}

fn kind_of(door: &Door) -> Kind {
    match door.stages[0].sub_type {
        0 => Kind::Dungeon,
        1 | 8 if door.name.contains("龙巢穴") => Kind::Raid,
        1 | 8 => Kind::Nest,
        _ => Kind::Other,
    }
}

/// Groups the doors that open the same dungeons.
fn find_places(zones: &BTreeMap<i32, Zone>, doors: &BTreeMap<i32, Door>) -> Vec<Place> {
    let mut entrances: Vec<Entrance> = Vec::new();
    for (&zone, info) in zones {
        for (exit, way) in info.exits.iter().enumerate() {
            for target in &way.targets {
                if let Target::Door(door) = *target
                    && !doors[&door].stages.is_empty()
                {
                    entrances.push(Entrance { zone, exit, door });
                }
            }
        }
    }
    // A door with more modes tells more about its place than one with a single mode.
    entrances.sort_by_key(|e| std::cmp::Reverse(doors[&e.door].stages.len()));

    let mut places: Vec<Place> = Vec::new();
    for entrance in entrances {
        let door = &doors[&entrance.door];
        let kind = kind_of(door);
        let groups: Vec<Vec<&Stage>> = if kind == Kind::Dungeon {
            door.stages.iter().map(|stage| vec![stage]).collect()
        } else {
            vec![door.stages.iter().collect()]
        };
        for group in groups {
            let known = places
                .iter_mut()
                .find(|place| group.iter().any(|stage| place.has(stage.map)));
            if let Some(place) = known {
                place.entrances.push(entrance);
                for stage in group {
                    if !place.has(stage.map) {
                        place.maps.push(stage.map);
                    }
                }
                continue;
            }
            let base = split_mode(&group[0].name).0;
            let same = group.iter().all(|stage| split_mode(&stage.name).0 == base);
            places.push(Place {
                kind,
                name: if same { base } else { &door.name }.to_string(),
                image: door.image.clone(),
                level: group.iter().map(|s| s.level).min().unwrap_or(0),
                level_top: group.iter().map(|s| s.level_top).max().unwrap_or(0),
                party: group.iter().map(|s| s.party_max).max().unwrap_or(0),
                entrances: vec![entrance],
                maps: group.iter().map(|s| s.map).collect(),
                haystack: String::new(),
            });
        }
    }
    for place in &mut places {
        let mut words = vec![place.name.clone()];
        for entrance in &place.entrances {
            let door = &doors[&entrance.door];
            words.push(door.name.clone());
            words.push(zones[&entrance.zone].name.clone());
            let own = door.stages.iter().filter(|s| place.maps.contains(&s.map));
            words.extend(own.map(|s| format!("{} {}", s.name, s.map)));
        }
        place.haystack = words.join("\n").to_lowercase();
    }
    places.sort_by_key(|p| {
        let party = std::cmp::Reverse(p.party);
        (p.kind, p.level, p.level_top, party, p.maps[0])
    });
    places
}

#[derive(Default)]
struct Areas {
    gates: HashMap<i32, Spot>,
    starts: HashMap<i32, Spot>,
    npcs: HashMap<i32, Spot>,
}

/// Width and height of a zone in world units, from `gridinfo.ini`.
fn read_size(file: &[u8]) -> Option<Spot> {
    let at = |at: usize| Some(u32::from_le_bytes(file.get(at..at + 4)?.try_into().ok()?));
    let (width, height) = (at(72)?, at(76)?);
    let ok = (1..=2_000).contains(&width) && (1..=2_000).contains(&height);
    ok.then_some([width as f32 * 100., height as f32 * 100.])
}

/// Finds the gates, start positions and NPCs among the event areas of a zone.
fn read_areas(file: &[u8]) -> Option<Areas> {
    let mut at = 0usize;
    let mut take = |len: usize| {
        let bytes = file.get(at..at.checked_add(len)?)?;
        at += len;
        Some(bytes)
    };
    fn int(bytes: &[u8]) -> Option<usize> {
        let n = i32::from_le_bytes(bytes.try_into().ok()?);
        usize::try_from(n).ok()
    }
    let float = |b: &[u8], at: usize| f32::from_le_bytes([b[at], b[at + 1], b[at + 2], b[at + 3]]);

    let mut areas = Areas::default();
    take(4)?;
    for _ in 0..int(take(4)?)? {
        take(4)?;
        for _ in 0..int(take(4)?)? {
            let len = int(take(4)?)?;
            let name = take(len)?;
            let name = name.split(|&b| b == 0).next().unwrap_or_default();
            let name = String::from_utf8_lossy(name).to_ascii_lowercase();
            // Lower and upper corner, rotation, ID.
            let head = take(32)?;
            take(AREA_TAIL)?;
            for size in [8, 12, 16] {
                let count = int(take(4)?)?;
                take(count.checked_mul(4 + size)?)?;
            }
            let texts = int(take(4)?)?;
            take(texts.checked_mul(4)?)?;
            for _ in 0..texts {
                let len = int(take(4)?)?;
                take(len)?;
            }

            let mut words = name.split_whitespace();
            let kind = match words.next() {
                Some("gate") => &mut areas.gates,
                Some("startposition") => &mut areas.starts,
                Some("npc") => &mut areas.npcs,
                _ => continue,
            };
            if let Some(number) = words.next().and_then(|word| word.parse().ok()) {
                let middle = |axis: usize| (float(head, axis) + float(head, axis + 12)) / 2.;
                kind.entry(number).or_insert([middle(0), middle(8)]);
            }
        }
    }
    Some(areas)
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::icons::{IconIndex, SheetKey};
    use std::path::Path;

    #[test]
    fn splits_gate_lists_and_nest_modes() {
        assert_eq!(numbers("28;33"), [28, 33]);
        assert_eq!(numbers(" 7 ;;0"), [7]);
        assert!(numbers("").is_empty());
        assert_eq!(split_mode("天启巢穴（地狱模式）"), ("天启巢穴", "地狱模式"));
        assert_eq!(split_mode("天启巢穴"), ("天启巢穴", ""));
    }

    #[test]
    fn reads_event_areas() {
        let mut file = Vec::new();
        let int = |file: &mut Vec<u8>, n: i32| file.extend(n.to_le_bytes());
        for n in [0, 1, 1, 2] {
            int(&mut file, n);
        }
        for (name, x) in [("Gate 3", 100f32), ("Npc Item 5", 0.)] {
            int(&mut file, name.len() as i32 + 1);
            file.extend(name.as_bytes());
            file.push(0);
            for v in [x, 0., 40., x + 50., 0., 60., 0.] {
                file.extend(v.to_le_bytes());
            }
            int(&mut file, 1);
            file.extend([0; AREA_TAIL]);
            for n in [0, 0, 0, 1, 0, 2] {
                int(&mut file, n);
            }
            file.extend(*b"a\0");
        }
        let areas = read_areas(&file).unwrap();
        assert_eq!(areas.gates[&3], [125., 50.]);
        assert!(areas.npcs.is_empty());
        assert!(read_areas(&file[..file.len() - 1]).is_none());
    }

    #[test]
    fn finds_a_way_to_every_place() {
        let dir = std::env::var("IRINE_GAMERES").unwrap_or("../../env/GameRes".into());
        let Ok(data) = GameData::open_folder(Path::new(&dir)) else {
            println!("skipped: no GameRes (set IRINE_GAMERES)");
            return;
        };
        let world = dnt::load_catalog(&data).unwrap().world;
        for place in &world.places {
            for town in TOWNS {
                let to = world.nearest(town, place, None).unwrap();
                let hops = world.route(town, to).unwrap();
                let names: Vec<String> = hops
                    .iter()
                    .map(|hop| {
                        let zone = &world.zones[&hop.zone];
                        let exit = &zone.exits[hop.exit];
                        assert!(exit.at.is_some(), "{} {:?}", zone.name, exit.way);
                        assert!(hop.from.is_some(), "{}", zone.name);
                        let share = zone.share(exit.at.unwrap());
                        assert!(share.iter().all(|s| (0. ..=1.).contains(s)));
                        format!("{} [{:?}]", zone.name, exit.way)
                    })
                    .collect();
                if town == 11 {
                    println!(
                        "{:?} {} Lv{}-{} P{} doors {} | {}",
                        place.kind,
                        place.name,
                        place.level,
                        place.level_top,
                        place.party,
                        place.entrances.len(),
                        names.join(" > ")
                    );
                }
            }
        }
        let find = |name: &str| world.places.iter().find(|p| p.name == name).unwrap();
        assert_eq!(find("沙漠龙巢穴").kind, Kind::Raid);
        assert_eq!(find("海龙巢穴").entrances.len(), 2);
        // One guard post per continent, but one name.
        assert_eq!(world.entrance_names(find("憎恨噩梦")), ["警戒关卡"]);
        let nest = find("天启巢穴");
        assert_eq!((nest.kind, nest.level, nest.party), (Kind::Nest, 40, 4));
        let modes: Vec<&str> = world
            .stages(nest, nest.entrances[0].door)
            .map(|stage| stage.label(nest))
            .collect();
        assert_eq!(modes, ["练习", "英雄", "普通", "地狱"]);
        // The first door is the time courtyard of level 60, two targets behind one gate.
        let typhoon = find("台风金巢穴");
        let hops = world.route(11, typhoon.entrances[0]).unwrap();
        let zones: Vec<i32> = hops.iter().map(|hop| hop.zone).collect();
        assert_eq!(zones, [11, 33]);
    }

    #[test]
    fn a_client_has_the_same_world_and_its_pictures() {
        let (Ok(gameres), Ok(client)) = (
            std::env::var("IRINE_GAMERES"),
            std::env::var("IRINE_CLIENT"),
        ) else {
            println!("skipped: set IRINE_GAMERES and IRINE_CLIENT");
            return;
        };
        let folder = GameData::open_folder(Path::new(&gameres)).unwrap();
        let client = Path::new(&client);
        let packed = GameData::open_client(client).unwrap();
        let folder = dnt::load_catalog(&folder).unwrap().world;
        let packed = dnt::load_catalog(&packed).unwrap().world;
        assert!(folder.places.len() > 80);
        let spots = |world: &World| -> Vec<Option<Spot>> {
            let exits = world.zones.values().flat_map(|zone| &zone.exits);
            exits.map(|exit| exit.at).collect()
        };
        assert_eq!(spots(&folder), spots(&packed));

        let index = IconIndex::open(client).unwrap();
        for zone in folder.zones.values() {
            assert!(
                [SheetKey::Zone, SheetKey::SmallZone]
                    .iter()
                    .any(|size| index.sheet(&size(zone.grid.clone())).is_some()),
                "{} {}",
                zone.name,
                zone.grid
            );
        }
        for place in &folder.places {
            let picture = index.sheet(&SheetKey::Door(place.image.clone()));
            assert!(picture.is_some(), "{} {}", place.name, place.image);
        }
    }
}
