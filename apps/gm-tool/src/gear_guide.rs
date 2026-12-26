//! Gear guide: what each second job should wear at every level range, and where this server hands it
//! out. The data is resolved from the server tables beforehand and embedded as `assets/gear-guide.json`.

use serde::Deserialize;
use std::collections::HashMap;
use std::sync::OnceLock;

#[derive(Debug, Deserialize)]
pub struct Guide {
    /// Short stage names for the tab bar, one per entry of `Job::stages`.
    pub stages: Vec<String>,
    pub items: HashMap<i32, Item>,
    pub jobs: Vec<Job>,
}

#[derive(Debug, Deserialize)]
pub struct Item {
    pub name: String,
    pub part: String,
    /// Where the item comes from, ways split by a full-width semicolon. Empty when the server never hands it out.
    #[serde(default)]
    pub source: String,
    #[serde(default)]
    pub recipe: String,
    #[serde(default)]
    pub effect: String,
    /// `_IconImageIndex` of the skill a skill crest belongs to; the crest items all share one picture.
    pub skill_icon: Option<i32>,
}

#[derive(Debug, Deserialize)]
pub struct Job {
    /// Row of `jobtable.dnt`.
    pub id: i32,
    pub name: String,
    pub first_job: String,
    pub class: String,
    pub magic: bool,
    pub weapon: String,
    pub sub: String,
    pub stat: String,
    pub element: String,
    pub note: String,
    pub stages: Vec<Stage>,
}

#[derive(Debug, Deserialize)]
pub struct Stage {
    pub level: String,
    pub title: String,
    pub facts: Vec<(String, String)>,
    pub groups: Vec<Group>,
}

/// Gear, accessories or crests of one stage.
#[derive(Debug, Deserialize)]
pub struct Group {
    pub title: String,
    pub tip: String,
    pub foot: String,
    /// Choice shown first.
    pub start: usize,
    /// The choices belong together and are all shown, instead of one at a time.
    pub all: bool,
    pub choices: Vec<Choice>,
}

#[derive(Debug, Deserialize)]
pub struct Choice {
    pub title: String,
    /// Set effects: number of pieces and what they add.
    pub effects: Vec<(i32, String)>,
    pub items: Vec<Entry>,
}

#[derive(Debug, Deserialize)]
pub struct Entry {
    pub id: i32,
    /// Shorter name inside this group; crests only, everything else is known by its part.
    pub label: Option<String>,
    pub count: Option<i32>,
    /// Second weapon type of the same first job.
    #[serde(default)]
    pub alt: bool,
}

impl Guide {
    pub fn get() -> &'static Guide {
        static GUIDE: OnceLock<Guide> = OnceLock::new();
        GUIDE.get_or_init(|| {
            serde_json::from_str(include_str!("../assets/gear-guide.json"))
                .expect("the embedded gear guide is valid")
        })
    }

    /// Base classes in job order, each once.
    pub fn classes(&self) -> Vec<&str> {
        let mut out: Vec<&str> = Vec::new();
        for job in &self.jobs {
            if !out.contains(&job.class.as_str()) {
                out.push(&job.class);
            }
        }
        out
    }
}

/// Kind of place an item comes from; decides the icon of its tag.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum WayKind {
    Dungeon,
    Field,
    Quest,
    Shop,
    Craft,
}

/// One way to get an item: a short label for a tag and the full text behind it.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Way {
    pub kind: WayKind,
    pub label: String,
    pub detail: String,
}

impl Way {
    fn new(kind: WayKind, label: impl Into<String>, detail: impl Into<String>) -> Self {
        Self {
            kind,
            label: label.into(),
            detail: detail.into(),
        }
    }

    fn parse(text: &str) -> Vec<Self> {
        if text.contains("商人处制作") {
            return vec![Self::new(WayKind::Craft, "商人制作", "")];
        }
        if text.contains("做成纹章") {
            return vec![Self::new(WayKind::Craft, "纹章学者制作", "")];
        }
        if text.starts_with("任务") {
            return vec![Self::new(WayKind::Quest, "任务", text)];
        }
        // The currency is the tag; pieces of one set may differ in price.
        if let Some((_, currency)) = text.strip_prefix("商店 ").and_then(|t| t.split_once(" 个"))
        {
            return vec![Self::new(WayKind::Shop, currency, text)];
        }
        if text.contains("次元水晶碎片") {
            let text = text.trim_start_matches('或');
            return vec![Self::new(WayKind::Shop, "次元水晶碎片", text)];
        }
        if text.contains("首领") {
            return vec![Self::new(WayKind::Field, "野外首领", text)];
        }
        let places = text.trim_end_matches("出金属板");
        let detail = if places == text { "" } else { "出金属板" };
        let short = |name: &str| {
            name.replace("（硬核模式）", " 硬核")
                .replace("（地狱模式）", " 地狱")
        };
        match places.split_once(" 等 ").or(places.split_once('等')) {
            // A long list is one tag: the first place and how many there are.
            Some((names, count)) if count.trim_end().ends_with('处') => {
                let first = names.split('、').next().unwrap_or(names);
                let label = format!("{} 等 {}", short(first), count.trim());
                vec![Self::new(WayKind::Dungeon, label, text)]
            }
            _ => places
                .split('、')
                .map(|name| Self::new(WayKind::Dungeon, short(name), detail))
                .collect(),
        }
    }
}

impl Item {
    pub fn ways(&self) -> Vec<Way> {
        self.source.split('；').flat_map(Way::parse).collect()
    }
}

/// A tag of a whole set. `note` says which pieces it covers when it does not cover all of them.
#[derive(Debug, PartialEq, Eq)]
pub struct SetWay {
    pub kind: WayKind,
    pub label: String,
    pub note: String,
}

impl Entry {
    /// What the piece is called inside its set.
    pub fn short_name<'a>(&'a self, item: &'a Item) -> &'a str {
        let name = self.label.as_deref().unwrap_or(&item.part);
        // Special crests carry the skill in brackets, which is what tells them apart.
        name.split_once('（')
            .map_or(name, |(_, skill)| skill.trim_end_matches('）'))
    }
}

impl Choice {
    /// Title without the words that the page already shows in another way.
    pub fn short_title(&self) -> String {
        let title = self.title.replace("（L级）", " L");
        let title = title.split('（').next().unwrap_or_default();
        let title = title.strip_suffix("过渡装").unwrap_or(title);
        let title = title.strip_suffix("套装").unwrap_or(title);
        match title.strip_suffix("首饰") {
            Some(set) if set != "任务" => set.to_string(),
            _ => title.to_string(),
        }
    }

    /// Where the set comes from: each place once, with the pieces it covers.
    pub fn ways(&self, guide: &Guide) -> Vec<SetWay> {
        // Tag, then every distinct detail with the pieces it applies to.
        type Tag<'a> = (WayKind, String, Vec<(String, Vec<&'a str>)>);
        let mut tags: Vec<Tag> = Vec::new();
        let mut pieces = 0;
        for entry in &self.items {
            let Some(item) = guide.items.get(&entry.id) else {
                continue;
            };
            pieces += 1;
            let name = entry.short_name(item);
            for way in item.ways() {
                let ix = tags
                    .iter()
                    .position(|(kind, label, _)| *kind == way.kind && *label == way.label)
                    .unwrap_or_else(|| {
                        tags.push((way.kind, way.label.clone(), Vec::new()));
                        tags.len() - 1
                    });
                let details = &mut tags[ix].2;
                match details.iter_mut().find(|(detail, _)| *detail == way.detail) {
                    Some((_, names)) => names.push(name),
                    None => details.push((way.detail, vec![name])),
                }
            }
        }
        tags.into_iter()
            .map(|(kind, label, details)| {
                let lines: Vec<String> = details
                    .into_iter()
                    .filter_map(|(detail, names)| {
                        match (names.len() == pieces, detail.is_empty()) {
                            (true, true) => None,
                            (true, false) => Some(detail),
                            (false, true) => Some(names.join("、")),
                            (false, false) => Some(format!("{}：{detail}", names.join("、"))),
                        }
                    })
                    .collect();
                SetWay {
                    kind,
                    label,
                    note: lines.join("\n"),
                }
            })
            .collect()
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn every_job_has_every_stage_and_every_item_has_a_source() {
        let guide = Guide::get();
        assert_eq!(guide.jobs.len(), 24);
        assert_eq!(guide.classes().len(), 6);
        for job in &guide.jobs {
            assert_eq!(job.stages.len(), guide.stages.len(), "{}", job.name);
            for stage in &job.stages {
                let at = format!("{} {}", job.name, stage.level);
                assert_eq!(stage.groups.len(), 3, "{at}");
                for group in &stage.groups {
                    assert!(group.start < group.choices.len(), "{at} {}", group.title);
                    for choice in &group.choices {
                        assert!(!choice.items.is_empty(), "{at} {}", choice.title);
                        for entry in &choice.items {
                            let item = guide.items.get(&entry.id);
                            let item = item.unwrap_or_else(|| panic!("{at}: no item {}", entry.id));
                            assert!(!item.source.is_empty(), "{at}: {} has no source", item.name);
                        }
                    }
                }
            }
        }
    }

    #[test]
    fn tags_stay_short_and_keep_the_full_text() {
        for item in Guide::get().items.values() {
            let ways = item.ways();
            assert!(!ways.is_empty(), "{}", item.name);
            for way in ways {
                let len = way.label.chars().count();
                assert!((2..=20).contains(&len), "{}: {}", item.name, way.label);
            }
        }
        let labels = |text: &str| -> Vec<(WayKind, String)> {
            text.split('；')
                .flat_map(Way::parse)
                .map(|w| (w.kind, w.label))
                .collect()
        };
        assert_eq!(
            labels("海龙巢穴、狮蝎巢穴；也能在商人处制作"),
            [
                (WayKind::Dungeon, "海龙巢穴".to_string()),
                (WayKind::Dungeon, "狮蝎巢穴".to_string()),
                (WayKind::Craft, "商人制作".to_string()),
            ]
        );
        assert_eq!(
            labels("商店 20 个女神的眼泪"),
            [(WayKind::Shop, "女神的眼泪".to_string())]
        );
    }

    #[test]
    fn a_set_names_the_pieces_only_when_a_tag_does_not_cover_all() {
        let guide = Guide::get();
        // Red set at level 24: the weapon also comes from a quest.
        let set = &guide.jobs[0].stages[1].groups[0].choices[0];
        assert_eq!(set.short_title(), "红色军团");
        let ways = set.ways(guide);
        let nest = ways.iter().find(|w| w.label == "牛头怪巢穴").unwrap();
        assert!(nest.note.is_empty());
        let quest = ways.iter().find(|w| w.kind == WayKind::Quest).unwrap();
        assert!(quest.note.starts_with("长剑"), "{}", quest.note);
    }

    /// Needs game files: every item of the guide exists there under the same name.
    #[test]
    fn items_match_the_game_tables() {
        let Some(root) = std::env::var_os("IRINE_GAMERES") else {
            println!("skipped: IRINE_GAMERES is not set");
            return;
        };
        let data = crate::game_files::GameData::find(&root.to_string_lossy(), "").unwrap();
        let catalog = crate::dnt::load_catalog(&data).unwrap();
        let plain = |s: &str| s.split_whitespace().collect::<String>();
        let names: HashMap<i32, String> = catalog
            .items
            .iter()
            .map(|it| (it.id, plain(&it.name)))
            .collect();
        for (id, item) in &Guide::get().items {
            assert_eq!(names.get(id), Some(&plain(&item.name)), "item {id}");
        }
        for job in &Guide::get().jobs {
            let row = catalog.jobs.iter().find(|j| j.id == job.id).unwrap();
            assert_eq!(row.name, job.name);
        }
        println!("checked {} items", names.len());
    }
}
