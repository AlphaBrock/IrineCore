# Account Creation & Management Guide (Without a Web Registration Page)

The bundled Nginx container (`irine-webserver`) serves launcher metadata and `.pak` patches only—it does **not** include a web registration portal. When running IrineCore without an external website, you can create and manage player or GM accounts directly in the **`DNMembership`** database using any SQL Server client (**Navicat**, **SQL Server Management Studio (SSMS)**, **DBeaver**, **Azure Data Studio**, or **`sqlcmd`**).

---

## 1. How IrineCore Authentication Works

Before editing accounts manually, keep these verified `DNMembership` rules in mind:

1. **Always use `dbo.P_AddAccount` (or `dbo.FN_HashPassphrase2`)**:
   - `DNLoginServer` authenticates accounts through `dbo.P_Login`, which verifies `Accounts.Passphrase` (`binary(20)`) against `dbo.FN_HashPassphrase2(@Password, @AccountID)` (`HASHBYTES('md5', @Password)` padded to 20 bytes).
   - **Do not** type plaintext passwords directly into the `Passphrase` column in a GUI table grid—login will fail with error `101110`.
2. **Password length limit**:
   - `@vchPassphrase` is `varchar(12)` (**maximum 12 characters**). Passwords longer than 12 characters are truncated during hashing.
3. **`PublisherCode` must be `0`**:
   - Local password verification in `dbo.P_Login` requires `PublisherCode = 0` (`Studio` / local authentication).
4. **Default connection details** (adjust if you customized `.env` or `env/dist/config/odbc.ini`):
   - **Host / Server**: `127.0.0.1` (or `<server-ip>` for a remote host)
   - **Port**: `1433`
   - **Database**: `DNMembership`
   - **Authentication**: SQL Server Authentication (`sa` or `DragonNest` — see your `.env` / `env/dist/config/odbc.ini`)
   - **TLS / Encryption**: Enable **Trust Server Certificate** (`TrustServerCertificate=Yes`) when connecting to SQL Server 2022 / Docker containers.

### Account Privilege Levels (`AccountLevelCode`)

| `AccountLevelCode` | Role | Description |
|---:|---|---|
| `0` | Normal Player | Standard player account |
| `10` | Junior GM | Basic moderation commands |
| `20` | Master GM | Extended GM commands |
| `30` | Lead GM | Senior GM privileges |
| `99` | QA / Full GM | Full in-game GM slash commands (recommended for testing) |
| `100` | Developer / Admin | Highest privilege tier |

> **Note:** If you populate `DNMembership.dbo.GMAccountAccessIPs`, accounts with `AccountLevelCode > 0` may only log in from listed IPs (otherwise `P_Login` returns `101168`). Leaving `GMAccountAccessIPs` empty allows GM logins from any IP.

---

## 2. Standard Account Creation SQL Script

Use this SQL script in **any** SQL management tool (Navicat, SSMS, DBeaver, Azure Data Studio, DataGrip, or `sqlcmd`). Replace `myplayer`, `mypass123`, and `@inyAccountLevelCode` (`0` for normal player, `99` for GM) as needed:

```sql
USE DNMembership;
GO

SET QUOTED_IDENTIFIER ON;
SET NOCOUNT ON;

DECLARE @AccountID INT;
DECLARE @ReturnCode INT;

EXEC @ReturnCode = dbo.P_AddAccount
      @nvcAccountName          = N'myplayer'    -- Login username (unique, max 50 chars)
    , @inyAccountLevelCode     = 0              -- 0 = Player, 99 = QA/GM, 100 = Admin
    , @inyCharacterCreateLimit = 7              -- Daily character creation limit
    , @inyCharacterMaxCount    = 8              -- Maximum character slots
    , @dt2LastLoginDate        = NULL
    , @vchLastLoginIP          = '127.0.0.1'
    , @intLastSessionID        = NULL
    , @vchJoinIP               = '127.0.0.1'
    , @inyPublisherCode        = 0              -- Must be 0 for local Passphrase login
    , @inyGenderCode           = 1              -- 1 = Male, 2 = Female
    , @datBirthDate            = '2000-01-01'
    , @vchPassphrase           = 'mypass123'    -- Max 12 characters!
    , @inyNationalityCode      = NULL
    , @inyChannelPartnerCode   = NULL
    , @intAccountID            = @AccountID OUTPUT;

SELECT @ReturnCode AS ReturnCode, @AccountID AS AccountID;
```

- **`ReturnCode = 0`** and a non-null **`AccountID`** means the account was created and is ready for immediate login.
- **`ReturnCode = 101101`** means that `AccountName` already exists.

---

## 3. Step-by-Step Guides by SQL Tool

### Method A — Navicat (Navicat Premium / Navicat for SQL Server)

Works on **Windows, macOS, and Linux**:

1. Open Navicat and click **Connection** → **SQL Server**.
2. Fill in the **General** tab:
   - **Connection Name**: `IrineCore MSSQL`
   - **Host**: `127.0.0.1` (or `<server-ip>`)
   - **Port**: `1433`
   - **Authentication**: `SQL Server Authentication`
   - **User Name**: `sa` (or `DragonNest`)
   - **Password**: Your SQL password from `.env` / `env/dist/config/odbc.ini`
3. Open the **SSL** (or **Advanced**) tab and enable **Trust Server Certificate** if connecting to SQL Server 2022 / Docker.
4. Click **Test Connection**, then **OK**.
5. Double-click the connection in the left sidebar, expand **Databases**, and double-click **`DNMembership`** to open it.
6. Click **New Query** in the top toolbar.
7. Paste the `dbo.P_AddAccount` SQL script from [Section 2](#2-standard-account-creation-sql-script) *(Note: if Navicat flags `GO` as a syntax separator in single-batch mode, omit the `USE DNMembership; GO` lines since `DNMembership` is already selected in the query target dropdown)*.
8. Click **Run**. Verify `ReturnCode = 0` and a valid `AccountID` in the result pane.
9. *(Optional)* Refresh **Tables → `dbo.Accounts`** to confirm the new account row appears with a hashed `Passphrase` (`0x...`).

> **Navicat Tip:** Never edit the `Passphrase` cell directly in Navicat's Table Grid view—always change passwords via a SQL query calling `dbo.FN_HashPassphrase2` (see [Section 4](#4-common-account-management-queries)).

---

### Method B — SQL Server Management Studio (SSMS — Windows)

1. Launch **SQL Server Management Studio (SSMS)**.
2. In the **Connect to Server** dialog:
   - **Server type**: `Database Engine`
   - **Server name**: `127.0.0.1,1433` (or `<server-ip>,1433`)
   - **Authentication**: `SQL Server Authentication`
   - **Login**: `sa` (or `DragonNest`)
   - **Password**: Your SQL password from `.env` / `env/dist/config/odbc.ini`
   - **Connection Security (SSMS 20+)**: Set **Encryption** to `Optional` or check **Trust server certificate**.
3. Click **Connect**.
4. In **Object Explorer**, expand **Databases** and select **`DNMembership`**.
5. Click **New Query** (or press `Ctrl+N`).
6. Paste the SQL script from [Section 2](#2-standard-account-creation-sql-script), customize `@nvcAccountName`, `@vchPassphrase`, and `@inyAccountLevelCode`, and press **F5** (or click **Execute**).
7. Verify the **Results** tab displays `ReturnCode = 0` and your new `AccountID`.

---

### Method C — DBeaver / Azure Data Studio / DataGrip (Cross-Platform)

#### DBeaver (Windows / Linux / macOS)
1. Click **Database** → **New Database Connection** → **SQL Server**.
2. Set **Host** = `127.0.0.1` (or `<server-ip>`), **Port** = `1433`, **Database** = `DNMembership`, **Authentication** = `SQL Server Authentication`, and enter your **Username** & **Password**.
3. Open the **Driver properties** tab and set **`trustServerCertificate`** = `true`.
4. Click **Test Connection** (download the Microsoft JDBC driver if prompted), then **Finish**.
5. Right-click **`DNMembership`** → **SQL Editor** → **New SQL Script**.
6. Paste the script from [Section 2](#2-standard-account-creation-sql-script) *(remove `GO` if executing as a single statement, or run with **Execute SQL Script** `Alt+X`)* and verify `ReturnCode = 0`.

#### Azure Data Studio (Windows / Linux / macOS)
1. Click **New Connection**, choose **Microsoft SQL Server**, enter **Server** = `127.0.0.1,1433`, **Authentication type** = `SQL Login`, **Database** = `DNMembership`, and set **Trust server certificate** = `True`.
2. Right-click **`DNMembership`** → **New Query**, paste the script from [Section 2](#2-standard-account-creation-sql-script), and click **Run** (`F5`).

---

### Method D — Command Line (`sqlcmd` — Native or Docker)

> Pass `-C` (trust server certificate) and `-I` (`SET QUOTED_IDENTIFIER ON`) whenever invoking `sqlcmd`.

#### Using Docker (`irine-database` container — Linux or Windows PowerShell)
```bash
# Linux / macOS / WSL
docker exec irine-database /opt/mssql-tools18/bin/sqlcmd \
  -S 127.0.0.1 -U sa -P '<YOUR_SA_PASSWORD>' -C -I -d DNMembership \
  -Q "DECLARE @id INT, @rc INT; EXEC @rc = dbo.P_AddAccount @nvcAccountName=N'myplayer', @inyAccountLevelCode=0, @inyCharacterCreateLimit=7, @inyCharacterMaxCount=8, @dt2LastLoginDate=NULL, @vchLastLoginIP='127.0.0.1', @intLastSessionID=NULL, @vchJoinIP='127.0.0.1', @inyPublisherCode=0, @inyGenderCode=1, @datBirthDate='2000-01-01', @vchPassphrase='mypass123', @intAccountID=@id OUTPUT; SELECT @rc AS ReturnCode, @id AS AccountID;"
```

```powershell
# Windows PowerShell
docker exec irine-database /opt/mssql-tools18/bin/sqlcmd `
  -S 127.0.0.1 -U sa -P "<YOUR_SA_PASSWORD>" -C -I -d DNMembership `
  -Q "DECLARE @id INT, @rc INT; EXEC @rc = dbo.P_AddAccount @nvcAccountName=N'myplayer', @inyAccountLevelCode=0, @inyCharacterCreateLimit=7, @inyCharacterMaxCount=8, @dt2LastLoginDate=NULL, @vchLastLoginIP='127.0.0.1', @intLastSessionID=NULL, @vchJoinIP='127.0.0.1', @inyPublisherCode=0, @inyGenderCode=1, @datBirthDate='2000-01-01', @vchPassphrase='mypass123', @intAccountID=@id OUTPUT; SELECT @rc AS ReturnCode, @id AS AccountID;"
```

#### Using Native `sqlcmd` (No Docker)
```bash
sqlcmd -S 127.0.0.1,1433 -U DragonNest -P '<YOUR_DB_PASSWORD>' -C -I -d DNMembership \
  -Q "DECLARE @id INT, @rc INT; EXEC @rc = dbo.P_AddAccount @nvcAccountName=N'myplayer', @inyAccountLevelCode=0, @inyCharacterCreateLimit=7, @inyCharacterMaxCount=8, @dt2LastLoginDate=NULL, @vchLastLoginIP='127.0.0.1', @intLastSessionID=NULL, @vchJoinIP='127.0.0.1', @inyPublisherCode=0, @inyGenderCode=1, @datBirthDate='2000-01-01', @vchPassphrase='mypass123', @intAccountID=@id OUTPUT; SELECT @rc AS ReturnCode, @id AS AccountID;"
```

---

## 4. Common Account Management Queries

All queries below target the **`DNMembership`** database (`SET QUOTED_IDENTIFIER ON;`).

### Reset or Change an Account Password
```sql
USE DNMembership;
SET QUOTED_IDENTIFIER ON;

UPDATE dbo.Accounts
SET Passphrase = dbo.FN_HashPassphrase2('newpass123', AccountID),
    PublisherCode = 0
WHERE AccountName = N'myplayer';
```
*(Remember: passwords are `varchar(12)` — 12 characters maximum.)*

### Promote or Demote GM / Developer Privileges
```sql
SET QUOTED_IDENTIFIER ON;

-- Promote to QA / Full GM (99) or Developer (100); set to 0 for normal player
UPDATE DNMembership.dbo.Accounts
SET AccountLevelCode = 99
WHERE AccountName = N'myplayer';

-- Sync privilege level onto existing characters of that account in DNWorld
UPDATE c
SET c.AccountLevelCode = a.AccountLevelCode
FROM DNWorld.dbo.Characters AS c
INNER JOIN DNMembership.dbo.Accounts AS a ON a.AccountID = c.AccountID
WHERE a.AccountName = N'myplayer';
```

### Reset / Clear a Character Selection 2nd Password
```sql
USE DNMembership;
EXEC dbo.P_InitSecondAuthForAccountName @nvcAccountName = N'myplayer';
```

### Lock or Unlock an Account
```sql
USE DNMembership;
SET QUOTED_IDENTIFIER ON;

-- 1 = Locked, 0 = Unlocked
UPDATE dbo.Accounts
SET LockFlag = 0
WHERE AccountName = N'myplayer';
```

### List Existing Accounts
```sql
USE DNMembership;
SELECT AccountID, AccountName, AccountLevelCode, CharacterMaxCount, PublisherCode, LockFlag, RegisterDate, LastLoginDate
FROM dbo.Accounts
ORDER BY AccountID DESC;
```

---

## 5. Common Login & Registration Error Codes

| Code | Meaning | Fix |
|---:|---|---|
| `0` | Success | Account created / authenticated normally |
| `101101` | Duplicate `AccountName` | Choose a different username |
| `101102` | Account does not exist | Create the account with `dbo.P_AddAccount` |
| `101109` | IP blocked or restricted in `BlockedIPs` / `TestAccounts` | Check `dbo.BlockedIPs` and `dbo.TestAccounts` |
| `101110` | Password mismatch | Re-hash via `dbo.FN_HashPassphrase2('password', AccountID)` (max 12 chars) and ensure `PublisherCode = 0` |
| `101168` | GM login blocked by IP allowlist | Add your client IP to `dbo.GMAccountAccessIPs` or clear that table |
| `101223` | Account is locked (`LockFlag = 1`) | Set `LockFlag = 0` in `dbo.Accounts` |

---

## 6. Automated Timed Cash Rewards (SQL Server Agent)

IrineCore includes a SQL stored procedure & **SQL Server Agent** job migration (`data/sql/updates/2026_12_19_01_timed_cash_reward.sql`) that automatically sends Cash to accounts on a configurable schedule (default: **1,000 Cash every 1 hour**), handled natively by SQL Server Agent with zero game/cash server overhead.

- **Docker (Linux & Windows)**: `MSSQL_AGENT_ENABLED=true` is enabled by default in `docker-compose.yml` and `deploy/mssql/docker-compose.yml`, and `init-db.sh` automatically applies the migration and registers the **`IrineCore - Timed Cash Reward`** SQL Server Agent job.
- **Standalone Windows SQL Server**: Ensure the **SQL Server Agent** service is running (Developer / Standard / Enterprise editions) and apply `data/sql/updates/2026_12_19_01_timed_cash_reward.sql` (or recreate the job anytime with `deploy/mssql/scripts/setup-cash-reward-agent.sql`).

### Modify Payout Interval (Hours / Seconds) & Cash Amount Live in SQL

The SQL Server Agent job ticks every 10 seconds and reads live settings from `DNMembership.dbo.TimedCashRewardConfig`, so you can adjust hours, seconds, cash amount, or online-only targeting anytime without editing the Agent job:

```sql
USE DNMembership;
SET QUOTED_IDENTIFIER ON;

-- Example 1: 1,000 Cash every 1 hour (default), all accounts
EXEC dbo.P_SetTimedCashRewardConfig
      @intHours      = 1
    , @intSeconds    = 0
    , @intCashAmount = 1000
    , @bitEnabled    = 1
    , @bitOnlineOnly = 0;

-- Example 2: 500 Cash every 15 minutes (900 seconds), online accounts only
EXEC dbo.P_SetTimedCashRewardConfig
      @intHours      = 0
    , @intSeconds    = 900
    , @intCashAmount = 500
    , @bitEnabled    = 1
    , @bitOnlineOnly = 1;

-- Example 3: 250 Cash every 30 seconds
EXEC dbo.P_SetTimedCashRewardConfig
      @intHours      = 0
    , @intSeconds    = 30
    , @intCashAmount = 250;

-- Pause / disable automatic payouts without deleting the Agent job
EXEC dbo.P_SetTimedCashRewardConfig @bitEnabled = 0;

-- Trigger an immediate manual payout right now (ignores cooldown timer)
EXEC dbo.P_DistributeTimedCashReward @bitForce = 1;

-- Inspect payout history
SELECT TOP (20) * FROM dbo.TimedCashRewardLog ORDER BY LogID DESC;
```

> **Note:** SQL Server Express Edition does not include SQL Server Agent. If hosting on SQL Server Express, invoke `sqlcmd -I -d DNMembership -Q "EXEC dbo.P_DistributeTimedCashReward;"` via Windows Task Scheduler or Linux `cron`.

---

## 7. Related Guides

- **[Complete GM, QA & Player-Bots Commands Reference](../guides/GM_COMMANDS.md)** — Full list of all 27 GM commands, 157 QA commands, and Player-Bots party chat commands.
- **[Deployment & Docker Guide](DEPLOYMENT_GUIDE.md)** — Full server deployment reference.
