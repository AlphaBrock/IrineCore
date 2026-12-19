#!/usr/bin/env python3
"""
IrineCore — Discord Account Registration & Management Bot
=========================================================
Provides private Discord Modal-based registration, password changes,
2nd-password resets, account lookup, and live server cluster status for
IrineCore Dragon Nest servers.

Security notes:
  - Passwords are collected ONLY via private Discord Modals (never echoed in
    public chat) and validated against Dragon Nest's varchar(12) passphrase rule.
  - All SQL Server calls use parameterized pyodbc queries with QUOTED_IDENTIFIER ON.
  - Keep DISCORD_BOT_TOKEN and SQL credentials in /etc/irinecore-discord-bot.env
    (chmod 600) or a local gitignored .env — NEVER commit secrets to git.
"""

from __future__ import annotations

import asyncio
import datetime
import logging
import os
import re
import sqlite3
import sys
import time
from pathlib import Path
from typing import Any, Dict, List, Optional, Tuple

import discord
from discord import app_commands
import pyodbc


# ---------------------------------------------------------------------------
# Configuration & Logging
# ---------------------------------------------------------------------------

logging.basicConfig(
    level=logging.INFO,
    format="%(asctime)s [%(levelname)s] %(name)s: %(message)s",
    stream=sys.stdout,
)
log = logging.getLogger("irinecore.discord_bot")

USERNAME_RE = re.compile(r"^[A-Za-z0-9_]{4,20}$")
PASSWORD_MIN_LEN = 4
PASSWORD_MAX_LEN = 12  # DNMembership.dbo.P_AddAccount @vchPassphrase is varchar(12)

SERVERS = [
    ("DNLogServer64", "LogServer"),
    ("DNDBServer64", "DBServer"),
    ("DNCashServer64", "CashServer"),
    ("DNMasterServer64", "MasterServer"),
    ("DNLoginServer64", "LoginServer"),
    ("DNVillageServer64", "VillageServer"),
    ("DNGameServer64", "GameServer"),
]

ACCOUNT_LEVEL_LABELS = {
    0: "Player",
    10: "Junior GM",
    20: "Master GM",
    30: "Lead GM",
    99: "QA / Full GM",
    100: "Developer",
}


def load_env_file(path: Optional[Path]) -> None:
    if not path or not path.is_file():
        return
    for raw in path.read_text(encoding="utf-8", errors="replace").splitlines():
        line = raw.strip()
        if not line or line.startswith("#") or "=" not in line:
            continue
        key, val = line.split("=", 1)
        key = key.strip()
        val = val.strip().strip('"').strip("'")
        if key and key not in os.environ:
            os.environ[key] = val


class BotConfig:
    def __init__(self) -> None:
        self.token: str = os.environ.get("DISCORD_BOT_TOKEN", "").strip()
        self.application_id: Optional[int] = (
            int(os.environ["DISCORD_APPLICATION_ID"].strip())
            if os.environ.get("DISCORD_APPLICATION_ID", "").strip().isdigit()
            else None
        )
        self.guild_id: Optional[int] = (
            int(os.environ["DISCORD_GUILD_ID"].strip())
            if os.environ.get("DISCORD_GUILD_ID", "").strip().isdigit()
            else None
        )
        self.register_channel_id: Optional[int] = (
            int(os.environ["DISCORD_REGISTER_CHANNEL_ID"].strip())
            if os.environ.get("DISCORD_REGISTER_CHANNEL_ID", "").strip().isdigit()
            else None
        )

        self.sql_driver: str = os.environ.get("SQL_ODBC_DRIVER", "ODBC Driver 18 for SQL Server").strip()
        self.sql_host: str = os.environ.get("SQL_HOST", "127.0.0.1").strip()
        self.sql_port: str = os.environ.get("SQL_PORT", "1433").strip()
        self.sql_user: str = os.environ.get("SQL_USER", "sa").strip()
        self.sql_password: str = os.environ.get("SQL_PASSWORD", "").strip()
        self.sql_membership_db: str = os.environ.get("SQL_MEMBERSHIP_DB", "DNMembership").strip()
        self.sql_world_db: str = os.environ.get("SQL_WORLD_DB", "DNWorld").strip()

        self.server_name: str = os.environ.get("IRINE_SERVER_NAME", "IrineCore Dragon Nest Cap 60").strip()
        self.server_host_display: str = os.environ.get("IRINE_HOST_DISPLAY", "localhost").strip()
        self.client_download_url: str = os.environ.get("DISCORD_CLIENT_DOWNLOAD_URL", "").strip()
        self.dist_dir: Path = Path(os.environ.get("IRINE_DIST_DIR", "/opt/irinecore/env/dist")).resolve()

        self.default_account_level: int = int(os.environ.get("DISCORD_DEFAULT_ACCOUNT_LEVEL", "0"))
        self.max_accounts_per_user: int = int(os.environ.get("DISCORD_MAX_ACCOUNTS_PER_USER", "2"))
        self.char_max_count: int = int(os.environ.get("DISCORD_CHAR_MAX_COUNT", "8"))
        self.char_create_limit: int = int(os.environ.get("DISCORD_CHAR_CREATE_LIMIT", "7"))
        self.cooldown_sec: int = int(os.environ.get("DISCORD_ACTION_COOLDOWN_SEC", "10"))
        self.sqlite_path: Path = Path(
            os.environ.get("DISCORD_BOT_DB_PATH", "/var/lib/irinecore-discord-bot/links.db")
        )

    @property
    def odbc_conn_str(self) -> str:
        return (
            f"DRIVER={{{self.sql_driver}}};"
            f"SERVER={self.sql_host},{self.sql_port};"
            f"DATABASE={self.sql_membership_db};"
            f"UID={self.sql_user};"
            f"PWD={self.sql_password};"
            "Encrypt=yes;"
            "TrustServerCertificate=yes;"
            "Connection Timeout=8;"
        )


# ---------------------------------------------------------------------------
# Local SQLite Discord <-> Account Link Store
# ---------------------------------------------------------------------------

class LinkStore:
    def __init__(self, db_path: Path) -> None:
        self.db_path = db_path
        self.db_path.parent.mkdir(parents=True, exist_ok=True)
        with self._connect() as conn:
            conn.execute(
                """
                CREATE TABLE IF NOT EXISTS account_links (
                    id INTEGER PRIMARY KEY AUTOINCREMENT,
                    discord_user_id TEXT NOT NULL,
                    discord_tag TEXT NOT NULL,
                    account_id INTEGER NOT NULL,
                    account_name TEXT NOT NULL UNIQUE,
                    created_at TEXT NOT NULL
                )
                """
            )
            conn.execute(
                "CREATE INDEX IF NOT EXISTS idx_links_discord ON account_links(discord_user_id)"
            )

    def _connect(self) -> sqlite3.Connection:
        return sqlite3.connect(str(self.db_path), timeout=10)

    def add_link(self, discord_user_id: int, discord_tag: str, account_id: int, account_name: str) -> None:
        now = datetime.datetime.now(datetime.timezone.utc).isoformat()
        with self._connect() as conn:
            conn.execute(
                """
                INSERT OR REPLACE INTO account_links
                    (discord_user_id, discord_tag, account_id, account_name, created_at)
                VALUES (?, ?, ?, ?, ?)
                """,
                (str(discord_user_id), discord_tag, int(account_id), account_name, now),
            )

    def get_user_accounts(self, discord_user_id: int) -> List[Dict[str, Any]]:
        with self._connect() as conn:
            rows = conn.execute(
                """
                SELECT account_id, account_name, created_at
                FROM account_links
                WHERE discord_user_id = ?
                ORDER BY id ASC
                """,
                (str(discord_user_id),),
            ).fetchall()
        return [
            {"account_id": r[0], "account_name": r[1], "created_at": r[2]}
            for r in rows
        ]

    def owns_account(self, discord_user_id: int, account_name: str) -> bool:
        with self._connect() as conn:
            row = conn.execute(
                """
                SELECT 1 FROM account_links
                WHERE discord_user_id = ? AND LOWER(account_name) = LOWER(?)
                """,
                (str(discord_user_id), account_name),
            ).fetchone()
        return row is not None


# ---------------------------------------------------------------------------
# Validation Helpers
# ---------------------------------------------------------------------------

def validate_username(username: str) -> Optional[str]:
    if not USERNAME_RE.match(username):
        return (
            "Username must be **4–20 characters** using only letters, numbers, "
            "and underscores (`A-Z`, `a-z`, `0-9`, `_`)."
        )
    return None


def validate_password(password: str) -> Optional[str]:
    if len(password) < PASSWORD_MIN_LEN or len(password) > PASSWORD_MAX_LEN:
        return (
            f"Password must be **{PASSWORD_MIN_LEN}–{PASSWORD_MAX_LEN} characters** "
            "(Dragon Nest's login protocol caps passphrases at 12 characters)."
        )
    if any(ord(ch) < 0x21 or ord(ch) > 0x7E for ch in password):
        return "Password must contain only printable ASCII characters with no spaces."
    return None


def is_pid_alive(pid: int) -> bool:
    if pid <= 0:
        return False
    try:
        os.kill(pid, 0)
        return True
    except ProcessLookupError:
        return False
    except PermissionError:
        return True


# ---------------------------------------------------------------------------
# SQL Server Service Layer (runs inside asyncio.to_thread)
# ---------------------------------------------------------------------------

class MembershipService:
    def __init__(self, cfg: BotConfig) -> None:
        self.cfg = cfg

    def _conn(self) -> pyodbc.Connection:
        conn = pyodbc.connect(self.cfg.odbc_conn_str, autocommit=True)
        return conn

    def test_connection(self) -> Tuple[bool, str]:
        try:
            with self._conn() as conn:
                cur = conn.cursor()
                cur.execute("SELECT COUNT(*) FROM dbo.Accounts")
                cnt = int(cur.fetchone()[0])
            return True, f"Connected ({cnt} accounts in {self.cfg.sql_membership_db})"
        except Exception as exc:
            return False, str(exc)

    def register_account(self, username: str, password: str) -> Tuple[bool, Optional[int], str]:
        try:
            with self._conn() as conn:
                cur = conn.cursor()
                cur.execute("SET QUOTED_IDENTIFIER ON; SET NOCOUNT ON;")
                cur.execute(
                    """
                    DECLARE @AccountID INT = NULL;
                    DECLARE @ReturnCode INT = -1;
                    EXEC @ReturnCode = dbo.P_AddAccount
                          @nvcAccountName          = ?
                        , @inyAccountLevelCode     = ?
                        , @inyCharacterCreateLimit = ?
                        , @inyCharacterMaxCount    = ?
                        , @dt2LastLoginDate        = NULL
                        , @vchLastLoginIP          = '127.0.0.1'
                        , @intLastSessionID        = NULL
                        , @vchJoinIP               = '127.0.0.1'
                        , @inyPublisherCode        = 0
                        , @inyGenderCode           = 1
                        , @datBirthDate            = '2000-01-01'
                        , @vchPassphrase           = ?
                        , @inyNationalityCode      = NULL
                        , @inyChannelPartnerCode   = NULL
                        , @intAccountID            = @AccountID OUTPUT;
                    SELECT @ReturnCode AS ReturnCode, @AccountID AS AccountID;
                    """,
                    (
                        username,
                        self.cfg.default_account_level,
                        self.cfg.char_create_limit,
                        self.cfg.char_max_count,
                        password,
                    ),
                )
                row = cur.fetchone()
                while row is None and cur.nextset():
                    row = cur.fetchone()
                if not row:
                    return False, None, "Database did not return a registration result."
                rc = int(row[0])
                acc_id = int(row[1]) if row[1] is not None else None
                if rc == 0 and acc_id is not None:
                    return True, acc_id, "Account created successfully."
                if rc == 101101:
                    return False, None, f"Username `{username}` is already taken. Please choose another."
                return False, None, f"Registration failed with SQL return code `{rc}`."
        except Exception as exc:
            log.exception("register_account failed for %s", username)
            return False, None, f"Database error: {exc}"

    def change_password(
        self, username: str, current_password: str, new_password: str, skip_current_check: bool = False
    ) -> Tuple[bool, str]:
        try:
            with self._conn() as conn:
                cur = conn.cursor()
                cur.execute("SET QUOTED_IDENTIFIER ON; SET NOCOUNT ON;")
                cur.execute(
                    """
                    SELECT AccountID,
                           CASE WHEN Passphrase = dbo.FN_HashPassphrase2(?, AccountID) THEN 1 ELSE 0 END AS PwMatch
                    FROM dbo.Accounts
                    WHERE AccountName = ?
                    """,
                    (current_password, username),
                )
                row = cur.fetchone()
                if not row:
                    return False, f"Account `{username}` does not exist."
                acc_id = int(row[0])
                pw_match = int(row[1]) == 1
                if not skip_current_check and not pw_match:
                    return False, "Current password is incorrect."
                cur.execute(
                    """
                    UPDATE dbo.Accounts
                    SET Passphrase = dbo.FN_HashPassphrase2(?, AccountID),
                        PublisherCode = 0
                    WHERE AccountID = ?
                    """,
                    (new_password, acc_id),
                )
            return True, f"Password updated successfully for `{username}`."
        except Exception as exc:
            log.exception("change_password failed for %s", username)
            return False, f"Database error: {exc}"

    def reset_second_password(self, username: str) -> Tuple[bool, str]:
        try:
            with self._conn() as conn:
                cur = conn.cursor()
                cur.execute("SET QUOTED_IDENTIFIER ON; SET NOCOUNT ON;")
                cur.execute("SELECT AccountID FROM dbo.Accounts WHERE AccountName = ?", (username,))
                if not cur.fetchone():
                    return False, f"Account `{username}` does not exist."
                cur.execute("EXEC dbo.P_InitSecondAuthForAccountName @nvcAccountName = ?", (username,))
            return True, f"2nd password has been cleared for `{username}`. You can set a new one on next login."
        except Exception as exc:
            log.exception("reset_second_password failed for %s", username)
            return False, f"Database error: {exc}"

    def set_account_level(self, username: str, level_code: int) -> Tuple[bool, str]:
        try:
            with self._conn() as conn:
                cur = conn.cursor()
                cur.execute("SET QUOTED_IDENTIFIER ON; SET NOCOUNT ON;")
                cur.execute("SELECT AccountID FROM dbo.Accounts WHERE AccountName = ?", (username,))
                row = cur.fetchone()
                if not row:
                    return False, f"Account `{username}` does not exist."
                acc_id = int(row[0])
                cur.execute(
                    "UPDATE dbo.Accounts SET AccountLevelCode = ? WHERE AccountID = ?",
                    (level_code, acc_id),
                )
                cur.execute(
                    f"UPDATE [{self.cfg.sql_world_db}].dbo.Characters SET AccountLevelCode = ? WHERE AccountID = ?",
                    (level_code, acc_id),
                )
            label = ACCOUNT_LEVEL_LABELS.get(level_code, f"Level {level_code}")
            return True, f"Updated `{username}` (`AccountID={acc_id}`) to **{label}** (`AccountLevelCode={level_code}`)."
        except Exception as exc:
            log.exception("set_account_level failed for %s", username)
            return False, f"Database error: {exc}"

    def get_account_details(self, account_name: str) -> Optional[Dict[str, Any]]:
        try:
            with self._conn() as conn:
                cur = conn.cursor()
                cur.execute(
                    """
                    SELECT AccountID, AccountName, AccountLevelCode, LockFlag,
                           RegisterDate, LastLoginDate
                    FROM dbo.Accounts
                    WHERE AccountName = ?
                    """,
                    (account_name,),
                )
                row = cur.fetchone()
                if not row:
                    return None
                acc_id = int(row[0])

                cur.execute(
                    """
                    SELECT
                        ISNULL((SELECT SUM(CAST(CashAmount AS BIGINT)) FROM dbo.CashIncome WHERE AccountID = ?), 0) -
                        ISNULL((SELECT SUM(CAST(CashAmount AS BIGINT)) FROM dbo.CashOutgo  WHERE AccountID = ?), 0)
                    """,
                    (acc_id, acc_id),
                )
                cash_row = cur.fetchone()
                cash_balance = int(cash_row[0]) if cash_row and cash_row[0] is not None else 0

                cur.execute(
                    f"""
                    SELECT c.CharacterName, s.CharacterLevel
                    FROM [{self.cfg.sql_world_db}].dbo.Characters AS c
                    INNER JOIN [{self.cfg.sql_world_db}].dbo.CharacterStatus AS s
                        ON c.CharacterID = s.CharacterID
                    WHERE c.AccountID = ? AND c.DeleteFlag = 0
                    ORDER BY s.CharacterLevel DESC, c.CharacterID ASC
                    """,
                    (acc_id,),
                )
                chars = [(str(r[0]), int(r[1])) for r in cur.fetchall()]

                return {
                    "account_id": acc_id,
                    "account_name": str(row[1]),
                    "level_code": int(row[2] or 0),
                    "locked": bool(row[3]),
                    "register_date": row[4],
                    "last_login": row[5],
                    "cash_balance": cash_balance,
                    "characters": chars,
                }
        except Exception:
            log.exception("get_account_details failed for %s", account_name)
            return None

    def get_server_stats(self) -> Dict[str, Any]:
        db_ok = False
        total_accounts = 0
        total_chars = 0
        try:
            with self._conn() as conn:
                cur = conn.cursor()
                cur.execute("SELECT COUNT(*) FROM dbo.Accounts")
                total_accounts = int(cur.fetchone()[0])
                cur.execute(f"SELECT COUNT(*) FROM [{self.cfg.sql_world_db}].dbo.Characters WHERE DeleteFlag = 0")
                total_chars = int(cur.fetchone()[0])
                db_ok = True
        except Exception as exc:
            log.warning("get_server_stats DB check failed: %s", exc)

        pid_dir = self.cfg.dist_dir / "run"
        daemon_states: List[Tuple[str, bool]] = []
        running_count = 0
        for bin_name, short_name in SERVERS:
            pf = pid_dir / f"{bin_name}.pid"
            alive = False
            if pf.is_file():
                try:
                    pid = int(pf.read_text(encoding="utf-8").strip())
                    alive = is_pid_alive(pid)
                except Exception:
                    pass
            if alive:
                running_count += 1
            daemon_states.append((short_name, alive))

        return {
            "db_ok": db_ok,
            "total_accounts": total_accounts,
            "total_chars": total_chars,
            "running_count": running_count,
            "total_daemons": len(SERVERS),
            "daemons": daemon_states,
        }


# ---------------------------------------------------------------------------
# Discord Modals & Persistent Panel Views
# ---------------------------------------------------------------------------

def is_admin(interaction: discord.Interaction) -> bool:
    perms = getattr(interaction, "permissions", None)
    return bool(perms and (perms.administrator or perms.manage_guild))


async def enforce_register_channel(bot: "IrineDiscordBot", interaction: discord.Interaction) -> bool:
    allowed_id = bot.cfg.register_channel_id
    if allowed_id and interaction.channel_id != allowed_id:
        await interaction.response.send_message(
            f"Registration commands can only be used in <#{allowed_id}>.",
            ephemeral=True,
        )
        return False
    return True


class RegisterModal(discord.ui.Modal, title="Create IrineCore Test Account"):
    username = discord.ui.TextInput(
        label="Username (4–20 chars: A-Z, 0-9, _)",
        placeholder="e.g. warrior01",
        min_length=4,
        max_length=20,
        required=True,
    )
    password = discord.ui.TextInput(
        label="Password (4–12 characters, no spaces)",
        placeholder="Max 12 characters",
        min_length=PASSWORD_MIN_LEN,
        max_length=PASSWORD_MAX_LEN,
        required=True,
    )
    confirm_password = discord.ui.TextInput(
        label="Confirm Password",
        placeholder="Re-enter password",
        min_length=PASSWORD_MIN_LEN,
        max_length=PASSWORD_MAX_LEN,
        required=True,
    )

    def __init__(self, bot: "IrineDiscordBot") -> None:
        super().__init__()
        self.bot = bot

    async def on_submit(self, interaction: discord.Interaction) -> None:
        uname = self.username.value.strip()
        pwd = self.password.value
        confirm = self.confirm_password.value

        if not self.bot.check_cooldown(interaction.user.id):
            await interaction.response.send_message(
                f"Please wait {self.bot.cfg.cooldown_sec} seconds before submitting again.",
                ephemeral=True,
            )
            return

        err = validate_username(uname)
        if err:
            await interaction.response.send_message(err, ephemeral=True)
            return
        err = validate_password(pwd)
        if err:
            await interaction.response.send_message(err, ephemeral=True)
            return
        if pwd != confirm:
            await interaction.response.send_message("Passwords do not match. Please try again.", ephemeral=True)
            return

        existing = self.bot.links.get_user_accounts(interaction.user.id)
        if not is_admin(interaction) and len(existing) >= self.bot.cfg.max_accounts_per_user:
            names = ", ".join(f"`{a['account_name']}`" for a in existing)
            await interaction.response.send_message(
                f"You already reached the limit of **{self.bot.cfg.max_accounts_per_user}** test account(s) "
                f"({names}). Use `/account` to view them or `/changepassword` to update your password.",
                ephemeral=True,
            )
            return

        await interaction.response.defer(ephemeral=True, thinking=True)
        ok, acc_id, msg = await asyncio.to_thread(self.bot.membership.register_account, uname, pwd)
        if not ok or acc_id is None:
            await interaction.followup.send(f"Registration failed: {msg}", ephemeral=True)
            return

        self.bot.links.add_link(interaction.user.id, str(interaction.user), acc_id, uname)
        log.info("Registered account '%s' (AccountID=%d) for Discord user %s (%d)", uname, acc_id, interaction.user, interaction.user.id)

        embed = discord.Embed(
            title="Account Registered!",
            description=f"Your **{self.bot.cfg.server_name}** test account is ready to log in.",
            color=0x2ECC71,
        )
        embed.add_field(name="Username", value=f"`{uname}`", inline=True)
        embed.add_field(name="Account ID", value=f"`{acc_id}`", inline=True)
        embed.add_field(name="Server", value=f"`{self.bot.cfg.server_host_display}`", inline=True)
        view: Optional[discord.ui.View] = None
        if self.bot.cfg.client_download_url:
            embed.add_field(
                name="Client Download",
                value=f"[Download Game Client]({self.bot.cfg.client_download_url})",
                inline=False,
            )
            view = discord.ui.View()
            view.add_item(
                discord.ui.Button(
                    label="Download Client",
                    style=discord.ButtonStyle.link,
                    url=self.bot.cfg.client_download_url,
                )
            )
        embed.set_footer(text="Keep your password private. Use /changepassword or /reset2ndpass anytime.")
        if view is not None:
            await interaction.followup.send(embed=embed, view=view, ephemeral=True)
        else:
            await interaction.followup.send(embed=embed, ephemeral=True)


class ChangePasswordModal(discord.ui.Modal, title="Change Account Password"):
    username = discord.ui.TextInput(
        label="Username",
        placeholder="Your game login username",
        min_length=4,
        max_length=20,
        required=True,
    )
    current_password = discord.ui.TextInput(
        label="Current Password",
        placeholder="Enter current password",
        min_length=1,
        max_length=PASSWORD_MAX_LEN,
        required=True,
    )
    new_password = discord.ui.TextInput(
        label="New Password (4–12 characters)",
        placeholder="Max 12 characters",
        min_length=PASSWORD_MIN_LEN,
        max_length=PASSWORD_MAX_LEN,
        required=True,
    )
    confirm_password = discord.ui.TextInput(
        label="Confirm New Password",
        placeholder="Re-enter new password",
        min_length=PASSWORD_MIN_LEN,
        max_length=PASSWORD_MAX_LEN,
        required=True,
    )

    def __init__(self, bot: "IrineDiscordBot") -> None:
        super().__init__()
        self.bot = bot

    async def on_submit(self, interaction: discord.Interaction) -> None:
        uname = self.username.value.strip()
        cur_pwd = self.current_password.value
        new_pwd = self.new_password.value
        confirm = self.confirm_password.value

        err = validate_username(uname) or validate_password(new_pwd)
        if err:
            await interaction.response.send_message(err, ephemeral=True)
            return
        if new_pwd != confirm:
            await interaction.response.send_message("New passwords do not match.", ephemeral=True)
            return

        await interaction.response.defer(ephemeral=True, thinking=True)
        # Non-admins must provide the right current password AND (if linked to someone) match their link
        ok, msg = await asyncio.to_thread(
            self.bot.membership.change_password, uname, cur_pwd, new_pwd, False
        )
        color = 0x2ECC71 if ok else 0xE74C3C
        embed = discord.Embed(
            title="Password Updated" if ok else "Password Change Failed",
            description=msg,
            color=color,
        )
        await interaction.followup.send(embed=embed, ephemeral=True)


class ResetSecondAuthModal(discord.ui.Modal, title="Reset Character 2nd Password"):
    username = discord.ui.TextInput(
        label="Your Registered Username",
        placeholder="Must be linked to your Discord account",
        min_length=4,
        max_length=20,
        required=True,
    )

    def __init__(self, bot: "IrineDiscordBot") -> None:
        super().__init__()
        self.bot = bot

    async def on_submit(self, interaction: discord.Interaction) -> None:
        uname = self.username.value.strip()
        err = validate_username(uname)
        if err:
            await interaction.response.send_message(err, ephemeral=True)
            return

        if not is_admin(interaction) and not self.bot.links.owns_account(interaction.user.id, uname):
            await interaction.response.send_message(
                f"Account `{uname}` is not linked to your Discord account. "
                "Only the Discord user who registered the account (or an Admin) can reset its 2nd password.",
                ephemeral=True,
            )
            return

        await interaction.response.defer(ephemeral=True, thinking=True)
        ok, msg = await asyncio.to_thread(self.bot.membership.reset_second_password, uname)
        embed = discord.Embed(
            title="2nd Password Reset" if ok else "Reset Failed",
            description=msg,
            color=0x2ECC71 if ok else 0xE74C3C,
        )
        await interaction.followup.send(embed=embed, ephemeral=True)


class RegistrationPanelView(discord.ui.View):
    def __init__(self, bot: "IrineDiscordBot") -> None:
        super().__init__(timeout=None)
        self.bot = bot

    @discord.ui.button(
        label="Register Account",
        style=discord.ButtonStyle.success,
        custom_id="irinecore:panel:register",
    )
    async def btn_register(self, interaction: discord.Interaction, _button: discord.ui.Button) -> None:
        if not await enforce_register_channel(self.bot, interaction):
            return
        await interaction.response.send_modal(RegisterModal(self.bot))

    @discord.ui.button(
        label="Change Password",
        style=discord.ButtonStyle.primary,
        custom_id="irinecore:panel:changepw",
    )
    async def btn_changepw(self, interaction: discord.Interaction, _button: discord.ui.Button) -> None:
        if not await enforce_register_channel(self.bot, interaction):
            return
        await interaction.response.send_modal(ChangePasswordModal(self.bot))

    @discord.ui.button(
        label="Reset 2nd Pass",
        style=discord.ButtonStyle.secondary,
        custom_id="irinecore:panel:reset2nd",
    )
    async def btn_reset2nd(self, interaction: discord.Interaction, _button: discord.ui.Button) -> None:
        if not await enforce_register_channel(self.bot, interaction):
            return
        await interaction.response.send_modal(ResetSecondAuthModal(self.bot))

    @discord.ui.button(
        label="My Account",
        style=discord.ButtonStyle.secondary,
        custom_id="irinecore:panel:myaccount",
    )
    async def btn_account(self, interaction: discord.Interaction, _button: discord.ui.Button) -> None:
        if not await enforce_register_channel(self.bot, interaction):
            return
        await self.bot.send_account_info(interaction)

    @discord.ui.button(
        label="Server Status",
        style=discord.ButtonStyle.secondary,
        custom_id="irinecore:panel:status",
    )
    async def btn_status(self, interaction: discord.Interaction, _button: discord.ui.Button) -> None:
        await self.bot.send_server_status(interaction, ephemeral=True)


# ---------------------------------------------------------------------------
# Bot Class & Slash Commands
# ---------------------------------------------------------------------------

class IrineDiscordBot(discord.Client):
    def __init__(self, cfg: BotConfig) -> None:
        intents = discord.Intents.default()
        super().__init__(
            intents=intents,
            application_id=cfg.application_id,
        )
        self.tree = app_commands.CommandTree(self)
        self.cfg = cfg
        self.links = LinkStore(cfg.sqlite_path)
        self.membership = MembershipService(cfg)
        self._cooldowns: Dict[int, float] = {}

    def check_cooldown(self, user_id: int) -> bool:
        now = time.monotonic()
        last = self._cooldowns.get(user_id, 0.0)
        if now - last < self.cfg.cooldown_sec:
            return False
        self._cooldowns[user_id] = now
        return True

    async def setup_hook(self) -> None:
        self.add_view(RegistrationPanelView(self))
        if self.cfg.guild_id:
            guild = discord.Object(id=self.cfg.guild_id)
            self.tree.copy_global_to(guild=guild)
            synced = await self.tree.sync(guild=guild)
            log.info("Synced %d guild slash command(s) to guild %d", len(synced), self.cfg.guild_id)
        else:
            synced = await self.tree.sync()
            log.info("Synced %d global slash command(s)", len(synced))

    async def on_ready(self) -> None:
        log.info("Logged in as %s (ID: %s) across %d guild(s)", self.user, self.user.id if self.user else "?", len(self.guilds))
        await self.change_presence(
            activity=discord.Game(name=f"{self.cfg.server_name} | /register")
        )

    async def send_account_info(self, interaction: discord.Interaction) -> None:
        await interaction.response.defer(ephemeral=True, thinking=True)
        linked = self.links.get_user_accounts(interaction.user.id)
        if not linked:
            await interaction.followup.send(
                "You haven't registered any test accounts yet. Use `/register` (or click **Register Account**) to create one!",
                ephemeral=True,
            )
            return

        embed = discord.Embed(
            title=f"Your {self.cfg.server_name} Account(s)",
            color=0x3498DB,
        )
        for entry in linked:
            details = await asyncio.to_thread(self.membership.get_account_details, entry["account_name"])
            if not details:
                embed.add_field(
                    name=f"`{entry['account_name']}`",
                    value="Account no longer exists in database.",
                    inline=False,
                )
                continue
            role = ACCOUNT_LEVEL_LABELS.get(details["level_code"], f"Level {details['level_code']}")
            lock_txt = "Locked" if details["locked"] else "Active"
            chars = details["characters"]
            char_str = (
                ", ".join(f"`{name}` (Lv.{lv})" for name, lv in chars[:8])
                if chars
                else "No characters yet"
            )
            last_login = (
                details["last_login"].strftime("%Y-%m-%d %H:%M")
                if details["last_login"]
                else "Never"
            )
            embed.add_field(
                name=f"{details['account_name']} (ID: {details['account_id']})",
                value=(
                    f"**Status:** {lock_txt} | **Role:** {role}\n"
                    f"**Cash Balance:** `{details['cash_balance']:,}`\n"
                    f"**Last Login:** `{last_login}`\n"
                    f"**Characters:** {char_str}"
                ),
                inline=False,
            )
        if self.cfg.client_download_url:
            embed.add_field(
                name="Client Download",
                value=f"[Download Game Client]({self.cfg.client_download_url})",
                inline=False,
            )
        embed.set_footer(text=f"Limit: {len(linked)}/{self.cfg.max_accounts_per_user} account(s) per Discord user")
        await interaction.followup.send(embed=embed, ephemeral=True)

    async def send_server_status(self, interaction: discord.Interaction, ephemeral: bool = False) -> None:
        await interaction.response.defer(ephemeral=ephemeral, thinking=True)
        stats = await asyncio.to_thread(self.membership.get_server_stats)
        all_up = stats["db_ok"] and stats["running_count"] == stats["total_daemons"]
        color = 0x2ECC71 if all_up else (0xE67E22 if stats["running_count"] > 0 else 0xE74C3C)

        daemon_lines = [
            f"{'🟢' if alive else '🔴'} `{name}`" for name, alive in stats["daemons"]
        ]
        embed = discord.Embed(
            title=f"{self.cfg.server_name} — Server Status",
            description=(
                f"**Host:** `{self.cfg.server_host_display}`\n"
                f"**Cluster:** **{stats['running_count']}/{stats['total_daemons']}** servers online\n"
                f"**Database:** {'🟢 Online' if stats['db_ok'] else '🔴 Offline'}"
            ),
            color=color,
            timestamp=datetime.datetime.now(datetime.timezone.utc),
        )
        embed.add_field(name="Daemons", value="\n".join(daemon_lines), inline=True)
        embed.add_field(
            name="Population",
            value=(
                f"**Accounts:** `{stats['total_accounts']}`\n"
                f"**Characters:** `{stats['total_chars']}`"
            ),
            inline=True,
        )
        await interaction.followup.send(embed=embed, ephemeral=ephemeral)


def register_commands(bot: IrineDiscordBot) -> None:
    @bot.tree.command(name="register", description="Create a new Dragon Nest test server account (private form)")
    async def cmd_register(interaction: discord.Interaction) -> None:
        if not await enforce_register_channel(bot, interaction):
            return
        await interaction.response.send_modal(RegisterModal(bot))

    @bot.tree.command(name="changepassword", description="Change your Dragon Nest account password (private form)")
    async def cmd_changepassword(interaction: discord.Interaction) -> None:
        if not await enforce_register_channel(bot, interaction):
            return
        await interaction.response.send_modal(ChangePasswordModal(bot))

    @bot.tree.command(name="reset2ndpass", description="Reset the character-select 2nd password on your linked account")
    async def cmd_reset2ndpass(interaction: discord.Interaction) -> None:
        if not await enforce_register_channel(bot, interaction):
            return
        await interaction.response.send_modal(ResetSecondAuthModal(bot))

    @bot.tree.command(name="account", description="View your linked test server account(s), cash balance, and characters")
    async def cmd_account(interaction: discord.Interaction) -> None:
        if not await enforce_register_channel(bot, interaction):
            return
        await bot.send_account_info(interaction)

    @bot.tree.command(name="status", description="Check live status of the Dragon Nest test server cluster")
    async def cmd_status(interaction: discord.Interaction) -> None:
        await bot.send_server_status(interaction, ephemeral=True)

    @bot.tree.command(name="panel", description="[Admin] Post a permanent Account Registration button panel in this channel")
    @app_commands.default_permissions(manage_guild=True)
    async def cmd_panel(interaction: discord.Interaction) -> None:
        if not is_admin(interaction):
            await interaction.response.send_message("Only server administrators can post the registration panel.", ephemeral=True)
            return
        if not await enforce_register_channel(bot, interaction):
            return
        embed = discord.Embed(
            title=f"{bot.cfg.server_name} — Account Portal",
            description=(
                "Use the buttons below to register and manage your test server account privately.\n\n"
                f"• **Username:** 4–20 chars (`A-Z`, `0-9`, `_`)\n"
                f"• **Password:** 4–12 characters (no spaces)\n"
                f"• **Limit:** Up to **{bot.cfg.max_accounts_per_user}** account(s) per Discord user\n"
                f"• **Patch / Launcher Host:** `{bot.cfg.server_host_display}`"
            ),
            color=0x5865F2,
        )
        embed.set_footer(text="All credentials are submitted via private Discord forms and never shown in chat.")
        if interaction.channel is None:
            await interaction.response.send_message("Cannot post panel in this context.", ephemeral=True)
            return
        try:
            await interaction.channel.send(embed=embed, view=RegistrationPanelView(bot))
        except discord.Forbidden:
            await interaction.response.send_message(
                "Missing permissions to send messages/embeds in this channel.", ephemeral=True
            )
            return
        await interaction.response.send_message("Registration panel posted.", ephemeral=True)

    @bot.tree.command(name="setgm", description="[Admin] Set AccountLevelCode (0=Player, 99=GM, 100=Dev) on an account")
    @app_commands.default_permissions(administrator=True)
    @app_commands.describe(username="Game account username", level="Privilege level (0=Player, 99=GM, 100=Dev)")
    @app_commands.choices(
        level=[
            app_commands.Choice(name="Normal Player (0)", value=0),
            app_commands.Choice(name="Junior GM (10)", value=10),
            app_commands.Choice(name="Master GM (20)", value=20),
            app_commands.Choice(name="Lead GM (30)", value=30),
            app_commands.Choice(name="QA / Full GM (99)", value=99),
            app_commands.Choice(name="Developer (100)", value=100),
        ]
    )
    async def cmd_setgm(
        interaction: discord.Interaction,
        username: str,
        level: app_commands.Choice[int],
    ) -> None:
        if not is_admin(interaction):
            await interaction.response.send_message("Administrator permission required.", ephemeral=True)
            return
        uname = username.strip()
        err = validate_username(uname)
        if err:
            await interaction.response.send_message(err, ephemeral=True)
            return
        await interaction.response.defer(ephemeral=True, thinking=True)
        ok, msg = await asyncio.to_thread(bot.membership.set_account_level, uname, level.value)
        await interaction.followup.send(msg, ephemeral=True)


def main() -> int:
    env_arg = None
    if len(sys.argv) >= 3 and sys.argv[1] == "--env-file":
        env_arg = Path(sys.argv[2])
    load_env_file(env_arg)
    load_env_file(Path(__file__).resolve().parent / ".env")

    cfg = BotConfig()
    if not cfg.token:
        log.error("DISCORD_BOT_TOKEN is not set.")
        return 1
    if not cfg.sql_password:
        log.error("SQL_PASSWORD is not set.")
        return 1

    ok, db_msg = MembershipService(cfg).test_connection()
    if ok:
        log.info("SQL Server check OK: %s", db_msg)
    else:
        log.warning("Initial SQL Server check failed (will retry on requests): %s", db_msg)

    bot = IrineDiscordBot(cfg)
    register_commands(bot)
    bot.run(cfg.token, log_handler=None)
    return 0


if __name__ == "__main__":
    sys.exit(main())
