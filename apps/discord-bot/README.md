# IrineCore Discord Registration Bot

A lightweight `discord.py` + `pyodbc` bot for private player account registration and management on IrineCore Dragon Nest servers.

## Commands

| Command | Access | Description |
|---|---|---|
| `/register` | Everyone | Opens a private Discord Modal form to create a new account (`dbo.P_AddAccount`, 4–12 char password) |
| `/changepassword` | Everyone | Opens a private Modal to change password (`dbo.FN_HashPassphrase2`) |
| `/reset2ndpass` | Linked owner / Admin | Clears character-select 2nd password (`dbo.P_InitSecondAuthForAccountName`) |
| `/account` | Everyone | Ephemeral summary of your linked account(s), cash balance, and characters |
| `/status` | Everyone | Live status of all 7 Linux server daemons + SQL Server |
| `/panel` | Admin (`Manage Server`) | Posts a permanent button panel (Register / Change Password / Reset 2nd Pass / My Account / Status) |
| `/setgm` | Admin (`Administrator`) | Sets `AccountLevelCode` (`0` Player, `99` GM, `100` Dev) and syncs characters |

## Privacy & Channel Lock

- Every command reply (`/register`, `/changepassword`, `/reset2ndpass`, `/account`, `/status`, `/setgm`) is **ephemeral** (visible only to the user who invoked it).
- Passwords are collected exclusively through private **Discord Modals** and never appear in channel chat.
- Set `DISCORD_REGISTER_CHANNEL_ID` in your env file to restrict registration/account commands (`/register`, `/changepassword`, `/reset2ndpass`, `/account`, `/panel`) to a single designated channel.

## Setup (Linux / Debian)

```bash
python3 -m venv /opt/irinecore-discord-bot/venv
/opt/irinecore-discord-bot/venv/bin/pip install -r apps/discord-bot/requirements.txt

cp apps/discord-bot/.env.example /etc/irinecore-discord-bot.env
chmod 600 /etc/irinecore-discord-bot.env
# Edit /etc/irinecore-discord-bot.env with your DISCORD_BOT_TOKEN and SQL_PASSWORD

/opt/irinecore-discord-bot/venv/bin/python apps/discord-bot/bot.py --env-file /etc/irinecore-discord-bot.env
```

> **Security:** Never commit `/etc/irinecore-discord-bot.env` or any real bot tokens to version control.
