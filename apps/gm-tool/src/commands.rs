/// One in-game command. `src/server/ServerCommon/DNGMCommand.cpp` and `DNCheatCommand.cpp`
/// decide which names exist and which account levels may use them.
#[derive(Debug, Clone)]
pub struct GmCommandTemplate {
    pub id: &'static str,
    pub category: &'static str,
    pub command: &'static str,
    /// `<required>` and `[optional]` parameters, in the order the server reads them.
    pub syntax: &'static str,
    pub default_args: &'static str,
    pub description: &'static str,
    /// Account levels that may use it. Other levels are refused, higher ones included.
    pub levels: &'static str,
    pub scope: &'static str,
}

impl GmCommandTemplate {
    /// First sentence of the description, for lists.
    pub fn summary(&self) -> &'static str {
        self.description
            .split('。')
            .next()
            .unwrap_or(self.description)
    }
}

pub const GM_COMMANDS: &[GmCommandTemplate] = &[
    GmCommandTemplate {
        id: "makeitem",
        category: "道具与货币",
        command: "/makeitem",
        syntax: "/makeitem <ItemID> [数量] [强化] [潜能] [选项] [点券物品天数]",
        default_args: "1073741840 1 0 0 0 0",
        description: "刷出任意道具或时装。天数只对点券物品有效，0 为永久。在副本里用，普通物品会掉在地上，强化、潜能和选项不生效",
        levels: "20、30、99",
        scope: "主城、副本",
    },
    GmCommandTemplate {
        id: "makecoin",
        category: "道具与货币",
        command: "/makecoin",
        syntax: "/makecoin <铜币数>",
        default_args: "10000000",
        description: "给自己加金币，1 金 = 10,000 铜币",
        levels: "20、30、99",
        scope: "主城、副本",
    },
    GmCommandTemplate {
        id: "invenclear",
        category: "道具与货币",
        command: "/invenclear",
        syntax: "/invenclear <背包 0=普通 1=点券 2=任务 3=坐骑>",
        default_args: "0",
        description: "清空自己的一个背包，清掉的物品找不回来",
        levels: "99",
        scope: "主城、副本",
    },
    GmCommandTemplate {
        id: "repairall",
        category: "道具与货币",
        command: "/repairall",
        syntax: "/repairall",
        default_args: "",
        description: "修好自己所有装备的耐久",
        levels: "99",
        scope: "主城",
    },
    GmCommandTemplate {
        id: "buildupall",
        category: "道具与货币",
        command: "/buildupall",
        syntax: "/buildupall <强化等级 1–15>",
        default_args: "12",
        description: "把穿着的和背包里的装备全部强化到指定等级",
        levels: "99",
        scope: "主城",
    },
    GmCommandTemplate {
        id: "lucky",
        category: "道具与货币",
        command: "/lucky",
        syntax: "/lucky [1=开 0=关]",
        default_args: "1",
        description: "强化、制作、纹章等必定成功",
        levels: "99",
        scope: "主城、副本",
    },
    GmCommandTemplate {
        id: "setlevel",
        category: "角色与成长",
        command: "/setlevel",
        syntax: "/setlevel <等级>",
        default_args: "60",
        description: "改自己的等级",
        levels: "10、20、30、99",
        scope: "主城、副本",
    },
    GmCommandTemplate {
        id: "setjob",
        category: "角色与成长",
        command: "/setjob",
        syntax: "/setjob <JobID>",
        default_args: "23",
        description: "转职。只能从当前职业往前转一阶，技能会重置",
        levels: "99",
        scope: "主城、副本",
    },
    GmCommandTemplate {
        id: "setsp",
        category: "角色与成长",
        command: "/setsp",
        syntax: "/setsp <技能点>",
        default_args: "200",
        description: "把技能点加到这个数，不能往下减",
        levels: "99",
        scope: "主城、副本",
    },
    GmCommandTemplate {
        id: "addskill",
        category: "角色与成长",
        command: "/addskill",
        syntax: "/addskill <SkillID>",
        default_args: "1001",
        description: "学会一个技能",
        levels: "99",
        scope: "主城",
    },
    GmCommandTemplate {
        id: "settitle",
        category: "角色与成长",
        command: "/settitle",
        syntax: "/settitle <称号ID>",
        default_args: "1",
        description: "获得一个称号",
        levels: "99",
        scope: "主城、副本",
    },
    GmCommandTemplate {
        id: "fatigue",
        category: "角色与成长",
        command: "/fatigue",
        syntax: "/fatigue [每日] [每周] [网吧] [活动] [VIP]",
        default_args: "9999 9999 9999 9999 9999",
        description: "回满疲劳。99 级必须带数值，超过上限按上限算；10、20、30 级只写 /fatigue",
        levels: "10、20、30、99",
        scope: "主城、副本",
    },
    GmCommandTemplate {
        id: "full",
        category: "角色与成长",
        command: "/full",
        syntax: "/full",
        default_args: "",
        description: "回满自己的生命和魔法",
        levels: "99",
        scope: "副本",
    },
    GmCommandTemplate {
        id: "ignorehit",
        category: "角色与成长",
        command: "/ignorehit",
        syntax: "/ignorehit",
        default_args: "",
        description: "开关无敌",
        levels: "99",
        scope: "副本",
    },
    GmCommandTemplate {
        id: "ignorect",
        category: "角色与成长",
        command: "/ignorect",
        syntax: "/ignorect",
        default_args: "",
        description: "开关技能无冷却",
        levels: "99",
        scope: "副本",
    },
    GmCommandTemplate {
        id: "go",
        category: "地图与副本",
        command: "/go",
        syntax: "/go <MapID> [难度 0=简单 1=普通 2=困难 3=大师 4=深渊]",
        default_args: "11",
        description: "传送到主城或副本",
        levels: "10、20、30、99、100",
        scope: "主城、副本",
    },
    GmCommandTemplate {
        id: "allkillmon",
        category: "地图与副本",
        command: "/allkillmon",
        syntax: "/allkillmon",
        default_args: "",
        description: "杀死当前副本里的所有怪物",
        levels: "20、30、99、100",
        scope: "副本",
    },
    GmCommandTemplate {
        id: "summonmob",
        category: "地图与副本",
        command: "/summonmob",
        syntax: "/summonmob <MonsterID> <数量>",
        default_args: "1001 1",
        description: "在自己的位置召唤怪物",
        levels: "20、30、99、100",
        scope: "副本",
    },
    GmCommandTemplate {
        id: "resetnestcount",
        category: "地图与副本",
        command: "/resetnestcount",
        syntax: "/resetnestcount",
        default_args: "",
        description: "重置自己的巢穴次数",
        levels: "99",
        scope: "主城、副本",
    },
    GmCommandTemplate {
        id: "completequest",
        category: "地图与副本",
        command: "/completequest",
        syntax: "/completequest <QuestID> <标记完成 1=是> <删除 0=否> <可重复 0=否>",
        default_args: "1 1 0 0",
        description: "完成一个任务（99 级用）",
        levels: "99",
        scope: "主城、副本",
    },
    GmCommandTemplate {
        id: "setquest",
        category: "地图与副本",
        command: "/setquest",
        syntax: "/setquest <QuestID> <标记完成 1=是> <固定填 0>",
        default_args: "1 1 0",
        description: "完成一个任务（10、20、30 级用）",
        levels: "10、20、30",
        scope: "主城、副本",
    },
    GmCommandTemplate {
        id: "delquest",
        category: "地图与副本",
        command: "/delquest",
        syntax: "/delquest <QuestID>",
        default_args: "1",
        description: "删除自己当前进行中的任务，不会标记为已完成",
        levels: "10、20、30、99、100",
        scope: "主城、副本",
    },
    GmCommandTemplate {
        id: "reloadmonsterai",
        category: "地图与副本",
        command: "/reloadmonsterai",
        syntax: "/reloadmonsterai",
        default_args: "",
        description: "重新读取怪物 AI 脚本",
        levels: "99",
        scope: "副本",
    },
    GmCommandTemplate {
        id: "hideoff",
        category: "玩家管理与公告",
        command: "/hideoff",
        syntax: "/hideoff",
        default_args: "",
        description: "关闭隐身，让周围玩家看到你",
        levels: "所有 GM",
        scope: "主城、副本",
    },
    GmCommandTemplate {
        id: "hideon",
        category: "玩家管理与公告",
        command: "/hideon",
        syntax: "/hideon",
        default_args: "",
        description: "开启隐身",
        levels: "所有 GM",
        scope: "主城、副本",
    },
    GmCommandTemplate {
        id: "notice",
        category: "玩家管理与公告",
        command: "/notice",
        syntax: "/notice <公告内容>",
        default_args: "欢迎来到 IrineCore 60级经典服！",
        description: "发全服公告",
        levels: "15、20、30、99",
        scope: "主城、副本",
    },
    GmCommandTemplate {
        id: "zone",
        category: "玩家管理与公告",
        command: "/zone",
        syntax: "/zone <公告内容>",
        default_args: "当前频道正在维护测试",
        description: "在当前地图发公告",
        levels: "20、30、99",
        scope: "主城",
    },
    GmCommandTemplate {
        id: "trace",
        category: "玩家管理与公告",
        command: "/trace",
        syntax: "/trace <角色名>",
        default_args: "PlayerName",
        description: "进入某个玩家所在的副本。自己不能在队伍里",
        levels: "15、20、30、99、100",
        scope: "主城",
    },
    GmCommandTemplate {
        id: "warp",
        category: "玩家管理与公告",
        command: "/warp",
        syntax: "/warp <角色名>",
        default_args: "PlayerName",
        description: "在同一个副本里移动到某个玩家身边",
        levels: "10、20、30、99、100",
        scope: "副本",
    },
    GmCommandTemplate {
        id: "recall",
        category: "玩家管理与公告",
        command: "/recall",
        syntax: "/recall <角色名>",
        default_args: "PlayerName",
        description: "把玩家叫到 GM 村",
        levels: "20、30、99、100",
        scope: "GM 村",
    },
    GmCommandTemplate {
        id: "userban",
        category: "玩家管理与公告",
        command: "/userban",
        syntax: "/userban <角色名>",
        default_args: "PlayerName",
        description: "把在线玩家踢下线",
        levels: "15、20、30、99",
        scope: "主城、副本",
    },
    GmCommandTemplate {
        id: "mute",
        category: "玩家管理与公告",
        command: "/mute",
        syntax: "/mute <角色名> <分钟>",
        default_args: "PlayerName 30",
        description: "禁止玩家聊天",
        levels: "30、99",
        scope: "主城、副本",
    },
    GmCommandTemplate {
        id: "bot_help",
        category: "Player-Bots 队友",
        command: "bot help",
        syntax: "bot help",
        default_args: "",
        description: "查看机器人能用的指令",
        levels: "任何人都能用",
        scope: "副本，发在队伍或普通聊天",
    },
    GmCommandTemplate {
        id: "bot_status",
        category: "Player-Bots 队友",
        command: "bot status",
        syntax: "bot status [对象 all/tank/healer/dps/support 或名字]",
        default_args: "",
        description: "查看机器人的状态",
        levels: "任何人都能用",
        scope: "副本，发在队伍或普通聊天",
    },
    GmCommandTemplate {
        id: "bot_follow",
        category: "Player-Bots 队友",
        command: "bot follow",
        syntax: "bot follow [对象 all/tank/healer/dps/support 或名字]",
        default_args: "",
        description: "让机器人跟着你",
        levels: "任何人都能用",
        scope: "副本，发在队伍或普通聊天",
    },
    GmCommandTemplate {
        id: "bot_stay",
        category: "Player-Bots 队友",
        command: "bot stay",
        syntax: "bot stay [对象 all/tank/healer/dps/support 或名字]",
        default_args: "",
        description: "让机器人停在原地",
        levels: "任何人都能用",
        scope: "副本，发在队伍或普通聊天",
    },
    GmCommandTemplate {
        id: "bot_attack",
        category: "Player-Bots 队友",
        command: "bot attack",
        syntax: "bot attack [对象 all/tank/healer/dps/support 或名字]",
        default_args: "",
        description: "让机器人攻击",
        levels: "任何人都能用",
        scope: "副本，发在队伍或普通聊天",
    },
    GmCommandTemplate {
        id: "bot_aggressive",
        category: "Player-Bots 队友",
        command: "bot aggressive",
        syntax: "bot aggressive [对象 all/tank/healer/dps/support 或名字]",
        default_args: "",
        description: "让机器人主动打怪",
        levels: "任何人都能用",
        scope: "副本，发在队伍或普通聊天",
    },
    GmCommandTemplate {
        id: "bot_defensive",
        category: "Player-Bots 队友",
        command: "bot defensive",
        syntax: "bot defensive [对象 all/tank/healer/dps/support 或名字]",
        default_args: "",
        description: "让机器人只还手",
        levels: "任何人都能用",
        scope: "副本，发在队伍或普通聊天",
    },
    GmCommandTemplate {
        id: "bot_passive",
        category: "Player-Bots 队友",
        command: "bot passive",
        syntax: "bot passive [对象 all/tank/healer/dps/support 或名字]",
        default_args: "",
        description: "让机器人不打怪",
        levels: "任何人都能用",
        scope: "副本，发在队伍或普通聊天",
    },
    GmCommandTemplate {
        id: "bot_boss",
        category: "Player-Bots 队友",
        command: "bot boss",
        syntax: "bot boss [对象 all/tank/healer/dps/support 或名字]",
        default_args: "",
        description: "让机器人先打首领",
        levels: "任何人都能用",
        scope: "副本，发在队伍或普通聊天",
    },
    GmCommandTemplate {
        id: "bot_adds",
        category: "Player-Bots 队友",
        command: "bot adds",
        syntax: "bot adds [对象 all/tank/healer/dps/support 或名字]",
        default_args: "",
        description: "让机器人先打小怪",
        levels: "任何人都能用",
        scope: "副本，发在队伍或普通聊天",
    },
    GmCommandTemplate {
        id: "bot_heal",
        category: "Player-Bots 队友",
        command: "bot heal",
        syntax: "bot heal [对象 all/tank/healer/dps/support 或名字]",
        default_args: "",
        description: "让机器人治疗",
        levels: "任何人都能用",
        scope: "副本，发在队伍或普通聊天",
    },
    GmCommandTemplate {
        id: "bot_buff",
        category: "Player-Bots 队友",
        command: "bot buff",
        syntax: "bot buff [对象 all/tank/healer/dps/support 或名字]",
        default_args: "",
        description: "让机器人加状态",
        levels: "任何人都能用",
        scope: "副本，发在队伍或普通聊天",
    },
    GmCommandTemplate {
        id: "bot_reset",
        category: "Player-Bots 队友",
        command: "bot reset",
        syntax: "bot reset [对象 all/tank/healer/dps/support 或名字]",
        default_args: "",
        description: "让机器人恢复默认设置",
        levels: "任何人都能用",
        scope: "副本，发在队伍或普通聊天",
    },
];

#[cfg(test)]
mod tests {
    use super::GM_COMMANDS;
    use std::collections::HashSet;

    /// Command names in one server table: `{ GM_MakeItem, _T("/makeitem"), CmdAuth_..., ... }`.
    fn table(source: &str) -> Vec<(String, String)> {
        source
            .lines()
            .filter(|l| l.trim_start().starts_with('{'))
            .filter_map(|l| {
                let (_, rest) = l.split_once("_T(\"/")?;
                let (name, rest) = rest.split_once('"')?;
                Some((format!("/{}", name.to_lowercase()), rest.to_string()))
            })
            .collect()
    }

    #[test]
    fn every_command_exists_on_the_server_for_its_levels() {
        let dir =
            std::path::Path::new(env!("CARGO_MANIFEST_DIR")).join("../../src/server/ServerCommon");
        let read = |file: &str| std::fs::read(dir.join(file)).ok();
        let (Some(gm), Some(cheat)) = (read("DNGMCommand.cpp"), read("DNCheatCommand.cpp")) else {
            eprintln!("server source not found, skipped");
            return;
        };
        let gm = table(&String::from_utf8_lossy(&gm));
        let cheat = table(&String::from_utf8_lossy(&cheat));
        assert!(gm.len() > 20 && cheat.len() > 100, "tables not recognised");

        let flags = [
            ("10", "CmdAuth_New"),
            ("15", "CmdAuth_Intern"),
            ("20", "CmdAuth_Monitoring"),
            ("30", "CmdAuth_Master"),
            ("99", "CmdAuth_QA"),
            ("100", "CmdAuth_Developer"),
        ];
        for c in GM_COMMANDS.iter().filter(|c| c.command.starts_with('/')) {
            let row = gm.iter().find(|(name, _)| name == c.command);
            let in_cheat = cheat.iter().any(|(name, _)| name == c.command);
            assert!(row.is_some() || in_cheat, "{} does not exist", c.command);

            let listed: HashSet<&str> = c.levels.split('、').collect();
            for (level, flag) in flags {
                if c.levels != "所有 GM" && !listed.contains(level) {
                    continue;
                }
                let allowed = row.is_some_and(|(_, rest)| rest.contains(flag));
                assert!(
                    allowed || (level == "99" && in_cheat),
                    "{} is refused for level {level}",
                    c.command
                );
            }
        }
    }
}
