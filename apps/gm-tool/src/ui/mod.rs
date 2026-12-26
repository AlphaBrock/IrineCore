mod accounts;
mod catalog;
mod char_picker;
mod characters;
mod cmd_studio;
mod dashboard;
mod gear_guide;
mod kit;
mod mail;
mod maps;
mod quests;
mod settings;
mod sql_console;
mod timed_cash;

use crate::RefreshAll;
use crate::commands::GM_COMMANDS;
use crate::config::{AppConfig, ServiceEndpoint};
use crate::db;
use crate::dnt::{self, LoadedCatalog};
use crate::game_files::{self, GameData, PickedDir};
use crate::icons::{IconId, IconIndex, IconLookup, IconStore, Sheet};
use crate::models::{
    AccountRow, AuditLogEntry, BagTab, CharacterRef, CharacterRow, DashboardStats, GameItem,
    ItemFineCategory, ItemSubSlot, MailAttachment, MakeItemArgs, ServerPortStatus, TimedCashConfig,
    TimedCashLogRow,
};
use crate::platform;
use crate::theme::{self, Palette};
use char_picker::PickerSlot;
use gpui_kit::assets::IconName as LucideIcon;
use gpui_kit::component::{
    ActiveTheme, Icon, IndexPath, VirtualListScrollHandle, WindowExt,
    button::{Button, ButtonVariants},
    h_flex,
    input::{InputEvent, InputState, TextareaState},
    notification::Notification,
    select::{SearchableVec, Select, SelectEvent, SelectItem, SelectState},
    separator::Separator,
    v_flex,
};
use gpui_kit::prelude::FluentBuilder as _;
use gpui_kit::*;
use std::cell::RefCell;
use std::rc::Rc;
use std::sync::Arc;

pub(crate) trait FontWeightExt: Styled + Sized {
    fn font_medium(self) -> Self {
        self.font_weight(FontWeight::MEDIUM)
    }

    fn font_semibold(self) -> Self {
        self.font_weight(FontWeight::SEMIBOLD)
    }
}

impl<T: Styled> FontWeightExt for T {}

/// Generic labeled option for searchable `Select` dropdowns.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct FilterOption {
    pub value: String,
    pub label: SharedString,
}

impl FilterOption {
    pub fn new(value: impl Into<String>, label: impl Into<SharedString>) -> Self {
        Self {
            value: value.into(),
            label: label.into(),
        }
    }
}

impl SelectItem for FilterOption {
    type Value = String;

    fn title(&self) -> SharedString {
        self.label.clone()
    }

    fn value(&self) -> &Self::Value {
        &self.value
    }
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum NavPage {
    Dashboard,
    Catalog,
    GearGuide,
    Maps,
    Quests,
    Mail,
    Accounts,
    Characters,
    TimedCash,
    CommandStudio,
    Sql,
    Settings,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum CatalogTab {
    Items,
    Monsters,
    Maps,
    Skills,
    Npcs,
    Jobs,
    Titles,
    Quests,
}

impl CatalogTab {
    pub const ALL: &'static [CatalogTab] = &[
        Self::Items,
        Self::Monsters,
        Self::Maps,
        Self::Skills,
        Self::Npcs,
        Self::Jobs,
        Self::Titles,
        Self::Quests,
    ];

    pub fn index(self) -> usize {
        match self {
            Self::Items => 0,
            Self::Monsters => 1,
            Self::Maps => 2,
            Self::Skills => 3,
            Self::Npcs => 4,
            Self::Jobs => 5,
            Self::Titles => 6,
            Self::Quests => 7,
        }
    }

    pub fn from_index(ix: usize) -> Self {
        Self::ALL.get(ix).copied().unwrap_or(Self::Items)
    }

    pub fn label(self) -> &'static str {
        match self {
            Self::Items => "物品",
            Self::Monsters => "怪物",
            Self::Maps => "地图",
            Self::Skills => "技能",
            Self::Npcs => "NPC",
            Self::Jobs => "职业",
            Self::Titles => "称号",
            Self::Quests => "任务",
        }
    }
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum SettingsTab {
    Connection,
    Endpoints,
    Resources,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum AccountFilter {
    All,
    GmOnly,
    LockedOnly,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub enum DbStatus {
    Connecting,
    Connected { latency_ms: u64, version: String },
    Disconnected(String),
}

pub struct GmStudioApp {
    pub config: AppConfig,
    pub active_page: NavPage,
    pub dark_mode: bool,
    pub glass_mode: bool,

    // Connection & global state
    pub db_status: DbStatus,
    pub busy_task: Option<String>,
    pub audit_logs: Vec<AuditLogEntry>,
    pub profile_select: Entity<SelectState<SearchableVec<FilterOption>>>,

    // Dashboard
    pub dashboard_stats: DashboardStats,
    pub port_statuses: Vec<ServerPortStatus>,

    // Accounts
    pub accounts: Vec<AccountRow>,
    pub selected_account_id: Option<i32>,
    pub account_filter: AccountFilter,
    pub show_create_account: bool,
    pub acc_search_input: Entity<InputState>,
    pub new_acc_name_input: Entity<InputState>,
    pub new_acc_pass_input: Entity<InputState>,
    pub new_acc_level: u8,
    pub cash_amount_input: Entity<InputState>,
    pub petal_amount_input: Entity<InputState>,

    // Characters
    pub characters: Vec<CharacterRow>,
    pub selected_character_id: Option<i64>,
    pub show_deleted_chars: bool,
    pub char_search_input: Entity<InputState>,
    pub edit_char_level_input: Entity<InputState>,
    pub edit_char_gold_input: Entity<InputState>,
    pub edit_char_ftg_input: Entity<InputState>,
    pub edit_char_rebirth_input: Entity<InputState>,
    pub edit_char_sp_input: Entity<InputState>,

    // Full GameRes Catalog & TOM-style Query Explorer
    pub catalog: LoadedCatalog,
    pub catalog_tab: CatalogTab,
    pub catalog_loading: bool,
    pub catalog_meta: String,
    pub filtered_indices: Vec<usize>,
    pub catalog_row_sizes: Rc<Vec<Size<Pixels>>>,
    pub catalog_scroll_handle: VirtualListScrollHandle,
    pub selected_entity_idx: Option<usize>,
    pub guide_view: gear_guide::GuideView,
    pub map_view: maps::MapView,
    pub map_search_input: Entity<InputState>,
    pub quest_view: quests::QuestView,
    pub quest_search_input: Entity<InputState>,
    /// Item icons from the client archives; filled lazily while rows are painted.
    pub icons: RefCell<IconStore>,
    pub icon_meta: String,
    /// Smooth and hard-edged enlargements shown by the icon viewer, released when it opens again.
    pub sql: sql_console::SqlConsole,
    pub zoomed_icon: Vec<Arc<RenderImage>>,
    pub zoom_sharp: bool,

    // Multi-facet filter controls
    pub q_name_input: Entity<InputState>,
    pub q_lv_min_input: Entity<InputState>,
    pub q_lv_max_input: Entity<InputState>,
    pub q_job_select: Entity<SelectState<SearchableVec<FilterOption>>>,
    pub q_cat_select: Entity<SelectState<SearchableVec<FilterOption>>>,
    pub q_slot_select: Entity<SelectState<SearchableVec<FilterOption>>>,
    pub q_rank_select: Entity<SelectState<SearchableVec<FilterOption>>>,
    pub q_source_select: Entity<SelectState<SearchableVec<FilterOption>>>,
    pub q_table_select: Entity<SelectState<SearchableVec<FilterOption>>>,
    pub q_date_select: Entity<SelectState<SearchableVec<FilterOption>>>,
    pub q_sort_select: Entity<SelectState<SearchableVec<FilterOption>>>,
    pub q_map_type_select: Entity<SelectState<SearchableVec<FilterOption>>>,

    // Active filter values
    pub f_job: i32, // -1 = any, 0 = all-class, 1..9 = base class
    pub f_cat: ItemFineCategory,
    pub f_slot: ItemSubSlot,
    pub f_rank: Option<i32>,
    pub f_cash_mode: i32,      // 0 = any, 1 = normal only, 2 = cash only
    pub f_table: String,       // "" = any
    pub f_date_filter: String, // "" | "dated" | "onsale" | "limited" | "YYYY"
    pub f_sort: i32,           // 0=id, 1=date desc, 2=date asc, 3=lv desc, 4=price desc
    pub f_map_type: Option<i32>,

    pub show_filters: bool,
    /// Tooltip-only guild perk items stay out of the list unless this is on.
    pub show_guild_placeholders: bool,
    /// How many of them match the current filters but are left out.
    pub hidden_placeholders: usize,

    // Fields of the "give" block in the item detail panel
    pub mk_count_input: Entity<InputState>,
    pub mk_enchant_input: Entity<InputState>,
    pub mk_pot_input: Entity<InputState>,
    pub mk_opt_input: Entity<InputState>,
    pub mk_days_input: Entity<InputState>,
    pub mk_mob_count_input: Entity<InputState>,
    pub show_more_params: bool,
    pub show_item_more: bool,

    // System mail
    pub mail_broadcast_mode: bool,
    /// Every character that can be picked, latest login first.
    pub people: Vec<CharacterRef>,
    people_loading: bool,
    mail_picker: char_picker::CharPicker,
    cmd_picker: char_picker::CharPicker,
    pub mail_sender_input: Entity<InputState>,
    pub mail_subject_input: Entity<InputState>,
    pub mail_content_input: Entity<TextareaState>,
    pub mail_gold_input: Entity<InputState>,
    pub mail_attachments: Vec<MailAttachment>,
    pub mail_item_input: Entity<InputState>,
    pub mail_item_hits: Vec<usize>,

    // Timed Cash Reward
    pub timed_cash_cfg: TimedCashConfig,
    pub timed_cash_logs: Vec<TimedCashLogRow>,
    pub tc_enabled: bool,
    pub tc_online_only: bool,
    pub tc_hours_input: Entity<InputState>,
    pub tc_seconds_input: Entity<InputState>,
    pub tc_amount_input: Entity<InputState>,

    // Command Studio
    pub cmd_search_input: Entity<InputState>,
    pub cmd_category_filter: Option<&'static str>,
    pub selected_cmd_id: &'static str,
    pub cmd_arg_inputs: Vec<Entity<InputState>>,

    // Settings & Custom Server Port Manager
    pub settings_tab: SettingsTab,
    pub cfg_profile_name_input: Entity<InputState>,
    pub cfg_db_host_input: Entity<InputState>,
    pub cfg_db_port_input: Entity<InputState>,
    pub cfg_db_user_input: Entity<InputState>,
    pub cfg_db_pass_input: Entity<InputState>,
    pub cfg_server_host_input: Entity<InputState>,
    pub cfg_db_membership_input: Entity<InputState>,
    pub cfg_db_world_input: Entity<InputState>,
    pub cfg_db_serverlog_input: Entity<InputState>,
    pub cfg_db_gsm_input: Entity<InputState>,
    pub cfg_db_staging_input: Entity<InputState>,
    pub cfg_gameres_input: Entity<InputState>,
    pub cfg_client_input: Entity<InputState>,
    pub cfg_sender_input: Entity<InputState>,
    pub cfg_trust_cert: bool,
    pub show_db_names: bool,

    // Endpoint inline editor
    pub selected_endpoint_id: Option<String>,
    pub ep_name_input: Entity<InputState>,
    pub ep_role_input: Entity<InputState>,
    pub ep_host_input: Entity<InputState>,
    pub ep_port_input: Entity<InputState>,

    _subscriptions: Vec<Subscription>,
}

fn job_filter_options() -> Vec<FilterOption> {
    vec![
        FilterOption::new("-1", "不限职业"),
        FilterOption::new("0", "全职业通用"),
        FilterOption::new("1", "战士系 (剑圣/战神)"),
        FilterOption::new("2", "弓箭手系 (箭神/游侠)"),
        FilterOption::new("3", "魔法师系 (元素/魔导)"),
        FilterOption::new("4", "牧师系 (贤者/祭司)"),
        FilterOption::new("5", "学者系 (工程/炼金)"),
        FilterOption::new("6", "舞娘系 (呐喊/舞者)"),
        FilterOption::new("7", "刺客系"),
    ]
}

fn category_filter_options() -> Vec<FilterOption> {
    ItemFineCategory::FILTER_OPTIONS
        .iter()
        .enumerate()
        .map(|(i, cat)| FilterOption::new(i.to_string(), cat.label()))
        .collect()
}

fn slot_filter_options() -> Vec<FilterOption> {
    ItemSubSlot::FILTER_OPTIONS
        .iter()
        .enumerate()
        .map(|(i, slot)| FilterOption::new(i.to_string(), slot.label()))
        .collect()
}

fn rank_filter_options() -> Vec<FilterOption> {
    vec![
        FilterOption::new("-1", "全部品质"),
        FilterOption::new("0", "D · 普通"),
        FilterOption::new("1", "C · 魔法"),
        FilterOption::new("2", "B · 稀有"),
        FilterOption::new("3", "A · 史诗"),
        FilterOption::new("4", "S · 独特"),
        FilterOption::new("5", "L · 传说"),
        FilterOption::new("6", "古代"),
    ]
}

fn source_filter_options() -> Vec<FilterOption> {
    vec![
        FilterOption::new("0", "全部来源"),
        FilterOption::new("1", "仅游戏常规"),
        FilterOption::new("2", "仅点券商城"),
    ]
}

fn date_filter_options(years: &[String]) -> Vec<FilterOption> {
    let mut opts = vec![
        FilterOption::new("", "全部上架时间"),
        FilterOption::new("dated", "有上架日期"),
        FilterOption::new("onsale", "商城在售"),
        FilterOption::new("limited", "限时上架"),
    ];
    for y in years {
        opts.push(FilterOption::new(y.clone(), format!("{} 年上架", y)));
    }
    opts
}

fn sort_filter_options() -> Vec<FilterOption> {
    vec![
        FilterOption::new("0", "排序: ID 升序"),
        FilterOption::new("1", "排序: 上架最新"),
        FilterOption::new("2", "排序: 上架最早"),
        FilterOption::new("3", "排序: 等级最高"),
        FilterOption::new("4", "排序: 售价最高"),
    ]
}

fn map_type_filter_options() -> Vec<FilterOption> {
    vec![
        FilterOption::new("-1", "全部地图类型"),
        FilterOption::new("1", "主城 (Town)"),
        FilterOption::new("2", "野外 (World)"),
        FilterOption::new("3", "副本/关卡 (Dungeon)"),
        FilterOption::new("4", "PVP 竞技场"),
        FilterOption::new("5", "农场"),
    ]
}

fn profile_options(cfg: &AppConfig) -> (Vec<FilterOption>, Option<IndexPath>) {
    let opts: Vec<FilterOption> = cfg
        .profiles
        .iter()
        .map(|p| FilterOption::new(p.id.clone(), p.name.clone()))
        .collect();
    let idx = cfg
        .profiles
        .iter()
        .position(|p| p.id == cfg.active_profile_id)
        .map(|r| IndexPath::default().row(r));
    (opts, idx)
}

impl GmStudioApp {
    pub fn new(config: AppConfig, window: &mut Window, cx: &mut Context<Self>) -> Self {
        let prof = config.active_profile().clone();
        let (prof_opts, prof_idx) = profile_options(&config);
        let profile_select = cx.new(|cx| {
            SelectState::new(SearchableVec::new(prof_opts), prof_idx, window, cx).searchable(true)
        });

        let acc_search_input =
            cx.new(|cx| InputState::new(window, cx).placeholder("输入账号名或编号，按回车搜索"));
        let new_acc_name_input =
            cx.new(|cx| InputState::new(window, cx).placeholder("例如 player01"));
        let new_acc_pass_input = cx.new(|cx| {
            InputState::new(window, cx)
                .placeholder("最多 12 位英文或数字")
                .masked(true)
        });
        let char_search_input = cx.new(|cx| {
            InputState::new(window, cx).placeholder("输入角色名、账号名或编号，按回车搜索")
        });
        // Catalog filter inputs & selects
        let q_name_input = cx.new(|cx| InputState::new(window, cx).placeholder("输入名称或 ID"));
        let q_lv_min_input = cx.new(|cx| InputState::new(window, cx).placeholder("最低"));
        let q_lv_max_input = cx.new(|cx| InputState::new(window, cx).placeholder("最高"));

        let q_job_select = cx.new(|cx| {
            SelectState::new(
                SearchableVec::new(job_filter_options()),
                Some(IndexPath::default().row(0)),
                window,
                cx,
            )
            .searchable(true)
        });
        let q_cat_select = cx.new(|cx| {
            SelectState::new(
                SearchableVec::new(category_filter_options()),
                Some(IndexPath::default().row(0)),
                window,
                cx,
            )
            .searchable(true)
        });
        let q_slot_select = cx.new(|cx| {
            SelectState::new(
                SearchableVec::new(slot_filter_options()),
                Some(IndexPath::default().row(0)),
                window,
                cx,
            )
            .searchable(true)
        });
        let q_rank_select = cx.new(|cx| {
            SelectState::new(
                SearchableVec::new(rank_filter_options()),
                Some(IndexPath::default().row(0)),
                window,
                cx,
            )
        });
        let q_source_select = cx.new(|cx| {
            SelectState::new(
                SearchableVec::new(source_filter_options()),
                Some(IndexPath::default().row(0)),
                window,
                cx,
            )
        });
        let q_table_select = cx.new(|cx| {
            SelectState::new(
                SearchableVec::new(vec![FilterOption::new("", "全部所在表")]),
                Some(IndexPath::default().row(0)),
                window,
                cx,
            )
            .searchable(true)
        });
        let q_date_select = cx.new(|cx| {
            SelectState::new(
                SearchableVec::new(date_filter_options(&[])),
                Some(IndexPath::default().row(0)),
                window,
                cx,
            )
        });
        let q_sort_select = cx.new(|cx| {
            SelectState::new(
                SearchableVec::new(sort_filter_options()),
                Some(IndexPath::default().row(0)),
                window,
                cx,
            )
        });
        let q_map_type_select = cx.new(|cx| {
            SelectState::new(
                SearchableVec::new(map_type_filter_options()),
                Some(IndexPath::default().row(0)),
                window,
                cx,
            )
        });

        let number_input = |value: i64,
                            min: f64,
                            max: f64,
                            step: f64,
                            window: &mut Window,
                            cx: &mut Context<Self>| {
            cx.new(|cx| {
                InputState::new(window, cx)
                    .default_value(value.to_string())
                    .min(min)
                    .max(max)
                    .step(step)
            })
        };
        let mk_count_input = number_input(1, 1., 9_999., 1., window, cx);
        let mk_enchant_input = number_input(0, 0., 15., 1., window, cx);
        let mk_pot_input = number_input(0, 0., 255., 1., window, cx);
        let mk_opt_input = number_input(0, 0., 255., 1., window, cx);
        let mk_days_input = number_input(0, 0., 3_650., 1., window, cx);
        let mk_mob_count_input = number_input(1, 1., 100., 1., window, cx);
        let cash_amount_input = number_input(10_000, 1., 100_000_000., 1_000., window, cx);
        let petal_amount_input = number_input(5_000, 1., 100_000_000., 1_000., window, cx);
        let edit_char_level_input = number_input(1, 1., 60., 1., window, cx);
        let edit_char_gold_input = number_input(0, 0., 10_000_000., 1_000., window, cx);
        let edit_char_ftg_input = number_input(0, 0., 32_767., 100., window, cx);
        let edit_char_rebirth_input = number_input(0, 0., 255., 1., window, cx);
        let edit_char_sp_input = number_input(0, 0., 32_767., 10., window, cx);

        let mail_sender_input = cx.new(|cx| {
            InputState::new(window, cx)
                .placeholder("发件人名称")
                .default_value(&prof.mail_sender)
        });
        let mail_subject_input = cx.new(|cx| {
            InputState::new(window, cx)
                .placeholder("邮件标题")
                .default_value("GM 福利发放")
        });
        let mail_content_input = cx.new(|cx| {
            TextareaState::new(window, cx)
                .placeholder("邮件正文内容")
                .default_value("请查收 GM 发放的附件道具与金币，祝游戏愉快！")
        });
        let mail_gold_input = number_input(0, 0., 1_000_000., 100., window, cx);
        let mail_item_input =
            cx.new(|cx| InputState::new(window, cx).placeholder("输入物品名称或 ID，添加附件"));

        let tc_hours_input = number_input(1, 0., 720., 1., window, cx);
        let tc_seconds_input = number_input(0, 0., 3_599., 1., window, cx);
        let tc_amount_input = number_input(1_000, 1., 10_000_000., 100., window, cx);

        let cmd_search_input = cx
            .new(|cx| InputState::new(window, cx).placeholder("想做什么？例如：等级、传送、公告"));
        let cmd_arg_inputs: Vec<Entity<InputState>> = (0..cmd_studio::MAX_ARGS)
            .map(|_| cx.new(|cx| InputState::new(window, cx)))
            .collect();

        // Settings inputs
        let cfg_profile_name_input =
            cx.new(|cx| InputState::new(window, cx).default_value(&prof.name));
        let cfg_db_host_input =
            cx.new(|cx| InputState::new(window, cx).default_value(&prof.db_host));
        let cfg_db_port_input =
            cx.new(|cx| InputState::new(window, cx).default_value(prof.db_port.to_string()));
        let cfg_db_user_input =
            cx.new(|cx| InputState::new(window, cx).default_value(&prof.db_user));
        let cfg_db_pass_input = cx.new(|cx| {
            InputState::new(window, cx)
                .default_value(&prof.db_password)
                .masked(true)
        });
        let cfg_server_host_input = cx.new(|cx| {
            InputState::new(window, cx)
                .placeholder("留空则沿用数据库主机")
                .default_value(&prof.server_host)
        });
        let cfg_db_membership_input =
            cx.new(|cx| InputState::new(window, cx).default_value(&prof.db_membership));
        let cfg_db_world_input =
            cx.new(|cx| InputState::new(window, cx).default_value(&prof.db_world));
        let cfg_db_serverlog_input =
            cx.new(|cx| InputState::new(window, cx).default_value(&prof.db_serverlog));
        let cfg_db_gsm_input = cx.new(|cx| InputState::new(window, cx).default_value(&prof.db_gsm));
        let cfg_db_staging_input =
            cx.new(|cx| InputState::new(window, cx).default_value(&prof.db_staging));
        let cfg_gameres_input = cx.new(|cx| {
            InputState::new(window, cx)
                .placeholder("留空自动查找")
                .default_value(&config.gameres_path)
        });
        let cfg_client_input = cx.new(|cx| {
            InputState::new(window, cx)
                .placeholder("留空自动查找")
                .default_value(&config.client_path)
        });
        let cfg_sender_input =
            cx.new(|cx| InputState::new(window, cx).default_value(&prof.mail_sender));

        let first_ep = prof.endpoints.first().cloned();
        let selected_endpoint_id = None;
        let ep_name_input = cx.new(|cx| {
            InputState::new(window, cx)
                .placeholder("服务名称，如 DNLoginServer64")
                .default_value(first_ep.as_ref().map(|e| e.name.as_str()).unwrap_or(""))
        });
        let ep_role_input = cx.new(|cx| {
            InputState::new(window, cx)
                .placeholder("用途说明")
                .default_value(first_ep.as_ref().map(|e| e.role.as_str()).unwrap_or(""))
        });
        let ep_host_input = cx.new(|cx| {
            InputState::new(window, cx)
                .placeholder("留空则继承游戏服默认主机")
                .default_value(first_ep.as_ref().map(|e| e.host.as_str()).unwrap_or(""))
        });
        let ep_port_input = cx.new(|cx| {
            InputState::new(window, cx)
                .placeholder("端口号 1~65535")
                .default_value(
                    first_ep
                        .as_ref()
                        .map(|e| e.port.to_string())
                        .unwrap_or_else(|| "14300".to_string()),
                )
        });

        let map_search_input =
            cx.new(|cx| InputState::new(window, cx).placeholder("搜索副本、巢穴、区域"));

        let quest_search_input =
            cx.new(|cx| InputState::new(window, cx).placeholder("搜索任务、NPC、地点"));

        let mut subscriptions = Vec::new();

        for input in [&map_search_input, &quest_search_input] {
            subscriptions.push(cx.subscribe_in(
                input,
                window,
                |_, _, ev: &InputEvent, _, cx| {
                    if matches!(ev, InputEvent::Change) {
                        cx.notify();
                    }
                },
            ));
        }

        // Top bar server profile switcher
        subscriptions.push(cx.subscribe_in(
            &profile_select,
            window,
            |this, _, ev: &SelectEvent<SearchableVec<FilterOption>>, window, cx| {
                if let SelectEvent::Confirm(Some(prof_id)) = ev {
                    this.switch_profile(prof_id, window, cx);
                }
            },
        ));

        // Live catalog filter inputs
        for input in [&q_name_input, &q_lv_min_input, &q_lv_max_input] {
            subscriptions.push(cx.subscribe_in(
                input,
                window,
                |this, _, ev: &InputEvent, _, cx| {
                    if matches!(ev, InputEvent::Change) {
                        this.rebuild_catalog_filter(cx);
                    }
                },
            ));
        }

        // `/makeitem` builder inputs trigger live preview refresh
        for input in [
            &mk_count_input,
            &mk_enchant_input,
            &mk_pot_input,
            &mk_opt_input,
            &mk_days_input,
            &mk_mob_count_input,
        ] {
            subscriptions.push(
                cx.subscribe_in(input, window, |_, _, ev: &InputEvent, _, cx| {
                    if matches!(ev, InputEvent::Change) {
                        cx.notify();
                    }
                }),
            );
        }

        // Multi-facet Select dropdown subscriptions
        subscriptions.push(cx.subscribe_in(
            &q_job_select,
            window,
            |this, _, ev: &SelectEvent<SearchableVec<FilterOption>>, _, cx| {
                if let SelectEvent::Confirm(Some(v)) = ev {
                    this.f_job = v.parse::<i32>().unwrap_or(-1);
                    this.rebuild_catalog_filter(cx);
                }
            },
        ));
        subscriptions.push(cx.subscribe_in(
            &q_cat_select,
            window,
            |this, _, ev: &SelectEvent<SearchableVec<FilterOption>>, _, cx| {
                if let SelectEvent::Confirm(Some(v)) = ev {
                    let ix = v.parse::<usize>().unwrap_or(0);
                    this.f_cat = ItemFineCategory::FILTER_OPTIONS
                        .get(ix)
                        .copied()
                        .unwrap_or(ItemFineCategory::All);
                    this.rebuild_catalog_filter(cx);
                }
            },
        ));
        subscriptions.push(cx.subscribe_in(
            &q_slot_select,
            window,
            |this, _, ev: &SelectEvent<SearchableVec<FilterOption>>, _, cx| {
                if let SelectEvent::Confirm(Some(v)) = ev {
                    let ix = v.parse::<usize>().unwrap_or(0);
                    this.f_slot = ItemSubSlot::FILTER_OPTIONS
                        .get(ix)
                        .copied()
                        .unwrap_or(ItemSubSlot::Any);
                    this.rebuild_catalog_filter(cx);
                }
            },
        ));
        subscriptions.push(cx.subscribe_in(
            &q_rank_select,
            window,
            |this, _, ev: &SelectEvent<SearchableVec<FilterOption>>, _, cx| {
                if let SelectEvent::Confirm(Some(v)) = ev {
                    let rv = v.parse::<i32>().unwrap_or(-1);
                    this.f_rank = if rv < 0 { None } else { Some(rv) };
                    this.rebuild_catalog_filter(cx);
                }
            },
        ));
        subscriptions.push(cx.subscribe_in(
            &q_source_select,
            window,
            |this, _, ev: &SelectEvent<SearchableVec<FilterOption>>, _, cx| {
                if let SelectEvent::Confirm(Some(v)) = ev {
                    this.f_cash_mode = v.parse::<i32>().unwrap_or(0);
                    this.rebuild_catalog_filter(cx);
                }
            },
        ));
        subscriptions.push(cx.subscribe_in(
            &q_table_select,
            window,
            |this, _, ev: &SelectEvent<SearchableVec<FilterOption>>, _, cx| {
                if let SelectEvent::Confirm(Some(v)) = ev {
                    this.f_table = v.clone();
                    this.rebuild_catalog_filter(cx);
                }
            },
        ));
        subscriptions.push(cx.subscribe_in(
            &q_date_select,
            window,
            |this, _, ev: &SelectEvent<SearchableVec<FilterOption>>, _, cx| {
                if let SelectEvent::Confirm(Some(v)) = ev {
                    this.f_date_filter = v.clone();
                    this.rebuild_catalog_filter(cx);
                }
            },
        ));
        subscriptions.push(cx.subscribe_in(
            &q_sort_select,
            window,
            |this, _, ev: &SelectEvent<SearchableVec<FilterOption>>, _, cx| {
                if let SelectEvent::Confirm(Some(v)) = ev {
                    this.f_sort = v.parse::<i32>().unwrap_or(0);
                    this.rebuild_catalog_filter(cx);
                }
            },
        ));
        subscriptions.push(cx.subscribe_in(
            &q_map_type_select,
            window,
            |this, _, ev: &SelectEvent<SearchableVec<FilterOption>>, _, cx| {
                if let SelectEvent::Confirm(Some(v)) = ev {
                    let mv = v.parse::<i32>().unwrap_or(-1);
                    this.f_map_type = if mv < 0 { None } else { Some(mv) };
                    this.rebuild_catalog_filter(cx);
                }
            },
        ));

        subscriptions.push(cx.subscribe_in(
            &cmd_search_input,
            window,
            |_, _, ev: &InputEvent, _, cx| {
                if matches!(ev, InputEvent::Change) {
                    cx.notify();
                }
            },
        ));
        for input in &cmd_arg_inputs {
            subscriptions.push(
                cx.subscribe_in(input, window, |_, _, ev: &InputEvent, _, cx| {
                    if matches!(ev, InputEvent::Change) {
                        cx.notify();
                    }
                }),
            );
        }
        subscriptions.push(cx.subscribe_in(
            &mail_item_input,
            window,
            |this, _, ev: &InputEvent, _, cx| {
                if matches!(ev, InputEvent::Change) {
                    this.update_mail_hits(cx);
                }
            },
        ));
        subscriptions.push(cx.subscribe_in(
            &acc_search_input,
            window,
            |this, input, ev: &InputEvent, window, cx| {
                let cleared = matches!(ev, InputEvent::Change) && input.read(cx).value().is_empty();
                if cleared || matches!(ev, InputEvent::PressEnter { .. }) {
                    this.fetch_accounts(window, cx);
                }
            },
        ));
        subscriptions.push(cx.subscribe_in(
            &char_search_input,
            window,
            |this, input, ev: &InputEvent, window, cx| {
                let cleared = matches!(ev, InputEvent::Change) && input.read(cx).value().is_empty();
                if cleared || matches!(ev, InputEvent::PressEnter { .. }) {
                    this.fetch_characters(window, cx);
                }
            },
        ));

        let mail_picker =
            char_picker::CharPicker::new(PickerSlot::Mail, &mut subscriptions, window, cx);
        let cmd_picker =
            char_picker::CharPicker::new(PickerSlot::Command, &mut subscriptions, window, cx);

        let dark_mode = config.dark_mode;
        let glass_mode = config.glass_mode && platform::supports_glass();
        let trust_cert = prof.trust_cert;

        let mut app = Self {
            config,
            active_page: NavPage::Dashboard,
            dark_mode,
            glass_mode,

            db_status: DbStatus::Connecting,
            busy_task: None,
            audit_logs: vec![AuditLogEntry::new(
                "系统",
                "GM Studio 已启动，正在读取游戏数据并检查服务端口",
                true,
            )],
            profile_select,

            dashboard_stats: DashboardStats::default(),
            port_statuses: Vec::new(),

            accounts: Vec::new(),
            selected_account_id: None,
            account_filter: AccountFilter::All,
            show_create_account: false,
            acc_search_input,
            new_acc_name_input,
            new_acc_pass_input,
            new_acc_level: 0,
            cash_amount_input,
            petal_amount_input,

            characters: Vec::new(),
            selected_character_id: None,
            show_deleted_chars: false,
            char_search_input,
            edit_char_level_input,
            edit_char_gold_input,
            edit_char_ftg_input,
            edit_char_rebirth_input,
            edit_char_sp_input,

            catalog: LoadedCatalog::default(),
            catalog_tab: CatalogTab::Items,
            catalog_loading: false,
            catalog_meta: "还没有读取游戏数据".to_string(),
            filtered_indices: Vec::new(),
            catalog_row_sizes: Rc::new(Vec::new()),
            catalog_scroll_handle: VirtualListScrollHandle::new(),
            selected_entity_idx: None,
            guide_view: gear_guide::GuideView::default(),
            map_view: maps::MapView::default(),
            map_search_input,
            quest_view: quests::QuestView::default(),
            quest_search_input,
            icons: RefCell::default(),
            icon_meta: String::new(),
            sql: sql_console::SqlConsole::new(window, cx),
            zoomed_icon: Vec::new(),
            zoom_sharp: false,

            q_name_input,
            q_lv_min_input,
            q_lv_max_input,
            q_job_select,
            q_cat_select,
            q_slot_select,
            q_rank_select,
            q_source_select,
            q_table_select,
            q_date_select,
            q_sort_select,
            q_map_type_select,

            f_job: -1,
            f_cat: ItemFineCategory::All,
            f_slot: ItemSubSlot::Any,
            f_rank: None,
            f_cash_mode: 0,
            f_table: String::new(),
            f_date_filter: String::new(),
            f_sort: 0,
            f_map_type: None,
            show_filters: false,
            show_guild_placeholders: false,
            hidden_placeholders: 0,

            mk_count_input,
            mk_enchant_input,
            mk_pot_input,
            mk_opt_input,
            mk_days_input,
            mk_mob_count_input,
            show_more_params: false,
            show_item_more: false,

            mail_broadcast_mode: false,
            people: Vec::new(),
            people_loading: false,
            mail_picker,
            cmd_picker,
            mail_sender_input,
            mail_subject_input,
            mail_content_input,
            mail_gold_input,
            mail_attachments: Vec::new(),
            mail_item_input,
            mail_item_hits: Vec::new(),

            timed_cash_cfg: TimedCashConfig::default(),
            timed_cash_logs: Vec::new(),
            tc_enabled: true,
            tc_online_only: false,
            tc_hours_input,
            tc_seconds_input,
            tc_amount_input,

            cmd_search_input,
            cmd_category_filter: None,
            selected_cmd_id: GM_COMMANDS[0].id,
            cmd_arg_inputs,

            settings_tab: SettingsTab::Connection,
            cfg_profile_name_input,
            cfg_db_host_input,
            cfg_db_port_input,
            cfg_db_user_input,
            cfg_db_pass_input,
            cfg_server_host_input,
            cfg_db_membership_input,
            cfg_db_world_input,
            cfg_db_serverlog_input,
            cfg_db_gsm_input,
            cfg_db_staging_input,
            cfg_gameres_input,
            cfg_client_input,
            cfg_sender_input,
            cfg_trust_cert: trust_cert,
            show_db_names: false,

            selected_endpoint_id,
            ep_name_input,
            ep_role_input,
            ep_host_input,
            ep_port_input,

            _subscriptions: subscriptions,
        };

        app.fill_command_defaults(&GM_COMMANDS[0], window, cx);
        app.reload_gameres_catalog(window, cx);
        app.probe_ports(cx);
        app.connect_and_refresh_all(window, cx);
        app
    }

    pub fn push_audit(&mut self, category: &str, msg: impl Into<String>, ok: bool) {
        let s = msg.into();
        self.audit_logs
            .insert(0, AuditLogEntry::new(category, s, ok));
        if self.audit_logs.len() > 80 {
            self.audit_logs.truncate(80);
        }
    }

    pub fn notify_ok(
        window: &mut Window,
        cx: &mut Context<Self>,
        title: &str,
        msg: impl Into<String>,
    ) {
        window.push_notification(
            Notification::success(msg.into()).title(title.to_string()),
            cx,
        );
    }

    pub fn notify_err(
        window: &mut Window,
        cx: &mut Context<Self>,
        title: &str,
        msg: impl Into<String>,
    ) {
        window.push_notification(Notification::error(msg.into()).title(title.to_string()), cx);
    }

    pub fn notify_info(
        window: &mut Window,
        cx: &mut Context<Self>,
        title: &str,
        msg: impl Into<String>,
    ) {
        window.push_notification(Notification::info(msg.into()).title(title.to_string()), cx);
    }

    pub fn copy_text(
        &mut self,
        text: String,
        label: &str,
        window: &mut Window,
        cx: &mut Context<Self>,
    ) {
        cx.write_to_clipboard(ClipboardItem::new_string(text.clone()));
        self.push_audit("剪贴板", format!("已复制 {}: {}", label, text), true);
        Self::notify_ok(window, cx, "已复制到剪贴板", text);
        cx.notify();
    }

    pub fn toggle_theme(&mut self, window: &mut Window, cx: &mut Context<Self>) {
        self.dark_mode = !self.dark_mode;
        self.config.dark_mode = self.dark_mode;
        let _ = self.config.save();
        if cx.has_global::<theme::ShellVisual>() {
            cx.global_mut::<theme::ShellVisual>().dark = self.dark_mode;
        }
        theme::apply(cx);
        platform::set_dark_frame(window, self.dark_mode);
        window.refresh();
        cx.notify();
    }

    pub fn toggle_glass(&mut self, window: &mut Window, cx: &mut Context<Self>) {
        if !platform::supports_glass() {
            Self::notify_info(
                window,
                cx,
                "系统不支持 MicaAlt",
                "MicaAlt 毛玻璃效果需要 Windows 11 22H2 (Build 22621) 及以上版本。",
            );
            return;
        }
        self.glass_mode = !self.glass_mode;
        self.config.glass_mode = self.glass_mode;
        let _ = self.config.save();
        if cx.has_global::<theme::ShellVisual>() {
            cx.global_mut::<theme::ShellVisual>().glass = self.glass_mode;
        }
        theme::apply(cx);
        let is_glass = self.glass_mode;
        gpui_kit::base::Root::update(window, cx, |root, _, _| {
            root.style().background = if is_glass {
                Some(transparent_black().into())
            } else {
                None
            };
        });
        window.refresh();
        cx.notify();
    }

    pub fn sync_profile_select(&mut self, window: &mut Window, cx: &mut Context<Self>) {
        let (opts, idx) = profile_options(&self.config);
        self.profile_select.update(cx, |s, cx| {
            s.set_items(SearchableVec::new(opts), window, cx);
            s.set_selected_index(idx, window, cx);
        });
    }

    pub fn sync_settings_from_active_profile(
        &mut self,
        window: &mut Window,
        cx: &mut Context<Self>,
    ) {
        let prof = self.config.active_profile().clone();
        self.cfg_profile_name_input
            .update(cx, |s, cx| s.set_value(prof.name.clone(), window, cx));
        self.cfg_db_host_input
            .update(cx, |s, cx| s.set_value(prof.db_host.clone(), window, cx));
        self.cfg_db_port_input.update(cx, |s, cx| {
            s.set_value(prof.db_port.to_string(), window, cx)
        });
        self.cfg_db_user_input
            .update(cx, |s, cx| s.set_value(prof.db_user.clone(), window, cx));
        self.cfg_db_pass_input.update(cx, |s, cx| {
            s.set_value(prof.db_password.clone(), window, cx)
        });
        self.cfg_server_host_input.update(cx, |s, cx| {
            s.set_value(prof.server_host.clone(), window, cx)
        });
        self.cfg_db_membership_input.update(cx, |s, cx| {
            s.set_value(prof.db_membership.clone(), window, cx)
        });
        self.cfg_db_world_input
            .update(cx, |s, cx| s.set_value(prof.db_world.clone(), window, cx));
        self.cfg_db_serverlog_input.update(cx, |s, cx| {
            s.set_value(prof.db_serverlog.clone(), window, cx)
        });
        self.cfg_db_gsm_input
            .update(cx, |s, cx| s.set_value(prof.db_gsm.clone(), window, cx));
        self.cfg_db_staging_input
            .update(cx, |s, cx| s.set_value(prof.db_staging.clone(), window, cx));
        self.cfg_sender_input.update(cx, |s, cx| {
            s.set_value(prof.mail_sender.clone(), window, cx)
        });
        self.mail_sender_input.update(cx, |s, cx| {
            s.set_value(prof.mail_sender.clone(), window, cx)
        });
        self.cfg_trust_cert = prof.trust_cert;

        let next_ep = self
            .selected_endpoint_id
            .as_ref()
            .and_then(|id| prof.endpoints.iter().find(|e| &e.id == id))
            .cloned();
        match next_ep {
            Some(ep) => self.load_endpoint_into_editor(&ep, window, cx),
            None => self.selected_endpoint_id = None,
        }
    }

    pub fn load_endpoint_into_editor(
        &mut self,
        ep: &ServiceEndpoint,
        window: &mut Window,
        cx: &mut Context<Self>,
    ) {
        self.selected_endpoint_id = Some(ep.id.clone());
        self.ep_name_input
            .update(cx, |s, cx| s.set_value(ep.name.clone(), window, cx));
        self.ep_role_input
            .update(cx, |s, cx| s.set_value(ep.role.clone(), window, cx));
        self.ep_host_input
            .update(cx, |s, cx| s.set_value(ep.host.clone(), window, cx));
        self.ep_port_input
            .update(cx, |s, cx| s.set_value(ep.port.to_string(), window, cx));
    }

    pub fn switch_profile(&mut self, prof_id: &str, window: &mut Window, cx: &mut Context<Self>) {
        if self.config.active_profile_id == prof_id {
            return;
        }
        if !self.config.profiles.iter().any(|p| p.id == prof_id) {
            return;
        }
        self.config.active_profile_id = prof_id.to_string();
        let _ = self.config.save();
        self.selected_endpoint_id = None;
        // Characters of the other server must not stay selected.
        self.set_people(Vec::new(), window, cx);
        self.reset_sql_console(cx);
        self.sync_settings_from_active_profile(window, cx);
        self.sync_profile_select(window, cx);
        let pname = self.config.active_profile().name.clone();
        self.push_audit("方案", format!("已切换服务器方案: {}", pname), true);
        self.probe_ports(cx);
        self.connect_and_refresh_all(window, cx);
        cx.notify();
    }

    fn reload_icons(&mut self, cx: &mut Context<Self>) {
        self.icon_meta = "正在查找图标...".to_string();
        let configured = self.config.client_path.clone();
        let task = cx
            .background_executor()
            .spawn(async move { IconIndex::open_configured(&configured) });
        cx.spawn(async move |this, cx| {
            let res = task.await;
            let _ = this.update(cx, |app, cx| {
                let index = match res {
                    Ok(index) => {
                        app.icon_meta = format!(
                            "已找到 {} 张图片：{}",
                            index.sheet_count(),
                            index.client_dir.display()
                        );
                        Some(Arc::new(index))
                    }
                    Err(e) => {
                        app.icon_meta = format!("未加载图标：{e}");
                        None
                    }
                };
                let stale = app.icons.borrow_mut().set_index(index);
                for img in stale {
                    cx.drop_image(img, None);
                }
                cx.notify();
            });
        })
        .detach();
    }

    /// Returns the icon if it is decoded, and starts loading its atlas in the background if not.
    pub fn icon(&self, icon: &IconId, cx: &mut Context<Self>) -> Option<Arc<RenderImage>> {
        let mut store = self.icons.borrow_mut();
        let (key, src) = match store.lookup(icon) {
            IconLookup::Ready(img) => return Some(img),
            IconLookup::Missing | IconLookup::Pending => return None,
            IconLookup::NeedsSheet(key, src) => (key, src),
        };
        let generation = store.generation();
        let task = cx
            .background_executor()
            .spawn(async move { Sheet::load(&src) });
        cx.spawn(async move |this, cx| {
            let sheet = task.await;
            let _ = this.update(cx, |app, cx| {
                let evicted = app.icons.borrow_mut().sheet_loaded(generation, key, sheet);
                for img in evicted {
                    cx.drop_image(img, None);
                }
                cx.notify();
            });
        })
        .detach();
        None
    }

    pub fn reload_gameres_catalog(&mut self, window: &mut Window, cx: &mut Context<Self>) {
        if self.catalog_loading {
            return;
        }
        self.reload_icons(cx);
        let gameres = self.config.gameres_path.clone();
        let client = self.config.client_path.clone();
        self.catalog_loading = true;
        self.catalog_meta = "正在查找并读取游戏数据…".to_string();
        cx.notify();

        let task = cx.background_executor().spawn(async move {
            let data = GameData::find(&gameres, &client)?;
            let catalog = dnt::load_catalog(&data)?;
            anyhow::Ok((catalog, data.origin, data.from_client))
        });
        cx.spawn_in(window, async move |this, cx| {
            let res = task.await;
            let _ = this.update_in(cx, |app, window, cx| {
                app.catalog_loading = false;
                match res {
                    Ok((cat, origin, from_client)) => {
                        app.catalog_meta = format!(
                            "已从{}读取 {} 件物品：{}",
                            if from_client {
                                "游戏客户端"
                            } else {
                                " GameRes "
                            },
                            cat.items.len(),
                            origin.display()
                        );
                        let stats = format!(
                            "{} 张表，{} 条文本，{} 毫秒",
                            cat.dnt_count, cat.uistring_count, cat.load_ms
                        );
                        let mut table_opts = vec![FilterOption::new("", "全部所在表")];
                        for t in &cat.item_tables {
                            table_opts.push(FilterOption::new(t.clone(), t.clone()));
                        }
                        app.q_table_select.update(cx, |s, cx| {
                            s.set_items(SearchableVec::new(table_opts), window, cx);
                            s.set_selected_index(Some(IndexPath::default().row(0)), window, cx);
                        });
                        let date_opts = date_filter_options(&cat.release_years);
                        app.q_date_select.update(cx, |s, cx| {
                            s.set_items(SearchableVec::new(date_opts), window, cx);
                            s.set_selected_index(Some(IndexPath::default().row(0)), window, cx);
                        });
                        app.f_table.clear();
                        app.f_date_filter.clear();
                        app.catalog = cat;
                        app.quest_view.forget_scenes();
                        app.rebuild_catalog_filter(cx);
                        app.push_audit("数据表", format!("{}（{stats}）", app.catalog_meta), true);
                    }
                    Err(e) => {
                        app.catalog_meta = format!("没有读到游戏数据：{e}");
                        app.push_audit("数据表", app.catalog_meta.clone(), false);
                    }
                }
                cx.notify();
            });
        })
        .detach();
    }

    /// Lets the user pick a GameRes or client folder, saves it and reads the data again.
    pub fn pick_data_dir(&mut self, window: &mut Window, cx: &mut Context<Self>) {
        let picked = cx.prompt_for_paths(PathPromptOptions {
            files: false,
            directories: true,
            multiple: false,
            prompt: Some("选择".into()),
        });
        cx.spawn_in(window, async move |this, cx| {
            // The sender is dropped, or `None` arrives, when the dialog is closed.
            let Ok(Ok(Some(paths))) = picked.await else {
                return;
            };
            let Some(dir) = paths.into_iter().next() else {
                return;
            };
            let shown = dir.display().to_string();
            let found = cx
                .background_executor()
                .spawn(async move { game_files::recognise(&dir) })
                .await;
            let _ = this.update_in(cx, |app, window, cx| match found {
                Some(found) => app.use_data_dir(found, window, cx),
                None => Self::notify_err(
                    window,
                    cx,
                    "这个目录里没有游戏数据",
                    format!(
                        "{shown}\n请选择有 Resource00.pak 的游戏客户端目录，或服务器的 GameRes 目录。官方加密客户端不支持。"
                    ),
                ),
            });
        })
        .detach();
    }

    fn use_data_dir(&mut self, found: PickedDir, window: &mut Window, cx: &mut Context<Self>) {
        let (input, dir) = match found {
            PickedDir::GameRes(dir) => (&self.cfg_gameres_input, dir),
            PickedDir::Client(dir) => (&self.cfg_client_input, dir),
        };
        let dir = dir.display().to_string();
        input.update(cx, |s, cx| s.set_value(dir, window, cx));
        self.apply_data_dirs(window, cx);
    }

    /// Saves both folder fields and reads the data again.
    pub fn apply_data_dirs(&mut self, window: &mut Window, cx: &mut Context<Self>) {
        self.config.gameres_path = self.cfg_gameres_input.read(cx).value().trim().to_string();
        self.config.client_path = self.cfg_client_input.read(cx).value().trim().to_string();
        if let Err(e) = self.config.save() {
            Self::notify_err(window, cx, "保存失败", e.to_string());
        }
        self.reload_gameres_catalog(window, cx);
    }

    pub fn reset_catalog_filters(&mut self, window: &mut Window, cx: &mut Context<Self>) {
        self.q_name_input
            .update(cx, |s, cx| s.set_value("", window, cx));
        self.q_lv_min_input
            .update(cx, |s, cx| s.set_value("", window, cx));
        self.q_lv_max_input
            .update(cx, |s, cx| s.set_value("", window, cx));
        let first = Some(IndexPath::default().row(0));
        self.q_job_select
            .update(cx, |s, cx| s.set_selected_index(first, window, cx));
        self.q_cat_select
            .update(cx, |s, cx| s.set_selected_index(first, window, cx));
        self.q_slot_select
            .update(cx, |s, cx| s.set_selected_index(first, window, cx));
        self.q_rank_select
            .update(cx, |s, cx| s.set_selected_index(first, window, cx));
        self.q_source_select
            .update(cx, |s, cx| s.set_selected_index(first, window, cx));
        self.q_table_select
            .update(cx, |s, cx| s.set_selected_index(first, window, cx));
        self.q_date_select
            .update(cx, |s, cx| s.set_selected_index(first, window, cx));
        self.q_sort_select
            .update(cx, |s, cx| s.set_selected_index(first, window, cx));
        self.q_map_type_select
            .update(cx, |s, cx| s.set_selected_index(first, window, cx));

        self.f_job = -1;
        self.f_cat = ItemFineCategory::All;
        self.f_slot = ItemSubSlot::Any;
        self.f_rank = None;
        self.f_cash_mode = 0;
        self.f_table.clear();
        self.f_date_filter.clear();
        self.f_sort = 0;
        self.f_map_type = None;
        self.rebuild_catalog_filter(cx);
    }

    pub fn rebuild_catalog_filter(&mut self, cx: &mut Context<Self>) {
        let name_q = self.q_name_input.read(cx).value().trim().to_lowercase();
        let lv_min = self
            .q_lv_min_input
            .read(cx)
            .value()
            .trim()
            .parse::<i32>()
            .ok();
        let lv_max = self
            .q_lv_max_input
            .read(cx)
            .value()
            .trim()
            .parse::<i32>()
            .ok();

        // One search box serves names and IDs.
        let id_query = (!name_q.is_empty() && name_q.bytes().all(|b| b.is_ascii_digit()))
            .then(|| name_q.clone());
        let id_matches = |id: i32| {
            id_query
                .as_deref()
                .is_some_and(|q| id.to_string().contains(q))
        };
        let mut indices = Vec::with_capacity(2048);
        let mut hidden_placeholders = 0;

        match self.catalog_tab {
            CatalogTab::Items => {
                for (i, it) in self.catalog.items.iter().enumerate() {
                    if !self.f_cat.matches(it.fine_category) {
                        continue;
                    }
                    if self.f_slot != ItemSubSlot::Any && it.sub_slot != Some(self.f_slot) {
                        continue;
                    }
                    if let Some(rk) = self.f_rank {
                        if it.rank != rk {
                            continue;
                        }
                    }
                    if self.f_cash_mode == 1 && it.is_cash {
                        continue;
                    }
                    if self.f_cash_mode == 2 && !it.is_cash {
                        continue;
                    }
                    if !self.f_table.is_empty() && it.source_table != self.f_table {
                        continue;
                    }
                    match self.f_date_filter.as_str() {
                        "" => {}
                        "dated" => {
                            if it.release_date.is_empty() {
                                continue;
                            }
                        }
                        "onsale" => {
                            if !it.cash_on_sale {
                                continue;
                            }
                        }
                        "limited" => {
                            if it.limit_sale_window.is_empty() {
                                continue;
                            }
                        }
                        year => {
                            if !it.release_date.starts_with(year) {
                                continue;
                            }
                        }
                    }
                    if self.f_job == 0 {
                        if it.base_class_mask != 0 {
                            continue;
                        }
                    } else if self.f_job > 0 {
                        let bit = 1u16 << (self.f_job as u16);
                        if (it.base_class_mask & bit) == 0 {
                            continue;
                        }
                    }
                    if let Some(mn) = lv_min {
                        if it.level_limit < mn {
                            continue;
                        }
                    }
                    if let Some(mx) = lv_max {
                        if it.level_limit > mx {
                            continue;
                        }
                    }
                    if !name_q.is_empty()
                        && !id_matches(it.id)
                        && !it.name_lower.contains(&name_q)
                        && !it.desc_lower.contains(&name_q)
                        && !it.source_table.to_lowercase().contains(&name_q)
                        && !it.release_date.contains(&name_q)
                    {
                        continue;
                    }
                    if it.guild_placeholder && !self.show_guild_placeholders {
                        hidden_placeholders += 1;
                        continue;
                    }
                    indices.push(i);
                }
                match self.f_sort {
                    0 if !name_q.is_empty() => {
                        // Exact ID first, then names, then hits in descriptions.
                        indices.sort_by_key(|&i| {
                            let it = &self.catalog.items[i];
                            if id_query.as_deref() == Some(it.id.to_string().as_str()) {
                                0
                            } else if it.name_lower == name_q {
                                1
                            } else if it.name_lower.contains(&name_q) {
                                2
                            } else {
                                3
                            }
                        });
                    }
                    1 => {
                        // Latest release date first (items with dates before undated)
                        indices.sort_by(|&a, &b| {
                            let ia = &self.catalog.items[a];
                            let ib = &self.catalog.items[b];
                            match (ia.release_date.is_empty(), ib.release_date.is_empty()) {
                                (false, true) => std::cmp::Ordering::Less,
                                (true, false) => std::cmp::Ordering::Greater,
                                (true, true) => ia.id.cmp(&ib.id),
                                (false, false) => ib
                                    .release_date
                                    .cmp(&ia.release_date)
                                    .then_with(|| ia.id.cmp(&ib.id)),
                            }
                        });
                    }
                    2 => {
                        // Earliest release date first (items with dates before undated)
                        indices.sort_by(|&a, &b| {
                            let ia = &self.catalog.items[a];
                            let ib = &self.catalog.items[b];
                            match (ia.release_date.is_empty(), ib.release_date.is_empty()) {
                                (false, true) => std::cmp::Ordering::Less,
                                (true, false) => std::cmp::Ordering::Greater,
                                (true, true) => ia.id.cmp(&ib.id),
                                (false, false) => ia
                                    .release_date
                                    .cmp(&ib.release_date)
                                    .then_with(|| ia.id.cmp(&ib.id)),
                            }
                        });
                    }
                    3 => {
                        indices.sort_by(|&a, &b| {
                            let ia = &self.catalog.items[a];
                            let ib = &self.catalog.items[b];
                            ib.level_limit
                                .cmp(&ia.level_limit)
                                .then_with(|| ia.id.cmp(&ib.id))
                        });
                    }
                    4 => {
                        indices.sort_by(|&a, &b| {
                            let ia = &self.catalog.items[a];
                            let ib = &self.catalog.items[b];
                            ib.cash_price
                                .cmp(&ia.cash_price)
                                .then_with(|| ia.id.cmp(&ib.id))
                        });
                    }
                    _ => {}
                }
            }
            CatalogTab::Monsters => {
                for (i, m) in self.catalog.monsters.iter().enumerate() {
                    if let Some(mn) = lv_min {
                        if m.level < mn {
                            continue;
                        }
                    }
                    if let Some(mx) = lv_max {
                        if m.level > mx {
                            continue;
                        }
                    }
                    if !name_q.is_empty()
                        && !id_matches(m.id)
                        && !m.name_lower.contains(&name_q)
                        && !m.custom_ai.to_lowercase().contains(&name_q)
                        && !m.source_table.to_lowercase().contains(&name_q)
                    {
                        continue;
                    }
                    indices.push(i);
                }
            }
            CatalogTab::Maps => {
                for (i, m) in self.catalog.maps.iter().enumerate() {
                    if let Some(mt) = self.f_map_type {
                        if m.map_type != mt {
                            continue;
                        }
                    }
                    if !name_q.is_empty()
                        && !id_matches(m.id)
                        && !m.name_lower.contains(&name_q)
                        && !m.tool_name.to_lowercase().contains(&name_q)
                    {
                        continue;
                    }
                    indices.push(i);
                }
            }
            CatalogTab::Skills => {
                for (i, s) in self.catalog.skills.iter().enumerate() {
                    if !name_q.is_empty()
                        && !id_matches(s.id)
                        && !s.name_lower.contains(&name_q)
                        && !s.static_name.to_lowercase().contains(&name_q)
                        && !s.job_display.to_lowercase().contains(&name_q)
                    {
                        continue;
                    }
                    indices.push(i);
                }
            }
            CatalogTab::Npcs => {
                for (i, n) in self.catalog.npcs.iter().enumerate() {
                    if !name_q.is_empty()
                        && !id_matches(n.id)
                        && !n.name_lower.contains(&name_q)
                        && !n.function_desc.to_lowercase().contains(&name_q)
                        && !n.talk_file.to_lowercase().contains(&name_q)
                    {
                        continue;
                    }
                    indices.push(i);
                }
            }
            CatalogTab::Jobs => {
                for (i, j) in self.catalog.jobs.iter().enumerate() {
                    if !name_q.is_empty()
                        && !id_matches(j.id)
                        && !j.name_lower.contains(&name_q)
                        && !j.english_name.to_lowercase().contains(&name_q)
                    {
                        continue;
                    }
                    indices.push(i);
                }
            }
            CatalogTab::Titles => {
                for (i, t) in self.catalog.titles.iter().enumerate() {
                    if let Some(mn) = lv_min {
                        if t.level_limit < mn {
                            continue;
                        }
                    }
                    if let Some(mx) = lv_max {
                        if t.level_limit > mx {
                            continue;
                        }
                    }
                    if !name_q.is_empty()
                        && !id_matches(t.id)
                        && !t.name_lower.contains(&name_q)
                        && !t.description.to_lowercase().contains(&name_q)
                        && !t.stats_summary.to_lowercase().contains(&name_q)
                    {
                        continue;
                    }
                    indices.push(i);
                }
            }
            CatalogTab::Quests => {
                for (i, q) in self.catalog.quests.iter().enumerate() {
                    if let Some(mn) = lv_min {
                        if q.level < mn {
                            continue;
                        }
                    }
                    if let Some(mx) = lv_max {
                        if q.level > mx {
                            continue;
                        }
                    }
                    if !name_q.is_empty()
                        && !id_matches(q.id)
                        && !q.name_lower.contains(&name_q)
                        && !q.talk_file.to_lowercase().contains(&name_q)
                    {
                        continue;
                    }
                    indices.push(i);
                }
            }
        }

        self.hidden_placeholders = hidden_placeholders;
        let sizes = vec![size(px(1200.), px(kit::ROW_H)); indices.len()];
        self.filtered_indices = indices;
        self.catalog_row_sizes = Rc::new(sizes);
        self.selected_entity_idx = self.filtered_indices.first().copied();
        if !self.filtered_indices.is_empty() {
            self.catalog_scroll_handle
                .scroll_to_item(0, ScrollStrategy::Top);
        }
        cx.notify();
    }

    pub fn probe_ports(&mut self, cx: &mut Context<Self>) {
        let prof = self.config.active_profile().clone();
        let task = cx
            .background_executor()
            .spawn(async move { db::runtime().block_on(db::probe_cluster_ports(&prof)) });
        cx.spawn(async move |this, cx| {
            let list = task.await;
            let _ = this.update(cx, |app, cx| {
                app.port_statuses = list;
                cx.notify();
            });
        })
        .detach();
    }

    pub fn probe_single_port(
        &mut self,
        ep: ServiceEndpoint,
        window: &mut Window,
        cx: &mut Context<Self>,
    ) {
        let prof = self.config.active_profile().clone();
        let label = ep.name.clone();
        let task = cx
            .background_executor()
            .spawn(async move { db::runtime().block_on(db::probe_single_endpoint(&prof, &ep)) });
        cx.spawn_in(window, async move |this, cx| {
            let st = task.await;
            let _ = this.update_in(cx, |app, window, cx| {
                if let Some(existing) = app.port_statuses.iter_mut().find(|p| p.id == st.id) {
                    *existing = st.clone();
                } else {
                    app.port_statuses.push(st.clone());
                }
                if let Some(ms) = st.latency_ms {
                    Self::notify_ok(
                        window,
                        cx,
                        "端口连通成功",
                        format!("{} ({}:{}) · {}ms", label, st.host, st.port, ms),
                    );
                } else {
                    Self::notify_err(
                        window,
                        cx,
                        "端口连接失败",
                        format!("{} ({}:{}) 未响应", label, st.host, st.port),
                    );
                }
                cx.notify();
            });
        })
        .detach();
    }

    pub fn connect_and_refresh_all(&mut self, window: &mut Window, cx: &mut Context<Self>) {
        self.db_status = DbStatus::Connecting;
        self.busy_task = Some("正在连接 SQL Server...".to_string());
        cx.notify();

        let prof = self.config.active_profile().clone();
        // Refreshing must not silently drop the search and filters the lists show.
        let acc_kw = self.acc_search_input.read(cx).value().to_string();
        let only_gm = self.account_filter == AccountFilter::GmOnly;
        let only_locked = self.account_filter == AccountFilter::LockedOnly;
        let char_kw = self.char_search_input.read(cx).value().to_string();
        let inc_del = self.show_deleted_chars;
        let task = cx.background_executor().spawn(async move {
            db::runtime().block_on(async move {
                let conn = db::test_connection(&prof).await?;
                let stats = db::fetch_dashboard_stats(&prof).await.unwrap_or_default();
                let accounts = db::list_accounts(&prof, &acc_kw, only_gm, only_locked)
                    .await
                    .unwrap_or_default();
                let chars = db::list_characters(&prof, &char_kw, inc_del)
                    .await
                    .unwrap_or_default();
                let timed = db::fetch_timed_cash(&prof).await.unwrap_or_default();
                Ok::<_, anyhow::Error>((conn, stats, accounts, chars, timed))
            })
        });

        cx.spawn_in(window, async move |this, cx| {
            let res = task.await;
            let _ = this.update_in(cx, |app, window, cx| {
                app.busy_task = None;
                let host = app.config.active_profile().db_host.clone();
                let port = app.config.active_profile().db_port;
                match res {
                    Ok(((latency_ms, version), stats, accounts, chars, (tc_cfg, tc_logs))) => {
                        app.db_status = DbStatus::Connected {
                            latency_ms,
                            version,
                        };
                        app.dashboard_stats = stats;
                        app.accounts = accounts;
                        app.characters = chars;
                        app.timed_cash_cfg = tc_cfg.clone();
                        app.timed_cash_logs = tc_logs;
                        app.sync_timed_cash_inputs(&tc_cfg, window, cx);
                        app.refresh_people(window, cx);
                        app.push_audit(
                            "数据库",
                            format!("已连接 {}:{} ({}ms)", host, port, latency_ms),
                            true,
                        );
                    }
                    Err(e) => {
                        let msg = format!("{:#}", e);
                        app.db_status = DbStatus::Disconnected(msg.clone());
                        app.push_audit(
                            "数据库",
                            format!(
                                "SQL Server 未连接（离线浏览全量数据表与指令仍可用）: {}",
                                msg
                            ),
                            false,
                        );
                    }
                }
                cx.notify();
            });
        })
        .detach();
    }

    pub fn sync_timed_cash_inputs(
        &mut self,
        tc: &TimedCashConfig,
        window: &mut Window,
        cx: &mut Context<Self>,
    ) {
        self.tc_enabled = tc.enabled;
        self.tc_online_only = tc.online_only;
        let hours = tc.interval_seconds / 3600;
        let secs = tc.interval_seconds % 3600;
        self.tc_hours_input
            .update(cx, |s, cx| s.set_value(hours.to_string(), window, cx));
        self.tc_seconds_input
            .update(cx, |s, cx| s.set_value(secs.to_string(), window, cx));
        self.tc_amount_input.update(cx, |s, cx| {
            s.set_value(tc.cash_amount.to_string(), window, cx)
        });
    }

    pub fn sync_char_editor_inputs(
        &mut self,
        ch: &CharacterRow,
        window: &mut Window,
        cx: &mut Context<Self>,
    ) {
        self.edit_char_level_input
            .update(cx, |s, cx| s.set_value(ch.level.to_string(), window, cx));
        self.edit_char_gold_input.update(cx, |s, cx| {
            s.set_value((ch.coin / 10_000).to_string(), window, cx)
        });
        self.edit_char_ftg_input
            .update(cx, |s, cx| s.set_value(ch.fatigue.to_string(), window, cx));
        self.edit_char_rebirth_input.update(cx, |s, cx| {
            s.set_value(ch.rebirth_coin.to_string(), window, cx)
        });
        self.edit_char_sp_input.update(cx, |s, cx| {
            s.set_value(ch.skill_point.to_string(), window, cx)
        });
    }

    pub fn fetch_accounts(&mut self, window: &mut Window, cx: &mut Context<Self>) {
        let prof = self.config.active_profile().clone();
        let kw = self.acc_search_input.read(cx).value().to_string();
        let only_gm = self.account_filter == AccountFilter::GmOnly;
        let only_locked = self.account_filter == AccountFilter::LockedOnly;

        self.busy_task = Some("刷新账号列表...".to_string());
        cx.notify();

        let task = cx.background_executor().spawn(async move {
            db::runtime().block_on(db::list_accounts(&prof, &kw, only_gm, only_locked))
        });
        cx.spawn_in(window, async move |this, cx| {
            let res = task.await;
            let _ = this.update_in(cx, |app, window, cx| {
                app.busy_task = None;
                match res {
                    Ok(rows) => {
                        app.accounts = rows;
                        if let Some(sel) = app.selected_account_id {
                            if !app.accounts.iter().any(|a| a.account_id == sel) {
                                app.selected_account_id =
                                    app.accounts.first().map(|a| a.account_id);
                            }
                        }
                    }
                    Err(e) => {
                        Self::notify_err(window, cx, "查询账号失败", format!("{:#}", e));
                    }
                }
                cx.notify();
            });
        })
        .detach();
    }

    pub fn fetch_characters(&mut self, window: &mut Window, cx: &mut Context<Self>) {
        let prof = self.config.active_profile().clone();
        let kw = self.char_search_input.read(cx).value().to_string();
        let inc_del = self.show_deleted_chars;

        self.busy_task = Some("刷新角色列表...".to_string());
        cx.notify();

        let task = cx
            .background_executor()
            .spawn(async move { db::runtime().block_on(db::list_characters(&prof, &kw, inc_del)) });
        cx.spawn_in(window, async move |this, cx| {
            let res = task.await;
            let _ = this.update_in(cx, |app, window, cx| {
                app.busy_task = None;
                match res {
                    Ok(rows) => {
                        app.characters = rows;
                        if let Some(sel) = app.selected_character_id {
                            if let Some(ch) = app
                                .characters
                                .iter()
                                .find(|c| c.character_id == sel)
                                .cloned()
                            {
                                app.sync_char_editor_inputs(&ch, window, cx);
                            }
                        }
                    }
                    Err(e) => {
                        Self::notify_err(window, cx, "查询角色失败", format!("{:#}", e));
                    }
                }
                cx.notify();
            });
        })
        .detach();
    }

    pub fn add_item_to_mail(
        &mut self,
        item: &GameItem,
        args: MakeItemArgs,
        window: &mut Window,
        cx: &mut Context<Self>,
    ) {
        // The server refuses to hand these out, and one of them blocks "take all" for the mailbox.
        if item.bag_tab == BagTab::Companion {
            Self::notify_err(
                window,
                cx,
                "坐骑和宠物不能用邮件发",
                "角色领取时会失败。请在游戏里用 /makeitem 发放。",
            );
            return;
        }
        let max_count = item.overlap_count.clamp(1, i16::MAX as i32) as i16;
        let add_cnt = args.count.clamp(1, max_count as i32) as i16;
        // Gear does not stack, so a second piece becomes its own attachment.
        if let Some(existing) = self
            .mail_attachments
            .iter_mut()
            .find(|a| a.item_id == item.id && a.count < a.max_count)
        {
            existing.count = existing.count.saturating_add(add_cnt).min(max_count);
            Self::notify_info(
                window,
                cx,
                "附件数量已叠加",
                format!("{} × {}", existing.item_name, existing.count),
            );
            cx.notify();
            return;
        }
        if self.mail_attachments.len() >= mail::MAX_ATTACHMENTS {
            Self::notify_err(
                window,
                cx,
                "附件已满",
                "一封邮件最多带 5 件，请先发送或移除一件。",
            );
            return;
        }
        // The mail procedures store what they are given, so the random option is rolled here.
        let option = match args.option {
            v if v > 0 => v.min(u8::MAX as i32) as u8,
            _ => self.catalog.roll_option(item, db::random_u32()),
        };
        self.mail_attachments.push(MailAttachment {
            item_id: item.id,
            item_name: item.name.clone(),
            count: add_cnt,
            enchant_level: args.enchant.clamp(0, 15) as u8,
            potential: args.potential.clamp(0, u8::MAX as i32) as u8,
            option,
            durability: item.durability.clamp(0, i16::MAX as i32) as i16,
            is_cash: item.is_cash,
            binding: item.binding,
            max_count,
        });
        Self::notify_ok(
            window,
            cx,
            "已加入邮件附件",
            if args.count > add_cnt as i32 {
                format!("{} × {add_cnt}，一份附件最多 {max_count} 个", item.name)
            } else {
                format!("{} × {add_cnt}", item.name)
            },
        );
        cx.notify();
    }

    // ---- Plume-style Shell Chrome ----

    fn render_top_bar(
        &self,
        pal: Palette,
        window: &mut Window,
        cx: &mut Context<Self>,
    ) -> impl IntoElement {
        let (db_dot, db_state) = match &self.db_status {
            DbStatus::Connecting => (pal.status_warn, "连接中"),
            DbStatus::Connected { .. } => (pal.status_ok, "已连接"),
            DbStatus::Disconnected(_) => (pal.status_err, "未连接"),
        };
        let db_hint = self
            .busy_task
            .clone()
            .unwrap_or_else(|| db_state.to_string());

        let is_maximized = window.is_maximized();
        let hover_bg = cx.theme().secondary_hover;
        let active_bg = cx.theme().secondary_active;
        let danger_bg = cx.theme().danger;
        let danger_active_bg = cx.theme().danger_active;
        let danger_fg = cx.theme().danger_foreground;

        let top_icon = |icon: LucideIcon, color: Hsla| {
            Icon::new(icon)
                .size(px(16.))
                .flex_shrink_0()
                .text_color(color)
        };

        let win_controls = h_flex()
            .flex_shrink_0()
            .h_full()
            .items_center()
            .child(
                div()
                    .id("win-ctl-min")
                    .flex()
                    .items_center()
                    .justify_center()
                    .w(px(44.))
                    .h_full()
                    .text_color(pal.text)
                    .hover(move |s| s.bg(hover_bg))
                    .active(move |s| s.bg(active_bg))
                    .window_control_area(WindowControlArea::Min)
                    .child(
                        Icon::default()
                            .path("icons/window-minimize.svg")
                            .size(px(17.)),
                    ),
            )
            .child(
                div()
                    .id("win-ctl-max")
                    .flex()
                    .items_center()
                    .justify_center()
                    .w(px(44.))
                    .h_full()
                    .text_color(pal.text)
                    .hover(move |s| s.bg(hover_bg))
                    .active(move |s| s.bg(active_bg))
                    .window_control_area(WindowControlArea::Max)
                    .child(
                        Icon::default()
                            .path(if is_maximized {
                                "icons/window-restore.svg"
                            } else {
                                "icons/window-maximize.svg"
                            })
                            .size(px(17.)),
                    ),
            )
            .child(
                div()
                    .id("win-ctl-close")
                    .flex()
                    .items_center()
                    .justify_center()
                    .w(px(46.))
                    .h_full()
                    .text_color(pal.text)
                    .hover(move |s| s.bg(danger_bg).text_color(danger_fg))
                    .active(move |s| s.bg(danger_active_bg).text_color(danger_fg))
                    .window_control_area(WindowControlArea::Close)
                    .child(Icon::default().path("icons/window-close.svg").size(px(17.))),
            );

        h_flex()
            .w_full()
            .h(px(theme::TOP_BAR_HEIGHT))
            .flex_none()
            .items_center()
            .justify_between()
            .pl(px(14.))
            .child(
                h_flex()
                    .flex_1()
                    .h_full()
                    .min_w_0()
                    .items_center()
                    .justify_between()
                    .window_control_area(WindowControlArea::Drag)
                    .on_mouse_down(MouseButton::Left, |ev, window, _| {
                        if ev.click_count == 2 {
                            window.zoom_window();
                        }
                    })
                    .child(
                        h_flex()
                            .items_center()
                            .gap(px(10.))
                            .min_w_0()
                            .child(
                                h_flex()
                                    .items_center()
                                    .gap(px(7.))
                                    .child(img(crate::APP_ICON_ASSET).size(px(20.)))
                                    .child(
                                        div()
                                            .text_size(px(13.5))
                                            .font_semibold()
                                            .text_color(pal.text)
                                            .child("IrineCore GM"),
                                    ),
                            )
                            .child(Separator::vertical().h(px(14.)))
                            .child(
                                h_flex().occlude().w(px(200.)).child(
                                    Select::new(&self.profile_select)
                                        .h(px(28.))
                                        .appearance(false)
                                        .menu_width(px(250.))
                                        .search_placeholder("切换方案..."),
                                ),
                            )
                            .child(
                                h_flex()
                                    .id("top-db-status")
                                    .occlude()
                                    .cursor_pointer()
                                    .items_center()
                                    .gap(px(6.))
                                    .px(px(8.))
                                    .h(px(24.))
                                    .rounded_full()
                                    .hover(move |s| s.bg(pal.hover_bg))
                                    .on_click(cx.listener(|this, _, _, cx| {
                                        this.active_page = NavPage::Settings;
                                        this.settings_tab = SettingsTab::Connection;
                                        cx.notify();
                                    }))
                                    .child(div().size(px(7.)).rounded_full().bg(db_dot))
                                    .child(
                                        div()
                                            .text_size(px(12.5))
                                            .text_color(pal.text_muted)
                                            .child(db_hint),
                                    ),
                            ),
                    )
                    .child(
                        h_flex()
                            .occlude()
                            .flex_shrink_0()
                            .items_center()
                            .gap(px(3.))
                            .pr(px(8.))
                            .child(
                                Button::new("btn-top-refresh")
                                    .ghost()
                                    .w(px(32.))
                                    .h(px(30.))
                                    .p_0()
                                    .tooltip("刷新连接、端口探测与数据 (Ctrl+R)")
                                    .loading(self.busy_task.is_some())
                                    .child(top_icon(LucideIcon::RefreshCw, pal.text))
                                    .on_click(cx.listener(|this, _, window, cx| {
                                        this.probe_ports(cx);
                                        this.connect_and_refresh_all(window, cx);
                                    })),
                            )
                            .child(
                                Button::new("btn-top-theme")
                                    .ghost()
                                    .w(px(32.))
                                    .h(px(30.))
                                    .p_0()
                                    .tooltip("切换浅色 / 深色主题")
                                    .child(top_icon(
                                        if self.dark_mode {
                                            LucideIcon::Sun
                                        } else {
                                            LucideIcon::Moon
                                        },
                                        pal.text,
                                    ))
                                    .on_click(cx.listener(|this, _, window, cx| {
                                        this.toggle_theme(window, cx);
                                    })),
                            )
                            .child(Separator::vertical().h(px(16.)).ml(px(4.))),
                    ),
            )
            .child(win_controls)
    }

    fn render_nav_rail(&self, pal: Palette, cx: &mut Context<Self>) -> impl IntoElement {
        let mail_count = self.mail_attachments.len();
        let nav_row = |id: &'static str,
                       icon: LucideIcon,
                       label: &'static str,
                       page: NavPage,
                       cx: &mut Context<Self>| {
            let active = self.active_page == page;
            h_flex()
                .id(id)
                .role(Role::Button)
                .aria_label(label)
                .w_full()
                .h(px(36.))
                .px(px(11.))
                .rounded(px(8.))
                .items_center()
                .gap(px(10.))
                .cursor_pointer()
                .text_size(px(13.5))
                .text_color(if active { pal.text } else { pal.text_muted })
                .when(active, |d| d.bg(pal.active_bg).font_medium())
                .when(!active, |d| {
                    d.hover(move |s| s.bg(pal.hover_bg).text_color(pal.text))
                })
                .on_click(cx.listener(move |this, _, window, cx| {
                    this.active_page = page;
                    if matches!(page, NavPage::Mail | NavPage::CommandStudio) {
                        this.refresh_people(window, cx);
                    }
                    cx.notify();
                }))
                .child(
                    Icon::new(icon)
                        .size(px(16.))
                        .flex_shrink_0()
                        .text_color(if active { pal.accent } else { pal.text_muted }),
                )
                .child(div().flex_1().truncate().child(label))
                .when(page == NavPage::Mail && mail_count > 0, |d| {
                    d.child(kit::pill(mail_count.to_string(), pal.accent))
                })
        };

        v_flex()
            .id("gm-nav-rail")
            .flex_none()
            .w(px(theme::NAV_RAIL_W))
            .h_full()
            .min_h_0()
            .overflow_hidden()
            .rounded(px(theme::PANEL_RADIUS))
            .bg(pal.sidebar_bg)
            .border_1()
            .border_color(pal.panel_border)
            .p(px(10.))
            .child(
                v_flex()
                    .flex_1()
                    .min_h_0()
                    .gap(px(3.))
                    .child(nav_row(
                        "nav-dashboard",
                        LucideIcon::House,
                        "概览",
                        NavPage::Dashboard,
                        cx,
                    ))
                    .child(nav_row(
                        "nav-catalog",
                        LucideIcon::Package,
                        "物品与资料",
                        NavPage::Catalog,
                        cx,
                    ))
                    .child(nav_row(
                        "nav-gear-guide",
                        LucideIcon::Shield,
                        "配装攻略",
                        NavPage::GearGuide,
                        cx,
                    ))
                    .child(nav_row(
                        "nav-maps",
                        LucideIcon::MapPinned,
                        "副本地图",
                        NavPage::Maps,
                        cx,
                    ))
                    .child(nav_row(
                        "nav-quests",
                        LucideIcon::ScrollText,
                        "剧情任务",
                        NavPage::Quests,
                        cx,
                    ))
                    .child(nav_row(
                        "nav-mail",
                        LucideIcon::Mail,
                        "发邮件",
                        NavPage::Mail,
                        cx,
                    ))
                    .child(nav_row(
                        "nav-accounts",
                        LucideIcon::Users,
                        "账号",
                        NavPage::Accounts,
                        cx,
                    ))
                    .child(nav_row(
                        "nav-characters",
                        LucideIcon::UserCheck,
                        "角色",
                        NavPage::Characters,
                        cx,
                    ))
                    .child(nav_row(
                        "nav-timed-cash",
                        LucideIcon::Clock,
                        "定时点券",
                        NavPage::TimedCash,
                        cx,
                    ))
                    .child(nav_row(
                        "nav-cmd",
                        LucideIcon::Terminal,
                        "GM 指令",
                        NavPage::CommandStudio,
                        cx,
                    ))
                    .child(nav_row(
                        "nav-sql",
                        LucideIcon::Database,
                        "SQL",
                        NavPage::Sql,
                        cx,
                    )),
            )
            .child(nav_row(
                "nav-settings",
                LucideIcon::Settings,
                "设置",
                NavPage::Settings,
                cx,
            ))
    }
}

impl Render for GmStudioApp {
    fn render(&mut self, window: &mut Window, cx: &mut Context<Self>) -> impl IntoElement {
        let pal = theme::palette(cx);

        let content: AnyElement = match self.active_page {
            NavPage::Dashboard => self.render_dashboard(pal, window, cx).into_any_element(),
            NavPage::Catalog => self.render_catalog(pal, window, cx).into_any_element(),
            NavPage::GearGuide => self.render_gear_guide(pal, window, cx).into_any_element(),
            NavPage::Maps => self.render_maps(pal, window, cx).into_any_element(),
            NavPage::Quests => self.render_quests(pal, window, cx).into_any_element(),
            NavPage::Mail => self.render_mail(pal, window, cx).into_any_element(),
            NavPage::Accounts => self.render_accounts(pal, window, cx).into_any_element(),
            NavPage::Characters => self.render_characters(pal, window, cx).into_any_element(),
            NavPage::TimedCash => self.render_timed_cash(pal, window, cx).into_any_element(),
            NavPage::CommandStudio => self.render_cmd_studio(pal, window, cx).into_any_element(),
            NavPage::Sql => self.render_sql_console(pal, window, cx).into_any_element(),
            NavPage::Settings => self.render_settings(pal, window, cx).into_any_element(),
        };

        let gap = px(theme::GAP);

        v_flex()
            .size_full()
            .font(theme::ui_font())
            .bg(pal.canvas_bg)
            .text_color(pal.text)
            .on_action(cx.listener(|this, _: &RefreshAll, window, cx| {
                this.probe_ports(cx);
                this.connect_and_refresh_all(window, cx);
            }))
            .child(self.render_top_bar(pal, window, cx))
            .child(
                h_flex()
                    .flex_1()
                    .min_h_0()
                    .min_w_0()
                    .px(gap)
                    .pb(gap)
                    .gap(gap)
                    .child(self.render_nav_rail(pal, cx))
                    .child(
                        v_flex()
                            .flex_1()
                            .h_full()
                            .min_w_0()
                            .min_h_0()
                            .overflow_hidden()
                            .rounded(px(theme::PANEL_RADIUS))
                            .bg(pal.home_canvas_bg)
                            .border_1()
                            .border_color(pal.panel_border)
                            .child(
                                div()
                                    .flex_1()
                                    .min_h_0()
                                    .min_w_0()
                                    .overflow_hidden()
                                    .child(content),
                            ),
                    ),
            )
    }
}
