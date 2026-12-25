//! Two linked dropdowns, account then character, filled from the database.
//!
//! The mail page and the GM command page each own one picker; both read `GmStudioApp::people`.

use super::{DbStatus, FilterOption, GmStudioApp, kit};
use crate::db;
use crate::models::{CharacterRef, class_name};
use crate::theme::Palette;
use gpui_kit::component::select::{SearchableVec, Select, SelectEvent, SelectState};
use gpui_kit::*;

type Options = SearchableVec<FilterOption>;

/// Which page a picker belongs to.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum PickerSlot {
    Mail,
    Command,
}

pub struct CharPicker {
    account_select: Entity<SelectState<Options>>,
    char_select: Entity<SelectState<Options>>,
    /// `None` offers the characters of every account.
    account: Option<i32>,
    character: Option<i64>,
}

fn job_label(ch: &CharacterRef) -> String {
    format!("Lv.{} {}", ch.level, class_name(ch.class_code))
}

/// Accounts in the order of `people`, which starts with the latest login.
fn account_options(people: &[CharacterRef]) -> Vec<FilterOption> {
    let mut accounts: Vec<(i32, &str, usize)> = Vec::new();
    let mut at = std::collections::HashMap::new();
    for ch in people {
        let ix = *at.entry(ch.account_id).or_insert_with(|| {
            accounts.push((ch.account_id, &ch.account_name, 0));
            accounts.len() - 1
        });
        accounts[ix].2 += 1;
    }
    let all = FilterOption::new("", "全部账号");
    std::iter::once(all)
        .chain(accounts.into_iter().map(|(id, name, count)| {
            FilterOption::new(id.to_string(), format!("{name} · {count} 个角色"))
        }))
        .collect()
}

fn character_options(people: &[CharacterRef], account: Option<i32>) -> Vec<FilterOption> {
    people
        .iter()
        .filter(|ch| account.is_none_or(|id| ch.account_id == id))
        .map(|ch| {
            let mut label = format!("{} · {}", ch.character_name, job_label(ch));
            if account.is_none() {
                label.push_str(&format!(" · {}", ch.account_name));
            }
            FilterOption::new(ch.character_id.to_string(), label)
        })
        .collect()
}

impl CharPicker {
    pub fn new(
        slot: PickerSlot,
        subscriptions: &mut Vec<Subscription>,
        window: &mut Window,
        cx: &mut Context<GmStudioApp>,
    ) -> Self {
        let mut select = |options: Vec<FilterOption>, selected| {
            cx.new(|cx| {
                SelectState::new(SearchableVec::new(options), selected, window, cx).searchable(true)
            })
        };
        let first = Some(gpui_kit::component::IndexPath::default());
        let account_select = select(account_options(&[]), first);
        let char_select = select(Vec::new(), None);
        subscriptions.push(cx.subscribe_in(
            &account_select,
            window,
            move |app, _, ev: &SelectEvent<Options>, window, cx| {
                if let SelectEvent::Confirm(Some(v)) = ev {
                    app.pick_account(slot, v.parse().ok(), window, cx);
                }
            },
        ));
        subscriptions.push(cx.subscribe_in(
            &char_select,
            window,
            move |app, _, ev: &SelectEvent<Options>, window, cx| {
                if let SelectEvent::Confirm(Some(v)) = ev {
                    app.pick_character(slot, v.parse().ok(), window, cx);
                }
            },
        ));
        Self {
            account_select,
            char_select,
            account: None,
            character: None,
        }
    }
}

impl GmStudioApp {
    fn picker(&self, slot: PickerSlot) -> &CharPicker {
        match slot {
            PickerSlot::Mail => &self.mail_picker,
            PickerSlot::Command => &self.cmd_picker,
        }
    }

    fn picker_mut(&mut self, slot: PickerSlot) -> &mut CharPicker {
        match slot {
            PickerSlot::Mail => &mut self.mail_picker,
            PickerSlot::Command => &mut self.cmd_picker,
        }
    }

    pub fn picked_character(&self, slot: PickerSlot) -> Option<&CharacterRef> {
        let id = self.picker(slot).character?;
        self.people.iter().find(|ch| ch.character_id == id)
    }

    fn pick_account(
        &mut self,
        slot: PickerSlot,
        account: Option<i32>,
        window: &mut Window,
        cx: &mut Context<Self>,
    ) {
        let mut own = self
            .people
            .iter()
            .filter(|ch| Some(ch.account_id) == account)
            .map(|ch| ch.character_id);
        // An account with a single character leaves nothing to choose.
        let only = own.next().filter(|_| own.next().is_none());
        let picker = self.picker_mut(slot);
        let kept = picker.character;
        picker.account = account;
        picker.character = only.or(kept);
        self.sync_picker(slot, window, cx);
        if self.picker(slot).character != kept {
            self.character_picked(slot, window, cx);
        }
        cx.notify();
    }

    fn pick_character(
        &mut self,
        slot: PickerSlot,
        character: Option<i64>,
        window: &mut Window,
        cx: &mut Context<Self>,
    ) {
        self.picker_mut(slot).character = character;
        self.character_picked(slot, window, cx);
        cx.notify();
    }

    fn character_picked(&mut self, slot: PickerSlot, window: &mut Window, cx: &mut Context<Self>) {
        if slot == PickerSlot::Command
            && let Some(ch) = self.picked_character(slot)
        {
            let name = ch.character_name.clone();
            self.fill_command_character(name, window, cx);
        }
    }

    /// Shows one character as the choice, also when it is missing from the loaded list.
    pub fn choose_character(
        &mut self,
        slot: PickerSlot,
        ch: CharacterRef,
        window: &mut Window,
        cx: &mut Context<Self>,
    ) {
        let picker = self.picker_mut(slot);
        picker.account = Some(ch.account_id);
        picker.character = Some(ch.character_id);
        if !self
            .people
            .iter()
            .any(|p| p.character_id == ch.character_id)
        {
            self.people.push(ch);
        }
        self.sync_picker(slot, window, cx);
        cx.notify();
    }

    /// Fills both dropdowns from `people` and drops choices that no longer exist.
    fn sync_picker(&mut self, slot: PickerSlot, window: &mut Window, cx: &mut Context<Self>) {
        let (mut account, mut character) = (self.picker(slot).account, self.picker(slot).character);
        if !self.people.iter().any(|ch| Some(ch.account_id) == account) {
            account = None;
        }
        if !self.people.iter().any(|ch| {
            Some(ch.character_id) == character && account.is_none_or(|id| ch.account_id == id)
        }) {
            character = None;
        }
        let accounts = account_options(&self.people);
        let characters = character_options(&self.people, account);
        let picker = self.picker_mut(slot);
        picker.account = account;
        picker.character = character;
        picker.account_select.update(cx, |s, cx| {
            s.set_items(SearchableVec::new(accounts), window, cx);
            let value = account.map(|id| id.to_string()).unwrap_or_default();
            s.set_selected_value(&value, window, cx);
        });
        picker.char_select.update(cx, |s, cx| {
            s.set_items(SearchableVec::new(characters), window, cx);
            let value = character.map(|id| id.to_string()).unwrap_or_default();
            s.set_selected_value(&value, window, cx);
        });
    }

    pub fn set_people(
        &mut self,
        people: Vec<CharacterRef>,
        window: &mut Window,
        cx: &mut Context<Self>,
    ) {
        self.people = people;
        for slot in [PickerSlot::Mail, PickerSlot::Command] {
            self.sync_picker(slot, window, cx);
        }
        cx.notify();
    }

    /// Reads the accounts and characters again, so that new ones can be picked.
    pub fn refresh_people(&mut self, window: &mut Window, cx: &mut Context<Self>) {
        if self.people_loading || !matches!(self.db_status, DbStatus::Connected { .. }) {
            return;
        }
        self.people_loading = true;
        let prof = self.config.active_profile().clone();
        let prof_id = prof.id.clone();
        let task = cx
            .background_executor()
            .spawn(async move { db::runtime().block_on(db::list_people(&prof)) });
        cx.spawn_in(window, async move |this, cx| {
            let res = task.await;
            let _ = this.update_in(cx, |app, window, cx| {
                app.people_loading = false;
                if app.config.active_profile_id != prof_id {
                    return;
                }
                match res {
                    // An open menu would jump when its entries are replaced by the same ones.
                    Ok(people) if people == app.people => {}
                    Ok(people) => app.set_people(people, window, cx),
                    Err(e) => {
                        app.push_audit("数据库", format!("读取角色列表失败: {e:#}"), false);
                    }
                }
            });
        })
        .detach();
    }

    /// The two dropdowns with their labels, account first.
    pub fn render_char_picker(&self, slot: PickerSlot, pal: Palette) -> (AnyElement, AnyElement) {
        let picker = self.picker(slot);
        let connected = matches!(self.db_status, DbStatus::Connected { .. });
        let hint = match () {
            _ if !connected => "连接数据库后可选",
            _ if self.people.is_empty() => "还没有角色",
            _ => "选择角色",
        };
        let empty = move |text: &'static str| {
            move |_: &mut Window, _: &App| {
                div()
                    .py(px(18.))
                    .text_center()
                    .text_size(px(13.))
                    .text_color(pal.text_muted)
                    .child(text)
            }
        };
        let account = Select::new(&picker.account_select)
            .search_placeholder("搜索账号")
            .menu_max_h(px(340.))
            .disabled(!connected)
            .empty(empty("没有找到账号"));
        let character = Select::new(&picker.char_select)
            .placeholder(hint)
            .search_placeholder("搜索角色")
            .menu_max_h(px(340.))
            .disabled(!connected)
            .empty(empty("没有找到角色"));
        (account.into_any_element(), character.into_any_element())
    }

    /// Both dropdowns below each other, for the narrow detail panel.
    pub fn render_char_picker_fields(&self, slot: PickerSlot, pal: Palette) -> Div {
        let (account, character) = self.render_char_picker(slot, pal);
        gpui_kit::component::v_flex()
            .w_full()
            .gap(px(14.))
            .child(kit::field("账号", account, pal).flex_none())
            .child(kit::field("角色", character, pal).flex_none())
    }
}

#[cfg(test)]
mod tests {
    // No glob import: it would bring in the `test` macro of gpui.
    use super::{account_options, character_options};
    use crate::models::CharacterRef;

    fn person(account_id: i32, character_id: i64, name: &str) -> CharacterRef {
        CharacterRef {
            account_id,
            account_name: format!("acc{account_id}"),
            character_id,
            character_name: name.into(),
            class_code: 1,
            level: 60,
        }
    }

    #[test]
    fn lists_accounts_once_and_only_their_characters() {
        let people = [person(2, 21, "B"), person(1, 11, "A"), person(2, 22, "C")];
        let values = |options: Vec<super::FilterOption>| -> Vec<String> {
            options.into_iter().map(|o| o.value).collect()
        };
        assert_eq!(values(account_options(&people)), ["", "2", "1"]);
        assert!(account_options(&people)[1].label.contains("2 个角色"));
        assert_eq!(values(character_options(&people, Some(2))), ["21", "22"]);
        assert_eq!(values(character_options(&people, None)).len(), 3);
        // Across accounts the label must say whose character it is.
        assert!(character_options(&people, None)[1].label.contains("acc1"));
        assert!(
            !character_options(&people, Some(1))[0]
                .label
                .contains("acc1")
        );
    }
}
