//! Async SQL Server (TDS 7.3) database operations and customizable cluster TCP endpoint probes.

use crate::config::{ServerProfile, ServiceEndpoint};
use crate::models::{
    AccountRow, CharacterRef, CharacterRow, DashboardStats, MailAttachment, ServerPortStatus,
    TimedCashConfig, TimedCashLogRow,
};
use anyhow::{Context, Result, bail};
use std::sync::OnceLock;
use std::sync::atomic::{AtomicU16, Ordering};
use std::time::{Duration, Instant, SystemTime, UNIX_EPOCH};
use tiberius::{AuthMethod, Client, Config, ToSql};
use tokio::net::TcpStream;
use tokio::runtime::Runtime;
use tokio_util::compat::{Compat, TokioAsyncWriteCompatExt};

static TOKIO_RT: OnceLock<Runtime> = OnceLock::new();
static SERIAL_COUNTER: AtomicU16 = AtomicU16::new(1);

pub fn runtime() -> &'static Runtime {
    TOKIO_RT.get_or_init(|| {
        tokio::runtime::Builder::new_multi_thread()
            .worker_threads(4)
            .enable_all()
            .thread_name("irine-gm-db")
            .build()
            .expect("Failed to create Tokio runtime")
    })
}

/// Validates and bracket-quotes a SQL Server database identifier (alphanumeric + underscore + hyphen).
fn safe_db_ident(name: &str, fallback: &str) -> String {
    let trimmed = name.trim();
    if trimmed.is_empty()
        || trimmed.len() > 64
        || !trimmed
            .chars()
            .all(|c| c.is_ascii_alphanumeric() || c == '_' || c == '-')
    {
        format!("[{}]", fallback)
    } else {
        format!("[{}]", trimmed)
    }
}

fn db_name_or<'a>(name: &'a str, fallback: &'a str) -> &'a str {
    let t = name.trim();
    if t.is_empty() { fallback } else { t }
}

/// Generates a collision-free 64-bit Dragon Nest ItemSerial matching `src/server/shared/Util.h`:
/// | 2byte(ServerID) | 2byte(Adder) | 4byte(Create Time) |
/// Uses reserved ServerID `0x7000` for GM Studio to avoid colliding with live village/game servers.
pub fn make_gm_item_serial() -> i64 {
    let server_id: u64 = 0x7000;
    let adder: u64 = SERIAL_COUNTER.fetch_add(1, Ordering::Relaxed) as u64;
    let ts = SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .map(|d| d.as_secs())
        .unwrap_or(1_700_000_000);
    let serial = ((server_id & 0xFFFF) << 48) | ((adder & 0xFFFF) << 32) | (ts & 0xFFFF_FFFF);
    serial as i64
}

/// Number that is different on every call, for item seeds and option rolls. Not for secrets.
pub fn random_u32() -> u32 {
    use std::hash::{BuildHasher, Hasher};
    // Every `RandomState` has its own random keys.
    std::hash::RandomState::new().build_hasher().finish() as u32
}

/// Seed range of `CMtRandom::rand` stays well inside `int`.
fn random_seed() -> i32 {
    (random_u32() & 0x7FFF_FFFF) as i32
}

pub(crate) async fn connect_db(
    prof: &ServerProfile,
    database: &str,
) -> Result<Client<Compat<TcpStream>>> {
    let mut tcfg = Config::new();
    tcfg.host(&prof.db_host);
    tcfg.port(prof.db_port);
    tcfg.database(database);
    tcfg.authentication(AuthMethod::sql_server(&prof.db_user, &prof.db_password));
    if prof.trust_cert {
        tcfg.trust_cert();
    }

    let addr = format!("{}:{}", prof.db_host, prof.db_port);
    let tcp = tokio::time::timeout(Duration::from_secs(6), TcpStream::connect(&addr))
        .await
        .with_context(|| format!("连接 SQL Server 超时 ({})", addr))?
        .with_context(|| format!("无法连接 SQL Server ({})", addr))?;
    tcp.set_nodelay(true)?;

    let client = tokio::time::timeout(
        Duration::from_secs(8),
        Client::connect(tcfg, tcp.compat_write()),
    )
    .await
    .context("SQL Server TDS 握手超时")?
    .context("SQL Server 登录认证失败（请检查账号/密码或 TrustCert 设置）")?;

    Ok(client)
}

pub async fn test_connection(prof: &ServerProfile) -> Result<(u64, String)> {
    let t0 = Instant::now();
    let mem_db = db_name_or(&prof.db_membership, "DNMembership");
    let mut client = connect_db(prof, mem_db).await?;
    let row = client
        .simple_query("SELECT CAST(@@VERSION AS NVARCHAR(200)) AS ver")
        .await?
        .into_row()
        .await?
        .context("未返回版本信息")?;
    let ver = row
        .get::<&str, _>(0)
        .unwrap_or("SQL Server")
        .lines()
        .next()
        .unwrap_or("SQL Server")
        .to_string();
    Ok((t0.elapsed().as_millis() as u64, ver))
}

pub async fn probe_single_endpoint(prof: &ServerProfile, ep: &ServiceEndpoint) -> ServerPortStatus {
    let host = prof.resolve_endpoint_host(ep).to_string();
    let port = prof.resolve_endpoint_port(ep);
    let t0 = Instant::now();
    let addr = format!("{}:{}", host, port);
    let ok = matches!(
        tokio::time::timeout(Duration::from_millis(600), TcpStream::connect(&addr)).await,
        Ok(Ok(_))
    );
    ServerPortStatus {
        id: ep.id.clone(),
        name: ep.name.clone(),
        role: ep.role.clone(),
        host,
        port,
        online: ok,
        latency_ms: if ok {
            Some(t0.elapsed().as_millis() as u64)
        } else {
            None
        },
    }
}

pub async fn probe_cluster_ports(prof: &ServerProfile) -> Vec<ServerPortStatus> {
    let mut handles = Vec::with_capacity(prof.endpoints.len());
    for ep in prof.endpoints.iter().filter(|e| e.enabled).cloned() {
        let host = prof.resolve_endpoint_host(&ep).to_string();
        let port = prof.resolve_endpoint_port(&ep);
        handles.push(tokio::spawn(async move {
            let t0 = Instant::now();
            let addr = format!("{}:{}", host, port);
            let ok = matches!(
                tokio::time::timeout(Duration::from_millis(500), TcpStream::connect(&addr)).await,
                Ok(Ok(_))
            );
            ServerPortStatus {
                id: ep.id,
                name: ep.name,
                role: ep.role,
                host,
                port,
                online: ok,
                latency_ms: if ok {
                    Some(t0.elapsed().as_millis() as u64)
                } else {
                    None
                },
            }
        }));
    }

    let mut results = Vec::with_capacity(handles.len());
    for handle in handles {
        if let Ok(st) = handle.await {
            results.push(st);
        }
    }
    results
}

pub async fn fetch_dashboard_stats(prof: &ServerProfile) -> Result<DashboardStats> {
    let mem_db = db_name_or(&prof.db_membership, "DNMembership");
    let mem_q = safe_db_ident(&prof.db_membership, "DNMembership");
    let world_q = safe_db_ident(&prof.db_world, "DNWorld");

    let mut client = connect_db(prof, mem_db).await?;
    let sql = format!(
        r#"
        SELECT
            (SELECT COUNT_BIG(*) FROM {mem}.dbo.Accounts WITH (NOLOCK)) AS TotalAccounts,
            (SELECT COUNT_BIG(*) FROM {mem}.dbo.Accounts WITH (NOLOCK) WHERE AccountLevelCode > 0) AS GmAccounts,
            (SELECT COUNT_BIG(*) FROM {mem}.dbo.Accounts WITH (NOLOCK) WHERE ISNULL(LockFlag, 0) = 1) AS LockedAccounts,
            (SELECT COUNT_BIG(*) FROM {world}.dbo.Characters WITH (NOLOCK) WHERE DeleteFlag = 0) AS ActiveChars,
            (SELECT COUNT_BIG(*) FROM {world}.dbo.Characters WITH (NOLOCK) WHERE DeleteFlag = 1) AS DeletedChars,
            (SELECT COUNT_BIG(*) FROM {world}.dbo.Mails WITH (NOLOCK) WHERE SendDate >= DATEADD(DAY, -7, GETDATE())) AS RecentMails,
            (
                ISNULL((SELECT SUM(CAST(CashAmount AS BIGINT)) FROM {mem}.dbo.CashIncome WITH (NOLOCK)), 0)
                - ISNULL((SELECT SUM(CAST(CashAmount AS BIGINT)) FROM {mem}.dbo.CashOutgo WITH (NOLOCK)), 0)
            ) AS TotalCash
        "#,
        mem = mem_q,
        world = world_q,
    );
    let row = client
        .simple_query(sql)
        .await?
        .into_row()
        .await?
        .context("查询统计数据失败")?;

    Ok(DashboardStats {
        total_accounts: row.get::<i64, _>(0).unwrap_or(0),
        gm_accounts: row.get::<i64, _>(1).unwrap_or(0),
        locked_accounts: row.get::<i64, _>(2).unwrap_or(0),
        active_characters: row.get::<i64, _>(3).unwrap_or(0),
        deleted_characters: row.get::<i64, _>(4).unwrap_or(0),
        recent_mails_7d: row.get::<i64, _>(5).unwrap_or(0),
        total_cash_circulation: row.get::<i64, _>(6).unwrap_or(0),
    })
}

pub async fn list_accounts(
    prof: &ServerProfile,
    keyword: &str,
    only_gm: bool,
    only_locked: bool,
) -> Result<Vec<AccountRow>> {
    let mem_db = db_name_or(&prof.db_membership, "DNMembership");
    let mem_q = safe_db_ident(&prof.db_membership, "DNMembership");
    let world_q = safe_db_ident(&prof.db_world, "DNWorld");

    let mut client = connect_db(prof, mem_db).await?;
    let kw = format!("%{}%", keyword.trim());
    let gm_flag: i32 = if only_gm { 1 } else { 0 };
    let lock_flag: i32 = if only_locked { 1 } else { 0 };

    let sql = format!(
        r#"
        SELECT TOP 200
            a.AccountID,
            a.AccountName,
            a.AccountLevelCode,
            CAST(ISNULL(a.LockFlag, 0) AS BIT) AS LockFlag,
            ISNULL(ci.TotalIn, 0) - ISNULL(co.TotalOut, 0) AS CashBalance,
            ISNULL(pi.TotalIn, 0) - ISNULL(po.TotalOut, 0) AS PetalBalance,
            ISNULL(ch.CharCnt, 0) AS CharCount,
            CONVERT(NVARCHAR(19), a.RegisterDate, 120) AS RegDate,
            ISNULL(CONVERT(NVARCHAR(19), a.LastLoginDate, 120), N'从未登录') AS LastLogin
        FROM {mem}.dbo.Accounts a WITH (NOLOCK)
        OUTER APPLY (
            SELECT SUM(CAST(CashAmount AS BIGINT)) AS TotalIn
            FROM {mem}.dbo.CashIncome WITH (NOLOCK)
            WHERE AccountID = a.AccountID
        ) ci
        OUTER APPLY (
            SELECT SUM(CAST(CashAmount AS BIGINT)) AS TotalOut
            FROM {mem}.dbo.CashOutgo WITH (NOLOCK)
            WHERE AccountID = a.AccountID
        ) co
        OUTER APPLY (
            SELECT SUM(CAST(PetalAmount AS BIGINT)) AS TotalIn
            FROM {mem}.dbo.PetalIncome WITH (NOLOCK)
            WHERE AccountID = a.AccountID
        ) pi
        OUTER APPLY (
            SELECT SUM(CAST(PetalAmount AS BIGINT)) AS TotalOut
            FROM {mem}.dbo.PetalOutgo WITH (NOLOCK)
            WHERE AccountID = a.AccountID
        ) po
        OUTER APPLY (
            SELECT COUNT(*) AS CharCnt
            FROM {world}.dbo.Characters WITH (NOLOCK)
            WHERE AccountID = a.AccountID AND DeleteFlag = 0
        ) ch
        WHERE (a.AccountName LIKE @P1 OR CAST(a.AccountID AS NVARCHAR(20)) LIKE @P1)
          AND (@P2 = 0 OR a.AccountLevelCode > 0)
          AND (@P3 = 0 OR ISNULL(a.LockFlag, 0) = 1)
        ORDER BY a.AccountID DESC
        "#,
        mem = mem_q,
        world = world_q,
    );

    let stream = client.query(sql, &[&kw, &gm_flag, &lock_flag]).await?;
    let rows = stream.into_first_result().await?;

    let mut out = Vec::with_capacity(rows.len());
    for r in rows {
        out.push(AccountRow {
            account_id: r.get::<i32, _>(0).unwrap_or(0),
            account_name: r.get::<&str, _>(1).unwrap_or("").to_string(),
            account_level_code: r.get::<u8, _>(2).unwrap_or(0),
            lock_flag: r.get::<bool, _>(3).unwrap_or(false),
            cash_balance: r.get::<i64, _>(4).unwrap_or(0),
            petal_balance: r.get::<i64, _>(5).unwrap_or(0),
            char_count: r.get::<i32, _>(6).unwrap_or(0),
            register_date: r.get::<&str, _>(7).unwrap_or("").to_string(),
            last_login_date: r.get::<&str, _>(8).unwrap_or("").to_string(),
        });
    }
    Ok(out)
}

pub async fn create_account(
    prof: &ServerProfile,
    account_name: &str,
    password: &str,
    level_code: u8,
) -> Result<i32> {
    let name = account_name.trim();
    if name.is_empty() || name.encode_utf16().count() > 50 {
        bail!("账号名长度必须在 1~50 字符之间");
    }
    if password.is_empty() || password.len() > 12 || !password.is_ascii() {
        bail!("密码须为 1 到 12 个英文字母、数字或符号");
    }

    let mem_db = db_name_or(&prof.db_membership, "DNMembership");
    let mut client = connect_db(prof, mem_db).await?;
    let sql = r#"
        SET QUOTED_IDENTIFIER ON;
        SET NOCOUNT ON;
        DECLARE @AccountID INT = 0;
        DECLARE @ReturnCode INT = 0;
        EXEC @ReturnCode = dbo.P_AddAccount
              @nvcAccountName          = @P1
            , @inyAccountLevelCode     = @P2
            , @inyCharacterCreateLimit = 7
            , @inyCharacterMaxCount    = 8
            , @dt2LastLoginDate        = NULL
            , @vchLastLoginIP          = '127.0.0.1'
            , @intLastSessionID        = NULL
            , @vchJoinIP               = '127.0.0.1'
            , @inyPublisherCode        = 0
            , @inyGenderCode           = 1
            , @datBirthDate            = '2000-01-01'
            , @vchPassphrase           = @P3
            , @inyNationalityCode      = NULL
            , @inyChannelPartnerCode   = NULL
            , @intAccountID            = @AccountID OUTPUT;
        SELECT @ReturnCode AS ReturnCode, ISNULL(@AccountID, 0) AS AccountID;
    "#;
    let row = client
        .query(sql, &[&name, &level_code, &password])
        .await?
        .into_row()
        .await?
        .context("P_AddAccount 未返回结果")?;

    let ret = row.get::<i32, _>(0).unwrap_or(-1);
    let aid = row.get::<i32, _>(1).unwrap_or(0);
    match ret {
        0 => Ok(aid),
        101101 => bail!("创建失败：账号名 '{}' 已存在 (101101)", name),
        101109 => bail!("创建失败：IP 在封禁列表中 (101109)"),
        other => bail!("创建账号失败，存储过程返回错误码 {}", other),
    }
}

pub async fn set_account_level(
    prof: &ServerProfile,
    account_id: i32,
    level_code: u8,
) -> Result<()> {
    let mem_db = db_name_or(&prof.db_membership, "DNMembership");
    let mem_q = safe_db_ident(&prof.db_membership, "DNMembership");
    let world_q = safe_db_ident(&prof.db_world, "DNWorld");

    let mut client = connect_db(prof, mem_db).await?;
    let sql = format!(
        r#"
        SET XACT_ABORT ON;
        BEGIN TRANSACTION;
        UPDATE {mem}.dbo.Accounts
        SET AccountLevelCode = @P1
        WHERE AccountID = @P2;
        UPDATE {world}.dbo.Characters
        SET AccountLevelCode = @P1
        WHERE AccountID = @P2;
        COMMIT TRANSACTION;
        "#,
        mem = mem_q,
        world = world_q,
    );
    client.execute(sql, &[&level_code, &account_id]).await?;
    Ok(())
}

pub async fn set_account_lock(prof: &ServerProfile, account_id: i32, locked: bool) -> Result<()> {
    let mem_db = db_name_or(&prof.db_membership, "DNMembership");
    let mem_q = safe_db_ident(&prof.db_membership, "DNMembership");
    let mut client = connect_db(prof, mem_db).await?;
    let sql = format!(
        "UPDATE {mem}.dbo.Accounts SET LockFlag = @P1 WHERE AccountID = @P2;",
        mem = mem_q
    );
    client.execute(sql, &[&locked, &account_id]).await?;
    Ok(())
}

/// Permanently deletes an account across `DNMembership` and `DNWorld` inside a single atomic transaction,
/// cleaning all foreign-key child tables in strict leaf-to-root topological order.
/// Returns the number of associated characters removed alongside the account.
pub async fn delete_account(prof: &ServerProfile, account_id: i32) -> Result<i32> {
    if account_id <= 0 {
        bail!("无效的 AccountID: {}", account_id);
    }

    let mem_db = db_name_or(&prof.db_membership, "DNMembership");
    let mem_q = safe_db_ident(&prof.db_membership, "DNMembership");
    let world_q = safe_db_ident(&prof.db_world, "DNWorld");

    let mut client = connect_db(prof, mem_db).await?;
    let sql = format!(
        r#"
        SET ANSI_NULLS ON;
        SET ANSI_PADDING ON;
        SET ANSI_WARNINGS ON;
        SET ARITHABORT ON;
        SET CONCAT_NULL_YIELDS_NULL ON;
        SET QUOTED_IDENTIFIER ON;
        SET NUMERIC_ROUNDABORT OFF;
        SET XACT_ABORT ON;
        SET NOCOUNT ON;

        DECLARE @AccountID INT = @P1;
        IF NOT EXISTS (SELECT 1 FROM {mem}.dbo.Accounts WHERE AccountID = @AccountID)
        BEGIN
            SELECT CAST(0 AS INT) AS DeletedAccounts, CAST(0 AS INT) AS DeletedChars;
            RETURN;
        END

        DECLARE @Chars TABLE (CharacterID BIGINT PRIMARY KEY);
        INSERT INTO @Chars (CharacterID)
        SELECT DISTINCT CharacterID
        FROM (
            SELECT CharacterID FROM {mem}.dbo.Characters WHERE AccountID = @AccountID
            UNION
            SELECT CharacterID FROM {world}.dbo.Characters WHERE AccountID = @AccountID
        ) c;

        DECLARE @CharCount INT = (SELECT COUNT(*) FROM @Chars);

        DECLARE @Orders TABLE (PurchaseOrderID BIGINT PRIMARY KEY);
        INSERT INTO @Orders (PurchaseOrderID)
        SELECT DISTINCT PurchaseOrderID
        FROM (
            SELECT PurchaseOrderID
            FROM {mem}.dbo.CashOutgo
            WHERE AccountID = @AccountID AND PurchaseOrderID IS NOT NULL
            UNION
            SELECT PurchaseOrderID
            FROM {mem}.dbo.PurchaseOrders
            WHERE CharacterID IN (SELECT CharacterID FROM @Chars)
               OR ReceiverCharacterID IN (SELECT CharacterID FROM @Chars)
        ) o;

        DECLARE @OrderDetails TABLE (PurchaseOrderDetailID BIGINT PRIMARY KEY);
        INSERT INTO @OrderDetails (PurchaseOrderDetailID)
        SELECT PurchaseOrderDetailID
        FROM {mem}.dbo.PurchaseOrderDetails
        WHERE PurchaseOrderID IN (SELECT PurchaseOrderID FROM @Orders);

        DECLARE @PetalIncomes TABLE (PetalIncomeID BIGINT PRIMARY KEY);
        INSERT INTO @PetalIncomes (PetalIncomeID)
        SELECT DISTINCT PetalIncomeID
        FROM {mem}.dbo.PetalIncome
        WHERE AccountID = @AccountID
           OR PurchaseOrderDetailID IN (SELECT PurchaseOrderDetailID FROM @OrderDetails);

        DECLARE @Restraints TABLE (RestraintID INT PRIMARY KEY);
        INSERT INTO @Restraints (RestraintID)
        SELECT DISTINCT RestraintID
        FROM {mem}.dbo.Restraints
        WHERE AccountID = @AccountID
           OR CharacterID IN (SELECT CharacterID FROM @Chars);

        BEGIN TRANSACTION;

        -- 1. Cash / Petal / Purchase order FK chain (leaf -> parent)
        DELETE FROM {mem}.dbo.SelectedItems
        WHERE PurchaseOrderDetailID IN (SELECT PurchaseOrderDetailID FROM @OrderDetails);

        DELETE FROM {mem}.dbo.PetalOutgo
        WHERE PetalIncomeID IN (SELECT PetalIncomeID FROM @PetalIncomes)
           OR PurchaseOrderID IN (SELECT PurchaseOrderID FROM @Orders);

        DELETE FROM {mem}.dbo.PetalIncome
        WHERE PetalIncomeID IN (SELECT PetalIncomeID FROM @PetalIncomes);

        DELETE FROM {mem}.dbo.CashOutgo
        WHERE AccountID = @AccountID
           OR PurchaseOrderID IN (SELECT PurchaseOrderID FROM @Orders);

        DELETE FROM {mem}.dbo.PurchaseOrderDetails
        WHERE PurchaseOrderID IN (SELECT PurchaseOrderID FROM @Orders);

        DELETE FROM {mem}.dbo.PurchaseOrders
        WHERE PurchaseOrderID IN (SELECT PurchaseOrderID FROM @Orders);

        -- 2. Restraints, VIP & DNMembership.Characters FK chain
        DELETE FROM {mem}.dbo.CanceledRestraints
        WHERE RestraintID IN (SELECT RestraintID FROM @Restraints);

        DELETE FROM {mem}.dbo.Restraints
        WHERE RestraintID IN (SELECT RestraintID FROM @Restraints);

        DELETE FROM {mem}.dbo.VIPPointLogs
        WHERE CharacterID IN (SELECT CharacterID FROM @Chars);

        DELETE FROM {mem}.dbo.VIPPoints
        WHERE CharacterID IN (SELECT CharacterID FROM @Chars);

        DELETE FROM {mem}.dbo.CharacterDeleteReviveLogs
        WHERE CharacterID IN (SELECT CharacterID FROM @Chars);

        DELETE FROM {mem}.dbo.CharacterNameChangeLogs
        WHERE CharacterID IN (SELECT CharacterID FROM @Chars);

        DELETE FROM {mem}.dbo.DeletedCharacters
        WHERE CharacterID IN (SELECT CharacterID FROM @Chars);

        DELETE FROM {mem}.dbo.Characters
        WHERE AccountID = @AccountID;

        -- 3. Remaining FK children of DNMembership.Accounts
        DELETE FROM {mem}.dbo.CashIncome WHERE AccountID = @AccountID;
        DELETE FROM {mem}.dbo.Employees WHERE AccountID = @AccountID;
        DELETE FROM {mem}.dbo.Introducers
        WHERE AccountID = @AccountID OR IntroducedAccountID = @AccountID;
        DELETE FROM {mem}.dbo.MobileAuthentication WHERE AccountID = @AccountID;
        DELETE FROM {mem}.dbo.SecondAuthLogs WHERE AccountID = @AccountID;
        DELETE FROM {mem}.dbo.TestAccounts WHERE AccountID = @AccountID;

        -- 4. Auxiliary non-FK account tables in DNMembership
        DELETE FROM {mem}.dbo.SecondPassphrases WHERE AccountID = @AccountID;
        DELETE FROM {mem}.dbo.CharacterSlotCounts WHERE AccountID = @AccountID;
        DELETE FROM {mem}.dbo.AccountLockLogs WHERE AccountID = @AccountID;
        DELETE FROM {mem}.dbo.AccountAuthenticationDelQueue WHERE AccountID = @AccountID;
        DELETE FROM {mem}.dbo.AccountConnectNoticeQueue WHERE AccountID = @AccountID;
        DELETE FROM {mem}.dbo.EventRewardReceivers WHERE AccountID = @AccountID;
        DELETE FROM {mem}.dbo.EventRewardTargets WHERE AccountID = @AccountID;
        DELETE FROM {mem}.dbo.LeavePreventionConnInfo WHERE AccountID = @AccountID;
        DELETE FROM {mem}.dbo.LeavePreventionLoginTerm WHERE AccountID = @AccountID;
        DELETE FROM {mem}.dbo.TransferAccounts WHERE AccountID = @AccountID;
        DELETE FROM {mem}.dbo.AccountLoginLogs0 WHERE AccountID = @AccountID;
        DELETE FROM {mem}.dbo.AccountLoginLogs1 WHERE AccountID = @AccountID;
        DELETE FROM {mem}.dbo.AccountLoginLogs2 WHERE AccountID = @AccountID;
        DELETE FROM {mem}.dbo.AccountLogoutLogs0 WHERE AccountID = @AccountID;
        DELETE FROM {mem}.dbo.AccountLogoutLogs1 WHERE AccountID = @AccountID;
        DELETE FROM {mem}.dbo.AccountLogoutLogs2 WHERE AccountID = @AccountID;

        -- 5. Clean up DNWorld characters, guild membership, depots & queues
        DELETE FROM {world}.dbo.GuildMembers
        WHERE CharacterID IN (SELECT CharacterID FROM @Chars);

        DELETE FROM {world}.dbo.CharacterStatus
        WHERE CharacterID IN (SELECT CharacterID FROM @Chars);

        DELETE FROM {world}.dbo.WorldDepots WHERE AccountID = @AccountID;
        DELETE FROM {world}.dbo.PushQueue WHERE AccountID = @AccountID;
        DELETE FROM {world}.dbo.ReturnQueue WHERE AccountID = @AccountID;

        DELETE FROM {world}.dbo.Characters WHERE AccountID = @AccountID;

        -- 6. Finally delete root account row
        DELETE FROM {mem}.dbo.Accounts WHERE AccountID = @AccountID;
        DECLARE @DeletedAccounts INT = @@ROWCOUNT;

        COMMIT TRANSACTION;

        SELECT @DeletedAccounts AS DeletedAccounts, @CharCount AS DeletedChars;
        "#,
        mem = mem_q,
        world = world_q,
    );

    let row = client
        .query(sql, &[&account_id])
        .await?
        .into_row()
        .await?
        .context("删除账号未返回结果")?;

    let deleted_accounts = row.get::<i32, _>(0).unwrap_or(0);
    let deleted_chars = row.get::<i32, _>(1).unwrap_or(0);
    if deleted_accounts == 0 {
        bail!("账号 #{} 不存在或已被删除", account_id);
    }
    Ok(deleted_chars)
}

pub async fn add_cash(prof: &ServerProfile, account_name: &str, amount: i32) -> Result<()> {
    if amount <= 0 {
        bail!("充值点券数额必须大于 0");
    }
    let mem_db = db_name_or(&prof.db_membership, "DNMembership");
    let mut client = connect_db(prof, mem_db).await?;
    let sql = r#"
        SET QUOTED_IDENTIFIER ON;
        SET NOCOUNT ON;
        DECLARE @Ret INT = 0;
        DECLARE @IncomeID INT = 0;
        EXEC @Ret = dbo.P_AddCashIncome
              @nvcAccountName    = @P1
            , @inyCashIncomeCode = 2
            , @inyPGCode         = 1
            , @nvcPGKey          = N'IrineGMStudio'
            , @intCashAmount     = @P2
            , @intCashIncomeID   = @IncomeID OUTPUT;
        SELECT @Ret AS RetCode;
    "#;
    let row = client
        .query(sql, &[&account_name, &amount])
        .await?
        .into_row()
        .await?
        .context("P_AddCashIncome 未返回结果")?;
    let ret = row.get::<i32, _>(0).unwrap_or(-1);
    if ret != 0 {
        bail!("点券充值失败，返回错误码 {}", ret);
    }
    Ok(())
}

pub async fn add_petal(prof: &ServerProfile, account_id: i32, amount: i32) -> Result<()> {
    if amount <= 0 {
        bail!("充值龙币数额必须大于 0");
    }
    let id_str = account_id.to_string();
    let mem_db = db_name_or(&prof.db_membership, "DNMembership");
    let mut client = connect_db(prof, mem_db).await?;
    let sql = r#"
        SET QUOTED_IDENTIFIER ON;
        SET NOCOUNT ON;
        DECLARE @Ret INT = 0;
        EXEC @Ret = dbo.P_AddPetalIncomeByAdmin
              @vchAccountIDs      = @P1
            , @nvcAccountNames    = NULL
            , @intAuditLogID      = 0
            , @inyPetalIncomeCode = 4
            , @intPetalAmount     = @P2;
        SELECT @Ret AS RetCode;
    "#;
    let stream = client.query(sql, &[&id_str, &amount]).await?;
    let sets = stream.into_results().await?;
    let ret = sets
        .last()
        .and_then(|s| s.first())
        .and_then(|r| r.get::<i32, _>(0))
        .unwrap_or(0);
    if ret != 0 {
        bail!("龙币充值失败，返回错误码 {}", ret);
    }
    Ok(())
}

pub async fn list_characters(
    prof: &ServerProfile,
    keyword: &str,
    include_deleted: bool,
) -> Result<Vec<CharacterRow>> {
    let world_db = db_name_or(&prof.db_world, "DNWorld");
    let world_q = safe_db_ident(&prof.db_world, "DNWorld");
    let mut client = connect_db(prof, world_db).await?;
    let kw = format!("%{}%", keyword.trim());
    let inc_del: i32 = if include_deleted { 1 } else { 0 };

    let sql = format!(
        r#"
        SELECT TOP 200
            c.CharacterID,
            c.AccountID,
            c.AccountName,
            c.AccountLevelCode,
            c.CharacterName,
            c.CharacterClassCode,
            s.JobCode,
            s.CharacterLevel,
            s.Coin,
            s.WarehouseCoin,
            s.Fatigue,
            s.RebirthCoin,
            s.SkillPoint,
            s.LastMapID,
            c.DeleteFlag,
            CONVERT(NVARCHAR(19), s.LastLoginDate, 120) AS LastLogin
        FROM {world}.dbo.Characters c WITH (NOLOCK)
        INNER JOIN {world}.dbo.CharacterStatus s WITH (NOLOCK)
            ON c.CharacterID = s.CharacterID
        WHERE (c.CharacterName LIKE @P1 OR c.AccountName LIKE @P1 OR CAST(c.CharacterID AS NVARCHAR(30)) LIKE @P1)
          AND (@P2 = 1 OR c.DeleteFlag = 0)
        ORDER BY s.LastLoginDate DESC, c.CharacterID DESC
        "#,
        world = world_q
    );

    let rows = client
        .query(sql, &[&kw, &inc_del])
        .await?
        .into_first_result()
        .await?;

    let mut out = Vec::with_capacity(rows.len());
    for r in rows {
        out.push(CharacterRow {
            character_id: r.get::<i64, _>(0).unwrap_or(0),
            account_id: r.get::<i32, _>(1).unwrap_or(0),
            account_name: r.get::<&str, _>(2).unwrap_or("").to_string(),
            account_level_code: r.get::<u8, _>(3).unwrap_or(0),
            character_name: r.get::<&str, _>(4).unwrap_or("").to_string(),
            class_code: r.get::<u8, _>(5).unwrap_or(1),
            job_code: r.get::<u8, _>(6).unwrap_or(1),
            level: r.get::<u8, _>(7).unwrap_or(1),
            coin: r.get::<i64, _>(8).unwrap_or(0),
            warehouse_coin: r.get::<i64, _>(9).unwrap_or(0),
            fatigue: r.get::<i16, _>(10).unwrap_or(0),
            rebirth_coin: r.get::<u8, _>(11).unwrap_or(0),
            skill_point: r.get::<i16, _>(12).unwrap_or(0),
            last_map_id: r.get::<i32, _>(13).unwrap_or(1),
            delete_flag: r.get::<bool, _>(14).unwrap_or(false),
            last_login_date: r.get::<&str, _>(15).unwrap_or("").to_string(),
        });
    }
    Ok(out)
}

/// Characters that can be picked, latest login first. Deleted ones cannot receive anything.
pub async fn list_people(prof: &ServerProfile) -> Result<Vec<CharacterRef>> {
    let world_db = db_name_or(&prof.db_world, "DNWorld");
    let world_q = safe_db_ident(&prof.db_world, "DNWorld");
    let mut client = connect_db(prof, world_db).await?;
    let sql = format!(
        r#"
        SELECT TOP 20000
            c.AccountID,
            c.AccountName,
            c.CharacterID,
            c.CharacterName,
            c.CharacterClassCode,
            s.CharacterLevel
        FROM {world_q}.dbo.Characters c WITH (NOLOCK)
        INNER JOIN {world_q}.dbo.CharacterStatus s WITH (NOLOCK)
            ON c.CharacterID = s.CharacterID
        WHERE c.DeleteFlag = 0
        ORDER BY s.LastLoginDate DESC, c.CharacterID DESC
        "#
    );
    let rows = client.query(sql, &[]).await?.into_first_result().await?;
    Ok(rows
        .iter()
        .map(|r| CharacterRef {
            account_id: r.get::<i32, _>(0).unwrap_or(0),
            account_name: r.get::<&str, _>(1).unwrap_or("").to_string(),
            character_id: r.get::<i64, _>(2).unwrap_or(0),
            character_name: r.get::<&str, _>(3).unwrap_or("").to_string(),
            class_code: r.get::<u8, _>(4).unwrap_or(1),
            level: r.get::<u8, _>(5).unwrap_or(1),
        })
        .collect())
}

/// New values for a character; `None` keeps what the database has.
#[derive(Debug, Clone, Default, PartialEq, Eq)]
pub struct CharacterEdit {
    /// Level and the experience it starts at. They must change together: the village server
    /// recomputes the level from the experience, and `P_ModCharacterLevel` flags a normal
    /// character as deleted when that drops it by 10 levels or more.
    pub level: Option<(u8, i32)>,
    pub coin_copper: Option<i64>,
    pub fatigue: Option<i16>,
    pub rebirth_coin: Option<u8>,
    pub skill_point: Option<i16>,
}

/// Updates `CharacterStatus` directly, because `P_ModCharacterLevel` deletes normal characters
/// that jump 10 levels or more.
pub async fn update_character_offline(
    prof: &ServerProfile,
    character_id: i64,
    edit: &CharacterEdit,
) -> Result<()> {
    let level = edit.level.map(|(lv, _)| lv.clamp(1, 60));
    let exp = edit.level.map(|(_, exp)| exp.max(0));
    let coin = edit.coin_copper.map(|v| v.max(0));
    let fatigue = edit.fatigue.map(|v| v.max(0));
    let skill_point = edit.skill_point.map(|v| v.max(0));

    let world_db = db_name_or(&prof.db_world, "DNWorld");
    let world_q = safe_db_ident(&prof.db_world, "DNWorld");
    let mut client = connect_db(prof, world_db).await?;
    let sql = format!(
        r#"
        UPDATE {world}.dbo.CharacterStatus
        SET CharacterLevel = COALESCE(@P1, CharacterLevel),
            CharacterExp   = COALESCE(@P2, CharacterExp),
            Coin           = COALESCE(@P3, Coin),
            Fatigue        = COALESCE(@P4, Fatigue),
            RebirthCoin    = COALESCE(@P5, RebirthCoin),
            SkillPoint     = COALESCE(@P6, SkillPoint)
        WHERE CharacterID = @P7;
        "#,
        world = world_q
    );
    let changed = client
        .execute(
            sql,
            &[
                &level,
                &exp,
                &coin,
                &fatigue,
                &edit.rebirth_coin,
                &skill_point,
                &character_id,
            ],
        )
        .await?
        .total();
    if changed == 0 {
        bail!("角色 #{character_id} 不存在");
    }
    Ok(())
}

/// Hides or restores a character. `DNWorld` holds the character itself, `DNMembership` the slot it
/// takes on the account, so both rows change together. Nothing the character owns is touched.
pub async fn set_character_deleted(
    prof: &ServerProfile,
    character_id: i64,
    deleted: bool,
) -> Result<()> {
    let world_db = db_name_or(&prof.db_world, "DNWorld");
    let world_q = safe_db_ident(&prof.db_world, "DNWorld");
    let mem_q = safe_db_ident(&prof.db_membership, "DNMembership");
    let mut client = connect_db(prof, world_db).await?;
    let body = if deleted {
        format!(
            r#"
            UPDATE {world_q}.dbo.Characters
            SET DeleteFlag = 1, DeleteDate = GETDATE(), DeleteByAdminFlag = 1
            WHERE CharacterID = @P1;
            UPDATE {mem_q}.dbo.Characters
            SET DeleteFlag = 1, DeleteByAdminFlag = 1
            WHERE CharacterID = @P1;
            "#
        )
    } else {
        // Characters below level 10 lose their DNMembership name when the player deletes them.
        format!(
            r#"
            UPDATE {world_q}.dbo.Characters
            SET DeleteFlag = 0, DeleteDate = NULL, DeleteByAdminFlag = NULL
            WHERE CharacterID = @P1;
            UPDATE m
            SET DeleteFlag = 0, DeleteByAdminFlag = NULL,
                CharacterName = ISNULL(m.CharacterName, w.CharacterName)
            FROM {mem_q}.dbo.Characters m
            INNER JOIN {world_q}.dbo.Characters w ON w.CharacterID = m.CharacterID
            WHERE m.CharacterID = @P1;
            DELETE {mem_q}.dbo.DeletedCharacters WHERE CharacterID = @P1;
            "#
        )
    };
    let sql = format!(
        "SET QUOTED_IDENTIFIER ON; SET XACT_ABORT ON; BEGIN TRANSACTION; {body} COMMIT TRANSACTION;"
    );
    match client.execute(sql, &[&character_id]).await {
        Ok(_) => Ok(()),
        Err(e) if matches!(e.code(), Some(2601 | 2627)) => {
            bail!("角色名已经被另一个角色占用，无法恢复")
        }
        Err(e) => Err(e.into()),
    }
}

/// Values one mail attachment binds, in the order of [`push_item_args`].
const ITEM_PARAMS: usize = 9;

/// Named arguments of attachment `n` (1-based); its first value is parameter `first + 1`.
/// Both mail procedures share these names. Items are permanent.
fn item_params_sql(n: usize, first: usize) -> String {
    let p = |offset: usize| format!("@P{}", first + offset);
    format!(
        ", @intItemID{n} = {}, @insItemCount{n} = {}, @insItemDurability{n} = {}, \
         @intRandomSeed{n} = {}, @inyItemLevel{n} = {}, @inyItemPotential{n} = {}, \
         @inyItemOption{n} = {}, @bitSoulBoundFlag{n} = {}, @inySealCount{n} = {}, \
         @bitEternityFlag{n} = 1, @intItemLifespan{n} = 0",
        p(1),
        p(2),
        p(3),
        p(4),
        p(5),
        p(6),
        p(7),
        p(8),
        p(9),
    )
}

fn push_item_args<'a>(
    args: &mut Vec<&'a dyn ToSql>,
    attachments: &'a [MailAttachment],
    seeds: &'a [i32],
) {
    for (att, seed) in attachments.iter().zip(seeds) {
        let values: [&'a dyn ToSql; ITEM_PARAMS] = [
            &att.item_id,
            &att.count,
            &att.durability,
            seed,
            &att.enchant_level,
            &att.potential,
            &att.option,
            &att.binding.bound,
            &att.binding.seal_count,
        ];
        args.extend(values);
    }
}

/// Sends an immediate system mail to a character (resolved by character name) with attached gold
/// and up to 5 items via `DNWorld.dbo.P_SendSystemMail`.
pub async fn send_system_mail(
    prof: &ServerProfile,
    receiver_name: &str,
    sender_name: &str,
    subject: &str,
    content: &str,
    attach_gold: i64,
    attachments: &[MailAttachment],
) -> Result<i32> {
    let recv = receiver_name.trim();
    if recv.is_empty() {
        bail!("请填写收件角色名");
    }
    if attachments.len() > 5 {
        bail!("单封系统邮件最多附加 5 件道具");
    }

    let world_db = db_name_or(&prof.db_world, "DNWorld");
    let world_q = safe_db_ident(&prof.db_world, "DNWorld");
    let mut client = connect_db(prof, world_db).await?;

    let lookup_sql = format!(
        "SELECT CharacterID FROM {world}.dbo.Characters WITH (NOLOCK) WHERE CharacterName = @P1 AND DeleteFlag = 0",
        world = world_q
    );
    let row = client.query(lookup_sql, &[&recv]).await?.into_row().await?;
    let Some(r) = row else {
        bail!("未找到角色名 '{}'（或角色已被删除）", recv);
    };
    let char_id: i64 = r.get::<i64, _>(0).unwrap_or(0);

    let attach_copper: i64 = attach_gold.max(0).saturating_mul(10_000);
    let any_cash = attachments.iter().any(|a| a.is_cash);
    let serials: Vec<i64> = attachments.iter().map(|_| make_gm_item_serial()).collect();
    let seeds: Vec<i32> = attachments.iter().map(|_| random_seed()).collect();

    const FIXED: usize = 6;
    let mut item_sql = String::new();
    for ix in 0..attachments.len() {
        let n = ix + 1;
        let serial_p = FIXED + attachments.len() * ITEM_PARAMS + n;
        item_sql.push_str(&format!(", @inbItemSerial{n} = @P{serial_p}"));
        item_sql.push_str(&item_params_sql(n, FIXED + ix * ITEM_PARAMS));
    }

    let sql = format!(
        r#"
        SET QUOTED_IDENTIFIER ON;
        SET NOCOUNT ON;
        DECLARE @Ret INT = 0;
        DECLARE @TotalMail INT = 0;
        DECLARE @NotReadMail INT = 0;
        DECLARE @Left7 INT = 0;
        DECLARE @MailID INT = 0;

        EXEC @Ret = dbo.P_SendSystemMail
              @nvcSenderName = @P1
            , @inbReceiverCharacterID = @P2
            , @inyMailTypeCode = 4
            , @inbSystemMailFKey = 0
            , @nvcSubject = @P3
            , @nvcContent = @P4
            , @inbAttachCoin = @P5
            {item_sql}
            , @intChannelID = 1
            , @intMapID = 11
            , @intTotalMailCount = @TotalMail OUTPUT
            , @intNotReadMailCount = @NotReadMail OUTPUT
            , @int7DaysLeftMailCount = @Left7 OUTPUT
            , @intMailID = @MailID OUTPUT
            , @bitNewFlag = 1
            , @intMailLifespan = 43200
            , @bitAttachCashItem = @P6;

        SELECT @Ret AS RetCode, ISNULL(@MailID, 0) AS MailID;
    "#
    );

    let sender = if sender_name.trim().is_empty() {
        "[GM] IrineCore"
    } else {
        sender_name.trim()
    };
    let subj = if subject.trim().is_empty() {
        "GM 系统发放"
    } else {
        subject.trim()
    };
    let body = if content.trim().is_empty() {
        "请查收 GM 发放的附件道具。"
    } else {
        content.trim()
    };

    let mut args: Vec<&dyn ToSql> =
        vec![&sender, &char_id, &subj, &body, &attach_copper, &any_cash];
    push_item_args(&mut args, attachments, &seeds);
    args.extend(serials.iter().map(|v| v as &dyn ToSql));
    let row = client
        .query(sql, &args)
        .await?
        .into_row()
        .await?
        .context("P_SendSystemMail 未返回结果")?;

    let ret = row.get::<i32, _>(0).unwrap_or(-1);
    let mail_id = row.get::<i32, _>(1).unwrap_or(0);
    match ret {
        0 => Ok(mail_id),
        103163 => bail!("发送失败：目标角色不存在 (103163)"),
        103149 => bail!("发送失败：物品 Serial 冲突，请重试 (103149)"),
        103380 => bail!("发送失败：不能向 DWC 赛事角色发送邮件 (103380)"),
        other => bail!("发送系统邮件失败，返回错误码 {}", other),
    }
}

/// Broadcasts a scheduled mail to all players via `DNWorld.dbo.P_AddMailSchedules` (`MailTypeCode = 0`).
pub async fn send_broadcast_mail(
    prof: &ServerProfile,
    sender_name: &str,
    subject: &str,
    content: &str,
    attach_gold: i64,
    attachments: &[MailAttachment],
) -> Result<()> {
    if attachments.len() > 5 {
        bail!("单封系统邮件最多附加 5 件道具");
    }
    let world_db = db_name_or(&prof.db_world, "DNWorld");
    let mut client = connect_db(prof, world_db).await?;
    let attach_copper: i64 = attach_gold.max(0).saturating_mul(10_000);

    let seeds: Vec<i32> = attachments.iter().map(|_| random_seed()).collect();

    let sender = if sender_name.trim().is_empty() {
        "[GM] IrineCore"
    } else {
        sender_name.trim()
    };
    let subj = if subject.trim().is_empty() {
        "全服福利发放"
    } else {
        subject.trim()
    };
    let body = if content.trim().is_empty() {
        "感谢支持 IrineCore，请查收全服福利附件。"
    } else {
        content.trim()
    };

    const FIXED: usize = 4;
    let item_sql: String = (0..attachments.len())
        .map(|ix| item_params_sql(ix + 1, FIXED + ix * ITEM_PARAMS))
        .collect();
    let sql = format!(
        r#"
        SET QUOTED_IDENTIFIER ON;
        SET NOCOUNT ON;
        DECLARE @Ret INT = 0;
        EXEC @Ret = dbo.P_AddMailSchedules
              @inyMailTypeCode = 0
            , @vchCharacterIDs = NULL
            , @dtsSendDate = NULL
            , @nvcSenderName = @P1
            , @nvcSubject = @P2
            , @nvcContent = @P3
            , @inbAttachCoin = @P4
            , @dtsMailScheduleExpireDate = NULL
            {item_sql}
            , @bitNewFlag = 1
            , @intMailLifespan = 43200;
        SELECT @Ret AS RetCode;
    "#
    );
    let mut args: Vec<&dyn ToSql> = vec![&sender, &subj, &body, &attach_copper];
    push_item_args(&mut args, attachments, &seeds);

    let row = client
        .query(sql, &args)
        .await?
        .into_row()
        .await?
        .context("P_AddMailSchedules 未返回结果")?;

    let ret = row.get::<i32, _>(0).unwrap_or(-1);
    if ret != 0 {
        bail!("创建全服定时邮件失败，返回错误码 {}", ret);
    }
    Ok(())
}

/// The timed cash tables store UTC; shows it in the time zone of this computer.
fn utc_to_local(raw: &str) -> String {
    const FORMAT: &str = "%Y-%m-%d %H:%M:%S";
    match chrono::NaiveDateTime::parse_from_str(raw, FORMAT) {
        Ok(utc) => utc
            .and_utc()
            .with_timezone(&chrono::Local)
            .format(FORMAT)
            .to_string(),
        Err(_) => raw.to_string(),
    }
}

pub async fn fetch_timed_cash(
    prof: &ServerProfile,
) -> Result<(TimedCashConfig, Vec<TimedCashLogRow>)> {
    let mem_db = db_name_or(&prof.db_membership, "DNMembership");
    let mut client = connect_db(prof, mem_db).await?;

    let exists_row = client
        .simple_query(
            "SELECT CASE WHEN OBJECT_ID(N'dbo.TimedCashRewardConfig', N'U') IS NOT NULL THEN 1 ELSE 0 END",
        )
        .await?
        .into_row()
        .await?;
    let exists = exists_row.and_then(|r| r.get::<i32, _>(0)).unwrap_or(0) == 1;
    if !exists {
        return Ok((TimedCashConfig::default(), Vec::new()));
    }

    let cfg_row = client
        .simple_query(
            r#"
            SELECT TOP 1
                Enabled,
                IntervalSeconds,
                CashAmount,
                OnlineOnly,
                ISNULL(CONVERT(NVARCHAR(19), LastRunAt, 120), N'') AS LastRunAt,
                CONVERT(NVARCHAR(19), UpdatedAt, 120) AS UpdatedAt
            FROM dbo.TimedCashRewardConfig WITH (NOLOCK)
            WHERE ConfigID = 1
            "#,
        )
        .await?
        .into_row()
        .await?;

    let tc = if let Some(r) = cfg_row {
        TimedCashConfig {
            enabled: r.get::<bool, _>(0).unwrap_or(false),
            interval_seconds: r.get::<i32, _>(1).unwrap_or(3600),
            cash_amount: r.get::<i32, _>(2).unwrap_or(1000),
            online_only: r.get::<bool, _>(3).unwrap_or(false),
            last_run_at: utc_to_local(r.get::<&str, _>(4).unwrap_or("")),
            updated_at: utc_to_local(r.get::<&str, _>(5).unwrap_or("")),
            table_exists: true,
        }
    } else {
        TimedCashConfig {
            table_exists: true,
            ..Default::default()
        }
    };

    let log_rows = client
        .simple_query(
            r#"
            SELECT TOP 50
                LogID,
                CONVERT(NVARCHAR(19), RunAt, 120) AS RunAt,
                IntervalSeconds,
                CashAmount,
                OnlineOnly,
                AccountsRewarded,
                TotalCashDistributed,
                ISNULL(Note, N'') AS Note
            FROM dbo.TimedCashRewardLog WITH (NOLOCK)
            ORDER BY LogID DESC
            "#,
        )
        .await?
        .into_first_result()
        .await?;

    let mut logs = Vec::with_capacity(log_rows.len());
    for r in log_rows {
        logs.push(TimedCashLogRow {
            log_id: r.get::<i64, _>(0).unwrap_or(0),
            run_at: utc_to_local(r.get::<&str, _>(1).unwrap_or("")),
            interval_seconds: r.get::<i32, _>(2).unwrap_or(0),
            cash_amount: r.get::<i32, _>(3).unwrap_or(0),
            online_only: r.get::<bool, _>(4).unwrap_or(false),
            accounts_rewarded: r.get::<i32, _>(5).unwrap_or(0),
            total_cash_distributed: r.get::<i64, _>(6).unwrap_or(0),
            note: r.get::<&str, _>(7).unwrap_or("").to_string(),
        });
    }

    Ok((tc, logs))
}

pub async fn save_timed_cash(
    prof: &ServerProfile,
    enabled: bool,
    hours: i32,
    seconds: i32,
    cash_amount: i32,
    online_only: bool,
) -> Result<()> {
    let mem_db = db_name_or(&prof.db_membership, "DNMembership");
    let mut client = connect_db(prof, mem_db).await?;
    let sql = r#"
        SET QUOTED_IDENTIFIER ON;
        SET NOCOUNT ON;
        EXEC dbo.P_SetTimedCashRewardConfig
              @intHours        = @P1
            , @intSeconds      = @P2
            , @intCashAmount   = @P3
            , @bitEnabled      = @P4
            , @bitOnlineOnly   = @P5
            , @bitSelectResult = 0;
    "#;
    client
        .execute(
            sql,
            &[&hours, &seconds, &cash_amount, &enabled, &online_only],
        )
        .await?;
    Ok(())
}

pub async fn trigger_timed_cash_now(prof: &ServerProfile) -> Result<(i32, i32)> {
    let mem_db = db_name_or(&prof.db_membership, "DNMembership");
    let mut client = connect_db(prof, mem_db).await?;
    let sql = r#"
        SET QUOTED_IDENTIFIER ON;
        SET NOCOUNT ON;
        DECLARE @Rewarded INT = 0;
        DECLARE @TotalCash INT = 0;
        EXEC dbo.P_DistributeTimedCashReward
              @bitForce = 1
            , @intRewardedCount = @Rewarded OUTPUT
            , @intTotalCash = @TotalCash OUTPUT;
        SELECT ISNULL(@Rewarded, 0) AS Rewarded, ISNULL(@TotalCash, 0) AS TotalCash;
    "#;
    let row = client
        .simple_query(sql)
        .await?
        .into_row()
        .await?
        .context("P_DistributeTimedCashReward 未返回结果")?;
    Ok((
        row.get::<i32, _>(0).unwrap_or(0),
        row.get::<i32, _>(1).unwrap_or(0),
    ))
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::models::ItemBinding;

    #[test]
    fn gm_item_serial_matches_irinecore_bit_layout() {
        let s1 = make_gm_item_serial() as u64;
        let s2 = make_gm_item_serial() as u64;
        assert_ne!(s1, s2, "consecutive GM item serials must be unique");
        assert_eq!(
            (s1 >> 48) & 0xFFFF,
            0x7000,
            "top 16 bits must use reserved GM server ID 0x7000"
        );
        assert_eq!((s2 >> 48) & 0xFFFF, 0x7000);
    }

    #[test]
    fn mail_values_line_up_with_their_parameters() {
        let att = |item_id| MailAttachment {
            item_id,
            item_name: String::new(),
            count: 1,
            enchant_level: 0,
            potential: 0,
            option: 0,
            durability: 24_000,
            is_cash: false,
            binding: ItemBinding {
                bound: true,
                seal_count: 5,
            },
            max_count: 1,
        };
        let items = [att(10), att(20)];
        let seeds = [1, 2];
        let mut args: Vec<&dyn ToSql> = Vec::new();
        push_item_args(&mut args, &items, &seeds);
        assert_eq!(args.len(), items.len() * ITEM_PARAMS);

        let second = item_params_sql(2, 6 + ITEM_PARAMS);
        assert!(second.contains("@intItemID2 = @P16,"), "{second}");
        assert!(second.contains("@inyItemOption2 = @P22,"), "{second}");
        assert!(second.contains("@bitSoulBoundFlag2 = @P23,"), "{second}");
        assert!(second.contains("@inySealCount2 = @P24,"), "{second}");
        assert!(!second.contains("@P25"), "{second}");
    }

    #[test]
    fn timed_cash_times_leave_unknown_text_alone() {
        assert_eq!(utc_to_local(""), "");
        let local = utc_to_local("2026-12-19 00:00:00");
        assert_eq!(local.len(), 19);
    }

    #[test]
    fn sanitizes_database_identifiers() {
        assert_eq!(
            safe_db_ident("DNWorld_Custom", "DNWorld"),
            "[DNWorld_Custom]"
        );
        assert_eq!(safe_db_ident("bad; DROP TABLE", "DNWorld"), "[DNWorld]");
        assert_eq!(safe_db_ident("", "DNMembership"), "[DNMembership]");
    }
}
