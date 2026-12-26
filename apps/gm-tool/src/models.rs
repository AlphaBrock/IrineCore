use crate::icons::IconId;
use chrono::Local;

#[derive(Debug, Clone)]
pub struct AccountRow {
    pub account_id: i32,
    pub account_name: String,
    pub account_level_code: u8,
    pub lock_flag: bool,
    pub cash_balance: i64,
    pub petal_balance: i64,
    pub char_count: i32,
    pub register_date: String,
    pub last_login_date: String,
}

/// Just enough of a character to pick it from a list.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct CharacterRef {
    pub account_id: i32,
    pub account_name: String,
    pub character_id: i64,
    pub character_name: String,
    pub class_code: u8,
    pub level: u8,
}

impl From<&CharacterRow> for CharacterRef {
    fn from(ch: &CharacterRow) -> Self {
        Self {
            account_id: ch.account_id,
            account_name: ch.account_name.clone(),
            character_id: ch.character_id,
            character_name: ch.character_name.clone(),
            class_code: ch.class_code,
            level: ch.level,
        }
    }
}

#[derive(Debug, Clone)]
#[allow(dead_code)]
pub struct CharacterRow {
    pub character_id: i64,
    pub account_id: i32,
    pub account_name: String,
    pub account_level_code: u8,
    pub character_name: String,
    pub class_code: u8,
    pub job_code: u8,
    pub level: u8,
    pub coin: i64,
    pub warehouse_coin: i64,
    pub fatigue: i16,
    pub rebirth_coin: u8,
    pub skill_point: i16,
    pub last_map_id: i32,
    pub delete_flag: bool,
    pub last_login_date: String,
}

/// Granular Dragon Nest Cap 60 item classification modeled after DN query tools
/// and backed by `common/Protocol/DNItemTypeDef.h` + `partstable*.dnt` + `weapontable*.dnt` + `glyphskilltable.dnt`.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash)]
pub enum ItemFineCategory {
    All,
    Weapon,
    Armor,
    Accessory,
    CashWeapon,
    CashCostume,
    ThreePieceSet, // Virtual filter: Wing | Tail | Decal
    Wing,
    Tail,
    FaceDeco,
    Fairy,
    GlyphEnchant,
    GlyphSkill,
    GlyphSpecial,
    Talisman,
    JewelPotential,
    Source,
    Mount,
    Pet,
    TitleItem,
    SkillBook,
    CouponToken,
    EnhanceSeal,
    BoxGacha,
    CubeMix,
    BuffConsumable,
    UtilityExpand,
    QuestTicket,
    FarmCookFish,
    MaterialEtc,
}

impl ItemFineCategory {
    pub const FILTER_OPTIONS: &'static [ItemFineCategory] = &[
        Self::All,
        Self::Weapon,
        Self::Armor,
        Self::Accessory,
        Self::CashWeapon,
        Self::CashCostume,
        Self::ThreePieceSet,
        Self::Wing,
        Self::Tail,
        Self::FaceDeco,
        Self::Fairy,
        Self::GlyphEnchant,
        Self::GlyphSkill,
        Self::GlyphSpecial,
        Self::Talisman,
        Self::JewelPotential,
        Self::Source,
        Self::Mount,
        Self::Pet,
        Self::TitleItem,
        Self::SkillBook,
        Self::CouponToken,
        Self::EnhanceSeal,
        Self::BoxGacha,
        Self::CubeMix,
        Self::BuffConsumable,
        Self::UtilityExpand,
        Self::QuestTicket,
        Self::FarmCookFish,
        Self::MaterialEtc,
    ];

    pub fn label(self) -> &'static str {
        match self {
            Self::All => "全部类型",
            Self::Weapon => "武器",
            Self::Armor => "防具",
            Self::Accessory => "饰品",
            Self::CashWeapon => "时装武器",
            Self::CashCostume => "时装部件",
            Self::ThreePieceSet => "三件套 (翅/尾/印)",
            Self::Wing => "翅膀",
            Self::Tail => "尾巴",
            Self::FaceDeco => "印花/面饰",
            Self::Fairy => "精灵",
            Self::GlyphEnchant => "强化纹章",
            Self::GlyphSkill => "技能纹章",
            Self::GlyphSpecial => "特殊纹章",
            Self::Talisman => "护符",
            Self::JewelPotential => "龙玉/宝玉/代码",
            Self::Source => "根源",
            Self::Mount => "坐骑/马具",
            Self::Pet => "宠物/宠装",
            Self::TitleItem => "称号道具",
            Self::SkillBook => "技能书",
            Self::CouponToken => "龙币/点券/优惠券",
            Self::EnhanceSeal => "强化/保护/封印",
            Self::BoxGacha => "宝箱/礼包/潘多拉",
            Self::CubeMix => "方块/转换/合成",
            Self::BuffConsumable => "增益/药水/消耗品",
            Self::UtilityExpand => "功能/外形/扩容",
            Self::QuestTicket => "任务/入场券",
            Self::FarmCookFish => "农场/烹饪/钓鱼",
            Self::MaterialEtc => "材料/杂项",
        }
    }

    pub fn matches(self, item_cat: ItemFineCategory) -> bool {
        match self {
            Self::All => true,
            Self::ThreePieceSet => matches!(item_cat, Self::Wing | Self::Tail | Self::FaceDeco),
            other => other == item_cat,
        }
    }
}

/// Equipment part slot or weapon sub-type joined from `partstable*.dnt` and `weapontable*.dnt`.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash)]
pub enum ItemSubSlot {
    Any,
    // Armor & costume slots
    Helmet,
    Body,
    Leg,
    Hand,
    Foot,
    Necklace,
    Earring,
    Ring,
    Wing,
    Tail,
    FaceDeco,
    Fairy,
    Face,
    Hair,
    // Weapon sub-types (CDnWeapon::EquipTypeEnum)
    Sword,
    Gauntlet,
    Axe,
    Hammer,
    SmallBow,
    BigBow,
    CrossBow,
    Arrow,
    Staff,
    Book,
    Orb,
    Puppet,
    Mace,
    Flail,
    Wand,
    Shield,
    Cannon,
    BubbleGun,
    Glove,
    Fan,
    Chakram,
    Charm,
    WeaponOther,
}

impl ItemSubSlot {
    pub const FILTER_OPTIONS: &'static [ItemSubSlot] = &[
        Self::Any,
        Self::Helmet,
        Self::Body,
        Self::Leg,
        Self::Hand,
        Self::Foot,
        Self::Necklace,
        Self::Earring,
        Self::Ring,
        Self::Wing,
        Self::Tail,
        Self::FaceDeco,
        Self::Fairy,
        Self::Face,
        Self::Hair,
        Self::Sword,
        Self::Axe,
        Self::Hammer,
        Self::Gauntlet,
        Self::SmallBow,
        Self::BigBow,
        Self::CrossBow,
        Self::Arrow,
        Self::Staff,
        Self::Book,
        Self::Orb,
        Self::Puppet,
        Self::Mace,
        Self::Flail,
        Self::Wand,
        Self::Shield,
        Self::Cannon,
        Self::BubbleGun,
        Self::Glove,
        Self::Fan,
        Self::Chakram,
        Self::Charm,
    ];

    pub fn label(self) -> &'static str {
        match self {
            Self::Any => "全部部位/子类",
            Self::Helmet => "头盔/头饰",
            Self::Body => "上衣",
            Self::Leg => "下装",
            Self::Hand => "手套",
            Self::Foot => "鞋子",
            Self::Necklace => "项链",
            Self::Earring => "耳环",
            Self::Ring => "戒指",
            Self::Wing => "翅膀",
            Self::Tail => "尾巴",
            Self::FaceDeco => "印花/面饰",
            Self::Fairy => "精灵",
            Self::Face => "脸型",
            Self::Hair => "发型",
            Self::Sword => "大剑",
            Self::Gauntlet => "战士护手",
            Self::Axe => "斧头",
            Self::Hammer => "战锤",
            Self::SmallBow => "短弓",
            Self::BigBow => "长弓",
            Self::CrossBow => "十字弓",
            Self::Arrow => "箭筒",
            Self::Staff => "法杖",
            Self::Book => "魔导书",
            Self::Orb => "宝珠",
            Self::Puppet => "玩偶",
            Self::Mace => "权杖",
            Self::Flail => "连枷",
            Self::Wand => "魔杖",
            Self::Shield => "盾牌",
            Self::Cannon => "加农炮",
            Self::BubbleGun => "卡巴拉",
            Self::Glove => "学者手套",
            Self::Fan => "扇子",
            Self::Chakram => "查克拉姆",
            Self::Charm => "护身符",
            Self::WeaponOther => "其他武器",
        }
    }

    pub fn from_normal_parts(parts: i32) -> Option<Self> {
        match parts {
            0 => Some(Self::Face),
            1 => Some(Self::Hair),
            2 => Some(Self::Helmet),
            3 => Some(Self::Body),
            4 => Some(Self::Leg),
            5 => Some(Self::Hand),
            6 => Some(Self::Foot),
            7 => Some(Self::Necklace),
            8 => Some(Self::Earring),
            9 | 10 => Some(Self::Ring),
            _ => None,
        }
    }

    pub fn from_cash_parts(parts: i32) -> Option<Self> {
        match parts {
            0 => Some(Self::Helmet),
            1 => Some(Self::Body),
            2 => Some(Self::Leg),
            3 => Some(Self::Hand),
            4 => Some(Self::Foot),
            5 => Some(Self::Necklace),
            6 => Some(Self::Earring),
            7 | 8 => Some(Self::Ring),
            9 => Some(Self::Wing),
            10 => Some(Self::Tail),
            11 => Some(Self::FaceDeco),
            12 => Some(Self::Fairy),
            _ => None,
        }
    }

    pub fn from_weapon_equip_type(equip_type: i32) -> Option<Self> {
        match equip_type {
            0 => Some(Self::Sword),
            1 => Some(Self::Gauntlet),
            2 => Some(Self::Axe),
            3 => Some(Self::Hammer),
            4 => Some(Self::SmallBow),
            5 => Some(Self::BigBow),
            6 => Some(Self::CrossBow),
            7 => Some(Self::Staff),
            8 => Some(Self::Book),
            9 => Some(Self::Orb),
            10 => Some(Self::Puppet),
            11 => Some(Self::Mace),
            12 => Some(Self::Flail),
            13 => Some(Self::Wand),
            14 => Some(Self::Shield),
            15 => Some(Self::Arrow),
            16 => Some(Self::Cannon),
            17 => Some(Self::BubbleGun),
            18 => Some(Self::Glove),
            19 => Some(Self::Fan),
            20 => Some(Self::Chakram),
            21 => Some(Self::Charm),
            v if v >= 0 => Some(Self::WeaponOther),
            _ => None,
        }
    }
}

/// Sub-tab of the client's cash inventory, numbered as `_Tab_Type` in `cashinventab.dnt`.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum CashTab {
    Costume,
    Consumable,
    Functional,
    Etc,
}

impl CashTab {
    /// The client puts item types that are missing from the table into the last tab.
    pub fn from_tab_type(tab_type: Option<i32>) -> Self {
        match tab_type {
            Some(1) => Self::Costume,
            Some(2) => Self::Consumable,
            Some(3) => Self::Functional,
            _ => Self::Etc,
        }
    }
}

/// Bag page in which an item shows up once a character receives it.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum BagTab {
    Normal,
    Quest,
    Cash(CashTab),
    Companion,
}

pub const ITEM_TYPE_QUEST: i32 = 7;
pub const ITEM_TYPE_PET: i32 = 35;
pub const ITEM_TYPE_VEHICLE: i32 = 44;

impl BagTab {
    /// Same order as `CDNGMCommand::CmdMakeItem`: quest type first, then `_IsCash`, then the normal bag.
    pub fn resolve(item_type: i32, is_cash: bool, cash_tab_type: Option<i32>) -> Self {
        if item_type == ITEM_TYPE_QUEST {
            Self::Quest
        } else if !is_cash {
            Self::Normal
        } else if matches!(item_type, ITEM_TYPE_PET | ITEM_TYPE_VEHICLE) {
            Self::Companion
        } else {
            Self::Cash(CashTab::from_tab_type(cash_tab_type))
        }
    }

    pub fn label(self) -> &'static str {
        match self {
            Self::Normal => "一般",
            Self::Quest => "任务",
            Self::Cash(CashTab::Costume) => "点券 → 服装",
            Self::Cash(CashTab::Consumable) => "点券 → 消耗品",
            Self::Cash(CashTab::Functional) => "点券 → 功能性",
            Self::Cash(CashTab::Etc) => "点券 → 其他",
            Self::Companion => "宠物&挚友",
        }
    }
}

/// Values for `/makeitem`. The server ignores the ones that do not apply to the item.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct MakeItemArgs {
    pub count: i32,
    pub enchant: i32,
    pub potential: i32,
    pub option: i32,
    /// Lifetime of a cash item in days; 0 means permanent.
    pub cash_days: i32,
}

impl Default for MakeItemArgs {
    fn default() -> Self {
        Self {
            count: 1,
            enchant: 0,
            potential: 0,
            option: 0,
            cash_days: 0,
        }
    }
}

/// Builds `/makeitem <ID> <count> <enchant> <potential> <option> <cash days>`.
///
/// Only values that `CDNGMCommand::CmdMakeItem` reads for this kind of item are sent:
/// the days sit in the sixth position and only cash items use them.
pub fn makeitem_command(item: &GameItem, args: MakeItemArgs) -> String {
    let count = args.count.max(1);
    match item.bag_tab {
        BagTab::Quest => format!("/makeitem {} {}", item.id, count),
        BagTab::Cash(_) | BagTab::Companion => {
            format!(
                "/makeitem {} {} 0 0 0 {}",
                item.id,
                count,
                args.cash_days.max(0)
            )
        }
        BagTab::Normal => format!(
            "/makeitem {} {} {} {} {}",
            item.id,
            count,
            args.enchant.clamp(0, 15),
            args.potential.max(0),
            args.option.max(0)
        ),
    }
}

/// Bind state of a newly delivered item: `SoulBoundFlag` and `SealCount` in the database.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct ItemBinding {
    pub bound: bool,
    /// Reseals left for normal items, trades left for cash items.
    pub seal_count: u8,
}

impl ItemBinding {
    /// `ITEMREVERSION_BELONG`: the item belongs to one character once it is unsealed.
    const REVERSION_BELONG: i32 = 1;

    /// Same rules as the server: `MakeCashItemStruct` for permanent cash items, `OnRecvPickUp` for the rest.
    /// Cash items must be bound, because the server only unseals items in the normal bag.
    pub fn resolve(
        is_cash: bool,
        reversion: i32,
        is_sealed: bool,
        seal_count: i32,
        cash_trade_count: i32,
    ) -> Self {
        // The server keeps the count in a signed byte.
        let count = |v: i32| v.clamp(0, i8::MAX as i32) as u8;
        if is_cash {
            Self {
                bound: true,
                seal_count: count(cash_trade_count),
            }
        } else if reversion == Self::REVERSION_BELONG {
            Self {
                bound: !is_sealed,
                seal_count: count(seal_count),
            }
        } else {
            Self {
                bound: false,
                seal_count: 0,
            }
        }
    }
}

#[derive(Debug, Clone)]
#[allow(dead_code)]
pub struct GameItem {
    pub id: i32,
    pub name: String,
    pub name_lower: String,
    pub description: String,
    pub desc_lower: String,
    pub item_type: i32,
    pub fine_category: ItemFineCategory,
    pub sub_slot: Option<ItemSubSlot>,
    pub rank: i32,
    pub level_limit: i32,
    pub is_cash: bool,
    pub bag_tab: BagTab,
    /// Only names a guild perk in its tooltip (`_TooltipItemID` in `guildrewardtable.dnt`); does nothing in a bag.
    pub guild_placeholder: bool,
    /// Listed in `instantitemtable.dnt`; the server removes it when the character logs in.
    pub removed_at_login: bool,
    pub overlap_count: i32,
    pub binding: ItemBinding,
    /// Full durability of weapons and armour; 0 for everything else.
    pub durability: i32,
    /// Key into `LoadedCatalog::potentials`; 0 when the item has no random option.
    pub potential_id: i32,
    pub icon_index: i32,
    pub need_job_class: String,
    /// Bitmask of base classes 1..=9 (bit `c` set => base class `c`); 0 means unrestricted (all classes).
    pub base_class_mask: u16,
    pub job_display: String,
    pub stats: Vec<(String, String)>,
    pub stats_summary: String,
    pub source_table: String,
    /// Earliest normalized listing date (`YYYY-MM-DD`) joined from `cashcommodity*.dnt` / `cashlimittable.dnt`.
    pub release_date: String,
    /// Optional limited-time sale window (`YYYY-MM-DD ~ YYYY-MM-DD`) from `cashlimittable.dnt`.
    pub limit_sale_window: String,
    pub cash_sn: i32,
    pub cash_price: i32,
    pub cash_on_sale: bool,
    pub cash_period: i32,
    pub cash_tag: String,
    pub cash_info: String,
}

#[derive(Debug, Clone)]
#[allow(dead_code)]
pub struct GameMonster {
    pub id: i32,
    pub name: String,
    pub name_lower: String,
    pub level: i32,
    pub hp: i32,
    pub atk_phys: i32,
    pub atk_magic: i32,
    pub def_phys: i32,
    pub def_magic: i32,
    pub custom_ai: String,
    pub source_table: String,
}

#[derive(Debug, Clone)]
#[allow(dead_code)]
pub struct GameMap {
    pub id: i32,
    pub name: String,
    pub name_lower: String,
    pub map_type: i32,
    pub map_sub_type: i32,
    pub tool_name: String,
}

#[derive(Debug, Clone)]
#[allow(dead_code)]
pub struct GameSkill {
    pub id: i32,
    pub name: String,
    pub name_lower: String,
    pub static_name: String,
    pub need_job: i32,
    pub job_display: String,
    pub max_level: i32,
    pub element: i32,
    pub source_table: String,
    pub icon: Option<IconId>,
}

#[derive(Debug, Clone)]
#[allow(dead_code)]
pub struct GameNpc {
    pub id: i32,
    pub name: String,
    pub name_lower: String,
    pub function_desc: String,
    pub talk_file: String,
    pub script_file: String,
}

impl GameNpc {
    /// Dialogue portrait; about half of the NPCs have one.
    pub fn icon(&self) -> IconId {
        IconId::Npc(self.talk_file.as_str().into())
    }
}

#[derive(Debug, Clone)]
#[allow(dead_code)]
pub struct GameJob {
    pub id: i32,
    pub name: String,
    pub name_lower: String,
    pub english_name: String,
    pub base_class: u8,
    pub job_tier: i32,
    pub parent_job: i32,
    pub service: bool,
    pub icon: Option<IconId>,
}

#[derive(Debug, Clone)]
#[allow(dead_code)]
pub struct GameTitle {
    pub id: i32,
    pub name: String,
    pub name_lower: String,
    pub level_limit: i32,
    pub description: String,
    pub stats: Vec<(String, String)>,
    pub stats_summary: String,
}

#[derive(Debug, Clone)]
#[allow(dead_code)]
pub struct GameQuest {
    pub id: i32,
    pub name: String,
    pub name_lower: String,
    pub level: i32,
    pub quest_type: i32,
    pub repeatable: bool,
    pub map_id: i32,
    pub talk_file: String,
}

#[derive(Debug, Clone)]
pub struct MailAttachment {
    pub item_id: i32,
    pub item_name: String,
    pub count: i16,
    pub enchant_level: u8,
    pub potential: u8,
    /// 1-based random option, 0 for none.
    pub option: u8,
    pub durability: i16,
    pub is_cash: bool,
    pub binding: ItemBinding,
    /// Most units one stack holds.
    pub max_count: i16,
}

#[derive(Debug, Clone, Default)]
#[allow(dead_code)]
pub struct TimedCashConfig {
    pub enabled: bool,
    pub interval_seconds: i32,
    pub cash_amount: i32,
    pub online_only: bool,
    pub last_run_at: String,
    pub updated_at: String,
    pub table_exists: bool,
}

#[derive(Debug, Clone)]
#[allow(dead_code)]
pub struct TimedCashLogRow {
    pub log_id: i64,
    pub run_at: String,
    pub interval_seconds: i32,
    pub cash_amount: i32,
    pub online_only: bool,
    pub accounts_rewarded: i32,
    pub total_cash_distributed: i64,
    pub note: String,
}

#[derive(Debug, Clone, Default)]
pub struct DashboardStats {
    pub total_accounts: i64,
    pub gm_accounts: i64,
    pub locked_accounts: i64,
    pub active_characters: i64,
    pub deleted_characters: i64,
    pub recent_mails_7d: i64,
    pub total_cash_circulation: i64,
}

#[derive(Debug, Clone)]
#[allow(dead_code)]
pub struct ServerPortStatus {
    pub id: String,
    pub name: String,
    pub role: String,
    pub host: String,
    pub port: u16,
    pub online: bool,
    pub latency_ms: Option<u64>,
}

#[derive(Debug, Clone)]
#[allow(dead_code)]
pub struct AuditLogEntry {
    pub timestamp: String,
    pub category: String,
    pub summary: String,
    pub success: bool,
}

impl AuditLogEntry {
    pub fn new(category: impl Into<String>, summary: impl Into<String>, success: bool) -> Self {
        Self {
            timestamp: Local::now().format("%H:%M:%S").to_string(),
            category: category.into(),
            summary: summary.into(),
            success,
        }
    }
}

pub fn account_level_label(code: u8) -> &'static str {
    match code {
        0 => "普通玩家",
        10 => "见习 GM (10)",
        15 => "实习 GM (15)",
        20 => "巡查 GM (20)",
        30 => "高级 GM (30)",
        99 => "QA 全权限 (99)",
        100 => "开发者 Dev (100)",
        110 => "DWC 赛事号",
        _ => "自定义权限",
    }
}

pub fn class_name(class_code: u8) -> &'static str {
    match class_code {
        1 => "战士",
        2 => "弓箭手",
        3 => "魔法师",
        4 => "牧师",
        5 => "学者",
        6 => "舞娘",
        7 => "刺客",
        8 => "萌骑士",
        9 => "兽娘",
        _ => "通用",
    }
}

pub fn rank_short(rank: i32) -> &'static str {
    match rank {
        0 => "普通",
        1 => "魔法",
        2 => "稀有",
        3 => "史诗",
        4 => "独特",
        5 => "传说",
        6 => "古代",
        _ => "其他",
    }
}

pub fn map_type_name(map_type: i32) -> &'static str {
    match map_type {
        1 => "主城",
        2 => "野外",
        3 => "副本/关卡",
        4 => "PVP 竞技场",
        5 => "农场",
        _ => "特殊区域",
    }
}

pub fn quest_type_name(qtype: i32) -> &'static str {
    match qtype {
        1 => "主线",
        2 => "支线",
        3 => "每日/活动",
        4 => "公会/深渊",
        _ => "其他",
    }
}

pub fn element_name(elem: i32) -> &'static str {
    match elem {
        0 => "火",
        1 => "水",
        2 => "光",
        3 => "暗",
        _ => "无",
    }
}

pub fn job_tier_name(tier: i32) -> &'static str {
    match tier {
        0 => "基础职业",
        1 => "一转职业",
        2 => "二转职业",
        _ => "扩展职业",
    }
}

/// Classifies any Cap 60 item accurately using `_Type`, `_IsCash`, joined `sub_slot`, and joined `glyph_type`.
pub fn classify_item(
    item_type: i32,
    is_cash: bool,
    sub_slot: Option<ItemSubSlot>,
    glyph_type: Option<i32>,
) -> ItemFineCategory {
    match item_type {
        0 => {
            if is_cash {
                ItemFineCategory::CashWeapon
            } else {
                ItemFineCategory::Weapon
            }
        }
        1 => {
            if is_cash {
                match sub_slot {
                    Some(ItemSubSlot::Wing) => ItemFineCategory::Wing,
                    Some(ItemSubSlot::Tail) => ItemFineCategory::Tail,
                    Some(ItemSubSlot::FaceDeco) => ItemFineCategory::FaceDeco,
                    Some(ItemSubSlot::Fairy) => ItemFineCategory::Fairy,
                    _ => ItemFineCategory::CashCostume,
                }
            } else {
                match sub_slot {
                    Some(ItemSubSlot::Necklace | ItemSubSlot::Earring | ItemSubSlot::Ring) => {
                        ItemFineCategory::Accessory
                    }
                    _ => ItemFineCategory::Armor,
                }
            }
        }
        128 => ItemFineCategory::Accessory,
        138 => ItemFineCategory::CashCostume,
        5 | 38 | 82 | 85 | 124 => match glyph_type {
            Some(3) => ItemFineCategory::GlyphSpecial,
            Some(2) => ItemFineCategory::GlyphSkill,
            Some(1 | 4 | 5) => ItemFineCategory::GlyphEnchant,
            _ => {
                if item_type == 38 {
                    ItemFineCategory::GlyphSkill
                } else {
                    ItemFineCategory::GlyphEnchant
                }
            }
        },
        132 | 133 => ItemFineCategory::Talisman,
        4 | 43 | 67 | 103 => ItemFineCategory::JewelPotential,
        90 => ItemFineCategory::Source,
        44 | 45 | 48 | 62 | 97 => ItemFineCategory::Mount,
        34 | 35 | 36 | 37 | 78 | 80 | 81 | 88 | 91 | 92 | 93 | 104 => ItemFineCategory::Pet,
        51 | 84 => ItemFineCategory::TitleItem,
        10 => ItemFineCategory::SkillBook,
        49 | 100 | 101 => ItemFineCategory::CouponToken,
        11 | 12 | 27 | 58 | 70 | 75 => ItemFineCategory::EnhanceSeal,
        8 | 28 | 32 | 46 | 102 | 109 | 110 | 112 | 122 => ItemFineCategory::BoxGacha,
        39 | 73 | 99 | 106 | 113 | 141 => ItemFineCategory::CubeMix,
        6 | 13 | 22 | 24 | 25 | 63 | 83 | 86 | 87 | 105 | 111 | 114 | 117 | 118 | 121 | 123
        | 125 | 130 | 131 => ItemFineCategory::BuffConsumable,
        9 | 14 | 15 | 16 | 17 | 18 | 19 | 20 | 21 | 23 | 26 | 29 | 30 | 31 | 33 | 40 | 41 | 42
        | 47 | 53 | 59 | 61 | 68 | 69 | 71 | 72 | 74 | 77 | 79 | 89 | 94 | 98 | 108 | 115 | 116
        | 119 | 120 | 129 | 134 | 135 | 137 => ItemFineCategory::UtilityExpand,
        7 | 95 | 96 | 126 | 127 => ItemFineCategory::QuestTicket,
        50 | 52 | 54 | 55 | 56 | 57 | 60 | 64 | 65 | 66 | 76 => ItemFineCategory::FarmCookFish,
        _ => ItemFineCategory::MaterialEtc,
    }
}

pub fn format_copper(copper: i64) -> String {
    let neg = copper < 0;
    let abs = copper.unsigned_abs();
    let gold = abs / 10_000;
    let silver = (abs % 10_000) / 100;
    let cop = abs % 100;
    let prefix = if neg { "-" } else { "" };
    if gold > 0 {
        format!("{}{}金 {}银 {}铜", prefix, gold, silver, cop)
    } else if silver > 0 {
        format!("{}{}银 {}铜", prefix, silver, cop)
    } else {
        format!("{}{}铜", prefix, cop)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn bag_tab_follows_server_order() {
        assert_eq!(BagTab::resolve(7, false, None), BagTab::Quest);
        assert_eq!(BagTab::resolve(7, true, Some(1)), BagTab::Quest);
        assert_eq!(BagTab::resolve(2, false, Some(2)), BagTab::Normal);
        assert_eq!(
            BagTab::resolve(2, true, Some(2)),
            BagTab::Cash(CashTab::Consumable)
        );
        assert_eq!(BagTab::resolve(999, true, None), BagTab::Cash(CashTab::Etc));
        assert_eq!(BagTab::resolve(35, true, None), BagTab::Companion);
        assert_eq!(BagTab::resolve(44, true, Some(4)), BagTab::Companion);
        // Vehicle and pet parts are ordinary cash items.
        assert_eq!(BagTab::resolve(45, true, None), BagTab::Cash(CashTab::Etc));
    }

    #[test]
    fn binding_follows_the_server_rules() {
        let get = |cash, reversion, sealed| {
            let b = ItemBinding::resolve(cash, reversion, sealed, 7, 5);
            (b.bound, b.seal_count)
        };
        for reversion in 0..=3 {
            assert_eq!(get(true, reversion, false), (true, 5));
        }
        assert_eq!(get(false, 1, false), (true, 7));
        assert_eq!(get(false, 1, true), (false, 7));
        // Only items that bind carry a seal count, or they would not stack with looted ones.
        assert_eq!(get(false, 0, true), (false, 0));
        assert_eq!(get(false, 2, false), (false, 0));
    }

    fn item(id: i32, bag_tab: BagTab) -> GameItem {
        GameItem {
            id,
            name: String::new(),
            name_lower: String::new(),
            description: String::new(),
            desc_lower: String::new(),
            item_type: 0,
            fine_category: ItemFineCategory::MaterialEtc,
            sub_slot: None,
            rank: 0,
            level_limit: 1,
            is_cash: matches!(bag_tab, BagTab::Cash(_) | BagTab::Companion),
            bag_tab,
            guild_placeholder: false,
            removed_at_login: false,
            overlap_count: 1,
            binding: ItemBinding::resolve(false, 0, false, 0, 0),
            durability: 0,
            potential_id: 0,
            icon_index: 0,
            need_job_class: String::new(),
            base_class_mask: 0,
            job_display: String::new(),
            stats: Vec::new(),
            stats_summary: String::new(),
            source_table: String::new(),
            release_date: String::new(),
            limit_sale_window: String::new(),
            cash_sn: 0,
            cash_price: 0,
            cash_on_sale: false,
            cash_period: 0,
            cash_tag: String::new(),
            cash_info: String::new(),
        }
    }

    #[test]
    fn makeitem_puts_days_in_the_sixth_position() {
        let args = MakeItemArgs {
            count: 1,
            enchant: 6,
            potential: 2,
            option: 3,
            cash_days: 7,
        };
        let cash = item(100, BagTab::Cash(CashTab::Costume));
        assert_eq!(makeitem_command(&cash, args), "/makeitem 100 1 0 0 0 7");
        assert_eq!(
            makeitem_command(&item(101, BagTab::Companion), args),
            "/makeitem 101 1 0 0 0 7"
        );
        assert_eq!(
            makeitem_command(&item(102, BagTab::Normal), args),
            "/makeitem 102 1 6 2 3"
        );
        assert_eq!(
            makeitem_command(&item(103, BagTab::Quest), args),
            "/makeitem 103 1"
        );
        assert_eq!(
            makeitem_command(
                &cash,
                MakeItemArgs {
                    count: 0,
                    cash_days: -5,
                    ..args
                }
            ),
            "/makeitem 100 1 0 0 0 0"
        );
    }

    #[test]
    fn formats_copper_correctly() {
        assert_eq!(format_copper(0), "0铜");
        assert_eq!(format_copper(250), "2银 50铜");
        assert_eq!(format_copper(123_456), "12金 34银 56铜");
        assert_eq!(format_copper(-10_005), "-1金 0银 5铜");
    }

    #[test]
    fn classifies_wings_tails_decals_and_fairies_precisely() {
        assert_eq!(
            classify_item(1, true, ItemSubSlot::from_cash_parts(9), None),
            ItemFineCategory::Wing
        );
        assert_eq!(
            classify_item(1, true, ItemSubSlot::from_cash_parts(10), None),
            ItemFineCategory::Tail
        );
        assert_eq!(
            classify_item(1, true, ItemSubSlot::from_cash_parts(11), None),
            ItemFineCategory::FaceDeco
        );
        assert_eq!(
            classify_item(1, true, ItemSubSlot::from_cash_parts(12), None),
            ItemFineCategory::Fairy
        );
        assert!(ItemFineCategory::ThreePieceSet.matches(ItemFineCategory::Wing));
        assert!(ItemFineCategory::ThreePieceSet.matches(ItemFineCategory::Tail));
        assert!(ItemFineCategory::ThreePieceSet.matches(ItemFineCategory::FaceDeco));
        assert!(!ItemFineCategory::ThreePieceSet.matches(ItemFineCategory::Fairy));
    }
}
