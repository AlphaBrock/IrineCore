//! Multi-profile connection settings with fully customizable SQL Server, database names,
//! and IrineCore cluster service endpoints/ports (with `.env` and `config/*.ini` auto-import).

use serde::{Deserialize, Serialize};
use std::collections::HashMap;
use std::path::{Path, PathBuf};

/// A customizable TCP service endpoint monitored by the cluster health probe.
#[derive(Debug, Clone, Serialize, Deserialize, PartialEq, Eq)]
pub struct ServiceEndpoint {
    pub id: String,
    pub name: String,
    pub role: String,
    /// Optional per-service host override. When empty, falls back to `ServerProfile::server_host` (or `db_host`).
    #[serde(default)]
    pub host: String,
    pub port: u16,
    #[serde(default = "default_true")]
    pub enabled: bool,
}

fn default_true() -> bool {
    true
}

fn default_db_membership() -> String {
    "DNMembership".to_string()
}

fn default_db_world() -> String {
    "DNWorld".to_string()
}

fn default_db_serverlog() -> String {
    "DNServerLog".to_string()
}

fn default_db_gsm() -> String {
    "DNGSM".to_string()
}

fn default_db_staging() -> String {
    "DNStaging".to_string()
}

fn default_mail_sender() -> String {
    "[GM] IrineCore".to_string()
}

/// Complete connection profile for one IrineCore environment (local, Docker, VPS, etc.).
#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct ServerProfile {
    pub id: String,
    pub name: String,
    pub db_host: String,
    pub db_port: u16,
    pub db_user: String,
    pub db_password: String,
    #[serde(default = "default_true")]
    pub trust_cert: bool,
    /// Default host/IP for game cluster daemons (independent from `db_host`).
    #[serde(default)]
    pub server_host: String,
    /// Database name overrides for the 5 IrineCore SQL Server databases.
    #[serde(default = "default_db_membership")]
    pub db_membership: String,
    #[serde(default = "default_db_world")]
    pub db_world: String,
    #[serde(default = "default_db_serverlog")]
    pub db_serverlog: String,
    #[serde(default = "default_db_gsm")]
    pub db_gsm: String,
    #[serde(default = "default_db_staging")]
    pub db_staging: String,
    #[serde(default = "default_mail_sender")]
    pub mail_sender: String,
    #[serde(default = "default_service_endpoints")]
    pub endpoints: Vec<ServiceEndpoint>,
}

impl ServerProfile {
    pub fn effective_server_host(&self) -> &str {
        let h = self.server_host.trim();
        if h.is_empty() {
            let db = self.db_host.trim();
            if db.is_empty() { "127.0.0.1" } else { db }
        } else {
            h
        }
    }

    pub fn resolve_endpoint_host<'a>(&'a self, ep: &'a ServiceEndpoint) -> &'a str {
        let h = ep.host.trim();
        if !h.is_empty() {
            return h;
        }
        if ep.id == "mssql" {
            let db = self.db_host.trim();
            if db.is_empty() { "127.0.0.1" } else { db }
        } else {
            self.effective_server_host()
        }
    }

    pub fn resolve_endpoint_port(&self, ep: &ServiceEndpoint) -> u16 {
        if ep.id == "mssql" {
            self.db_port
        } else {
            ep.port
        }
    }

    /// Synchronize the `mssql` endpoint entry port with `db_port` (leaving host empty unless explicitly overridden).
    pub fn sync_mssql_endpoint(&mut self) {
        if let Some(ep) = self.endpoints.iter_mut().find(|e| e.id == "mssql") {
            ep.port = self.db_port;
            ep.host.clear();
        }
    }

    /// Apply the LAN / VPS Docker Compose preset: enables only the 5 host-exposed TCP ports
    /// (`mssql`, `webserver`, `login`, `village`, `game`) and disables container-internal daemons.
    pub fn apply_docker_lan_preset(&mut self) {
        if self.endpoints.is_empty() {
            self.endpoints = default_service_endpoints();
        }
        for ep in &mut self.endpoints {
            ep.enabled = matches!(
                ep.id.as_str(),
                "mssql" | "webserver" | "login" | "village" | "game"
            );
        }
        self.sync_mssql_endpoint();
    }

    /// Apply the local native preset: enables all 10 IrineCore ports.
    pub fn apply_local_full_preset(&mut self) {
        if self.endpoints.is_empty() {
            self.endpoints = default_service_endpoints();
        }
        for ep in &mut self.endpoints {
            ep.enabled = true;
        }
        self.sync_mssql_endpoint();
    }

    /// Parse pasted `docker compose ps` output, automatically extracting published host TCP ports
    /// (e.g. `0.0.0.0:18443->80/tcp`) and disabling container-internal services without host mappings.
    /// Returns `(exposed_count, disabled_internal_count)`.
    pub fn import_docker_compose_ps(&mut self, text: &str) -> (usize, usize) {
        if self.endpoints.is_empty() {
            self.endpoints = default_service_endpoints();
        }
        let service_rules: &[(&str, &[&str], &[u16])] = &[
            ("mssql", &["irine-database", "mssql"], &[1433]),
            ("webserver", &["irine-webserver", "nginx"], &[80, 443]),
            ("log", &["irine-logserver"], &[3000]),
            ("db", &["irine-dbserver"], &[2600]),
            ("cash", &["irine-cashserver"], &[12600]),
            ("master", &["irine-masterserver"], &[8000]),
            ("master_game", &["irine-masterserver"], &[9000]),
            ("login", &["irine-loginserver"], &[14300]),
            ("village", &["irine-villageserver"], &[14400]),
            ("game", &["irine-gameserver"], &[15000]),
        ];

        let mut matched_any = false;
        let mut exposed_map: HashMap<&str, u16> = HashMap::new();
        let mut seen_ids: Vec<&str> = Vec::new();

        for line in text.lines() {
            let low = line.to_ascii_lowercase();
            for &(ep_id, keywords, container_ports) in service_rules {
                if !keywords.iter().any(|kw| low.contains(kw)) {
                    continue;
                }
                matched_any = true;
                seen_ids.push(ep_id);
                if let Some(host_port) = extract_docker_published_tcp_port(line, container_ports) {
                    exposed_map.insert(ep_id, host_port);
                }
            }
        }

        if !matched_any {
            return (0, 0);
        }

        let mut exposed_cnt = 0usize;
        let mut internal_cnt = 0usize;
        for ep in &mut self.endpoints {
            if let Some(&port) = exposed_map.get(ep.id.as_str()) {
                ep.port = port;
                ep.enabled = true;
                if ep.id == "mssql" {
                    self.db_port = port;
                }
                exposed_cnt += 1;
            } else if seen_ids.contains(&ep.id.as_str()) {
                ep.enabled = false;
                internal_cnt += 1;
            }
        }
        self.sync_mssql_endpoint();
        (exposed_cnt, internal_cnt)
    }

    /// Import custom ports from IrineCore's `.env` and `env/dist/config/*.ini` files if present.
    /// Returns the number of endpoints updated.
    pub fn import_ports_from_workspace(&mut self, gameres_path: &str) -> usize {
        let Some(root) = detect_repo_root(gameres_path) else {
            return 0;
        };

        let mut updated = 0usize;
        let mut env_map = HashMap::new();
        for candidate in [root.join(".env"), root.join(".env.example")] {
            if let Ok(raw) = std::fs::read_to_string(&candidate) {
                parse_dotenv(&raw, &mut env_map);
                if candidate.ends_with(".env") {
                    break;
                }
            }
        }

        if let Some(ip) = env_map.get("IRINE_PUBLIC_IP").filter(|s| !s.is_empty()) {
            self.server_host = ip.clone();
        }
        if let Some(p) = env_map.get("MSSQL_PORT").and_then(|s| s.parse::<u16>().ok()) {
            self.db_port = p;
            updated += 1;
        }
        if let Some(pw) = env_map.get("MSSQL_SA_PASSWORD").filter(|s| !s.is_empty()) {
            if self.db_user.eq_ignore_ascii_case("sa") {
                self.db_password = pw.clone();
            }
        }

        let env_port_mapping = [
            ("webserver", "WEBSERVER_PORT"),
            ("login", "LOGIN_PORT"),
            ("village", "VILLAGE_PORT"),
            ("game", "GAME_TCP_PORT"),
        ];
        for (ep_id, key) in env_port_mapping {
            if let Some(port) = env_map.get(key).and_then(|s| s.parse::<u16>().ok()) {
                if let Some(ep) = self.endpoints.iter_mut().find(|e| e.id == ep_id) {
                    if ep.port != port {
                        ep.port = port;
                        updated += 1;
                    }
                }
            }
        }

        // Also scan env/dist/config/*.ini for server-specific accept ports
        let cfg_dir = root.join("env").join("dist").join("config");
        if cfg_dir.is_dir() {
            let ini_specs: &[(&str, &str, &[&str])] = &[
                ("log", "DNLog.ini", &["AcceptPort", "Port"]),
                ("db", "DNDB.ini", &["AcceptPort", "Port"]),
                ("cash", "DNCash.ini", &["AcceptPort", "Port"]),
                ("master", "DNMaster.ini", &["VillageAcceptPort", "AcceptPort"]),
                ("master_game", "DNMaster.ini", &["GameAcceptPort"]),
                ("login", "DNLogin.ini", &["ClientAcceptPort", "AcceptPort"]),
                ("village", "DNVillage.ini", &["ClientAcceptPort", "AcceptPort"]),
                ("game", "DNGame.ini", &["ClientAcceptPort", "AcceptPort"]),
            ];
            for &(ep_id, ini_name, keys) in ini_specs {
                let p = cfg_dir.join(ini_name);
                if let Ok(raw) = std::fs::read_to_string(&p) {
                    if let Some(port) = find_ini_port(&raw, keys) {
                        if let Some(ep) = self.endpoints.iter_mut().find(|e| e.id == ep_id) {
                            if ep.port != port {
                                ep.port = port;
                                updated += 1;
                            }
                        }
                    }
                }
            }
        }

        self.sync_mssql_endpoint();
        updated
    }
}

impl Default for ServerProfile {
    fn default() -> Self {
        Self {
            id: "local-default".to_string(),
            name: "本地默认服 (127.0.0.1)".to_string(),
            db_host: "127.0.0.1".to_string(),
            db_port: 1433,
            db_user: "sa".to_string(),
            db_password: "DnCap60!Local2026".to_string(),
            trust_cert: true,
            server_host: "127.0.0.1".to_string(),
            db_membership: default_db_membership(),
            db_world: default_db_world(),
            db_serverlog: default_db_serverlog(),
            db_gsm: default_db_gsm(),
            db_staging: default_db_staging(),
            mail_sender: default_mail_sender(),
            endpoints: default_service_endpoints(),
        }
    }
}

pub fn default_service_endpoints() -> Vec<ServiceEndpoint> {
    vec![
        ServiceEndpoint {
            id: "mssql".to_string(),
            name: "SQL Server".to_string(),
            role: "数据库".to_string(),
            host: String::new(),
            port: 1433,
            enabled: true,
        },
        ServiceEndpoint {
            id: "webserver".to_string(),
            name: "WebServer".to_string(),
            role: "补丁站".to_string(),
            host: String::new(),
            port: 80,
            enabled: true,
        },
        ServiceEndpoint {
            id: "login".to_string(),
            name: "LoginServer".to_string(),
            role: "登录服".to_string(),
            host: String::new(),
            port: 14300,
            enabled: true,
        },
        ServiceEndpoint {
            id: "village".to_string(),
            name: "VillageServer".to_string(),
            role: "主城服".to_string(),
            host: String::new(),
            port: 14400,
            enabled: true,
        },
        ServiceEndpoint {
            id: "game".to_string(),
            name: "GameServer".to_string(),
            role: "副本服".to_string(),
            host: String::new(),
            port: 15000,
            enabled: true,
        },
        ServiceEndpoint {
            id: "log".to_string(),
            name: "LogServer".to_string(),
            role: "容器内网".to_string(),
            host: String::new(),
            port: 3000,
            enabled: false,
        },
        ServiceEndpoint {
            id: "db".to_string(),
            name: "DBServer".to_string(),
            role: "容器内网".to_string(),
            host: String::new(),
            port: 2600,
            enabled: false,
        },
        ServiceEndpoint {
            id: "cash".to_string(),
            name: "CashServer".to_string(),
            role: "容器内网".to_string(),
            host: String::new(),
            port: 12600,
            enabled: false,
        },
        ServiceEndpoint {
            id: "master".to_string(),
            name: "Master (Village)".to_string(),
            role: "容器内网".to_string(),
            host: String::new(),
            port: 8000,
            enabled: false,
        },
        ServiceEndpoint {
            id: "master_game".to_string(),
            name: "Master (Game)".to_string(),
            role: "容器内网".to_string(),
            host: String::new(),
            port: 9000,
            enabled: false,
        },
    ]
}

/// Top-level persisted application configuration.
#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct AppConfig {
    #[serde(default)]
    pub active_profile_id: String,
    #[serde(default)]
    pub profiles: Vec<ServerProfile>,
    #[serde(default = "detect_default_gameres_path")]
    pub gameres_path: String,
    /// Game client folder used for item icons; empty means search near the tool.
    #[serde(default)]
    pub client_path: String,
    #[serde(default)]
    pub dark_mode: bool,
    #[serde(default = "default_true")]
    pub glass_mode: bool,
}

/// Legacy v0.1 flat `gm-tool.json` schema for transparent migration.
#[derive(Debug, Deserialize)]
struct LegacyAppConfig {
    db_host: String,
    db_port: u16,
    db_user: String,
    db_password: String,
    #[serde(default = "default_true")]
    trust_cert: bool,
    #[serde(default)]
    gameres_path: String,
    #[serde(default)]
    dark_mode: bool,
    #[serde(default = "default_mail_sender")]
    mail_sender: String,
}

impl Default for AppConfig {
    fn default() -> Self {
        let default_profile = ServerProfile::default();
        Self {
            active_profile_id: default_profile.id.clone(),
            profiles: vec![default_profile],
            gameres_path: detect_default_gameres_path(),
            client_path: String::new(),
            dark_mode: false,
            glass_mode: true,
        }
    }
}

impl AppConfig {
    pub fn config_file_path() -> PathBuf {
        if let Ok(exe) = std::env::current_exe() {
            if let Some(dir) = exe.parent() {
                let candidate = dir.join("gm-tool.json");
                if candidate.exists() {
                    return candidate;
                }
            }
        }
        std::env::current_dir()
            .unwrap_or_else(|_| PathBuf::from("."))
            .join("gm-tool.json")
    }

    pub fn active_profile(&self) -> &ServerProfile {
        self.profiles
            .iter()
            .find(|p| p.id == self.active_profile_id)
            .or_else(|| self.profiles.first())
            .expect("AppConfig always retains at least one ServerProfile")
    }

    pub fn active_profile_mut(&mut self) -> &mut ServerProfile {
        let idx = self
            .profiles
            .iter()
            .position(|p| p.id == self.active_profile_id)
            .unwrap_or(0);
        if self.profiles.is_empty() {
            let p = ServerProfile::default();
            self.active_profile_id = p.id.clone();
            self.profiles.push(p);
            return &mut self.profiles[0];
        }
        &mut self.profiles[idx]
    }

    fn normalize(&mut self) {
        if self.profiles.is_empty() {
            let p = ServerProfile::default();
            self.active_profile_id = p.id.clone();
            self.profiles.push(p);
        }
        if !self.profiles.iter().any(|p| p.id == self.active_profile_id) {
            self.active_profile_id = self.profiles[0].id.clone();
        }
        for prof in &mut self.profiles {
            if prof.endpoints.is_empty() {
                prof.endpoints = default_service_endpoints();
            }
            prof.sync_mssql_endpoint();
        }
        if self.gameres_path.trim().is_empty() || !Path::new(&self.gameres_path).exists() {
            let detected = detect_default_gameres_path();
            if !detected.is_empty() {
                self.gameres_path = detected;
            }
        }
    }

    pub fn load() -> Self {
        let path = Self::config_file_path();
        if let Ok(raw) = std::fs::read_to_string(&path) {
            if let Ok(mut cfg) = serde_json::from_str::<AppConfig>(&raw) {
                if !cfg.profiles.is_empty() {
                    cfg.normalize();
                    return cfg;
                }
            }
            if let Ok(legacy) = serde_json::from_str::<LegacyAppConfig>(&raw) {
                let mut prof = ServerProfile {
                    db_host: legacy.db_host.clone(),
                    db_port: legacy.db_port,
                    db_user: legacy.db_user,
                    db_password: legacy.db_password,
                    trust_cert: legacy.trust_cert,
                    server_host: legacy.db_host,
                    mail_sender: legacy.mail_sender,
                    ..ServerProfile::default()
                };
                prof.sync_mssql_endpoint();
                let mut cfg = Self {
                    active_profile_id: prof.id.clone(),
                    profiles: vec![prof],
                    gameres_path: legacy.gameres_path,
                    client_path: String::new(),
                    dark_mode: legacy.dark_mode,
                    glass_mode: true,
                };
                cfg.normalize();
                return cfg;
            }
        }
        let mut cfg = Self::default();
        cfg.normalize();
        cfg
    }

    pub fn save(&self) -> anyhow::Result<PathBuf> {
        let path = Self::config_file_path();
        let json = serde_json::to_string_pretty(self)?;
        std::fs::write(&path, json)?;
        Ok(path)
    }
}

/// Extracts a published host TCP port from a `docker compose ps` line like `0.0.0.0:18443->80/tcp`.
fn extract_docker_published_tcp_port(line: &str, expected_container_ports: &[u16]) -> Option<u16> {
    let mut fallback = None;
    for raw_tok in line.split(|c: char| c.is_whitespace() || c == ',') {
        let tok = raw_tok.trim();
        let Some((lhs, rhs)) = tok.split_once("->") else {
            continue;
        };
        if rhs.ends_with("/udp") {
            continue;
        }
        let cport_str = rhs.split('/').next().unwrap_or(rhs);
        let Ok(cport) = cport_str.parse::<u16>() else {
            continue;
        };
        let hport_str = lhs.rsplit(':').next().unwrap_or(lhs);
        let Ok(hport) = hport_str.parse::<u16>() else {
            continue;
        };
        if expected_container_ports.contains(&cport) {
            return Some(hport);
        }
        if fallback.is_none() {
            fallback = Some(hport);
        }
    }
    fallback
}

fn parse_dotenv(raw: &str, out: &mut HashMap<String, String>) {
    for line in raw.lines() {
        let t = line.trim();
        if t.is_empty() || t.starts_with('#') {
            continue;
        }
        if let Some((k, v)) = t.split_once('=') {
            let key = k.trim().to_string();
            let val = v.trim().trim_matches('"').trim_matches('\'').to_string();
            out.insert(key, val);
        }
    }
}

fn find_ini_port(raw: &str, keys: &[&str]) -> Option<u16> {
    for line in raw.lines() {
        let t = line.trim();
        if t.is_empty() || t.starts_with(';') || t.starts_with('#') || t.starts_with('[') {
            continue;
        }
        if let Some((k, v)) = t.split_once('=') {
            let kt = k.trim();
            if keys.iter().any(|cand| cand.eq_ignore_ascii_case(kt)) {
                let cleaned = v.split(';').next().unwrap_or(v).trim();
                if let Ok(port) = cleaned.parse::<u16>() {
                    if port > 0 {
                        return Some(port);
                    }
                }
            }
        }
    }
    None
}

fn detect_repo_root(gameres_path: &str) -> Option<PathBuf> {
    let mut bases = Vec::new();
    let gp = PathBuf::from(gameres_path.trim());
    if gp.exists() {
        if let Some(p1) = gp.parent() {
            bases.push(p1.to_path_buf());
            if let Some(p2) = p1.parent() {
                bases.push(p2.to_path_buf());
            }
        }
    }
    if let Ok(cwd) = std::env::current_dir() {
        bases.push(cwd.clone());
        if let Some(p1) = cwd.parent() {
            bases.push(p1.to_path_buf());
            if let Some(p2) = p1.parent() {
                bases.push(p2.to_path_buf());
            }
        }
    }
    if let Ok(exe) = std::env::current_exe() {
        if let Some(dir) = exe.parent() {
            let mut cur = Some(dir);
            for _ in 0..5 {
                if let Some(d) = cur {
                    bases.push(d.to_path_buf());
                    cur = d.parent();
                }
            }
        }
    }
    for b in bases {
        if b.join("docker-compose.yml").exists() || b.join(".env.example").exists() {
            return Some(b);
        }
    }
    None
}

/// Auto-detect IrineCore `env/GameRes` relative to CWD or executable without hardcoding host paths.
pub fn detect_default_gameres_path() -> String {
    let mut bases = Vec::new();
    if let Ok(cwd) = std::env::current_dir() {
        bases.push(cwd);
    }
    if let Ok(exe) = std::env::current_exe() {
        if let Some(dir) = exe.parent() {
            bases.push(dir.to_path_buf());
        }
    }

    let rel_candidates = [
        "env/GameRes",
        "../env/GameRes",
        "../../env/GameRes",
        "../../../env/GameRes",
        "../../../../env/GameRes",
        "GameRes",
    ];

    for base in bases {
        for rel in rel_candidates {
            let p = base.join(rel);
            if p.join("resource").exists() || p.join("Resource").exists() {
                if let Ok(canon) = p.canonicalize() {
                    let s = canon.to_string_lossy().to_string();
                    return s.strip_prefix(r"\\?\").unwrap_or(&s).to_string();
                }
                return p.to_string_lossy().to_string();
            }
        }
    }

    "env/GameRes".to_string()
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn migrates_legacy_config_json() {
        let raw = r#"{
            "db_host": "10.0.0.5",
            "db_port": 11433,
            "db_user": "sa",
            "db_password": "secret",
            "trust_cert": true,
            "gameres_path": "env/GameRes",
            "dark_mode": true,
            "mail_sender": "[GM] Test"
        }"#;
        let legacy: LegacyAppConfig = serde_json::from_str(raw).unwrap();
        assert_eq!(legacy.db_host, "10.0.0.5");
        assert_eq!(legacy.db_port, 11433);
    }

    #[test]
    fn parses_env_and_ini_ports() {
        let mut env = HashMap::new();
        parse_dotenv("MSSQL_PORT=11433\nLOGIN_PORT=\"24300\"\n# comment\n", &mut env);
        assert_eq!(env.get("MSSQL_PORT").map(String::as_str), Some("11433"));
        assert_eq!(env.get("LOGIN_PORT").map(String::as_str), Some("24300"));
        assert_eq!(
            find_ini_port("[Connection]\nClientAcceptPort=14309 ; test\n", &["ClientAcceptPort"]),
            Some(14309)
        );
    }

    #[test]
    fn imports_lan_docker_compose_ps_ports_and_disables_internal_daemons() {
        let sample = r#"
NAME                  IMAGE                                       COMMAND                   SERVICE               CREATED         STATUS                   PORTS
irine-cashserver      ghcr.io/irinecore/irinecore-server:latest   "/usr/local/bin/irin…"   irine-cashserver      3 minutes ago   Up 3 minutes (healthy)   2600/tcp, 3000/tcp, 12600/tcp
irine-database        irinecore-mssql:2022                        "/opt/dn-init/script…"   irine-database        3 minutes ago   Up 3 minutes (healthy)   0.0.0.0:1433->1433/tcp, [::]:1433->1433/tcp
irine-dbserver        ghcr.io/irinecore/irinecore-server:latest   "/usr/local/bin/irin…"   irine-dbserver        3 minutes ago   Up 3 minutes (healthy)   2600/tcp, 3000/tcp
irine-gameserver      ghcr.io/irinecore/irinecore-server:latest   "/usr/local/bin/irin…"   irine-gameserver      3 minutes ago   Up 2 minutes (healthy)   0.0.0.0:15000->15000/tcp, 0.0.0.0:15100-15110->15100-15110/udp
irine-loginserver     ghcr.io/irinecore/irinecore-server:latest   "/usr/local/bin/irin…"   irine-loginserver     3 minutes ago   Up 2 minutes (healthy)   0.0.0.0:14300->14300/tcp
irine-logserver       ghcr.io/irinecore/irinecore-server:latest   "/usr/local/bin/irin…"   irine-logserver       3 minutes ago   Up 3 minutes (healthy)   3000/tcp
irine-masterserver    ghcr.io/irinecore/irinecore-server:latest   "/usr/local/bin/irin…"   irine-masterserver    3 minutes ago   Up 3 minutes (healthy)   8000/tcp, 9000/tcp
irine-villageserver   ghcr.io/irinecore/irinecore-server:latest   "/usr/local/bin/irin…"   irine-villageserver   3 minutes ago   Up 2 minutes (healthy)   0.0.0.0:14400->14400/tcp
irine-webserver       irinecore-webserver:nginx                   "/docker-entrypoint.…"   irine-webserver       3 minutes ago   Up 3 minutes (healthy)   0.0.0.0:18443->80/tcp, [::]:18443->80/tcp
"#;
        let mut prof = ServerProfile::default();
        prof.apply_local_full_preset();
        let (exposed, internal) = prof.import_docker_compose_ps(sample);
        assert_eq!(exposed, 5);
        assert_eq!(internal, 5);
        assert_eq!(prof.db_port, 1433);
        let web = prof.endpoints.iter().find(|e| e.id == "webserver").unwrap();
        assert_eq!(web.port, 18443);
        assert!(web.enabled);
        let cash = prof.endpoints.iter().find(|e| e.id == "cash").unwrap();
        assert!(!cash.enabled);
    }
}
