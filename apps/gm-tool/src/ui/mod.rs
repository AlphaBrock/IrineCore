mod accounts;
mod characters;
mod cmd_studio;
mod dashboard;
mod items_mail;
mod settings;
mod timed_cash;

use crate::commands::GM_COMMANDS;
use crate::config::{AppConfig, ServiceEndpoint};
use crate::db;
use crate::dnt::{self, LoadedCatalog};
use crate::icons::{IconIndex, IconLookup, IconStore, Sheet};
use crate::models::{
    AccountRow, AuditLogEntry, CharacterRow, DashboardStats, GameItem, ItemFineCategory,
    ItemSubSlot, MailAttachment, ServerPortStatus, TimedCashConfig, TimedCashLogRow,
};
use crate::platform;
use crate::theme::{self, Palette};
use crate::RefreshAll;
use gpui_kit::assets::IconName as LucideIcon;
use gpui_kit::component::{
    ActiveTheme, Icon, IndexPath, Sizable, VirtualListScrollHandle, WindowExt,
    button::{Button, ButtonVariants},
    h_flex,
    input::{InputEvent, InputState},
    notification::Notification,
    select::{SearchableVec, Select, SelectEvent, SelectItem, SelectState},
    separator::Separator,
    tag::Tag,
    v_flex,
};
use gpui_kit::prelude::FluentBuilder as _;
use gpui_kit::*;
use std::cell::RefCell;
use std::path::PathBuf;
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
    ItemsMail,
    Accounts,
    Characters,
    TimedCash,
    CommandStudio,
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

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum CatalogRightPanel {
    Detail,
    Mail,
}

pub struct GmStudioApp {
    pub config: AppConfig,
    pub active_page: NavPage,
    pub dark_mode: bool,
    pub glass_mode: bool,

    // Connection & global state
    pub db_status: DbStatus,
    pub busy_task: Option<String>,
    pub status_message: String,
    pub audit_logs: Vec<AuditLogEntry>,
    pub profile_select: Entity<SelectState<SearchableVec<FilterOption>>>,

    // Dashboard
    pub dashboard_stats: DashboardStats,
    pub port_statuses: Vec<ServerPortStatus>,

    // Accounts
    pub accounts: Vec<AccountRow>,
    pub selected_account_id: Option<i32>,
    pub confirm_delete_account_id: Option<i32>,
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
    /// Item icons from the client archives; filled lazily while rows are painted.
    pub icons: RefCell<IconStore>,
    pub icon_meta: String,
    /// Smooth and hard-edged enlargements shown by the icon viewer, released when it opens again.
    pub zoomed_icon: Vec<Arc<RenderImage>>,
    pub zoom_sharp: bool,

    // Multi-facet filter controls
    pub q_id_input: Entity<InputState>,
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
    pub f_job: i32,                  // -1 = any, 0 = all-class, 1..9 = base class
    pub f_cat: ItemFineCategory,
    pub f_slot: ItemSubSlot,
    pub f_rank: Option<i32>,
    pub f_cash_mode: i32,            // 0 = any, 1 = normal only, 2 = cash only
    pub f_table: String,             // "" = any
    pub f_date_filter: String,       // "" | "dated" | "onsale" | "limited" | "YYYY"
    pub f_sort: i32,                 // 0=id, 1=date desc, 2=date asc, 3=lv desc, 4=price desc
    pub f_map_type: Option<i32>,

    // Quick `/makeitem` command builder bar
    pub mk_count_input: Entity<InputState>,
    pub mk_enchant_input: Entity<InputState>,
    pub mk_pot_input: Entity<InputState>,
    pub mk_opt_input: Entity<InputState>,
    pub mk_days_input: Entity<InputState>,

    // Right-Side Inspector / System Mail Panel
    pub right_panel_open: bool,
    pub right_panel_mode: CatalogRightPanel,
    pub mail_broadcast_mode: bool,
    pub mail_receiver_input: Entity<InputState>,
    pub mail_sender_input: Entity<InputState>,
    pub mail_subject_input: Entity<InputState>,
    pub mail_content_input: Entity<InputState>,
    pub mail_gold_input: Entity<InputState>,
    pub mail_attachments: Vec<MailAttachment>,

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
    pub cmd_args_input: Entity<InputState>,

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

    // Endpoint inline editor
    pub selected_endpoint_id: Option<String>,
    pub ep_name_input: Entity<InputState>,
    pub ep_role_input: Entity<InputState>,
    pub ep_host_input: Entity<InputState>,
    pub ep_port_input: Entity<InputState>,
    pub ep_enabled: bool,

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

        let acc_search_input = cx.new(|cx| {
            InputState::new(window, cx).placeholder("搜索账号名或 AccountID...")
        });
        let new_acc_name_input = cx.new(|cx| {
            InputState::new(window, cx).placeholder("例如: player01 (1~50字符)")
        });
        let new_acc_pass_input = cx.new(|cx| {
            InputState::new(window, cx)
                .placeholder("最多 12 位 ASCII 密码")
                .masked(true)
        });
        let cash_amount_input = cx.new(|cx| {
            InputState::new(window, cx)
                .placeholder("充值点券数量")
                .default_value("10000")
        });
        let petal_amount_input = cx.new(|cx| {
            InputState::new(window, cx)
                .placeholder("充值龙币数量")
                .default_value("5000")
        });

        let char_search_input = cx.new(|cx| {
            InputState::new(window, cx).placeholder("搜索角色名、账号名或 CharacterID...")
        });
        let edit_char_level_input = cx.new(|cx| InputState::new(window, cx).placeholder("1 - 60"));
        let edit_char_gold_input = cx.new(|cx| {
            InputState::new(window, cx).placeholder("单位: 金 (1金 = 10000铜)")
        });
        let edit_char_ftg_input = cx.new(|cx| InputState::new(window, cx).placeholder("疲劳值"));
        let edit_char_rebirth_input =
            cx.new(|cx| InputState::new(window, cx).placeholder("复活币"));
        let edit_char_sp_input = cx.new(|cx| InputState::new(window, cx).placeholder("技能点"));

        // Catalog filter inputs & selects
        let q_id_input = cx.new(|cx| InputState::new(window, cx).placeholder("ID 精确或前缀..."));
        let q_name_input = cx.new(|cx| {
            InputState::new(window, cx).placeholder("搜索中文名称、描述、脚本或关键词...")
        });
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

        let mk_count_input = cx.new(|cx| InputState::new(window, cx).default_value("1"));
        let mk_enchant_input = cx.new(|cx| InputState::new(window, cx).default_value("0"));
        let mk_pot_input = cx.new(|cx| InputState::new(window, cx).default_value("0"));
        let mk_opt_input = cx.new(|cx| InputState::new(window, cx).default_value("0"));
        let mk_days_input = cx.new(|cx| InputState::new(window, cx).default_value("0"));

        let mail_receiver_input =
            cx.new(|cx| InputState::new(window, cx).placeholder("精确角色名（收件人）"));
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
            InputState::new(window, cx)
                .placeholder("邮件正文内容")
                .default_value("请查收 GM 发放的附件道具与金币，祝游戏愉快！")
        });
        let mail_gold_input = cx.new(|cx| {
            InputState::new(window, cx)
                .placeholder("附加金币")
                .default_value("0")
        });

        let tc_hours_input = cx.new(|cx| InputState::new(window, cx).default_value("1"));
        let tc_seconds_input = cx.new(|cx| InputState::new(window, cx).default_value("0"));
        let tc_amount_input = cx.new(|cx| InputState::new(window, cx).default_value("1000"));

        let cmd_search_input =
            cx.new(|cx| InputState::new(window, cx).placeholder("按中文描述或 /命令 过滤..."));
        let cmd_args_input = cx.new(|cx| {
            InputState::new(window, cx)
                .placeholder("命令参数")
                .default_value(GM_COMMANDS[0].default_args)
        });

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
        let cfg_db_gsm_input =
            cx.new(|cx| InputState::new(window, cx).default_value(&prof.db_gsm));
        let cfg_db_staging_input =
            cx.new(|cx| InputState::new(window, cx).default_value(&prof.db_staging));
        let cfg_gameres_input = cx.new(|cx| {
            InputState::new(window, cx)
                .placeholder("例如 env/GameRes")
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
        let selected_endpoint_id = first_ep.as_ref().map(|e| e.id.clone());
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
        let ep_enabled = first_ep.as_ref().map(|e| e.enabled).unwrap_or(true);

        let mut subscriptions = Vec::new();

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
        for input in [&q_id_input, &q_name_input, &q_lv_min_input, &q_lv_max_input] {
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
        ] {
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
        subscriptions.push(cx.subscribe_in(
            &cmd_args_input,
            window,
            |_, _, ev: &InputEvent, _, cx| {
                if matches!(ev, InputEvent::Change) {
                    cx.notify();
                }
            },
        ));
        subscriptions.push(cx.subscribe_in(
            &acc_search_input,
            window,
            |this, _, ev: &InputEvent, window, cx| {
                if matches!(ev, InputEvent::PressEnter { .. }) {
                    this.fetch_accounts(window, cx);
                }
            },
        ));
        subscriptions.push(cx.subscribe_in(
            &char_search_input,
            window,
            |this, _, ev: &InputEvent, window, cx| {
                if matches!(ev, InputEvent::PressEnter { .. }) {
                    this.fetch_characters(window, cx);
                }
            },
        ));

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
            status_message: "正在初始化 IrineCore GM Studio...".to_string(),
            audit_logs: vec![AuditLogEntry::new(
                "系统",
                "GM Studio 已启动，正在加载 GameRes 全量数据表并探测集群端口",
                true,
            )],
            profile_select,

            dashboard_stats: DashboardStats::default(),
            port_statuses: Vec::new(),

            accounts: Vec::new(),
            selected_account_id: None,
            confirm_delete_account_id: None,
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
            catalog_meta: "尚未加载 GameRes".to_string(),
            filtered_indices: Vec::new(),
            catalog_row_sizes: Rc::new(Vec::new()),
            catalog_scroll_handle: VirtualListScrollHandle::new(),
            selected_entity_idx: None,
            icons: RefCell::default(),
            icon_meta: String::new(),
            zoomed_icon: Vec::new(),
            zoom_sharp: false,

            q_id_input,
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

            mk_count_input,
            mk_enchant_input,
            mk_pot_input,
            mk_opt_input,
            mk_days_input,

            right_panel_open: true,
            right_panel_mode: CatalogRightPanel::Detail,
            mail_broadcast_mode: false,
            mail_receiver_input,
            mail_sender_input,
            mail_subject_input,
            mail_content_input,
            mail_gold_input,
            mail_attachments: Vec::new(),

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
            cmd_args_input,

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

            selected_endpoint_id,
            ep_name_input,
            ep_role_input,
            ep_host_input,
            ep_port_input,
            ep_enabled,

            _subscriptions: subscriptions,
        };

        app.reload_gameres_catalog(window, cx);
        app.probe_ports(cx);
        app.connect_and_refresh_all(window, cx);
        app
    }

    pub fn push_audit(&mut self, category: &str, msg: impl Into<String>, ok: bool) {
        let s = msg.into();
        self.status_message = s.clone();
        self.audit_logs.insert(0, AuditLogEntry::new(category, s, ok));
        if self.audit_logs.len() > 80 {
            self.audit_logs.truncate(80);
        }
    }

    pub fn notify_ok(window: &mut Window, cx: &mut Context<Self>, title: &str, msg: impl Into<String>) {
        window.push_notification(
            Notification::success(msg.into()).title(title.to_string()),
            cx,
        );
    }

    pub fn notify_err(window: &mut Window, cx: &mut Context<Self>, title: &str, msg: impl Into<String>) {
        window.push_notification(
            Notification::error(msg.into()).title(title.to_string()),
            cx,
        );
    }

    pub fn notify_info(window: &mut Window, cx: &mut Context<Self>, title: &str, msg: impl Into<String>) {
        window.push_notification(
            Notification::info(msg.into()).title(title.to_string()),
            cx,
        );
    }

    pub fn copy_text(&mut self, text: String, label: &str, window: &mut Window, cx: &mut Context<Self>) {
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

    pub fn sync_settings_from_active_profile(&mut self, window: &mut Window, cx: &mut Context<Self>) {
        let prof = self.config.active_profile().clone();
        self.cfg_profile_name_input
            .update(cx, |s, cx| s.set_value(prof.name.clone(), window, cx));
        self.cfg_db_host_input
            .update(cx, |s, cx| s.set_value(prof.db_host.clone(), window, cx));
        self.cfg_db_port_input
            .update(cx, |s, cx| s.set_value(prof.db_port.to_string(), window, cx));
        self.cfg_db_user_input
            .update(cx, |s, cx| s.set_value(prof.db_user.clone(), window, cx));
        self.cfg_db_pass_input
            .update(cx, |s, cx| s.set_value(prof.db_password.clone(), window, cx));
        self.cfg_server_host_input
            .update(cx, |s, cx| s.set_value(prof.server_host.clone(), window, cx));
        self.cfg_db_membership_input
            .update(cx, |s, cx| s.set_value(prof.db_membership.clone(), window, cx));
        self.cfg_db_world_input
            .update(cx, |s, cx| s.set_value(prof.db_world.clone(), window, cx));
        self.cfg_db_serverlog_input
            .update(cx, |s, cx| s.set_value(prof.db_serverlog.clone(), window, cx));
        self.cfg_db_gsm_input
            .update(cx, |s, cx| s.set_value(prof.db_gsm.clone(), window, cx));
        self.cfg_db_staging_input
            .update(cx, |s, cx| s.set_value(prof.db_staging.clone(), window, cx));
        self.cfg_sender_input
            .update(cx, |s, cx| s.set_value(prof.mail_sender.clone(), window, cx));
        self.mail_sender_input
            .update(cx, |s, cx| s.set_value(prof.mail_sender.clone(), window, cx));
        self.cfg_trust_cert = prof.trust_cert;

        let next_ep = self
            .selected_endpoint_id
            .as_ref()
            .and_then(|id| prof.endpoints.iter().find(|e| &e.id == id))
            .or_else(|| prof.endpoints.first())
            .cloned();
        if let Some(ep) = next_ep {
            self.load_endpoint_into_editor(&ep, window, cx);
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
        self.ep_enabled = ep.enabled;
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
        self.sync_settings_from_active_profile(window, cx);
        self.sync_profile_select(window, cx);
        let pname = self.config.active_profile().name.clone();
        self.push_audit("方案", format!("已切换服务器方案: {}", pname), true);
        self.probe_ports(cx);
        self.connect_and_refresh_all(window, cx);
        cx.notify();
    }

    fn reload_icons(&mut self, cx: &mut Context<Self>) {
        self.icon_meta = "正在查找物品图标...".to_string();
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
                            "已读取 {} 张图集：{}",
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
    pub fn item_icon(&self, icon_index: i32, cx: &mut Context<Self>) -> Option<Arc<RenderImage>> {
        let mut store = self.icons.borrow_mut();
        let (no, src) = match store.lookup(icon_index) {
            IconLookup::Ready(img) => return Some(img),
            IconLookup::Missing | IconLookup::Pending => return None,
            IconLookup::NeedsSheet(no, src) => (no, src),
        };
        let generation = store.generation();
        let task = cx.background_executor().spawn(async move { Sheet::load(&src) });
        cx.spawn(async move |this, cx| {
            let sheet = task.await;
            let _ = this.update(cx, |app, cx| {
                let evicted = app.icons.borrow_mut().sheet_loaded(generation, no, sheet);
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
        let path = PathBuf::from(self.config.gameres_path.trim());
        self.catalog_loading = true;
        self.catalog_meta = "正在解析 GameRes 全量 .dnt 数据表...".to_string();
        cx.notify();

        let task = cx
            .background_executor()
            .spawn(async move { dnt::load_gameres_catalog(&path) });
        cx.spawn_in(window, async move |this, cx| {
            let res = task.await;
            let _ = this.update_in(cx, |app, window, cx| {
                app.catalog_loading = false;
                match res {
                    Ok(cat) => {
                        app.catalog_meta = format!(
                            "物品 {} · 怪物 {} · 地图 {} · 技能 {} ({}表 / {}文本 / {}ms)",
                            cat.items.len(),
                            cat.monsters.len(),
                            cat.maps.len(),
                            cat.skills.len(),
                            cat.dnt_count,
                            cat.uistring_count,
                            cat.load_ms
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
                        app.rebuild_catalog_filter(cx);
                        app.push_audit("数据表", format!("已加载 {}", app.catalog_meta), true);
                    }
                    Err(e) => {
                        app.catalog_meta = format!("未加载 ({})", e);
                        app.push_audit("数据表", format!("加载 GameRes 失败: {}", e), false);
                    }
                }
                cx.notify();
            });
        })
        .detach();
    }

    pub fn reset_catalog_filters(&mut self, window: &mut Window, cx: &mut Context<Self>) {
        self.q_id_input.update(cx, |s, cx| s.set_value("", window, cx));
        self.q_name_input.update(cx, |s, cx| s.set_value("", window, cx));
        self.q_lv_min_input.update(cx, |s, cx| s.set_value("", window, cx));
        self.q_lv_max_input.update(cx, |s, cx| s.set_value("", window, cx));
        let first = Some(IndexPath::default().row(0));
        self.q_job_select.update(cx, |s, cx| s.set_selected_index(first, window, cx));
        self.q_cat_select.update(cx, |s, cx| s.set_selected_index(first, window, cx));
        self.q_slot_select.update(cx, |s, cx| s.set_selected_index(first, window, cx));
        self.q_rank_select.update(cx, |s, cx| s.set_selected_index(first, window, cx));
        self.q_source_select.update(cx, |s, cx| s.set_selected_index(first, window, cx));
        self.q_table_select.update(cx, |s, cx| s.set_selected_index(first, window, cx));
        self.q_date_select.update(cx, |s, cx| s.set_selected_index(first, window, cx));
        self.q_sort_select.update(cx, |s, cx| s.set_selected_index(first, window, cx));
        self.q_map_type_select.update(cx, |s, cx| s.set_selected_index(first, window, cx));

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
        let id_q = self.q_id_input.read(cx).value().trim().to_string();
        let name_q = self.q_name_input.read(cx).value().trim().to_lowercase();
        let lv_min = self.q_lv_min_input.read(cx).value().trim().parse::<i32>().ok();
        let lv_max = self.q_lv_max_input.read(cx).value().trim().parse::<i32>().ok();

        let mut indices = Vec::with_capacity(2048);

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
                    if !id_q.is_empty() && !it.id.to_string().contains(&id_q) {
                        continue;
                    }
                    if !name_q.is_empty()
                        && !it.name_lower.contains(&name_q)
                        && !it.desc_lower.contains(&name_q)
                        && !it.source_table.to_lowercase().contains(&name_q)
                        && !it.release_date.contains(&name_q)
                    {
                        continue;
                    }
                    indices.push(i);
                }
                match self.f_sort {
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
                    if !id_q.is_empty() && !m.id.to_string().contains(&id_q) {
                        continue;
                    }
                    if !name_q.is_empty()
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
                    if !id_q.is_empty() && !m.id.to_string().contains(&id_q) {
                        continue;
                    }
                    if !name_q.is_empty()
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
                    if !id_q.is_empty() && !s.id.to_string().contains(&id_q) {
                        continue;
                    }
                    if !name_q.is_empty()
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
                    if !id_q.is_empty() && !n.id.to_string().contains(&id_q) {
                        continue;
                    }
                    if !name_q.is_empty()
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
                    if !id_q.is_empty() && !j.id.to_string().contains(&id_q) {
                        continue;
                    }
                    if !name_q.is_empty()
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
                    if !id_q.is_empty() && !t.id.to_string().contains(&id_q) {
                        continue;
                    }
                    if !name_q.is_empty()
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
                    if !id_q.is_empty() && !q.id.to_string().contains(&id_q) {
                        continue;
                    }
                    if !name_q.is_empty()
                        && !q.name_lower.contains(&name_q)
                        && !q.talk_file.to_lowercase().contains(&name_q)
                    {
                        continue;
                    }
                    indices.push(i);
                }
            }
        }

        let row_h = if self.catalog_tab == CatalogTab::Items {
            px(46.)
        } else {
            px(40.)
        };
        let sizes = vec![size(px(1200.), row_h); indices.len()];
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
        let task = cx.background_executor().spawn(async move {
            db::runtime().block_on(db::probe_single_endpoint(&prof, &ep))
        });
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
        let task = cx.background_executor().spawn(async move {
            db::runtime().block_on(async move {
                let conn = db::test_connection(&prof).await?;
                let stats = db::fetch_dashboard_stats(&prof).await.unwrap_or_default();
                let accounts = db::list_accounts(&prof, "", false, false)
                    .await
                    .unwrap_or_default();
                let chars = db::list_characters(&prof, "", false)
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
                            format!("SQL Server 未连接（离线浏览全量数据表与指令仍可用）: {}", msg),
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
        self.tc_amount_input
            .update(cx, |s, cx| s.set_value(tc.cash_amount.to_string(), window, cx));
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
        self.edit_char_rebirth_input
            .update(cx, |s, cx| s.set_value(ch.rebirth_coin.to_string(), window, cx));
        self.edit_char_sp_input
            .update(cx, |s, cx| s.set_value(ch.skill_point.to_string(), window, cx));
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
                                app.selected_account_id = app.accounts.first().map(|a| a.account_id);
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

        let task = cx.background_executor().spawn(async move {
            db::runtime().block_on(db::list_characters(&prof, &kw, inc_del))
        });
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
        count: i16,
        enchant: u8,
        window: &mut Window,
        cx: &mut Context<Self>,
    ) {
        self.right_panel_open = true;
        let add_cnt = count.clamp(1, 999);
        if let Some(existing) = self
            .mail_attachments
            .iter_mut()
            .find(|a| a.item_id == item.id)
        {
            existing.count = existing.count.saturating_add(add_cnt).min(999);
            Self::notify_info(
                window,
                cx,
                "附件数量已叠加",
                format!("{} × {}", existing.item_name, existing.count),
            );
            cx.notify();
            return;
        }
        if self.mail_attachments.len() >= 5 {
            Self::notify_err(
                window,
                cx,
                "附件槽已满 (5/5)",
                "龙之谷单封系统邮件最多附加 5 件道具，请先发送或移除后再添加。",
            );
            return;
        }
        self.mail_attachments.push(MailAttachment {
            item_id: item.id,
            item_name: item.name.clone(),
            count: add_cnt,
            enchant_level: enchant.min(15),
            is_cash: item.is_cash,
            eternity: true,
        });
        Self::notify_ok(
            window,
            cx,
            "已加入邮件附件",
            format!("{} (ID: {}) ×{}", item.name, item.id, add_cnt),
        );
        cx.notify();
    }

    // ---- Plume-style Shell Chrome ----

    fn render_top_bar(&self, pal: Palette, window: &mut Window, cx: &mut Context<Self>) -> impl IntoElement {
        let prof = self.config.active_profile();
        let (db_dot, db_hint) = match &self.db_status {
            DbStatus::Connecting => (pal.status_warn, "连接中".to_string()),
            DbStatus::Connected { latency_ms, .. } => (
                pal.status_ok,
                format!("{}:{} · {}ms", prof.db_host, prof.db_port, latency_ms),
            ),
            DbStatus::Disconnected(_) => (
                pal.status_err,
                format!("{}:{} · 离线", prof.db_host, prof.db_port),
            ),
        };

        let is_maximized = window.is_maximized();
        let hover_bg = cx.theme().secondary_hover;
        let active_bg = cx.theme().secondary_active;
        let danger_bg = cx.theme().danger;
        let danger_active_bg = cx.theme().danger_active;
        let danger_fg = cx.theme().danger_foreground;

        let top_icon = |icon: LucideIcon, color: Hsla| {
            Icon::new(icon).size(px(16.)).flex_shrink_0().text_color(color)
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
                    .child(Icon::default().path("icons/window-minimize.svg").size(px(17.))),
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
                                            .font(theme::mono_font())
                                            .text_size(px(11.5))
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
                                Button::new("btn-top-glass")
                                    .ghost()
                                    .w(px(32.))
                                    .h(px(30.))
                                    .p_0()
                                    .tooltip(if self.glass_mode {
                                        "当前：MicaAlt 毛玻璃（点击切换纯色）"
                                    } else {
                                        "当前：纯色面板（点击切换 MicaAlt 毛玻璃）"
                                    })
                                    .child(top_icon(
                                        LucideIcon::Layers,
                                        if self.glass_mode { pal.accent } else { pal.text_muted },
                                    ))
                                    .on_click(cx.listener(|this, _, window, cx| {
                                        this.toggle_glass(window, cx);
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
        let online_ports = self.port_statuses.iter().filter(|p| p.online).count();
        let total_ports = self.port_statuses.len();
        let ports_badge = if total_ports > 0 {
            Some(format!("{}/{}", online_ports, total_ports))
        } else {
            None
        };
        let items_badge = if !self.catalog.items.is_empty() {
            Some(format!("{}", self.catalog.items.len()))
        } else {
            None
        };
        let acc_badge = if !self.accounts.is_empty() {
            Some(format!("{}", self.accounts.len()))
        } else {
            None
        };
        let char_badge = if !self.characters.is_empty() {
            Some(format!("{}", self.characters.len()))
        } else {
            None
        };
        let mail_count = self.mail_attachments.len();

        let nav_row = |id: &'static str,
                       icon: LucideIcon,
                       label: &'static str,
                       page: NavPage,
                       badge: Option<String>,
                       cx: &mut Context<Self>| {
            let active = self.active_page == page;
            h_flex()
                .id(id)
                .w_full()
                .h(px(34.))
                .px(px(10.))
                .rounded(px(8.))
                .items_center()
                .justify_between()
                .gap(px(8.))
                .cursor_pointer()
                .text_size(px(13.))
                .font_weight(if active {
                    FontWeight::SEMIBOLD
                } else {
                    FontWeight::NORMAL
                })
                .text_color(if active { pal.text } else { pal.text_muted })
                .when(active, |d| d.bg(pal.active_bg))
                .when(!active, |d| {
                    d.hover(move |s| s.bg(pal.hover_bg).text_color(pal.text))
                })
                .on_click(cx.listener(move |this, _, _, cx| {
                    this.active_page = page;
                    cx.notify();
                }))
                .child(
                    h_flex()
                        .items_center()
                        .gap(px(9.))
                        .min_w_0()
                        .child(
                            Icon::new(icon)
                                .size(px(15.5))
                                .flex_shrink_0()
                                .text_color(if active { pal.accent } else { pal.text_muted }),
                        )
                        .child(div().truncate().child(label)),
                )
                .when_some(badge, |d, b| {
                    d.child(
                        Tag::custom(pal.muted_surface, pal.text_dimmed, transparent_black())
                            .xsmall()
                            .rounded_full()
                            .flex_shrink_0()
                            .text_size(px(11.))
                            .child(b),
                    )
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
            .child(
                v_flex().p(px(12.)).pb(px(8.)).child(
                    theme::action_button("rail-quick-mail")
                        .primary()
                        .w_full()
                        .icon(LucideIcon::Send)
                        .label(if mail_count > 0 {
                            format!("发邮件 ({}/5)", mail_count)
                        } else {
                            "发邮件".to_string()
                        })
                        .on_click(cx.listener(|this, _, _, cx| {
                            this.active_page = NavPage::ItemsMail;
                            this.right_panel_open = true;
                            this.right_panel_mode = CatalogRightPanel::Mail;
                            cx.notify();
                        })),
                ),
            )
            .child(
                v_flex()
                    .flex_1()
                    .min_h_0()
                    .px(px(10.))
                    .gap(px(3.))
                    .child(nav_row(
                        "nav-dashboard",
                        LucideIcon::LayoutDashboard,
                        "仪表盘",
                        NavPage::Dashboard,
                        ports_badge,
                        cx,
                    ))
                    .child(nav_row(
                        "nav-catalog",
                        LucideIcon::Database,
                        "数据查询",
                        NavPage::ItemsMail,
                        items_badge,
                        cx,
                    ))
                    .child(div().py(px(4.)).child(Separator::horizontal()))
                    .child(nav_row(
                        "nav-accounts",
                        LucideIcon::Users,
                        "账号",
                        NavPage::Accounts,
                        acc_badge,
                        cx,
                    ))
                    .child(nav_row(
                        "nav-characters",
                        LucideIcon::UserCheck,
                        "角色",
                        NavPage::Characters,
                        char_badge,
                        cx,
                    ))
                    .child(div().py(px(4.)).child(Separator::horizontal()))
                    .child(nav_row(
                        "nav-timed-cash",
                        LucideIcon::Clock,
                        "定时点券",
                        NavPage::TimedCash,
                        None,
                        cx,
                    ))
                    .child(nav_row(
                        "nav-cmd",
                        LucideIcon::Terminal,
                        "GM 指令",
                        NavPage::CommandStudio,
                        None,
                        cx,
                    )),
            )
            .child(
                v_flex()
                    .p(px(10.))
                    .border_t_1()
                    .border_color(pal.subtle_border)
                    .child(nav_row(
                        "nav-settings",
                        LucideIcon::Settings,
                        "连接设置",
                        NavPage::Settings,
                        None,
                        cx,
                    )),
            )
    }

    fn render_bottom_strip(&self, pal: Palette) -> impl IntoElement {
        h_flex()
            .h(px(28.))
            .flex_none()
            .px(px(16.))
            .items_center()
            .justify_between()
            .border_t_1()
            .border_color(pal.subtle_border)
            .text_size(px(11.5))
            .text_color(pal.text_dimmed)
            .child(
                h_flex()
                    .items_center()
                    .gap(px(6.))
                    .min_w_0()
                    .child(
                        Icon::new(if self.busy_task.is_some() {
                            LucideIcon::LoaderCircle
                        } else {
                            LucideIcon::Activity
                        })
                        .size(px(12.5))
                        .text_color(pal.text_dimmed),
                    )
                    .child(
                        div()
                            .truncate()
                            .child(self.busy_task.clone().unwrap_or_else(|| self.status_message.clone())),
                    ),
            )
            .child(
                h_flex()
                    .flex_shrink_0()
                    .items_center()
                    .gap(px(12.))
                    .child(self.catalog_meta.clone())
                    .child("Ctrl+R 刷新"),
            )
    }
}

impl Render for GmStudioApp {
    fn render(&mut self, window: &mut Window, cx: &mut Context<Self>) -> impl IntoElement {
        let pal = theme::palette(cx);

        let content: AnyElement = match self.active_page {
            NavPage::Dashboard => self.render_dashboard(pal, window, cx).into_any_element(),
            NavPage::ItemsMail => self.render_items_mail(pal, window, cx).into_any_element(),
            NavPage::Accounts => self.render_accounts(pal, window, cx).into_any_element(),
            NavPage::Characters => self.render_characters(pal, window, cx).into_any_element(),
            NavPage::TimedCash => self.render_timed_cash(pal, window, cx).into_any_element(),
            NavPage::CommandStudio => self.render_cmd_studio(pal, window, cx).into_any_element(),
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
                            )
                            .child(self.render_bottom_strip(pal)),
                    ),
            )
    }
}
