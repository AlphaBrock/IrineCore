//! Quests with their steps, places, rewards and dialogue, and the main story of every class.
//!
//! `questtable.dnt` names a file below `script/talk_quest` that holds the rest: the journal says
//! where each step leads, `condition_data` who may take the quest, `talk_paragraph` the dialogue.
//! Rewards come from `questrewardtable.dnt`; the NPC table lists the quests an NPC gives.

use crate::dnt::{self, Row};
use crate::game_files::{DataFile, GameData};
use crate::models::{GameJob, GameNpc};
use crate::world::{Spot, World};
use std::collections::{HashMap, HashSet};
use std::sync::Arc;

/// Highest level of this server version.
pub const LEVEL_CAP: i32 = 60;
/// Base classes with a story of their own, and the quest it starts with.
/// Source: the `api_quest_AddQuest` calls of the NPCs that welcome a new character
/// (`script/talk_npc/n125_*`, `n126_*`, `n560_*`, `n733_*`, `n1206_*`).
pub const STORY_STARTS: [(u8, i32); 7] = [
    (1, 12),
    (2, 12),
    (3, 135),
    (4, 125),
    (5, 91),
    (6, 26),
    (7, 31),
];
const NPC_QUESTS: usize = 50;
const REWARD_ITEMS: usize = 6;

/// Looks up the name behind a `{kind:number}` tag of a quest text.
pub type Names<'a> = &'a dyn Fn(&str, i32) -> Option<String>;

#[derive(Debug, Clone, Copy, PartialEq, Eq, PartialOrd, Ord, Hash)]
pub enum Kind {
    Story,
    Side,
    Daily,
    /// Requests on the boards of the adventurer guild.
    Board,
    /// Started by the server or by an NPC that is not around, such as past events.
    Other,
}

/// Where a step takes place.
#[derive(Debug, Clone, Default, PartialEq)]
pub enum Where {
    #[default]
    Unknown,
    Zone(i32, Option<Spot>),
    /// Index into `World::places`.
    Place(usize),
    /// A map that belongs to the quest and has no door of its own.
    Map(i32),
}

#[derive(Debug, Clone)]
pub struct Step {
    /// File stem of the picture below `npcimage`, lower case.
    pub image: Arc<str>,
    pub npc: i32,
    pub goal: String,
    pub text: String,
    /// The place in the words of the journal, e.g. `zone -> NPC`.
    pub place: String,
    pub at: Where,
}

#[derive(Debug, Clone)]
pub struct Reward {
    /// Base class, 0 for all.
    pub class: i32,
    pub gold: i32,
    pub exp: i32,
    /// How many of the items the player picks; `None` hands out all.
    pub pick: Option<i32>,
    /// Item and count.
    pub items: Vec<(i32, i32)>,
}

#[derive(Debug, Clone)]
pub struct Quest {
    pub id: i32,
    pub name: String,
    pub kind: Kind,
    /// Level needed to take it.
    pub level: i32,
    pub repeatable: bool,
    /// Base classes that may take it; empty for all.
    pub classes: Vec<u8>,
    pub chapter: i32,
    /// NPC that hands it out.
    pub giver: Option<i32>,
    /// Zone of that NPC.
    pub zone: Option<i32>,
    /// Quests that must be done first.
    pub needs: Vec<i32>,
    pub steps: Vec<Step>,
    pub rewards: Vec<Reward>,
    pub haystack: String,
    file: DataFile,
    /// Quests this one may lead to.
    next: Vec<i32>,
}

#[derive(Debug, Clone, Default)]
pub struct Book {
    pub quests: Vec<Quest>,
    pub chapters: HashMap<i32, String>,
    /// Per base class: indexes into `quests`, in the order they are played.
    pub stories: HashMap<u8, Vec<usize>>,
    by_id: HashMap<i32, usize>,
}

impl Quest {
    pub fn open_to(&self, class: u8) -> bool {
        self.classes.is_empty() || self.classes.contains(&class)
    }

    /// The rewards of one class.
    pub fn rewards_for(&self, class: u8) -> impl Iterator<Item = &Reward> {
        self.rewards
            .iter()
            .filter(move |r| r.class == 0 || r.class == i32::from(class))
    }

    /// Whether the classes get different rewards.
    pub fn rewards_differ(&self) -> bool {
        self.rewards.iter().any(|r| r.class != 0)
            && self
                .rewards
                .windows(2)
                .any(|pair| pair[0].items != pair[1].items)
    }

    /// Reads the dialogue; it is only needed for the quest on screen.
    pub fn scenes(&self, names: Names) -> Vec<Scene> {
        self.file
            .read()
            .map(|raw| read_scenes(&String::from_utf8_lossy(&raw), names))
            .unwrap_or_default()
    }
}

impl Book {
    pub fn load(
        data: &GameData,
        npcs: &[GameNpc],
        jobs: &[GameJob],
        world: &World,
        text: impl Fn(i32) -> String,
        names: Names,
    ) -> Self {
        let rows = |file: &str, cols: &[String]| -> Vec<Row> {
            let cols: Vec<&str> = cols.iter().map(String::as_str).collect();
            data.file(file)
                .and_then(|file| dnt::read_rows(file, &cols).ok())
                .unwrap_or_default()
        };

        let npc_names: HashMap<i32, &str> = npcs.iter().map(|n| (n.id, n.name.as_str())).collect();
        let mut givers: HashMap<i32, (i32, Option<i32>)> = HashMap::new();
        let cols: Vec<String> = (1..=NPC_QUESTS).map(|n| format!("_Quest{n}")).collect();
        for row in rows("ext/npctable.dnt", &cols) {
            let zone = world.zone_of_npc(row.id);
            for quest in row.nums.into_iter().filter(|&id| id > 0) {
                let giver = givers.entry(quest).or_insert((row.id, zone));
                // Some NPCs exist twice, and only one of them stands in the world.
                if giver.1.is_none() {
                    *giver = (row.id, zone);
                }
            }
        }

        let mut cols: Vec<String> = ["_questID", "_class", "_Gold", "_Exp", "_Type", "_SelectMax"]
            .map(String::from)
            .to_vec();
        for n in 1..=REWARD_ITEMS {
            cols.push(format!("_ItemIndex{n}"));
            cols.push(format!("_ItemCount{n}"));
        }
        let mut rewards: HashMap<i32, Vec<(i32, Reward)>> = HashMap::new();
        for row in rows("ext/questrewardtable.dnt", &cols) {
            let items = row.nums[6..].chunks(2).filter(|item| item[0] > 0);
            let reward = Reward {
                class: row.nums[1],
                gold: row.nums[2],
                exp: row.nums[3],
                pick: (row.nums[4] == 2).then_some(row.nums[5].max(1)),
                items: items.map(|item| (item[0], item[1].max(1))).collect(),
            };
            rewards
                .entry(row.nums[0])
                .or_default()
                .push((row.id, reward));
        }

        let chapters = rows(
            "ext/questchaptertable.dnt",
            &["_ChapterIndex", "_ChapterStringIndex"].map(String::from),
        )
        .into_iter()
        .map(|row| (row.nums[0], text(row.nums[1])))
        .collect();

        let cols = ["_QuestLv", "_QuestRepeatable", "_QuestTalk"].map(String::from);
        let mut quests: Vec<Quest> = Vec::new();
        for row in rows("ext/questtable.dnt", &cols) {
            let stem = row.texts[2].to_ascii_lowercase();
            let Some(file) = data.file(&format!("script/talk_quest/{stem}")) else {
                continue;
            };
            let Ok(raw) = file.read() else { continue };
            let raw = String::from_utf8_lossy(&raw);
            let name = clean(tag(&raw, "qkname").unwrap_or_default(), names);
            let steps = read_steps(&raw, world, names);
            if name.is_empty() || steps.is_empty() {
                continue;
            }
            let list = |name: &str| numbers(tag(&raw, name).unwrap_or_default());
            let level = tag(&raw, "user_level")
                .and_then(|range| range.split(':').next()?.trim().parse().ok())
                .filter(|&level: &i32| level > 0)
                .unwrap_or(row.nums[0]);
            let (giver, zone) = match givers.get(&row.id) {
                Some(&(npc, zone)) => (Some(npc), zone),
                None => (None, None),
            };
            let kind = match stem.get(..2) {
                _ if name.starts_with("[活动]") => Kind::Other,
                Some("mq") => Kind::Story,
                Some("sq") if zone.is_some() => Kind::Side,
                Some("dq") if zone.is_some() => Kind::Daily,
                Some("gq") => Kind::Board,
                _ => Kind::Other,
            };
            let mut found = rewards.remove(&row.id).unwrap_or_default();
            // The table keeps rows of older versions; the quest names the ones it uses.
            let used = attribute(&raw, "<journal_data", "recompense")
                .map(|list| {
                    let last = |part: &str| numbers(part).last().copied();
                    list.split(',').filter_map(last).collect::<Vec<i32>>()
                })
                .unwrap_or_default();
            if found.iter().any(|(id, _)| used.contains(id)) {
                found.retain(|(id, _)| used.contains(id));
            }
            let mut next = list("nextqid");
            next.extend(raw.match_indices("AddQuest").filter_map(|(at, _)| {
                let (args, _) = raw[at..].split_once(')')?;
                args.split(',').nth(1)?.trim().parse::<i32>().ok()
            }));
            let mut needs = list("prev_quest");
            if kind == Kind::Story {
                needs.extend(list("have_quest"));
            }

            let mut words = vec![name.clone(), row.id.to_string()];
            words.extend(
                giver
                    .and_then(|npc| npc_names.get(&npc))
                    .map(|n| n.to_string()),
            );
            words.extend(steps.iter().map(|s| format!("{}\n{}", s.goal, s.place)));
            // The tab says so already.
            let short = name
                .strip_prefix("[公会委托]")
                .map(|name| name.trim().to_string());
            quests.push(Quest {
                id: row.id,
                name: short.unwrap_or(name),
                kind,
                level: level.max(1),
                repeatable: row.nums[1] != 0,
                classes: list("user_class").iter().map(|&c| c as u8).collect(),
                chapter: list("qchapter").first().copied().unwrap_or(0),
                giver,
                zone,
                needs,
                steps,
                rewards: found.into_iter().map(|(_, reward)| reward).collect(),
                haystack: words.join("\n").to_lowercase(),
                file: file.clone(),
                next,
            });
        }
        quests.sort_by_key(|quest| (quest.kind, quest.level, quest.id));
        let by_id = quests.iter().enumerate().map(|(ix, q)| (q.id, ix));
        let mut book = Self {
            by_id: by_id.collect(),
            quests,
            chapters,
            stories: HashMap::new(),
        };
        book.stories = STORY_STARTS
            .iter()
            // The scripts know classes that the job table of this version does not have.
            .filter(|(class, _)| *class == 1 || jobs.iter().any(|job| job.id == i32::from(*class)))
            .map(|&(class, start)| (class, book.story(class, start)))
            .collect();
        // Main quests that no class comes across belong to older versions.
        let told: HashSet<usize> = book.stories.values().flatten().copied().collect();
        for (ix, quest) in book.quests.iter_mut().enumerate() {
            if quest.kind == Kind::Story && !told.contains(&ix) {
                quest.kind = Kind::Other;
            }
        }
        book
    }

    pub fn find(&self, id: i32) -> Option<usize> {
        self.by_id.get(&id).copied()
    }

    /// Base classes of this version, in the order of the job table.
    pub fn classes(&self) -> Vec<u8> {
        let mut classes: Vec<u8> = self.stories.keys().copied().collect();
        classes.sort();
        classes
    }

    /// Follows the main quests of a class from the first to the last.
    fn story(&self, class: u8, start: i32) -> Vec<usize> {
        let mut story: Vec<usize> = Vec::new();
        let mut at = self.find(start);
        while let Some(ix) = at {
            story.push(ix);
            at = self.follow_ups(ix, class).find(|ix| !story.contains(ix));
        }
        story
    }

    fn follow_ups(&self, ix: usize, class: u8) -> impl Iterator<Item = usize> {
        let quest = &self.quests[ix];
        let named = quest.next.iter().filter_map(|&id| self.find(id));
        let waiting =
            (0..self.quests.len()).filter(|&ix| self.quests[ix].needs.contains(&quest.id));
        named.chain(waiting).filter(move |&ix| {
            let next = &self.quests[ix];
            next.kind == Kind::Story && next.open_to(class)
        })
    }
}

/// Body of the first element with this name, without its CDATA wrapper.
fn tag<'a>(text: &'a str, name: &str) -> Option<&'a str> {
    let mut rest = text;
    loop {
        let at = rest.find(&format!("<{name}"))?;
        rest = &rest[at + 1 + name.len()..];
        // `destination` must not find `destination_pos`.
        if rest.starts_with([' ', '>', '/']) {
            break;
        }
    }
    let (head, rest) = rest.split_once('>')?;
    if head.ends_with('/') {
        return Some("");
    }
    let (body, _) = rest.split_once(&format!("</{name}>"))?;
    let body = body.trim();
    let body = body.strip_prefix("<![CDATA[").unwrap_or(body);
    Some(body.strip_suffix("]]>").unwrap_or(body).trim())
}

/// Value of an attribute of the first element that starts with `element`.
fn attribute<'a>(text: &'a str, element: &str, name: &str) -> Option<&'a str> {
    let (_, rest) = text.split_once(element)?;
    let (head, _) = rest.split_once('>')?;
    let (_, rest) = head.split_once(&format!("{name}=\""))?;
    Some(rest.split_once('"')?.0)
}

/// All whole numbers above zero in a text.
fn numbers(text: &str) -> Vec<i32> {
    text.split(|c: char| !c.is_ascii_digit())
        .filter_map(|part| part.parse().ok())
        .filter(|&n| n > 0)
        .collect()
}

/// Plain text of the HTML in a quest file: one line per `<BR>`, no empty lines.
fn clean(html: &str, names: Names) -> String {
    let mut out = String::with_capacity(html.len());
    let mut rest = html;
    while let Some(at) = rest.find(['<', '{']) {
        out.push_str(&rest[..at]);
        let html = rest[at..].starts_with('<');
        let Some((body, after)) = rest[at + 1..].split_once(if html { '>' } else { '}' }) else {
            rest = &rest[at + 1..];
            continue;
        };
        rest = after;
        if html {
            if body.trim_end_matches('/').trim().eq_ignore_ascii_case("br") {
                out.push('\n');
            }
        } else if body == "user_nick" || body == "user_class" {
            out.push_str("冒险家");
        } else if let Some((kind, id)) = body.split_once(':')
            && let Ok(id) = id.trim().parse()
            && let Some(name) = names(kind, id)
        {
            out.push_str(&name);
        }
    }
    out.push_str(rest);
    let out = out
        .replace("&lt;", "<")
        .replace("&gt;", ">")
        .replace("&nbsp;", " ")
        .replace("&amp;", "&");
    let lines = out.lines().map(str::trim).filter(|line| !line.is_empty());
    lines.collect::<Vec<_>>().join("\n")
}

fn read_steps(raw: &str, world: &World, names: Names) -> Vec<Step> {
    let mut steps: Vec<Step> = Vec::new();
    for part in raw.split("<journal index=").skip(1) {
        let part = part.split("</journal>").next().unwrap_or_default();
        let get = |name: &str| tag(part, name).unwrap_or_default();
        let goal = clean(get("destination"), names);
        let title = clean(get("title"), names);
        let text = clean(get("contents"), names);
        // The last line of the journal names the place.
        let (text, place) = match text.rsplit_once('\n') {
            Some((text, last)) if last.contains('→') || last.contains(" - ") => (text, last),
            _ => (text.as_str(), ""),
        };
        let npc = numbers(get("statemark_npcid")).first().copied();
        let (at, target) = locate(get("destination_pos"), get("destination_mode"), npc, world);
        let image = get("contents_image").to_ascii_lowercase();
        steps.push(Step {
            image: image.trim_end_matches(".dds").into(),
            npc: target.or(npc).unwrap_or(0),
            goal: if goal.is_empty() { title } else { goal }.replace('\n', " "),
            text: text.to_string(),
            place: place.split_whitespace().collect::<Vec<_>>().join(" "),
            at,
        });
    }
    steps
}

/// `pos` is `map,x,z`, `map,x,y,z` or `map,n<NPC>`; `mode` may list the maps of a dungeon as
/// `custom:<map>@<gate>,...`. Returns the NPC named by `pos` as well.
fn locate(pos: &str, mode: &str, npc: Option<i32>, world: &World) -> (Where, Option<i32>) {
    let parts: Vec<&str> = pos.split(',').map(str::trim).collect();
    let map = parts[0].parse::<i32>().ok().filter(|&map| map > 0);
    let target = parts
        .get(1)
        .and_then(|part| part.strip_prefix('n')?.parse::<i32>().ok());
    if let Some(map) = map
        && let Some(zone) = world.zones.get(&map)
    {
        let at = target
            .or(npc)
            .and_then(|npc| zone.npcs.get(&npc).copied())
            .or_else(|| {
                let x: f32 = parts.get(1)?.parse().ok()?;
                let z: f32 = parts.get(2..)?.last()?.parse().ok()?;
                (x != 0. || z != 0.).then(|| zone.spot_from_middle([x, z]))
            });
        return (Where::Zone(map, at), target);
    }
    let maps: Vec<i32> = mode
        .split([':', ','])
        .filter_map(|part| part.split_once('@')?.0.trim().parse().ok())
        .chain(map)
        .collect();
    let place = maps
        .iter()
        .find_map(|&map| world.places.iter().position(|place| place.has(map)));
    let zone = maps.iter().find(|map| world.zones.contains_key(map));
    let at = match (place, zone, maps.first()) {
        (Some(place), ..) => Where::Place(place),
        (_, Some(&zone), _) => Where::Zone(zone, None),
        (_, _, Some(&map)) => Where::Map(map),
        _ => Where::Unknown,
    };
    (at, target)
}

/// The talk with one NPC in one step.
#[derive(Debug, Clone, PartialEq)]
pub struct Scene {
    /// Number of the step, counted from 1; 0 is the talk that hands out the quest.
    pub step: usize,
    pub lines: Vec<Line>,
}

#[derive(Debug, Clone, PartialEq)]
pub enum Line {
    Npc {
        /// Name of the dialogue file, for the portrait.
        talk_file: Arc<str>,
        speaker: String,
        text: String,
    },
    /// What the player may answer.
    Me(Vec<String>),
}

struct Paragraph<'a> {
    /// `<NPC>-<step>` or `<NPC>-<step>-<part>`.
    index: &'a str,
    body: &'a str,
}

impl Paragraph<'_> {
    /// Links to the next paragraphs with the answers that lead there.
    fn answers(&self, names: Names) -> Vec<(&str, String)> {
        let mut answers = Vec::new();
        for part in self.body.split("<talk_answer").skip(1) {
            let link = part
                .split_once("link_index=\"")
                .and_then(|(_, rest)| rest.split_once('"'))
                .map_or("", |(link, _)| link);
            let text = part
                .split_once('>')
                .and_then(|(_, rest)| rest.split_once("</talk_answer>"))
                .map_or("", |(text, _)| text);
            let text = text.trim_start_matches("<![CDATA[").trim_end_matches("]]>");
            answers.push((link, clean(text, names)));
        }
        answers
    }
}

/// `n001_elder_harold-2-a` -> (`n001_elder_harold`, 2). Taking the quest counts as step 0.
fn split_index(index: &str) -> Option<(&str, usize)> {
    let (npc, rest) = index.split_once('-')?;
    let step = rest.split('-').next()?;
    let step = match step {
        "accepting" => 0,
        step => step.parse().ok()?,
    };
    npc.starts_with('n').then_some((npc, step))
}

fn read_scenes(raw: &str, names: Names) -> Vec<Scene> {
    let mut parts: Vec<Paragraph> = Vec::new();
    for part in raw.split("<talk_paragraph index=\"").skip(1) {
        let Some((index, body)) = part.split_once('"') else {
            continue;
        };
        let body = body.split("</talk_paragraph>").next().unwrap_or_default();
        parts.push(Paragraph { index, body });
    }

    let mut scenes: Vec<Scene> = Vec::new();
    let mut said: HashSet<String> = HashSet::new();
    let mut seen: HashSet<usize> = HashSet::new();
    // The first words of an NPC come before the parts that only the script leads to.
    let mut starts: Vec<(usize, bool, usize)> = parts
        .iter()
        .enumerate()
        .filter_map(|(ix, part)| {
            let later = part.index.split('-').count() > 2;
            Some((split_index(part.index)?.1, later, ix))
        })
        .collect();
    starts.sort();
    for (step, _, start) in starts {
        let mut lines = Vec::new();
        let mut spoken = 0;
        let mut open = vec![start];
        while let Some(ix) = open.pop() {
            // Every step keeps to itself: a link into the next one is its own start.
            if split_index(parts[ix].index).map(|(_, step)| step) != Some(step) || !seen.insert(ix)
            {
                continue;
            }
            let (npc, _) = split_index(parts[ix].index).unwrap_or_default();
            let text = tag(parts[ix].body, "talk_question").unwrap_or_default();
            let text = clean(text, names);
            let (speaker, text) = match text.strip_prefix('$').and_then(|t| t.split_once('$')) {
                Some((speaker, text)) => (speaker.trim(), text.trim_start_matches([':', '\n'])),
                None => ("", text.as_str()),
            };
            let text = text.trim();
            if !text.is_empty() && said.insert(text.to_string()) {
                spoken += 1;
                lines.push(Line::Npc {
                    talk_file: format!("{npc}.xml").into(),
                    speaker: speaker.to_string(),
                    text: text.to_string(),
                });
            }
            let answers = parts[ix].answers(names);
            let mine: Vec<String> = answers
                .iter()
                .map(|(_, text)| text.clone())
                .filter(|text| !text.is_empty() && !is_button(text))
                .collect();
            if !mine.is_empty() && !matches!(lines.last(), None | Some(Line::Me(_))) {
                lines.push(Line::Me(mine));
            }
            let find = |link: &str| parts.iter().position(|part| part.index == link);
            open.extend(answers.iter().rev().filter_map(|(link, _)| find(link)));
        }
        // A single sentence without an answer only reminds the player where to go.
        let talk = spoken > 1 || lines.iter().any(|line| matches!(line, Line::Me(_)));
        if !talk {
            continue;
        }
        let npc_of = |lines: &[Line]| match lines.first() {
            Some(Line::Npc { talk_file, .. }) => Some(talk_file.clone()),
            _ => None,
        };
        match scenes.last_mut() {
            // The same NPC often goes on with the first step.
            Some(last)
                if (last.step == step || (last.step, step) == (0, 1))
                    && npc_of(&last.lines) == npc_of(&lines) =>
            {
                last.step = step;
                last.lines.extend(lines);
            }
            _ => scenes.push(Scene { step, lines }),
        }
    }
    scenes
}

/// Answers that only turn the page.
fn is_button(text: &str) -> bool {
    let text = text.trim_matches(['(', ')', '（', '）', '[', ']', '。', '.', ' ']);
    matches!(text, "继续" | "获得奖励" | "结束对话" | "接受奖励")
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::path::Path;

    const NO_NAMES: Names = &|_, _| None;

    #[test]
    fn cleans_quest_texts() {
        let names: Names = &|kind, id| (kind == "item" && id == 7).then(|| "Key".to_string());
        let text =
            "<html>Bring <FONT color=#a82424>{item:7}</FONT>{action:Talk}<BR> <BR/>A &lt; B</html>";
        assert_eq!(clean(text, names), "Bring Key\nA < B");
        assert_eq!(numbers("1:2021,-1&#xD;"), [1, 2021, 1]);
        assert_eq!(tag("<a_b>1</a_b><a />", "a"), Some(""));
        assert_eq!(tag("<a m=\"1\"><![CDATA[x]]></a>", "a"), Some("x"));
    }

    #[test]
    fn puts_the_dialogue_in_order() {
        let part = |index: &str, question: &str, answer: &str, link: &str| {
            format!(
                "<talk_paragraph index=\"{index}\"><talk_answer link_index=\"{link}\" mid=\"1\">\
                 <![CDATA[<html>{answer}</html>]]></talk_answer><talk_question mid=\"2\">\
                 <![CDATA[<html>${{Bob}}Bob$<BR>{question}</html>]]></talk_question></talk_paragraph>"
            )
        };
        let raw = [
            part("n1_bob-1-b", "Third", "（继续）", "n1_bob-2"),
            part("n1_bob-1", "First", "Yes?", "n1_bob-1-a"),
            part("n1_bob-1-a", "Second", "（继续）", "n1_bob-1-b"),
            part("n1_bob-2", "Reminder", "", ""),
        ]
        .concat();
        let scenes = read_scenes(&raw, NO_NAMES);
        assert_eq!(scenes.len(), 1);
        let texts = scenes[0].lines.iter().map(|line| match line {
            Line::Npc { text, .. } => text.clone(),
            Line::Me(answers) => answers.join("|"),
        });
        assert_eq!(
            texts.collect::<Vec<_>>(),
            ["First", "Yes?", "Second", "Third"]
        );
    }

    #[test]
    fn tells_the_story_of_every_class() {
        let Ok(gameres) = std::env::var("IRINE_GAMERES") else {
            println!("skipped: set IRINE_GAMERES");
            return;
        };
        let data = GameData::open_folder(Path::new(&gameres)).unwrap();
        let catalog = dnt::load_catalog(&data).unwrap();
        let (book, world) = (&catalog.book, &catalog.world);

        assert!(book.stories.len() >= 6);
        for (class, start) in STORY_STARTS {
            let Some(story) = book.stories.get(&class) else {
                continue;
            };
            assert!(story.len() > 100, "class {class}: {}", story.len());
            assert_eq!(book.quests[story[0]].id, start);
            let levels: Vec<i32> = story.iter().map(|&ix| book.quests[ix].level).collect();
            assert!(*levels.last().unwrap() >= LEVEL_CAP);
            for &ix in story {
                let quest = &book.quests[ix];
                assert!(book.chapters.contains_key(&quest.chapter), "{}", quest.name);
                let mut next: Vec<usize> = book
                    .follow_ups(ix, class)
                    .filter(|ix| story.contains(ix))
                    .collect();
                next.sort();
                next.dedup();
                assert!(next.len() <= 1, "{class} {} {next:?}", quest.id);
            }
            println!(
                "class {class}: {} quests, last {}",
                story.len(),
                levels.last().unwrap()
            );
        }

        let mut count: HashMap<(Kind, &str), usize> = HashMap::new();
        let (mut items, mut lost) = (0, 0);
        let mut known = Vec::new();
        for quest in &book.quests {
            *count.entry((quest.kind, "quests")).or_default() += 1;
            for step in &quest.steps {
                let key = match step.at {
                    Where::Unknown => "nowhere",
                    Where::Zone(_, Some(_)) => "spot",
                    Where::Zone(_, None) => "zone",
                    Where::Place(_) => "place",
                    Where::Map(_) => "map",
                };
                *count.entry((quest.kind, key)).or_default() += 1;
                if let Where::Zone(zone, Some(spot)) = step.at {
                    let share = world.zones[&zone].share(spot);
                    if let Some(npc) = world.zones[&zone].npcs.get(&step.npc) {
                        known.push((quest.id, step.npc, *npc));
                    }
                    let inside = share.iter().all(|s| (-0.05..1.05).contains(s));
                    if !inside {
                        println!("outside: {} {} {share:?}", quest.id, step.goal);
                    }
                }
            }
            for (item, _) in quest.rewards.iter().flat_map(|reward| &reward.items) {
                items += 1;
                lost += usize::from(catalog.items.binary_search_by_key(item, |i| i.id).is_err());
            }
        }
        // Positions written as numbers must agree with where the NPC stands.
        let mut far = 0;
        let mut checked = 0;
        for (id, npc, spot) in known {
            let quest = &book.quests[book.find(id).unwrap()];
            let raw = String::from_utf8_lossy(&quest.file.read().unwrap()).into_owned();
            for part in raw.split("<journal index=").skip(1) {
                if numbers(tag(part, "statemark_npcid").unwrap_or_default()) != [npc] {
                    continue;
                }
                let (Where::Zone(zone, Some(at)), None) = locate(
                    tag(part, "destination_pos").unwrap_or_default(),
                    "",
                    None,
                    world,
                ) else {
                    continue;
                };
                if world.zones[&zone].npcs.get(&npc) == Some(&spot) {
                    checked += 1;
                    far += usize::from((at[0] - spot[0]).hypot(at[1] - spot[1]) > 1_500.);
                }
            }
        }
        println!("positions {checked}, far off {far}");
        assert!(far * 10 < checked);
        let mut count: Vec<_> = count.into_iter().collect();
        count.sort();
        println!("{count:?}\nrewards {items}, unknown items {lost}");
        assert!(lost * 50 < items);
    }
}
