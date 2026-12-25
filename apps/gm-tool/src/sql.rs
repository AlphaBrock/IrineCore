//! Free-form T-SQL for troubleshooting.
//!
//! Read-only runs are guarded twice: [`check`] refuses statements that change data or could leave
//! the transaction, and the whole run is rolled back at the end. Changing runs are committed only
//! after every batch succeeded.

use crate::config::ServerProfile;
use crate::db;
use anyhow::{Context, Result, anyhow, bail};
use futures_util::TryStreamExt;
use std::time::{Duration, Instant};
use tiberius::{ColumnData, FromSql, QueryItem};

/// Rows kept per result set. A read-only run stops there; a changing run still reads to the end.
pub const MAX_ROWS: usize = 1000;
const MAX_RESULT_SETS: usize = 20;
const MAX_CELL_CHARS: usize = 20_000;
const MAX_BINARY_BYTES: usize = 256;
const READ_TIMEOUT: Duration = Duration::from_secs(30);
const WRITE_TIMEOUT: Duration = Duration::from_secs(120);

#[derive(Debug, Clone, Default)]
pub struct ResultSet {
    pub columns: Vec<String>,
    /// `None` is NULL.
    pub rows: Vec<Vec<Option<String>>>,
    /// There were more rows than [`MAX_ROWS`].
    pub truncated: bool,
}

#[derive(Debug, Clone, Default)]
pub struct Outcome {
    pub sets: Vec<ResultSet>,
    /// Rows touched by the last statement of a changing run.
    pub affected: Option<i64>,
    pub elapsed_ms: u64,
}

/// What a script does, as far as its text tells.
#[derive(Debug, Clone, PartialEq, Eq)]
pub enum Kind {
    ReadOnly,
    /// Holds the word that gave it away.
    Changes(String),
}

/// Words that change data, or that would escape the final rollback.
const CHANGING_WORDS: &[&str] = &[
    "ALTER",
    "BACKUP",
    "BULK",
    "CHECKPOINT",
    "COMMIT",
    "CREATE",
    "DBCC",
    "DELETE",
    "DENY",
    "DROP",
    "EXEC",
    "EXECUTE",
    "GRANT",
    "INSERT",
    "INTO",
    "KILL",
    "MERGE",
    "OPENDATASOURCE",
    "OPENQUERY",
    "OPENROWSET",
    "RECONFIGURE",
    "RESTORE",
    "REVOKE",
    "ROLLBACK",
    "SHUTDOWN",
    "TRUNCATE",
    "UPDATE",
    "UPDATETEXT",
    "WRITETEXT",
];

/// The first statement of a batch may call a procedure without EXEC, so only these may open one.
const READING_STARTS: &[&str] = &[
    "BEGIN", "DECLARE", "IF", "PRINT", "SELECT", "SET", "USE", "WHILE", "WITH",
];

/// System procedures that only report.
const READING_PROCEDURES: &[&str] = &[
    "SP_COLUMNS",
    "SP_HELP",
    "SP_HELPINDEX",
    "SP_HELPTEXT",
    "SP_LOCK",
    "SP_WHO",
    "SP_WHO2",
];

#[derive(Debug, Clone, PartialEq, Eq)]
enum Token {
    /// Bare word, upper case.
    Word(String),
    /// String, or a name in quotes or brackets.
    Quoted,
    Symbol(char),
}

/// Splits T-SQL into words and symbols; comments are gone and quoted text is opaque.
fn tokens(sql: &str) -> Vec<Token> {
    let c: Vec<char> = sql.chars().collect();
    let at = |i: usize| c.get(i).copied().unwrap_or('\0');
    let is_word = |ch: char| ch.is_alphanumeric() || matches!(ch, '_' | '@' | '#' | '$');
    let mut out = Vec::new();
    let mut i = 0;
    while i < c.len() {
        let ch = c[i];
        if ch == '-' && at(i + 1) == '-' {
            while i < c.len() && c[i] != '\n' {
                i += 1;
            }
        } else if ch == '/' && at(i + 1) == '*' {
            // Block comments nest in T-SQL.
            let mut depth = 0;
            while i < c.len() {
                if at(i) == '/' && at(i + 1) == '*' {
                    depth += 1;
                    i += 2;
                } else if at(i) == '*' && at(i + 1) == '/' {
                    depth -= 1;
                    i += 2;
                    if depth == 0 {
                        break;
                    }
                } else {
                    i += 1;
                }
            }
        } else if matches!(ch, '\'' | '"' | '[') {
            let close = if ch == '[' { ']' } else { ch };
            i += 1;
            while i < c.len() {
                if c[i] == close {
                    if at(i + 1) == close {
                        i += 1;
                    } else {
                        break;
                    }
                }
                i += 1;
            }
            i += 1;
            out.push(Token::Quoted);
        } else if ch.is_ascii_digit() {
            // A number ends without a space: `1DELETE` is `1` and `DELETE`.
            if ch == '0' && matches!(at(i + 1), 'x' | 'X') {
                i += 2;
                while at(i).is_ascii_hexdigit() {
                    i += 1;
                }
            } else {
                while at(i).is_ascii_digit() || at(i) == '.' {
                    i += 1;
                }
                if matches!(at(i), 'e' | 'E') {
                    let sign = usize::from(matches!(at(i + 1), '+' | '-'));
                    if at(i + 1 + sign).is_ascii_digit() {
                        i += 1 + sign;
                        while at(i).is_ascii_digit() {
                            i += 1;
                        }
                    }
                }
            }
            out.push(Token::Symbol('0'));
        } else if is_word(ch) {
            let start = i;
            while i < c.len() && is_word(c[i]) {
                i += 1;
            }
            let word: String = c[start..i].iter().collect();
            out.push(Token::Word(word.to_uppercase()));
        } else {
            if !ch.is_whitespace() {
                out.push(Token::Symbol(ch));
            }
            i += 1;
        }
    }
    out
}

/// One line ending for this module and the server, so both see the same comments.
fn normalize(sql: &str) -> String {
    sql.replace("\r\n", "\n")
        .replace(['\r', '\u{85}', '\u{2028}', '\u{2029}'], "\n")
}

/// Splits at `GO` lines like SSMS does. Each batch comes with the number of lines before it.
fn batches(sql: &str) -> Vec<(usize, String)> {
    let mut out = Vec::new();
    let mut start = 0;
    let mut lines: Vec<&str> = Vec::new();
    for (no, line) in sql.split('\n').enumerate() {
        if line.trim().trim_end_matches(';').eq_ignore_ascii_case("go") {
            out.push((start, lines.join("\n")));
            lines.clear();
            start = no + 1;
        } else {
            lines.push(line);
        }
    }
    out.push((start, lines.join("\n")));
    out.retain(|(_, batch)| !tokens(batch).is_empty());
    out
}

/// Tells whether the script only reads.
pub fn check(sql: &str) -> Kind {
    for (_, batch) in batches(&normalize(sql)) {
        let tokens = tokens(&batch);
        let first = tokens.iter().find(|t| **t != Token::Symbol(';'));
        match first {
            Some(Token::Word(w))
                if !READING_STARTS.contains(&w.as_str())
                    && !CHANGING_WORDS.contains(&w.as_str()) =>
            {
                return Kind::Changes(w.clone());
            }
            Some(Token::Quoted) => return Kind::Changes("EXEC".into()),
            _ => {}
        }
        for (i, token) in tokens.iter().enumerate() {
            let Token::Word(word) = token else { continue };
            if !CHANGING_WORDS.contains(&word.as_str()) {
                continue;
            }
            let reports = word.starts_with("EXEC")
                && matches!(tokens.get(i + 1), Some(Token::Word(p))
                    if READING_PROCEDURES.contains(&p.as_str()))
                // `sp_help.something` is a procedure in a schema of that name.
                && tokens.get(i + 2) != Some(&Token::Symbol('.'));
            if !reports {
                return Kind::Changes(word.clone());
            }
        }
    }
    Kind::ReadOnly
}

/// `UPDATE` or `DELETE` that has no `WHERE` and so hits the whole table.
pub fn whole_table_change(sql: &str) -> Option<String> {
    const NEXT: &[&str] = &[
        "UPDATE", "DELETE", "INSERT", "MERGE", "SELECT", "EXEC", "EXECUTE", "DECLARE", "IF",
        "COMMIT", "PRINT",
    ];
    for (_, batch) in batches(&normalize(sql)) {
        let mut depth = 0i32;
        let mut open: Option<String> = None;
        for token in tokens(&batch) {
            match token {
                Token::Symbol('(') => depth += 1,
                Token::Symbol(')') => depth -= 1,
                Token::Symbol(';') if open.is_some() => return open,
                Token::Word(w) if depth <= 0 => {
                    if w == "WHERE" {
                        open = None;
                    } else if NEXT.contains(&w.as_str()) {
                        if open.is_some() {
                            return open;
                        }
                        if w == "UPDATE" || w == "DELETE" {
                            open = Some(w);
                        }
                    }
                }
                _ => {}
            }
        }
        if open.is_some() {
            return open;
        }
    }
    None
}

fn shorten(text: &str) -> String {
    match text.char_indices().nth(MAX_CELL_CHARS) {
        Some((end, _)) => format!("{}...", &text[..end]),
        None => text.to_string(),
    }
}

fn cell_text(data: &ColumnData<'static>) -> Option<String> {
    fn date<'a, T: FromSql<'a>>(
        data: &'a ColumnData<'static>,
        show: impl Fn(T) -> String,
    ) -> Option<String> {
        T::from_sql(data).ok().flatten().map(show)
    }
    match data {
        ColumnData::U8(v) => v.map(|v| v.to_string()),
        ColumnData::I16(v) => v.map(|v| v.to_string()),
        ColumnData::I32(v) => v.map(|v| v.to_string()),
        ColumnData::I64(v) => v.map(|v| v.to_string()),
        ColumnData::F32(v) => v.map(|v| v.to_string()),
        ColumnData::F64(v) => v.map(|v| v.to_string()),
        ColumnData::Bit(v) => v.map(|v| i32::from(v).to_string()),
        ColumnData::String(v) => v.as_ref().map(|v| shorten(v)),
        ColumnData::Guid(v) => v.map(|v| v.to_string().to_uppercase()),
        ColumnData::Binary(v) => v.as_ref().map(|v| {
            let hex: String = v
                .iter()
                .take(MAX_BINARY_BYTES)
                .map(|b| format!("{b:02X}"))
                .collect();
            let rest = if v.len() > MAX_BINARY_BYTES {
                "..."
            } else {
                ""
            };
            format!("0x{hex}{rest}")
        }),
        ColumnData::Numeric(v) => v.map(|v| match v.scale() {
            0 => v.int_part().to_string(),
            _ => v.to_string(),
        }),
        ColumnData::Xml(v) => v.as_ref().map(|v| shorten(v.as_ref().as_ref())),
        ColumnData::DateTime(_) | ColumnData::SmallDateTime(_) | ColumnData::DateTime2(_) => {
            date(data, |v: chrono::NaiveDateTime| {
                v.format("%Y-%m-%d %H:%M:%S%.f").to_string()
            })
        }
        ColumnData::Date(_) => date(data, |v: chrono::NaiveDate| v.to_string()),
        ColumnData::Time(_) => date(data, |v: chrono::NaiveTime| {
            v.format("%H:%M:%S%.f").to_string()
        }),
        ColumnData::DateTimeOffset(_) => date(data, |v: chrono::DateTime<chrono::FixedOffset>| {
            v.format("%Y-%m-%d %H:%M:%S%.f %:z").to_string()
        }),
    }
}

fn explain(e: tiberius::error::Error, lines_before: usize) -> anyhow::Error {
    match e {
        tiberius::error::Error::Server(t) => {
            // Inside a procedure the line counts from the start of that procedure.
            let place = match t.procedure() {
                "" => format!("第 {} 行", t.line() as usize + lines_before),
                p => format!("存储过程 {p} 第 {} 行", t.line()),
            };
            anyhow!("{place}：{}（错误 {}）", t.message(), t.code())
        }
        e => anyhow!(e),
    }
}

/// Runs the script on `database`. The caller has already asked the user about a changing one.
pub async fn run(
    prof: &ServerProfile,
    database: &str,
    sql: &str,
    allow_changes: bool,
) -> Result<Outcome> {
    let sql = normalize(sql);
    let batches = batches(&sql);
    if batches.is_empty() {
        bail!("没有可执行的语句");
    }
    if let (Kind::Changes(word), false) = (check(&sql), allow_changes) {
        bail!("只读模式不执行 {word}");
    }

    let mut client = db::connect_db(prof, database).await?;
    let started = Instant::now();
    let mut out = Outcome::default();
    let limit = if allow_changes {
        WRITE_TIMEOUT
    } else {
        READ_TIMEOUT
    };

    let work = async {
        // Reading never waits for, or blocks, the running game server.
        let setup = if allow_changes {
            "SET XACT_ABORT ON; SET LOCK_TIMEOUT 15000; BEGIN TRANSACTION;"
        } else {
            "SET TRANSACTION ISOLATION LEVEL READ UNCOMMITTED; SET LOCK_TIMEOUT 5000; \
             BEGIN TRANSACTION;"
        };
        client.simple_query(setup).await?.into_results().await?;

        'batches: for (lines_before, batch) in &batches {
            let explain = |e| explain(e, *lines_before);
            let mut stream = client.simple_query(batch.as_str()).await.map_err(explain)?;
            let mut keep = false;
            while let Some(item) = stream.try_next().await.map_err(explain)? {
                match item {
                    QueryItem::Metadata(meta) => {
                        keep = out.sets.len() < MAX_RESULT_SETS && !meta.columns().is_empty();
                        if keep {
                            out.sets.push(ResultSet {
                                columns: meta.columns().iter().map(|c| c.name().into()).collect(),
                                ..Default::default()
                            });
                        }
                    }
                    QueryItem::Row(row) => {
                        let Some(set) = out.sets.last_mut().filter(|_| keep) else {
                            continue;
                        };
                        if set.rows.len() < MAX_ROWS {
                            set.rows
                                .push(row.cells().map(|(_, d)| cell_text(d)).collect());
                        } else {
                            set.truncated = true;
                            if !allow_changes {
                                break 'batches;
                            }
                        }
                    }
                }
            }
        }
        anyhow::Ok(())
    };
    match tokio::time::timeout(limit, work).await {
        Ok(done) => done?,
        Err(_) => {
            // Tell the server to stop instead of leaving the statement running.
            let _ = tokio::time::timeout(Duration::from_secs(3), client.cancel_query()).await;
            bail!("超过 {} 秒还没执行完，已停止", limit.as_secs());
        }
    }

    if allow_changes {
        // The script may have ended the transaction by itself.
        let row = client
            .simple_query("SELECT CAST(@@ROWCOUNT AS BIGINT), @@TRANCOUNT")
            .await?
            .into_row()
            .await?
            .context("没有收到执行结果")?;
        out.affected = row.get::<i64, _>(0);
        if row.get::<i32, _>(1).unwrap_or(0) > 0 {
            client
                .simple_query("WHILE @@TRANCOUNT > 0 COMMIT TRANSACTION")
                .await
                .context("提交时出错，请查询确认数据有没有改")?
                .into_results()
                .await
                .context("提交时出错，请查询确认数据有没有改")?;
        }
    }
    // A read-only transaction is rolled back by the server when the connection closes here.
    out.elapsed_ms = started.elapsed().as_millis() as u64;
    Ok(out)
}

/// Tab separated text with a header line, ready to paste into a spreadsheet.
pub fn to_tsv(set: &ResultSet) -> String {
    let clean = |s: &str| s.replace(['\t', '\n', '\r'], " ");
    let mut out = set
        .columns
        .iter()
        .map(|c| clean(c))
        .collect::<Vec<_>>()
        .join("\t");
    for row in &set.rows {
        out.push_str("\r\n");
        let cells: Vec<String> = row
            .iter()
            .map(|c| clean(c.as_deref().unwrap_or("NULL")))
            .collect();
        out.push_str(&cells.join("\t"));
    }
    out
}

#[cfg(test)]
mod tests {
    use super::*;

    fn changes(sql: &str) -> bool {
        check(sql) != Kind::ReadOnly
    }

    #[test]
    fn reading_scripts_are_read_only() {
        for sql in [
            "SELECT * FROM dbo.Characters",
            "  -- delete this later\nSELECT 'DROP TABLE x', [update], \"insert\" FROM t",
            "/* a /* nested */ DELETE */ WITH x AS (SELECT 1 a) SELECT a FROM x",
            "DECLARE @a INT = 1;\nIF @a = 1 SELECT 1e5, 0xFF, 'it''s'",
            "USE DNWorld\nGO\nSELECT LastUpdate, IsDeleted FROM t",
            "EXEC sp_helptext N'dbo.P_AddCash'",
        ] {
            assert_eq!(check(sql), Kind::ReadOnly, "{sql}");
        }
    }

    #[test]
    fn changing_scripts_are_noticed() {
        for sql in [
            "update t set a = 1",
            "SELECT 1; DeLeTe FROM t",
            "SELECT * INTO t2 FROM t",
            "SELECT 1DELETE FROM t",
            "SELECT 0xABDELETE FROM t WHERE 1=0 DROP TABLE t",
            "SELECT 1\nGO\nP_DeleteAccount 5",
            "[dbo].[P_DeleteAccount] 5",
            "EXEC dbo.P_DeleteAccount 5",
            "EXEC sp_help.P_DeleteAccount 5",
            "EXEC('DROP TABLE t')",
            "SELECT 1 COMMIT",
            "-- note\rDROP TABLE t",
            "/* x */ */ DELETE t",
            "DBCC CHECKIDENT('t', RESEED, 1)",
        ] {
            assert!(changes(sql), "{sql}");
        }
    }

    #[test]
    fn warns_about_changes_without_where() {
        let word = |sql| whole_table_change(sql);
        assert_eq!(word("UPDATE t SET a = 1").as_deref(), Some("UPDATE"));
        assert_eq!(
            word("DELETE FROM t; SELECT 1 WHERE 1=1").as_deref(),
            Some("DELETE")
        );
        assert_eq!(
            word("DELETE FROM t\nSELECT * FROM t WHERE a=1").as_deref(),
            Some("DELETE")
        );
        assert_eq!(
            word("UPDATE t SET a = (SELECT 1 FROM b WHERE c = 1)").as_deref(),
            Some("UPDATE")
        );
        assert_eq!(word("UPDATE t SET a = 1 WHERE b = 2"), None);
        assert_eq!(word("INSERT INTO t VALUES (1)"), None);
    }

    #[test]
    fn splits_batches_and_keeps_line_numbers() {
        let got = batches("SELECT 1\ngo\n\nSELECT 2\nGO;\n-- end");
        assert_eq!(got, [(0, "SELECT 1".into()), (2, "\nSELECT 2".to_string())]);
    }

    #[test]
    fn shows_values_as_text() {
        let text = |d| cell_text(&d);
        assert_eq!(text(ColumnData::I32(None)), None);
        assert_eq!(text(ColumnData::Bit(Some(true))).as_deref(), Some("1"));
        assert_eq!(
            text(ColumnData::Binary(Some(vec![1u8, 0xAB].into()))).as_deref(),
            Some("0x01AB")
        );
        let numeric =
            |v, s| ColumnData::Numeric(Some(tiberius::numeric::Numeric::new_with_scale(v, s)));
        assert_eq!(text(numeric(-1250, 2)).as_deref(), Some("-12.50"));
        assert_eq!(text(numeric(7, 0)).as_deref(), Some("7"));
        let set = ResultSet {
            columns: vec!["a".into(), "b".into()],
            rows: vec![vec![None, Some("x\ty".into())]],
            truncated: false,
        };
        assert_eq!(to_tsv(&set), "a\tb\r\nNULL\tx y");
    }
}
