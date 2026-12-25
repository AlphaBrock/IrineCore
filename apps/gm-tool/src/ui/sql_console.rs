//! SQL page: write a statement, run it, read the result.

use super::{DbStatus, FontWeightExt, GmStudioApp, kit};
use crate::config::ServerProfile;
use crate::db;
use crate::sql::{self, Kind, Outcome, ResultSet};
use crate::theme::{self, Palette};
use gpui_kit::assets::IconName as LucideIcon;
use gpui_kit::component::{
    Disableable, Icon, Sizable, Size,
    button::ButtonVariants,
    h_flex,
    input::{InputEvent, Textarea, TextareaState},
    menu::{DropdownMenu, PopupMenuItem},
    switch::Switch,
    tab::{Tab, TabBar},
    table::{Column, DataTable, TableDelegate, TableEvent, TableState},
    v_flex,
};
use gpui_kit::prelude::FluentBuilder as _;
use gpui_kit::*;

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum SqlDb {
    World,
    Membership,
    ServerLog,
    Gsm,
    Staging,
}

impl SqlDb {
    const ALL: [SqlDb; 5] = [
        Self::World,
        Self::Membership,
        Self::ServerLog,
        Self::Gsm,
        Self::Staging,
    ];

    /// Real name on this server; profiles can rename the databases.
    fn name(self, prof: &ServerProfile) -> String {
        let (name, fallback) = match self {
            Self::World => (&prof.db_world, "DNWorld"),
            Self::Membership => (&prof.db_membership, "DNMembership"),
            Self::ServerLog => (&prof.db_serverlog, "DNServerLog"),
            Self::Gsm => (&prof.db_gsm, "DNGSM"),
            Self::Staging => (&prof.db_staging, "DNStaging"),
        };
        match name.trim() {
            "" => fallback.to_string(),
            name => name.to_string(),
        }
    }

    fn hint(self) -> &'static str {
        match self {
            Self::World => "角色、物品、邮件",
            Self::Membership => "账号、点券",
            Self::ServerLog => "服务器日志",
            Self::Gsm => "服务器管理",
            Self::Staging => "日志归档",
        }
    }
}

struct Preset {
    label: &'static str,
    /// `None` works in every database.
    db: Option<SqlDb>,
    sql: &'static str,
}

const PRESETS: &[Preset] = &[
    Preset {
        label: "按名字查角色",
        db: Some(SqlDb::World),
        sql: "DECLARE @name NVARCHAR(30) = N'角色名';

SELECT c.CharacterID, c.CharacterName, c.AccountID, c.AccountName, c.DeleteFlag,
       s.CharacterLevel, s.JobCode, s.Coin, s.Fatigue, s.LastMapID,
       s.LastLoginDate, s.LastLogoutDate
FROM dbo.Characters c
JOIN dbo.CharacterStatus s ON s.CharacterID = c.CharacterID
WHERE c.CharacterName = @name;",
    },
    Preset {
        label: "角色的物品",
        db: Some(SqlDb::World),
        sql: "DECLARE @name NVARCHAR(30) = N'角色名';

SELECT i.MaterializedItemID, i.ItemID, i.ItemCount, i.ItemLevel, i.ItemPotential, i.ItemOption,
       i.ItemDurability, i.ItemLocationCode, i.ItemLocationIndex,
       i.ItemMaterializeDate, i.ItemExpireDate, i.ExpireCompleteFlag
FROM dbo.MaterializedItems i
JOIN dbo.Characters c ON c.CharacterID = i.OwnerCharacterID
WHERE c.CharacterName = @name
ORDER BY i.ItemLocationCode, i.ItemLocationIndex;",
    },
    Preset {
        label: "角色的邮件和附件",
        db: Some(SqlDb::World),
        sql: "DECLARE @name NVARCHAR(30) = N'角色名';

SELECT m.MailID, m.SendDate, m.SenderName, m.Subject, m.ReadFlag, m.DeleteFlag,
       m.AttachCoin, m.AttachCoinReceiveFlag, m.MailExpireDate,
       a.ItemID, a.AttachItemCount, a.ReceiveFlag
FROM dbo.Mails m
JOIN dbo.Characters c ON c.CharacterID = m.ReceiverCharacterID
LEFT JOIN dbo.MailAttachItems a ON a.MailID = m.MailID
WHERE c.CharacterName = @name
ORDER BY m.MailID DESC;",
    },
    Preset {
        label: "最近登录的角色",
        db: Some(SqlDb::World),
        sql: "SELECT TOP 100 c.CharacterID, c.CharacterName, c.AccountName, s.CharacterLevel,
       s.LastMapID, s.LastLoginDate, s.LastLogoutDate
FROM dbo.CharacterStatus s
JOIN dbo.Characters c ON c.CharacterID = s.CharacterID
ORDER BY s.LastLoginDate DESC;",
    },
    Preset {
        label: "账号的点券进出",
        db: Some(SqlDb::Membership),
        sql: "DECLARE @account NVARCHAR(50) = N'账号名';

SELECT x.LogDate, x.Cash, x.Code
FROM (
    SELECT AccountID, IncomeDate AS LogDate, CashAmount AS Cash, CashIncomeCode AS Code
    FROM dbo.CashIncome
    UNION ALL
    SELECT AccountID, OutgoDate, -CashAmount, CashOutgoCode
    FROM dbo.CashOutgo
) x
JOIN dbo.Accounts a ON a.AccountID = x.AccountID
WHERE a.AccountName = @account
ORDER BY x.LogDate DESC;",
    },
    Preset {
        label: "最近的数据库报错",
        db: None,
        sql: "SELECT TOP 100 occurredDate, errorProcedure, errorLine, errorNumber, errorMessage
FROM dbo.ErrorLogs
ORDER BY occurredDate DESC;",
    },
    Preset {
        label: "所有表和行数",
        db: None,
        sql: "SELECT t.name AS TableName, SUM(p.rows) AS TotalRows
FROM sys.tables t
JOIN sys.partitions p ON p.object_id = t.object_id AND p.index_id IN (0, 1)
GROUP BY t.name
ORDER BY TotalRows DESC;",
    },
    Preset {
        label: "一张表的字段",
        db: None,
        sql:
            "SELECT ORDINAL_POSITION, COLUMN_NAME, DATA_TYPE, CHARACTER_MAXIMUM_LENGTH, IS_NULLABLE
FROM INFORMATION_SCHEMA.COLUMNS
WHERE TABLE_NAME = N'Characters'
ORDER BY ORDINAL_POSITION;",
    },
    Preset {
        label: "存储过程的代码",
        db: None,
        sql: "EXEC sp_helptext N'dbo.P_DelMail';",
    },
    Preset {
        label: "正在执行和被卡住的语句",
        db: None,
        sql: "SELECT r.session_id, r.blocking_session_id, r.status, r.wait_type, r.wait_time,
       DB_NAME(r.database_id) AS DatabaseName, s.program_name, t.text
FROM sys.dm_exec_requests r
JOIN sys.dm_exec_sessions s ON s.session_id = r.session_id
CROSS APPLY sys.dm_exec_sql_text(r.sql_handle) t
WHERE s.is_user_process = 1 AND r.session_id <> @@SPID;",
    },
];

/// Result grid.
pub struct SqlTable {
    set: ResultSet,
    widths: Vec<f32>,
}

impl SqlTable {
    fn new(set: ResultSet) -> Self {
        // Wide enough for the header and the first rows; the user can drag the rest.
        let text_width = |s: &str| {
            let units: usize = s
                .chars()
                .take(60)
                .map(|c| if c.is_ascii() { 1 } else { 2 })
                .sum();
            units as f32 * 7.6 + 26.
        };
        let widths = (0..set.columns.len())
            .map(|ix| {
                set.rows
                    .iter()
                    .take(50)
                    .filter_map(|row| row.get(ix)?.as_deref())
                    .map(text_width)
                    .fold(text_width(&set.columns[ix]), f32::max)
                    .clamp(64., 340.)
            })
            .collect();
        Self { set, widths }
    }

    fn cell(&self, row: usize, col: usize) -> Option<&Option<String>> {
        self.set.rows.get(row)?.get(col)
    }
}

impl TableDelegate for SqlTable {
    fn columns_count(&self, _: &App) -> usize {
        self.set.columns.len()
    }

    fn rows_count(&self, _: &App) -> usize {
        self.set.rows.len()
    }

    fn column(&self, ix: usize, _: &App) -> Column {
        let name = match self.set.columns[ix].as_str() {
            "" => "（无列名）".to_string(),
            name => name.to_string(),
        };
        Column::new(format!("c{ix}"), name)
            .width(px(self.widths[ix]))
            .movable(false)
    }

    fn render_td(
        &mut self,
        row: usize,
        col: usize,
        _: &mut Window,
        cx: &mut Context<TableState<Self>>,
    ) -> impl IntoElement {
        let pal = theme::palette(cx);
        let base = div().w_full().truncate().text_size(px(12.5));
        match self.cell(row, col) {
            Some(Some(text)) => {
                let line: String = text.chars().take(300).collect();
                base.child(line.replace(['\n', '\r', '\t'], " "))
            }
            _ => base.text_color(pal.text_dimmed).child("NULL"),
        }
    }

    fn cell_label(&self, row: usize, col: usize, _: &App) -> Option<SharedString> {
        let text = self.cell(row, col)?.as_deref().unwrap_or("NULL");
        Some(text.chars().take(300).collect::<String>().into())
    }
}

pub struct SqlConsole {
    input: Entity<TextareaState>,
    table: Entity<TableState<SqlTable>>,
    db: SqlDb,
    allow_changes: bool,
    running: Option<tokio::task::AbortHandle>,
    /// Counts runs, so a late answer of an abandoned run is dropped.
    run_no: u64,
    outcome: Option<Result<Outcome, String>>,
    /// Result set on screen.
    shown: usize,
    _subscriptions: Vec<Subscription>,
}

impl SqlConsole {
    pub fn new(window: &mut Window, cx: &mut Context<GmStudioApp>) -> Self {
        let input = cx.new(|cx| {
            TextareaState::new(window, cx).placeholder("写 SQL，或从“常用查询”里选一条再改")
        });
        let table = cx.new(|cx| {
            TableState::new(SqlTable::new(ResultSet::default()), window, cx)
                .cell_selectable(true)
                .row_header(false)
                .row_selectable(false)
                .col_selectable(false)
                .sortable(false)
        });
        let subscriptions = vec![
            cx.subscribe_in(
                &input,
                window,
                |this, _, ev: &InputEvent, window, cx| match ev {
                    InputEvent::PressEnter {
                        secondary: true, ..
                    } => this.run_sql(window, cx),
                    InputEvent::Change => cx.notify(),
                    _ => {}
                },
            ),
            cx.subscribe(&table, |_, _, ev: &TableEvent, cx| {
                if matches!(ev, TableEvent::SelectCell(..)) {
                    cx.notify();
                }
            }),
        ];
        Self {
            input,
            table,
            db: SqlDb::World,
            allow_changes: false,
            running: None,
            run_no: 0,
            outcome: None,
            shown: 0,
            _subscriptions: subscriptions,
        }
    }
}

impl GmStudioApp {
    /// Another server: nothing on the page may look as if it came from there.
    pub(super) fn reset_sql_console(&mut self, cx: &mut Context<Self>) {
        if let Some(run) = self.sql.running.take() {
            run.abort();
        }
        self.sql.run_no += 1;
        self.sql.allow_changes = false;
        self.sql.outcome = None;
        self.show_result_set(0, cx);
    }

    fn show_result_set(&mut self, ix: usize, cx: &mut Context<Self>) {
        let set = match &self.sql.outcome {
            Some(Ok(outcome)) => outcome.sets.get(ix).cloned().unwrap_or_default(),
            _ => ResultSet::default(),
        };
        self.sql.shown = ix;
        self.sql.table.update(cx, |table, cx| {
            table.clear_selection(cx);
            *table.delegate_mut() = SqlTable::new(set);
            table.refresh(cx);
        });
        cx.notify();
    }

    fn run_sql(&mut self, window: &mut Window, cx: &mut Context<Self>) {
        let text = self.sql.input.read(cx).value().to_string();
        if self.sql.running.is_some() || text.trim().is_empty() {
            return;
        }
        let prof = self.config.active_profile().clone();
        let database = self.sql.db.name(&prof);
        let word = match sql::check(&text) {
            Kind::ReadOnly => {
                self.start_sql(prof, database, text, false, window, cx);
                return;
            }
            Kind::Changes(word) => word,
        };
        if !self.sql.allow_changes {
            self.sql.outcome = Some(Err(format!(
                "没有执行：里面有 {word}，可能会改数据。确定要改，先打开“允许修改”。"
            )));
            self.show_result_set(0, cx);
            return;
        }

        let warning = match sql::whole_table_change(&text) {
            Some(word) => format!("注意：有一条 {word} 没写 WHERE，会改到整张表！"),
            None => String::new(),
        };
        let message = format!(
            "{warning}服务器「{}」，数据库 {database}。全部成功才会生效，中途出错会撤销；\
             生效后不能撤回。改角色数据前先让角色下线，否则存档时会被盖回去。",
            prof.name
        );
        let app = cx.entity();
        kit::confirm(
            "执行会改数据的 SQL？",
            message,
            "执行",
            true,
            window,
            cx,
            move |window, cx| {
                app.update(cx, |this, cx| {
                    this.start_sql(
                        prof.clone(),
                        database.clone(),
                        text.clone(),
                        true,
                        window,
                        cx,
                    )
                });
            },
        );
    }

    fn start_sql(
        &mut self,
        prof: ServerProfile,
        database: String,
        text: String,
        changes: bool,
        window: &mut Window,
        cx: &mut Context<Self>,
    ) {
        if self.sql.running.is_some() {
            return;
        }
        let summary: String = text
            .split_whitespace()
            .collect::<Vec<_>>()
            .join(" ")
            .chars()
            .take(80)
            .collect();
        let kind = if changes { "SQL 修改" } else { "SQL 查询" };
        let run =
            db::runtime().spawn(async move { sql::run(&prof, &database, &text, changes).await });
        self.sql.running = Some(run.abort_handle());
        self.sql.run_no += 1;
        let run_no = self.sql.run_no;
        self.sql.outcome = None;
        self.show_result_set(0, cx);

        cx.spawn_in(window, async move |this, cx| {
            let done = run.await;
            let _ = this.update_in(cx, |app, window, cx| {
                if app.sql.run_no != run_no {
                    return;
                }
                app.sql.running = None;
                let outcome = match done {
                    Ok(Ok(outcome)) => Ok(outcome),
                    Ok(Err(e)) if changes => Err(format!(
                        "{e:#}\n这次的修改已撤销（语句里自己写了 COMMIT 的除外）。"
                    )),
                    Ok(Err(e)) => Err(format!("{e:#}")),
                    Err(e) if e.is_cancelled() && changes => {
                        Err("已停止。请查询确认数据有没有改。".to_string())
                    }
                    Err(e) if e.is_cancelled() => Err("已停止".to_string()),
                    Err(_) => Err("读取结果时出错，可能有不支持的字段类型".to_string()),
                };
                app.push_audit(kind, summary, outcome.is_ok());
                if changes && outcome.is_ok() {
                    Self::notify_ok(window, cx, "修改已生效", "");
                }
                app.sql.outcome = Some(outcome);
                app.show_result_set(0, cx);
            });
        })
        .detach();
        cx.notify();
    }

    fn use_preset(&mut self, preset: &'static Preset, window: &mut Window, cx: &mut Context<Self>) {
        let apply = move |this: &mut Self, window: &mut Window, cx: &mut Context<Self>| {
            if let Some(db) = preset.db {
                this.sql.db = db;
            }
            this.sql.input.update(cx, |input, cx| {
                input.set_value(preset.sql, window, cx);
                input.focus(window, cx);
            });
            cx.notify();
        };
        let current = self.sql.input.read(cx).value();
        let current = current.trim();
        if current.is_empty() || PRESETS.iter().any(|p| p.sql == current) {
            apply(self, window, cx);
            return;
        }
        let app = cx.entity();
        kit::confirm(
            "替换现在的语句？",
            "你写的内容会被这条常用查询换掉。",
            "替换",
            false,
            window,
            cx,
            move |window, cx| app.update(cx, |this, cx| apply(this, window, cx)),
        );
    }

    pub(super) fn render_sql_console(
        &mut self,
        pal: Palette,
        window: &mut Window,
        cx: &mut Context<Self>,
    ) -> impl IntoElement {
        // A small window keeps most of its height for the result.
        let editor_height = (window.viewport_size().height * 0.22).clamp(px(110.), px(260.));
        let prof = self.config.active_profile().clone();
        let running = self.sql.running.is_some();
        let empty = self.sql.input.read(cx).value().trim().is_empty();
        let current = self.sql.db;
        let app = cx.entity();

        let db_menu = {
            let app = app.clone();
            let names = SqlDb::ALL.map(|db| (db, db.name(&prof)));
            theme::tool_button("sql-db")
                .outline()
                .icon(LucideIcon::Database)
                .label(current.name(&prof))
                .dropdown_caret(true)
                .dropdown_menu_with_anchor(Anchor::TopRight, move |mut menu, _, _| {
                    for (db, name) in &names {
                        let (app, db) = (app.clone(), *db);
                        menu = menu.item(
                            PopupMenuItem::new(format!("{name}（{}）", db.hint()))
                                .checked(db == current)
                                .on_click(move |_, _, cx| {
                                    app.update(cx, |this, cx| {
                                        this.sql.db = db;
                                        cx.notify();
                                    });
                                }),
                        );
                    }
                    menu
                })
        };
        let preset_menu = theme::tool_button("sql-presets")
            .outline()
            .label("常用查询")
            .dropdown_caret(true)
            .dropdown_menu_with_anchor(Anchor::TopRight, move |mut menu, _, _| {
                for preset in PRESETS {
                    let app = app.clone();
                    menu = menu.item(PopupMenuItem::new(preset.label).on_click(
                        move |_, window, cx| {
                            app.update(cx, |this, cx| this.use_preset(preset, window, cx));
                        },
                    ));
                }
                menu
            });

        let run_button = if running {
            theme::action_button("sql-stop")
                .outline()
                .icon(LucideIcon::Square)
                .label("停止")
                .on_click(cx.listener(|this, _, _, cx| {
                    if let Some(run) = &this.sql.running {
                        run.abort();
                    }
                    cx.notify();
                }))
        } else {
            theme::action_button("sql-run")
                .primary()
                .icon(LucideIcon::Play)
                .label("执行")
                .disabled(empty)
                .tooltip("Ctrl+Enter")
                .on_click(cx.listener(|this, _, window, cx| this.run_sql(window, cx)))
        };
        let allow = self.sql.allow_changes;

        v_flex()
            .size_full()
            .min_h_0()
            .px(px(28.))
            .py(px(24.))
            .gap(px(14.))
            .child(kit::page_header(
                "SQL",
                h_flex().gap(px(8.)).child(preset_menu).child(db_menu),
                pal,
            ))
            .child(
                Textarea::new(&self.sql.input)
                    .h(editor_height)
                    .font(theme::mono_font())
                    .text_size(px(13.)),
            )
            .child(
                h_flex()
                    .w_full()
                    .flex_wrap()
                    .items_center()
                    .gap(px(14.))
                    .child(run_button)
                    .child(
                        Switch::new("sql-allow-changes")
                            .small()
                            .label("允许修改")
                            .checked(allow)
                            .on_click(cx.listener(|this, on: &bool, _, cx| {
                                this.sql.allow_changes = *on;
                                // The refusal on screen no longer applies.
                                if matches!(this.sql.outcome, Some(Err(_))) {
                                    this.sql.outcome = None;
                                }
                                cx.notify();
                            })),
                    )
                    .child(
                        div()
                            .flex_1()
                            .min_w_0()
                            .text_size(px(12.5))
                            .text_color(if allow {
                                pal.status_warn
                            } else {
                                pal.text_dimmed
                            })
                            .child(if allow {
                                "会改数据的语句执行前还会再问一次"
                            } else {
                                "现在只能查询，不会改数据"
                            }),
                    ),
            )
            .child(self.render_sql_result(running, pal, cx))
    }

    fn render_sql_result(&self, running: bool, pal: Palette, cx: &mut Context<Self>) -> AnyElement {
        let outcome = match &self.sql.outcome {
            _ if running => {
                return kit::list_card(pal, cx)
                    .child(kit::empty_state(
                        LucideIcon::Clock,
                        "正在执行...",
                        None,
                        pal,
                    ))
                    .into_any_element();
            }
            None => {
                let text = match self.db_status {
                    DbStatus::Connected { .. } => "执行后在这里看结果",
                    _ => "执行时会自动连接数据库，结果显示在这里",
                };
                return kit::list_card(pal, cx)
                    .child(kit::empty_state(LucideIcon::Database, text, None, pal))
                    .into_any_element();
            }
            Some(Err(message)) => {
                return div()
                    .id("sql-error")
                    .flex_1()
                    .min_h_0()
                    .w_full()
                    .overflow_y_scroll()
                    .child(kit::note(message.clone(), pal.status_err, pal))
                    .into_any_element();
            }
            Some(Ok(outcome)) => outcome,
        };

        let time = format!("{} 毫秒", outcome.elapsed_ms);
        let Some(set) = outcome.sets.get(self.sql.shown) else {
            let text = match outcome.affected {
                Some(n) => format!("执行成功，最后一条语句影响 {n} 行，用时 {time}"),
                None => format!("执行成功，没有返回数据，用时 {time}"),
            };
            return kit::list_card(pal, cx)
                .child(kit::empty_state(LucideIcon::CircleCheck, text, None, pal))
                .into_any_element();
        };

        let rows = if set.truncated {
            format!("只显示前 {} 行 · {time}", sql::MAX_ROWS)
        } else {
            format!("{} 行 · {time}", set.rows.len())
        };
        let mut bar = h_flex().w_full().items_center().gap(px(12.));
        if outcome.sets.len() > 1 {
            let mut tabs = TabBar::new("sql-sets")
                .segmented()
                .selected_index(self.sql.shown)
                .on_click(cx.listener(|this, ix: &usize, _, cx| this.show_result_set(*ix, cx)));
            for no in 1..=outcome.sets.len() {
                tabs = tabs.child(Tab::new().label(format!("结果 {no}")));
            }
            bar = bar.child(tabs);
        }
        let bar = bar
            .child(
                div()
                    .flex_1()
                    .min_w_0()
                    .text_size(px(12.5))
                    .text_color(pal.text_muted)
                    .child(rows),
            )
            .when(!set.rows.is_empty(), |d| {
                d.child(
                    theme::row_button("sql-copy")
                        .outline()
                        .icon(LucideIcon::Copy)
                        .label("复制表格")
                        .tooltip("可以直接粘贴到 Excel")
                        .on_click(cx.listener(|this, _, window, cx| {
                            let table = this.sql.table.read(cx);
                            let set = &table.delegate().set;
                            let (text, n) = (sql::to_tsv(set), set.rows.len());
                            cx.write_to_clipboard(ClipboardItem::new_string(text));
                            Self::notify_ok(window, cx, "已复制", format!("{n} 行，含表头"));
                        })),
                )
            });

        let selected = {
            let table = self.sql.table.read(cx);
            table.selected_cell().and_then(|(row, col)| {
                let data = table.delegate();
                let value = data.cell(row, col)?.clone();
                Some((data.set.columns.get(col)?.clone(), value))
            })
        };

        v_flex()
            .flex_1()
            .min_h_0()
            .w_full()
            .gap(px(10.))
            .child(bar)
            .child(
                kit::list_card(pal, cx).child(
                    DataTable::new(&self.sql.table)
                        .bordered(false)
                        .with_size(Size::Small)
                        .accessibility_label("查询结果"),
                ),
            )
            .children(selected.map(|(name, value)| self.render_sql_cell(name, value, pal, cx)))
            .into_any_element()
    }

    /// Full text of the selected cell; the grid only shows its first line.
    fn render_sql_cell(
        &self,
        name: String,
        value: Option<String>,
        pal: Palette,
        cx: &mut Context<Self>,
    ) -> AnyElement {
        let is_null = value.is_none();
        let text = value.unwrap_or_else(|| "NULL".to_string());
        let copy = text.clone();
        h_flex()
            .w_full()
            .items_start()
            .gap(px(12.))
            .p(px(12.))
            .rounded(px(9.))
            .bg(pal.muted_surface)
            .child(
                v_flex()
                    .flex_1()
                    .min_w_0()
                    .gap(px(4.))
                    .child(
                        div()
                            .text_size(px(12.))
                            .font_semibold()
                            .text_color(pal.text_muted)
                            .child(name),
                    )
                    .child(
                        div()
                            .id("sql-cell-text")
                            .w_full()
                            .max_h(px(120.))
                            .overflow_y_scroll()
                            .font(theme::mono_font())
                            .text_size(px(12.5))
                            .line_height(px(19.))
                            .text_color(if is_null { pal.text_dimmed } else { pal.text })
                            .child(text),
                    ),
            )
            .child(
                theme::row_button("sql-copy-cell")
                    .ghost()
                    .icon(Icon::new(LucideIcon::Copy))
                    .tooltip("复制这一格")
                    .on_click(cx.listener(move |_, _, window, cx| {
                        cx.write_to_clipboard(ClipboardItem::new_string(copy.clone()));
                        Self::notify_ok(window, cx, "已复制", "");
                    })),
            )
            .into_any_element()
    }
}

#[cfg(test)]
mod tests {
    use super::PRESETS;
    use crate::sql::{Kind, check};

    #[test]
    fn presets_only_read() {
        for preset in PRESETS {
            assert_eq!(check(preset.sql), Kind::ReadOnly, "{}", preset.label);
        }
    }
}
