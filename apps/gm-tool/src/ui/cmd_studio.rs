//! GM command library: pick what you want to do, fill in the named fields, copy the command.

use super::char_picker::PickerSlot;
use super::{FontWeightExt, GmStudioApp, kit};
use crate::commands::{GM_COMMANDS, GmCommandTemplate};
use crate::theme::{self, Palette};
use gpui_kit::assets::IconName as LucideIcon;
use gpui_kit::component::{
    Disableable, Icon,
    button::ButtonVariants,
    h_flex,
    input::Input,
    tab::{Tab, TabBar},
    v_flex,
};
use gpui_kit::prelude::FluentBuilder as _;
use gpui_kit::*;

/// Most parameters any command in [`GM_COMMANDS`] takes.
pub const MAX_ARGS: usize = 6;

/// Label of the parameter that takes a character name.
const CHARACTER_PARAM: &str = "角色名";

const CATEGORIES: &[(&str, Option<&str>)] = &[
    ("全部", None),
    ("道具", Some("道具与货币")),
    ("角色", Some("角色与成长")),
    ("地图", Some("地图与副本")),
    ("管理", Some("玩家管理与公告")),
    ("机器人", Some("Player-Bots 队友")),
];

const TOWNS: &[(&str, &str)] = &[
    ("1", "普雷利镇"),
    ("5", "魔法山脊"),
    ("8", "凯德拉关卡"),
    ("11", "神圣天堂"),
    ("15", "莲花沼泽"),
];

/// One `<required>` or `[optional]` parameter of a command syntax string.
#[derive(Debug, PartialEq, Eq)]
struct Param {
    label: &'static str,
    required: bool,
}

fn params(syntax: &'static str) -> Vec<Param> {
    let mut out = Vec::new();
    let mut rest = syntax;
    while let Some(start) = rest.find(['<', '[']) {
        let required = rest.as_bytes()[start] == b'<';
        let close = if required { '>' } else { ']' };
        let body = &rest[start + 1..];
        let Some(end) = body.find(close) else { break };
        out.push(Param {
            label: &body[..end],
            required,
        });
        rest = &body[end + 1..];
    }
    out
}

/// Spreads the default argument string over the parameters; the last one keeps any spaces.
fn default_values(cmd: &GmCommandTemplate) -> Vec<String> {
    let count = params(cmd.syntax).len();
    let mut values: Vec<String> = cmd
        .default_args
        .splitn(count.max(1), ' ')
        .map(str::to_string)
        .collect();
    values.resize(count, String::new());
    values
}

/// Joins the command with its values. `None` when a required value is missing.
/// Optional values are dropped from the end; a gap in the middle becomes `0`.
fn build_command(cmd: &GmCommandTemplate, values: &[String]) -> Option<String> {
    let params = params(cmd.syntax);
    let used = values
        .iter()
        .take(params.len())
        .rposition(|v| !v.trim().is_empty())
        .map_or(0, |ix| ix + 1);
    if params.iter().skip(used).any(|p| p.required) {
        return None;
    }
    let mut out = cmd.command.to_string();
    for (param, value) in params.iter().zip(values).take(used) {
        let value = value.trim();
        if value.is_empty() && param.required {
            return None;
        }
        out.push(' ');
        out.push_str(if value.is_empty() { "0" } else { value });
    }
    Some(out)
}

impl GmStudioApp {
    fn select_command(
        &mut self,
        cmd: &GmCommandTemplate,
        window: &mut Window,
        cx: &mut Context<Self>,
    ) {
        self.selected_cmd_id = cmd.id;
        self.fill_command_defaults(cmd, window, cx);
        cx.notify();
    }

    pub(super) fn fill_command_defaults(
        &mut self,
        cmd: &GmCommandTemplate,
        window: &mut Window,
        cx: &mut Context<Self>,
    ) {
        let mut values = default_values(cmd);
        // Keep the picked character when switching between commands that need one. Without one
        // the field stays empty, so that no command with a sample name can be copied.
        if let Some(ix) = params(cmd.syntax)
            .iter()
            .position(|p| p.label == CHARACTER_PARAM)
        {
            let picked = self.picked_character(PickerSlot::Command);
            values[ix] = picked
                .map(|ch| ch.character_name.clone())
                .unwrap_or_default();
        }
        for (ix, input) in self.cmd_arg_inputs.iter().enumerate() {
            let value = values.get(ix).cloned().unwrap_or_default();
            input.update(cx, |s, cx| s.set_value(value, window, cx));
        }
    }

    /// Puts a picked character into the parameter that asks for one.
    pub(super) fn fill_command_character(
        &mut self,
        name: String,
        window: &mut Window,
        cx: &mut Context<Self>,
    ) {
        let Some(cmd) = GM_COMMANDS.iter().find(|c| c.id == self.selected_cmd_id) else {
            return;
        };
        let at = params(cmd.syntax)
            .iter()
            .position(|p| p.label == CHARACTER_PARAM);
        if let Some(input) = at.and_then(|ix| self.cmd_arg_inputs.get(ix)) {
            input.update(cx, |s, cx| s.set_value(name, window, cx));
        }
    }

    pub fn render_cmd_studio(
        &self,
        pal: Palette,
        _window: &mut Window,
        cx: &mut Context<Self>,
    ) -> impl IntoElement {
        let kw = self.cmd_search_input.read(cx).value().trim().to_lowercase();
        let filtered: Vec<&'static GmCommandTemplate> = GM_COMMANDS
            .iter()
            .filter(|c| self.cmd_category_filter.is_none_or(|cat| c.category == cat))
            .filter(|c| {
                kw.is_empty()
                    || c.command.to_lowercase().contains(&kw)
                    || c.description.to_lowercase().contains(&kw)
                    || c.syntax.to_lowercase().contains(&kw)
            })
            .collect();
        let selected = GM_COMMANDS
            .iter()
            .find(|c| c.id == self.selected_cmd_id)
            .unwrap_or(&GM_COMMANDS[0]);

        let mut tabs = TabBar::new("cmd-category-tabs")
            .segmented()
            .selected_index(
                CATEGORIES
                    .iter()
                    .position(|(_, cat)| *cat == self.cmd_category_filter)
                    .unwrap_or(0),
            )
            .on_click(cx.listener(|this, ix: &usize, _, cx| {
                this.cmd_category_filter = CATEGORIES.get(*ix).and_then(|(_, cat)| *cat);
                cx.notify();
            }));
        for (label, _) in CATEGORIES {
            tabs = tabs.child(Tab::new().label(*label));
        }

        let rows: Vec<AnyElement> = filtered
            .into_iter()
            .enumerate()
            .map(|(ix, cmd)| {
                kit::list_row(("cmd-row", ix), cmd.command, cmd.id == selected.id, pal)
                    .on_click(cx.listener(move |this, _, window, cx| {
                        this.select_command(cmd, window, cx);
                    }))
                    .child(kit::row_text(cmd.summary(), pal.text, "", pal))
                    .child(
                        div()
                            .flex_none()
                            .font(theme::mono_font())
                            .text_size(px(12.5))
                            .text_color(pal.text_dimmed)
                            .child(cmd.command),
                    )
                    .into_any_element()
            })
            .collect();

        let list = v_flex()
            .size_full()
            .min_h_0()
            .gap(px(16.))
            .child(kit::page_header("GM 指令", tabs, pal))
            .child(
                Input::new(&self.cmd_search_input).cleanable(true).prefix(
                    Icon::new(LucideIcon::Search)
                        .size(px(15.))
                        .text_color(pal.text_dimmed),
                ),
            )
            .child(kit::list_card(pal, cx).child(if rows.is_empty() {
                kit::empty_state(LucideIcon::Terminal, "没有找到这条指令", None, pal)
                    .into_any_element()
            } else {
                div()
                    .id("cmd-list-scroll")
                    .flex()
                    .flex_col()
                    .size_full()
                    .overflow_y_scroll()
                    .children(rows)
                    .into_any_element()
            }));

        kit::split_page(list, self.render_command_detail(selected, pal, cx), pal)
    }

    fn render_command_detail(
        &self,
        cmd: &'static GmCommandTemplate,
        pal: Palette,
        cx: &mut Context<Self>,
    ) -> impl IntoElement + use<> {
        let params = params(cmd.syntax);
        let values: Vec<String> = self
            .cmd_arg_inputs
            .iter()
            .map(|i| i.read(cx).value().to_string())
            .collect();
        let built = build_command(cmd, &values);
        let ready = built.is_some();
        let text = built.unwrap_or_else(|| cmd.syntax.to_string());
        let shown = text.clone();

        kit::detail_body("cmd-detail-scroll")
            .child(
                v_flex()
                    .w_full()
                    .gap(px(6.))
                    .child(
                        div()
                            .font(theme::mono_font())
                            .text_size(px(17.))
                            .font_semibold()
                            .text_color(pal.text)
                            .child(cmd.command),
                    )
                    .child(
                        div()
                            .w_full()
                            .text_size(px(13.))
                            .line_height(px(20.))
                            .text_color(pal.text_muted)
                            .child(cmd.description),
                    ),
            )
            .when(!params.is_empty(), |d| {
                d.child(v_flex().w_full().gap(px(14.)).children(
                    params.iter().zip(&self.cmd_arg_inputs).map(|(p, input)| {
                        // Without a character list the name has to be typed.
                        if p.label == CHARACTER_PARAM && !self.people.is_empty() {
                            return self.render_char_picker_fields(PickerSlot::Command, pal);
                        }
                        let label = if p.required {
                            p.label.to_string()
                        } else {
                            format!("{}（可不填）", p.label)
                        };
                        kit::field(label, Input::new(input), pal).flex_none()
                    }),
                ))
            })
            .when(cmd.id == "go", |d| {
                d.child(
                    h_flex()
                        .w_full()
                        .flex_wrap()
                        .gap(px(8.))
                        .children(TOWNS.iter().map(|&(id, name)| {
                            theme::row_button(("cmd-town", id.parse::<usize>().unwrap_or(0)))
                                .outline()
                                .label(name)
                                .on_click(cx.listener(move |this, _, window, cx| {
                                    if let Some(input) = this.cmd_arg_inputs.first() {
                                        input.update(cx, |s, cx| s.set_value(id, window, cx));
                                    }
                                    cx.notify();
                                }))
                        })),
                )
            })
            .child(
                v_flex()
                    .w_full()
                    .gap(px(12.))
                    .child(kit::command_line(shown, pal))
                    .child(
                        theme::action_button("btn-copy-built-cmd")
                            .primary()
                            .w_full()
                            .icon(LucideIcon::Copy)
                            .label("复制指令")
                            .disabled(!ready)
                            .on_click(cx.listener(move |this, _, window, cx| {
                                this.copy_text(text.clone(), "GM 指令", window, cx);
                            })),
                    ),
            )
            .child(
                v_flex()
                    .w_full()
                    .gap(px(10.))
                    .child(kit::fact("账号权限", cmd.levels, pal))
                    .child(kit::fact("可用位置", cmd.scope, pal)),
            )
    }
}

#[cfg(test)]
mod tests {
    // No glob import: it would bring in the `test` macro of gpui.
    use super::{GM_COMMANDS, GmCommandTemplate, MAX_ARGS, build_command, default_values, params};

    fn cmd(id: &str) -> &'static GmCommandTemplate {
        GM_COMMANDS
            .iter()
            .find(|c| c.id == id)
            .expect("unknown command")
    }

    fn strings(values: &[&str]) -> Vec<String> {
        values.iter().map(|v| v.to_string()).collect()
    }

    #[test]
    fn defaults_rebuild_the_documented_command() {
        for c in GM_COMMANDS {
            let params = params(c.syntax);
            assert!(
                params.len() <= MAX_ARGS,
                "{} takes too many arguments",
                c.command
            );
            let expected = format!("{} {}", c.command, c.default_args);
            assert_eq!(
                build_command(c, &default_values(c)).as_deref(),
                Some(expected.trim()),
                "{}",
                c.id
            );
        }
    }

    #[test]
    fn makeitem_fields_match_the_server_order() {
        let c = cmd("makeitem");
        let labels: Vec<&str> = params(c.syntax).iter().map(|p| p.label).collect();
        assert_eq!(
            labels,
            ["ItemID", "数量", "强化", "潜能", "选项", "点券物品天数"]
        );
        assert_eq!(
            build_command(c, &strings(&["100", "1", "", "", "", "7"])).as_deref(),
            Some("/makeitem 100 1 0 0 0 7")
        );
        assert_eq!(
            build_command(c, &strings(&["100", "", "", "", "", ""])).as_deref(),
            Some("/makeitem 100")
        );
        assert_eq!(build_command(c, &strings(&["", "1", "", "", "", ""])), None);
    }

    #[test]
    fn messages_keep_their_spaces() {
        let c = cmd("notice");
        assert_eq!(
            build_command(c, &strings(&["server restarts at 9"])).as_deref(),
            Some("/notice server restarts at 9")
        );
    }
}
