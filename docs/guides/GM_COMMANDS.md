# IrineCore — Complete GM, QA & Player-Bots Commands Reference

This guide documents **every in-game slash command** supported by IrineCore across `DNVillageServer` and `DNGameServer`, including standard GM moderation commands (`DNGMCommand`), QA/Admin developer commands (`DNCheatCommand`), and autonomous party companion commands (`Player-Bots`).

---

## 1. Account Privilege Levels & Staff Identification

Account permissions are controlled by `DNMembership.dbo.Accounts.AccountLevelCode`.

| `AccountLevelCode` | Enum Name | Role | Command Access | In-Game Staff Badge |
|---:|---|---|---|---|
| `0` | `AccountLevel_None` | Normal Player | Player-Bots party chat only | None |
| `10` | `AccountLevel_New` | Junior GM | Basic GM commands | Auto-grants & equips `[GM]` title (or `[GM] ` prefix if title absent) |
| `15` | `AccountLevel_Intern` | Intern GM | Moderation + trace/notice | Auto-grants & equips `[GM]` title (or `[GM] ` prefix if title absent) |
| `20` | `AccountLevel_Monitoring` | Monitoring GM | Extended GM commands | Auto-grants & equips `[GM]` title (or `[GM] ` prefix if title absent) |
| `30` | `AccountLevel_Master` | Master GM | Full GM commands + `/mute` | Auto-grants & equips `[GM]` title (or `[GM] ` prefix if title absent) |
| `99` | `AccountLevel_QA` | **QA / Full Admin** | **ALL QA/Cheat commands + ALL GM commands** | Auto-grants & equips `[GM]` title (or `[GM] ` prefix if title absent) |
| `100` | `AccountLevel_Developer` | Developer | GM commands (`CmdAuth_Developer`) | Auto-grants `[Dev]` title if present in `appellationtable.dnt`, otherwise prepends **`[Dev] `** to character name in-game |
| `110` | `AccountLevel_DWC` | DWC Account | Standard player | None |

> **Recommended Admin Level:** Use **`AccountLevelCode = 99` (`AccountLevel_QA`)** for full access to every GM and developer/testing command (leveling, spawning items, teleporting, god-mode, managing guilds/quests/missions). Use **`AccountLevelCode = 100`** when you want the `[Dev] ` character name prefix (stock Cap 60 `GameRes` ships `[GM]` title `AppID 1162` but no `[Dev]` title).
>
> **Automatic GM Hide Behavior:** Accounts with `AccountLevelCode` `10..99` spawn invisible (`hide`) by default when entering a village. Type **`/hideoff`** to become visible to other players, or **`/hideon`** to hide again.
>
> **Command Priority for QA (`99`):** When an account has `AccountLevelCode = 99`, `DNCheatCommand` parses slash commands **before** `DNGMCommand`. Any command name shared by both (such as `/go`, `/makeitem`, `/makecoin`, `/notice`, `/trace`, `/recall`, `/fatigue`, `/destroypvp`) executes the richer QA version, while GM-only commands (such as `/hideon`, `/hideoff`, `/w_on`, `/w_off`, `/userban`, `/mute`, `/warp`, `/zone`, `/?`) fall through seamlessly to `DNGMCommand`.

### Promoting an Account via SQL

```sql
-- Update both the account and any existing characters belonging to that account:
UPDATE DNMembership.dbo.Accounts
SET AccountLevelCode = 99   -- 99 = QA/Full GM, 100 = Developer, 30 = Master GM, 0 = Normal Player
WHERE AccountName = N'your_account_name';

UPDATE c
SET c.AccountLevelCode = a.AccountLevelCode
FROM DNWorld.dbo.Characters AS c
INNER JOIN DNMembership.dbo.Accounts AS a ON a.AccountID = c.AccountID
WHERE a.AccountName = N'your_account_name';
```

*(Re-log the character for the new privilege level and staff title/prefix to take effect.)*

---

## 2. Standard GM Commands (`DNGMCommand`)

Available to GM accounts (`AccountLevelCode` `10..100`) according to each command's permission mask. Type commands directly into normal chat.

| Command | Syntax & Parameters | Allowed Levels | Scope | Description |
|---|---|---|---|---|
| `/?` | `/?` | `10, 20, 30, 99, 100` | Village / Game | Prints the list of available GM commands |
| `/notice` | `/notice <message>` | `15, 20, 30, 99` | Village / Game | Broadcasts a world-wide server announcement banner |
| `/zone` | `/zone <message>` | `20, 30, 99` | Village / Game | Broadcasts an announcement to the current map/zone only |
| `/w_on` | `/w_on <CharacterName>` | `10, 20, 30, 99, 100` | Village / Game | Whitelists a player to whisper you (GMs reject whispers by default) |
| `/w_off` | `/w_off <CharacterName>` | `10, 20, 30, 99, 100` | Village / Game | Removes a player from your whisper whitelist |
| `/hideon` | `/hideon` | `10, 15, 20, 30, 99, 100` | Village / Game | Turns GM invisibility ON (hidden from nearby players) |
| `/hideoff` | `/hideoff` | `10, 15, 20, 30, 99, 100` | Village / Game | Turns GM invisibility OFF (visible to nearby players) |
| `/summonmob` | `/summonmob <MonsterID> <Count>` | `20, 30, 99, 100` | Game (Dungeon) | Spawns monsters at your position. `Count` is required |
| `/allkillmon` | `/allkillmon` | `20, 30, 99, 100` | Game (Dungeon) | Instantly kills all monsters in the current dungeon room |
| `/makeitem` | `/makeitem <ItemID> [Count] [Enchant] [Potential] [Option] [CashDays]` | `20, 30, 99` | Village / Game | Creates an item in your inventory. `CashDays` is the sixth value and only counts for cash items (`0` = permanent). In a dungeon, normal items drop on the ground without enchant, potential or option |
| `/makecoin` | `/makecoin <CopperAmount>` | `20, 30, 99` | Village / Game | Adds gold/silver/copper (`10000` copper = `1` gold) |
| `/setlevel` | `/setlevel <Level>` | `10, 20, 30, 99` | Village / Game | Sets your character's level (clamped to server level cap) |
| `/go` | `/go <MapID> [Difficulty 0-4]` | `10, 20, 30, 99, 100` | Village / Game | Warps to a village or dungeon (`0`=Easy, `1`=Normal, `2`=Hard, `3`=Master, `4`=Abyss) |
| `/setquest` | `/setquest <QuestID> <0\|1> <0>` | `10, 20, 30` | Village / Game | Finishes an active quest and removes it from the journal; `1` also marks it as completed. The third value is required but ignored. `99` accounts get the QA version (section 3.5) |
| `/delquest` | `/delquest <QuestID>` | `10, 20, 30, 99, 100` | Village / Game | Deletes one of your active quests without marking it as completed |
| `/trace` | `/trace <CharacterName>` | `15, 20, 30, 99, 100` | Village / Game | Intrudes silently into the target player's active dungeon or village |
| `/trace_aid` | `/trace_aid <AccountDBID>` | `15, 20, 30, 99, 100` | Village / Game | Traces a player by numeric Account DB ID |
| `/trace_cid` | `/trace_cid <CharacterDBID>` | `15, 20, 30, 99, 100` | Village / Game | Traces a player by numeric Character DB ID |
| `/warp` | `/warp <CharacterName>` | `10, 20, 30, 99, 100` | Game (Dungeon) | Teleports directly to a character's coordinates inside the same GameServer room |
| `/recall` | `/recall <CharacterName>` | `20, 30, 99, 100` | Village / Game | Summons the target character to the GM Village |
| `/userban` | `/userban <CharacterName>` | `15, 20, 30, 99` | Village / Game | Force-disconnects (kicks) the specified character from the server |
| `/fatigue` | `/fatigue` | `10, 20, 30, 99` | Village / Game | Resets/restores FTG (fatigue) |
| `/destroypvp` | `/destroypvp <PvPIndex> [ForceWinGuildName]` | `10, 20, 30, 99, 100` | Village / Game | Force-closes a PvP / Guild War room |
| `/clearevent` | `/clearevent` | `30, 99, 100` | Village / Game | Clears active world event state |
| `/teamred` | `/teamred <CharName...>` | `10, 15, 20, 30, 99` | Village | Assigns listed characters to Red Team in World Combine PvP |
| `/teamblue` | `/teamblue <CharName...>` | `10, 15, 20, 30, 99` | Village | Assigns listed characters to Blue Team in World Combine PvP |
| `/tournament` | `/tournament <MatchNo> <CharName...>` | `10, 15, 20, 30, 99` | Village | Configures a tournament bracket match |
| `/mute` | `/mute <CharacterName> <Minutes>` | `30, 99` | Village / Game | Mutes a player's chat for the specified duration |

---

## 3. QA / Admin Commands (`DNCheatCommand` — `AccountLevelCode = 99`)

All commands below require **`AccountLevelCode = 99` (`AccountLevel_QA`)**.

### 3.1 Character Level, Stats, Class & Skills

| Command | Syntax | Description |
|---|---|---|
| `/help` | `/help` | Displays QA cheat command help |
| `/level` | `/level <1..Cap>` | Sets character level (`1`–`60` on `CAP_60`) |
| `/setjob` | `/setjob <JobID>` | Changes character class/specialization (e.g. `24` Moonlord, `43` Saint, `36` Elestra) |
| `/setsp` | `/setsp <SkillPoints>` | Sets available Skill Points (SP) |
| `/addskill` | `/addskill <SkillID>` | Learns a skill directly (Village only) |
| `/removeskill` | `/removeskill <SkillID>` | Removes a learned skill |
| `/addskilllevel` | `/addskilllevel <SkillID> <DeltaLevel>` | Adjusts a learned skill's rank |
| `/setsecondjobskill` | `/setsecondjobskill <SecondJobID>` | Grants 2nd-specialization skill tree |
| `/clearsecondjobskill` | `/clearsecondjobskill` | Clears 2nd-specialization skills |
| `/settitle` | `/settitle <AppellationID>` | Grants an appellation/title by `appellationtable.dnt` ID (1-based) |
| `/hp` | `/hp <Value>` | Sets current HP (GameServer) |
| `/mp` | `/mp <Value>` | Sets current MP (GameServer) |
| `/full` | `/full` | Restores HP and MP to 100% (GameServer) |
| `/gethp` | `/gethp [CharacterName]` | Displays current and max HP of yourself or a party member (GameServer) |
| `/ignorect` | `/ignorect` | Toggles zero skill cooldowns ON/OFF (GameServer) |
| `/ignorehit` | `/ignorehit` | Toggles invincibility / ignore incoming hits ON/OFF (GameServer) |
| `/addse` | `/addse <BlowID> <DurationMs> <Value>` | Applies a `STATE_BLOW` state effect directly (GameServer) |
| `/rebirth` | `/rebirth <Normal> <PCBang> <Cash>` | Sets Resurrection Heart counts. All three values are required; `0` becomes `1` |
| `/fatigue` | `/fatigue <Daily> <Weekly> <PCBang>` | Sets Daily, Weekly, and PCBang fatigue values |
| `/cp` | `/cp <Amount>` | Sets stage Combat Points (GameServer) |
| `/resetsa` | `/resetsa` | **No effect in this build**: the handler is empty |
| `/fcm` | `/fcm` | **No effect in this build**: the handler is empty |
| `/setfcm` | `/setfcm <OnlineMinutes>` | **No effect in this build**: the handler is empty |
| `/cheatset` | `/cheatset <SetName>` | Executes a predefined cheat preset bundle |

### 3.2 Items, Enhancement, Inventory, Cash & Gifts

| Command | Syntax | Description |
|---|---|---|
| `/makeitem` | `/makeitem <ItemID> [Count] [Enchant] [Potential] [Option] [CashDays]` | Same as the GM version in section 2; accepts any ID from `itemtable*.dnt` |
| `/makecitem` | `/makecitem <CompoundID> [Count]` | Spawns an item from `itemcompoundtable.dnt` |
| `/makegitem` | `/makegitem <ItemGroupTableID>` | Spawns items from `itemdropgrouptable.dnt` |
| `/makecoin` | `/makecoin <CopperAmount>` | Adds gold (`10000` = `1g`, `10000000` = `1000g`) |
| `/enchant` | `/enchant <InvenSlotIdx> <Level> [Potential]` | Sets enhancement level and potential on an inventory item |
| `/buildupall` | `/buildupall <Level 0..15>` | Enhances all equipped and inventory gear at once |
| `/potentialall` | `/potentialall <Potential>` | Applies the given potential value to all equipped items (Village only) |
| `/lucky` | `/lucky [0\|1]` | Turns 100% success rate for enhancing, crafting, and heraldry plates on (default) or off (`0`) |
| `/repairall` | `/repairall` | Repairs durability on all items to 100% |
| `/invencount` | `/invencount <Count>` | Expands inventory slots (up to `50` pages/slots cap) |
| `/warecount` | `/warecount <Count>` | Expands storage warehouse slots |
| `/invenclear` | `/invenclear <0:Normal\|1:Cash\|2:Quest>` | Deletes all items in the specified inventory tab |
| `/gift` | `/gift <ProductSN>` | Sends a Cash Shop product to your Gift Box by Product SN |
| `/cleargift` | `/cleargift` | Clears pending Cash Shop gift box entries |
| `/specialbox` | `/specialbox <MailID>` | Sends a Special Storage Box reward |
| `/setpccafeitem` | `/setpccafeitem` | Grants PC-Cafe rental items |
| `/itemexpiredate` | `/itemexpiredate <ItemSerial>` | Adjusts an item's expiration timestamp |
| `/mailremain` | `/mailremain <Value>` | **No effect in this build**: the value is read but not used |
| `/getlistrepurchase` | `/getlistrepurchase` | Lists NPC shop repurchase items |
| `/repurchase` | `/repurchase <RepurchaseID>` | Tests repurchasing a sold item |
| `/cmdtriggerequip` | `/cmdtriggerequip <ItemID> <ShootMode>` | Trigger-equips a weapon/prop item |
| `/cmdunride` | `/cmdunride` | Force-dismounts current vehicle/mount |
| `/goldboxitem` | `/goldboxitem <ItemID>` | Overrides gold chest named item reward |
| `/nameditemcount` | `/nameditemcount <ItemID>` | Checks named item drop count |
| `/limititemmax` | `/limititemmax <ItemSN> <NewCount>` | Modifies limited-quantity Cash Shop stock |
| `/setboxnum` | `/setboxnum <GroupNum>` | Sets stage-clear bonus box reward group (GameServer only) |

### 3.3 Maps, Movement, Dungeons & Nests

| Command | Syntax | Description |
|---|---|---|
| `/go` | `/go <MapID> [Difficulty 0-4] [GateIdx]` | Warps directly to any Village, Field, Dungeon, or Nest |
| `/changemap` | `/changemap <MapID> [Difficulty 0-4] [GateIdx]` | Alias of `/go` |
| `/getpos` | `/getpos` | Prints your current `(X, Y, Z)` world coordinates |
| `/setpos` | `/setpos <X> <Y> <Z>` | Teleports to exact coordinates on the current map |
| `/clear` | `/clear <Rank 0..6>` | **No effect in this build**: the handler is only compiled with `_TEST_CODE_KAL` |
| `/forcerank` | `/forcerank <Rank>` | **No effect in this build**: the handler is empty |
| `/nest` | `/nest <NestMapID>` | Marks a Nest cleared / tests Nest clear rewards |
| `/resetnestcount` | `/resetnestcount` | Resets weekly Nest clear count limits |
| `/gofarm` | `/gofarm` | Enters the Farm area (Village only) |
| `/trace` | `/trace <CharacterName>` | Intrudes into a character's dungeon/village |
| `/recall` | `/recall <CharacterName>` | Summons a character to GM Village |

### 3.4 Monsters, NPCs & Combat Diagnostics

| Command | Syntax | Description |
|---|---|---|
| `/killmon` | `/killmon` | Kills all monsters in the current stage (GameServer) |
| `/genmon` | `/genmon <MonsterID> [Count]` | Spawns monsters by `monstertable.dnt` ID (GameServer) |
| `/gencmon` | `/gencmon <MonsterCompoundID> <Count>` | Spawns a monster group from `monstercompoundtable.dnt` (GameServer). `Count` is required |
| `/gennpc` | `/gennpc <NpcID>` | Spawns an NPC at your position |
| `/reportdps` | `/reportdps <0\|1>` | Stops (`0`) or starts (`1`) DPS measurement report logging (GameServer) |
| `/initcprank` | `/initcprank <0:All\|1:Legend\|2:Monthly\|3:Personal>` | Resets Stage CP rankings |

### 3.5 Quests, Missions, Events & Stamps

| Command | Syntax | Description |
|---|---|---|
| `/showquest` | `/showquest` | Prints active quest journal info |
| `/setquest` | `/setquest <QuestID> <Type> <Step> [Journal]` | Starts the quest if needed and sets its step and journal index. `Type` is required but ignored; `Journal` defaults to `1` |
| `/completequest` | `/completequest <QuestID> <Mark:1\|0> <Delete:0\|1> <Repeat:0\|1>` | Completes a quest with mark/delete/repeat flags |
| `/delquest` | `/delquest <QuestID>` | Same as the GM version in section 2 |
| `/clearquest` | `/clearquest` | Clears ALL active and completed quest records |
| `/gain_rq` | `/gain_rq <QuestID>` | Acquires a remote quest |
| `/accept_rq` | `/accept_rq <QuestID>` | Accepts a remote quest |
| `/complete_rq` | `/complete_rq <QuestID>` | Completes a remote quest |
| `/missiongain` | `/missiongain <MissionID>` | Acquires a normal mission |
| `/missionachieve` | `/missionachieve <MissionID>` | Completes a normal mission |
| `/missiongain?` | `/missiongain? <MissionID>` | Checks whether a mission is acquired |
| `/dmissiongain` | `/dmissiongain <MissionID>` | Acquires a daily mission |
| `/dmissionachieve` | `/dmissionachieve <MissionID>` | Completes a daily mission |
| `/wmissiongain` | `/wmissiongain <MissionID>` | Acquires a weekly mission |
| `/wmissionachieve` | `/wmissionachieve <MissionID>` | Completes a weekly mission |
| `/mmissiongain` | `/mmissiongain <MissionID>` | Acquires a monthly mission |
| `/mmissionachieve` | `/mmissionachieve <MissionID>` | Completes a monthly mission |
| `/activemission` | `/activemission <MissionID>` | Activates a stage active mission |
| `/clearmission` | `/clearmission` | Clears mission progress |
| `/setperiodquest` | `/setperiodquest <ScheduleID> <0\|1> <Start:End>` | Configures a periodic quest schedule (`yyyymmddhhmm:yyyymmddhhmm`) |
| `/setworldquest` | `/setworldquest <ScheduleID> <CollectStart> <CollectEnd> <RewardStart>` | Configures a world quest event schedule |
| `/periodreset` | `/periodreset <Type>` | Sets the periodic counter of the given type to `0` |
| `/addstamp` | `/addstamp <Index 1..8> <Day 1..7>` | Grants an attendance stamp |
| `/clearstamp` | `/clearstamp` | Clears attendance stamps |
| `/setrepute` | `/setrepute <NpcID> <Favor> <Disfavor>` | Sets NPC Alliance/Reputation favor & disfavor values |
| `/makeunionpoint` | `/makeunionpoint <UnionType> <Points>` | Grants NPC Union points |

### 3.6 Guilds & Guild War

| Command | Syntax | Description |
|---|---|---|
| `/gcreate` | `/gcreate <GuildName>` | Creates a guild |
| `/gdismiss` | `/gdismiss` | Disbands your current guild |
| `/glevel` | `/glevel <1..20>` | Sets guild level |
| `/gcoin` | `/gcoin <Amount>` | Adds guild funds |
| `/gcommon` | `/gcommon <Points>` | Adds guild common points |
| `/gmission` | `/gmission <Points> <MissionID>` | Adds guild mission points |
| `/gwar` | `/gwar <Points>` | Adds guild war points |
| `/gmember` | `/gmember <Count>` | Modifies guild member capacity |
| `/gcommonachieve` | `/gcommonachieve <MissionID>` | Completes a guild common mission |
| `/gmissionachieve` | `/gmissionachieve <MissionID>` | Completes a guild war mission |
| `/makefestivalpoint` | `/makefestivalpoint <Points>` | Adds Guild War festival points |
| `/guildwarreward` | `/guildwarreward <1..5>` | **No effect in this build**: the server has no handler |
| `/setguildwarevent` | `/setguildwarevent <Round> <StartDate> <EventMin> <PrepMin>` | Schedules a Guild War event |
| `/setprewinguild` | `/setprewinguild` | Sets previous Guild War winner |
| `/setguildwarfinaltime` | `/setguildwarfinaltime <+Seconds>` | Shifts Guild War finals countdown |
| `/setguildwarreload` | `/setguildwarreload` | Reloads Guild War schedule from DB |
| `/farmguildwarfinal` | `/farmguildwarfinal` | Triggers Farm Guild War finals |
| `/grewardreset` | `/grewardreset <GuildRewardItemID>` | Removes a timed guild reward effect |
| `/gmarkreset` | `/gmarkreset` | Resets guild emblem/mark |
| `/gwantedreset` | `/gwantedreset` | Clears pending guild recruit applications |
| `/gapplicationreset` | `/gapplicationreset` | Cancels your own guild join application |
| `/resetglimit` | `/resetglimit` | Resets daily guild EXP cap |

### 3.7 PvP, Colosseum, Ladder & Racing

| Command | Syntax | Description |
|---|---|---|
| `/getpvpscore` | `/getpvpscore` | Displays your PvP score record |
| `/add_xp` | `/add_xp <Amount>` | Adds PvP rank EXP |
| `/pvprank` | `/pvprank` | Recalculates PvP rank |
| `/rank` | `/rank` | Re-aggregates PvP rankings |
| `/ladderrank` | `/ladderrank` | Re-aggregates PvP Ladder rankings |
| `/setladderpoint` | `/setladderpoint <Mode 1=1v1,2=2v2...> <Points>` | Sets Ladder points |
| `/setladdergradepoint` | `/setladdergradepoint <Mode> <Rating>` | Sets Ladder rating |
| `/setladderhiddengradepoint` | `/setladderhiddengradepoint <Mode> <PreRating>` | Sets hidden Ladder MMR |
| `/getladderpoint` | `/getladderpoint <Mode>` | Prints Ladder points |
| `/forcematching` | `/forcematching` | Forces immediate Ladder queue match |
| `/pvpjoin` | `/pvpjoin` | **No effect in this build**: the handler is empty |
| `/pvpmake` | `/pvpmake` | **No effect in this build**: the server has no handler |
| `/pvpladder` | `/pvpladder` | **No effect in this build**: the handler is empty |
| `/quickpvp` | `/quickpvp <OpponentCharName>` | Starts a Quick 1v1 PvP duel |
| `/pvptimeover` | `/pvptimeover` | Forces PvP match timer expiration |
| `/destroypvp` | `/destroypvp <PvPIndex> [ForceWinGuildName]` | Force-closes a PvP room |
| `/startracing` | `/startracing` | Starts a PvP Racing mode match |
| `/endracing` | `/endracing <Index>` | Ends a PvP Racing mode match |
| `/creategambleroom` | `/creategambleroom <RoomIdx> <Reg> <GambleType> <Price>` | Creates a PvP wager/gamble room |

### 3.8 Farm, Secondary Skills, Master/Pupil, Pets & Social

| Command | Syntax | Description |
|---|---|---|
| `/plantseed` | `/plantseed <AreaIdx> <ActionType> <SeedInvenIdx>` | Plants a seed in Farm |
| `/destroyseed` | `/destroyseed <AreaIdx>` | Destroys a Farm plant |
| `/skipseed` | `/skipseed <AreaIdx>` | Instantly matures a Farm plant |
| `/farmaddattr` | `/farmaddattr <Attr>` | Adds Farm area attribute |
| `/farmdelattr` | `/farmdelattr <Attr>` | Removes Farm area attribute |
| `/add2ndskill` | `/add2ndskill <SkillID>` | Learns a secondary life skill (Cooking/Fishing/Farming) |
| `/del2ndskill` | `/del2ndskill <SkillID>` | Removes a secondary life skill |
| `/add2ndskillexp` | `/add2ndskillexp <SkillID> <Exp>` | Adds secondary skill EXP |
| `/add2ndskillrecipe` | `/add2ndskillrecipe <SkillID> <RecipeInvenIdx>` | Learns a secondary skill recipe |
| `/add2ndskillrecipeexp` | `/add2ndskillrecipeexp <SkillID> <RecipeItemID> <Exp>` | Adds recipe mastery EXP |
| `/del2ndskillrecipe` | `/del2ndskillrecipe <SkillID> <RecipeItemID>` | Deletes a learned recipe |
| `/extract2ndskillrecipe` | `/extract2ndskillrecipe <SkillID> <RecipeItemID>` | Extracts a recipe |
| `/modgraduatecount` | `/modgraduatecount <Value>` | Modifies Master/Pupil graduation count |
| `/skipmasterdate` | `/skipmasterdate <1\|0>` | Toggles Master/Pupil cooldown skip |
| `/modmasterfavorpoint` | `/modmasterfavorpoint <PupilName> <Value>` | Modifies Master-Pupil favor points |
| `/modmasterrespectpoint` | `/modmasterrespectpoint <Value>` | Modifies Master respect points |
| `/updatepetexp` | `/updatepetexp <Exp>` | Adds EXP to active Pet |
| `/setpetcolor` | `/setpetcolor <1:Body\|2:Tattoo> <ColorVal>` | Changes active Pet color |
| `/fullfriend` | `/fullfriend` | Populates test entries in Friend list |
| `/fullblock` | `/fullblock` | Populates test entries in Block list |
| `/closebf` | `/closebf` | Dissolves Best Friend bond immediately |

### 3.9 Server Hot-Reload & Engine Diagnostics

| Command | Syntax | Description |
|---|---|---|
| `/notice` | `/notice <Message>` | Broadcasts a world-wide notice |
| `/reloadaction` | `/reloadaction` | **No effect in this build**: the server has no handler |
| `/reloadscript` | `/reloadscript` | Reloads Lua quest/NPC scripts |
| `/reloadmonsterai` | `/reloadmonsterai` | Reloads Monster AI Lua scripts (GameServer) |
| `/respawnlogic` | `/respawnlogic` | Toggles PvP respawn point test logic. Takes no value |
| `/setculling` | `/setculling <SyncMs> <Distance>` | Adjusts Village user visibility culling |
| `/enableshadow` | `/enableshadow [0\|1]` | **No effect in this build**: the handler is only compiled with `_SHADOW_TEST` |

---

## 4. Player-Bots Party Chat Commands (Any Player)

When playing a Hard/Master/Abyss dungeon or Nest alone, or an 8-player Nest with 2-4 players, with AI Party Bots enabled (`modules/Player-Bots/modules/Player-Bots.ini`), **any player** (no GM level required) can command their bots live in **Party Chat** (or Normal Chat inside a dungeon):

These commands have no effect on the bots that fill PvP rooms.

Prefix commands with **`bot`**, **`!bot`**, or **`bots`** (optional target filter: bot name, `tank`, `healer`, `dps`, `support`, or `ice` before the subcommand).

| Party Chat Command | Effect |
|---|---|
| `bot help` | Lists all available bot tactical commands |
| `bot status` | Prints each bot's role, level, active combat strategies, and non-combat strategies |
| `bot stay` | Orders bots to hold position (disables `follow`) |
| `bot follow` | Orders bots to follow the human party leader |
| `bot attack` | Orders bots to engage enemies without waiting for the player to attack first (clears `passive`, focuses leader's target) |
| `bot passive` | Orders bots to stop attacking (heals, cures, and party buffs remain active) |
| `bot defensive` | Switches bots to safe defensive posture (`+defensive,+avoid_aoe,+dodge_cancel`) |
| `bot aggressive` | Switches bots to maximum offense (`-defensive,+aoe,+burst`) |
| `bot boss` | Focuses fire on the Boss (`+focus_boss`) |
| `bot adds` | Prioritizes clearing adds (`+clear_adds`) |
| `bot buff` | Triggers immediate party buff check across all bots |
| `bot heal` | Triggers immediate heal/cure triage from healers |
| `bot co <+flag,-flag,...>` | Composes combat strategies (`aoe`, `burst`, `threat`, `avoid_aoe`, `defensive`, `assist`, `focus_boss`, `clear_adds`, `save_mana`, `break_props`, `dodge_cancel`, `reset`) |
| `bot nc <+flag,-flag,...>` | Composes non-combat strategies (`follow`, `stay`, `buff`, `gather_gate`, `passive`, `reset`) |
| `bot reset` | Restores all bots to default `Player-Bots.ini` strategies |

Bot damage is set in the `[Damage]` section of `Player-Bots.ini`, not by a chat command: lower `BotDamagePercent` for weaker bots, raise it for stronger ones, then restart the game server. `BotPartyDamageLimit` caps all bots together. Fight pacing (who attacks first, ultimates, reaction time) is in `[PartyTactics]`, and the callout text is in `Player-Bots-Callouts.conf`.

### Examples

```text
bot status
bot boss
bot defensive
bot healer heal
bot co +burst,+focus_boss,-save_mana
bot nc +stay,-follow
bot reset
```

---

## 5. Useful Cap 60 Quick-Reference IDs

### Popular Village & Nest Map IDs (`/go <MapID>`)

| Map ID | Location |
|---:|---|
| `1` | Prairie Town |
| `5` | Mana Ridge |
| `8` | Calderock Village |
| `11` | Saint's Haven |
| `15` | Lotus Marsh |
| `13010` | Minotaur Nest |
| `13011` | Cerberus Nest |
| `13012` | Manticore Nest |
| `13013` | Apocalypse Nest |
| `13014` | Sea Dragon Nest |
| `13015` | Archbishop Nest |
| `13016` | Gigantes Nest |
| `13017` | Green Dragon Nest |
| `13018` | Typhoon Kim Nest |
| `13019` | Professor K Nest |
| `13020` | Desert Dragon Nest |

### Cap 60 2nd-Specialization Job IDs (`/setjob <JobID>`)

| Base Class | 2nd Specialization Job IDs |
|---|---|
| **Warrior (`1`)** | `23` Gladiator, `24` Moonlord, `25` Barbarian, `26` Destroyer |
| **Archer (`2`)** | `29` Sniper, `30` Artillery, `31` Tempest, `32` Windwalker |
| **Sorceress (`3`)** | `35` Saleana, `36` Elestra, `37` Smasher, `38` Majesty |
| **Cleric (`4`)** | `41` Guardian, `42` Crusader, `43` Saint, `44` Inquisitor |
| **Academic (`5`)** | `47` Shooting Star, `48` Gear Master, `50` Adept, `51` Physician |
| **Kali (`6`)** | `55` Dark Summoner, `56` Soul Eater, `58` Blade Dancer, `59` Spirit Dancer |

---

## 6. Related Guides

- **[Account Creation & Timed Cash Rewards](../deployment/ACCOUNT_CREATION.md)** — Creating player/GM accounts without a web portal and configuring hourly Cash payouts (`P_SetTimedCashRewardConfig`).
- **[Deployment Guide](../deployment/DEPLOYMENT_GUIDE.md)** — Cross-platform Linux & Windows server deployment.
- **[Linux Setup Guide](../deployment/LINUX_SETUP.md)** — Native Linux server compilation, `GameRes` setup, and ODBC configuration.
