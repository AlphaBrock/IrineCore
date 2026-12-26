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

impl Choice {
    /// Where to get the items: pieces with the same source share one line.
    pub fn sources(&self, guide: &'static Guide) -> Vec<(String, &'static str)> {
        let mut out: Vec<(Vec<&str>, &'static str)> = Vec::new();
        for entry in &self.items {
            let Some(item) = guide.items.get(&entry.id).filter(|i| !i.source.is_empty()) else {
                continue;
            };
            let name = entry.label.as_deref().unwrap_or(&item.part);
            match out.iter_mut().find(|(_, source)| *source == item.source) {
                Some((names, _)) => names.push(name),
                None => out.push((vec![name], &item.source)),
            }
        }
        let single = out.len() == 1;
        out.into_iter()
            .map(|(names, source)| {
                let names = if single {
                    String::new()
                } else {
                    names.join("、")
                };
                (names, source)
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
    fn same_source_shares_one_line() {
        let guide = Guide::get();
        let crests = &guide.jobs[0].stages[1].groups[2].choices[0];
        let lines = crests.sources(guide);
        assert_eq!(lines.len(), 1);
        assert!(lines[0].0.is_empty());
        assert!(lines[0].1.contains("牛头怪巢穴"));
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
