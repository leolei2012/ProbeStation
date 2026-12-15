use serde::{Deserialize, Serialize};
use std::fs::{self, OpenOptions};
use std::io::{BufRead, BufReader, Write};
use std::path::{Path, PathBuf};
use std::process::{Child, ChildStdin, Command, Stdio};
use std::sync::{Arc, Condvar, Mutex};
use std::thread;
use std::time::{Duration, Instant};
use tauri::{AppHandle, Emitter, Manager};

use crate::win_job::JobGuard;

const RESTART_EXIT_CODE: i32 = 75;
const READY_PREFIX: &str = "PROBESTATION_READY ";

#[derive(Debug, Clone, Deserialize)]
#[serde(rename_all = "camelCase")]
#[allow(dead_code)]
pub struct ReadyPayload {
    pub web_host: String,
    pub web_port: u16,
    pub mcp_enabled: bool,
    pub mcp_host: String,
    pub mcp_port: u16,
    pub slave_port: u16,
    #[serde(default)]
    pub lan_addresses: Vec<String>,
    #[serde(default)]
    pub data_dir: Option<String>,
}

#[derive(Debug, Clone, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct BackendStatus {
    pub ready: bool,
    pub web_host: String,
    pub web_port: Option<u16>,
    pub mcp_enabled: bool,
    pub mcp_port: Option<u16>,
    pub lan_addresses: Vec<String>,
    pub data_dir: String,
    pub message: String,
    pub error: Option<String>,
}

struct InnerState {
    status: BackendStatus,
    shutting_down: bool,
    restart_requested: bool,
    reset_ports: bool,
    wake_generation: u64,
    child_stdin: Option<ChildStdin>,
    child_pid: Option<u32>,
}

#[derive(Clone)]
pub struct BackendSupervisor {
    inner: Arc<(Mutex<InnerState>, Condvar)>,
    data_dir: PathBuf,
}

#[derive(Debug, Clone)]
enum BackendLaunch {
    Bundled {
        node_exe: PathBuf,
        entry_mjs: PathBuf,
        static_dir: PathBuf,
        working_dir: PathBuf,
    },
    WorkspaceDev {
        node_exe: PathBuf,
        tsx_cli: PathBuf,
        entry_ts: PathBuf,
        static_dir: PathBuf,
        working_dir: PathBuf,
    },
}

fn clean_path(path: &Path) -> PathBuf {
    #[cfg(windows)]
    {
        let s = path.to_string_lossy();
        if let Some(rest) = s.strip_prefix(r"\\?\UNC\") {
            return PathBuf::from(format!(r"\\{rest}"));
        }
        if let Some(rest) = s.strip_prefix(r"\\?\") {
            return PathBuf::from(rest);
        }
    }
    path.to_path_buf()
}

pub fn resolve_data_dir(app: &AppHandle) -> PathBuf {
    if let Ok(env_dir) = std::env::var("PROBESTATION_DATA_DIR") {
        let trimmed = env_dir.trim();
        if !trimmed.is_empty() {
            return clean_path(Path::new(trimmed));
        }
    }
    if let Ok(exe) = std::env::current_exe() {
        let exe = clean_path(&exe);
        if let Some(exe_dir) = exe.parent() {
            if exe_dir.join("portable.flag").exists() {
                return exe_dir.join("data");
            }
        }
    }
    if let Ok(local_app_data) = std::env::var("LOCALAPPDATA") {
        let trimmed = local_app_data.trim();
        if !trimmed.is_empty() {
            return clean_path(&PathBuf::from(trimmed).join("ProbeStation"));
        }
    }
    if let Ok(dir) = app.path().app_local_data_dir() {
        return clean_path(&dir);
    }
    clean_path(
        &std::env::current_dir()
            .unwrap_or_else(|_| PathBuf::from("."))
            .join("data"),
    )
}

fn check_bundled_dir(dir: &Path) -> Option<BackendLaunch> {
    let dir = clean_path(dir);
    let node_name = if cfg!(windows) { "node.exe" } else { "node" };
    let node_exe = dir.join(node_name);
    let entry_mjs = dir.join("server.mjs");
    let static_dir = dir.join("web-dist");
    if node_exe.is_file() && entry_mjs.is_file() && static_dir.is_dir() {
        Some(BackendLaunch::Bundled {
            node_exe,
            entry_mjs,
            static_dir,
            working_dir: dir,
        })
    } else {
        None
    }
}

fn find_workspace_root(start: &Path) -> Option<PathBuf> {
    let mut cur = Some(start);
    while let Some(dir) = cur {
        if dir.join("apps").join("cli").join("src").join("main.ts").is_file()
            && dir.join("node_modules").join("tsx").join("dist").join("cli.mjs").is_file()
        {
            return Some(dir.to_path_buf());
        }
        cur = dir.parent();
    }
    None
}

fn resolve_backend_launch(app: &AppHandle) -> Result<BackendLaunch, String> {
    let prefer_dev = std::env::var("PROBESTATION_DEV_BACKEND").ok().as_deref() == Some("1");

    if !prefer_dev {
        if let Ok(res_dir) = app.path().resource_dir() {
            if let Some(found) = check_bundled_dir(&res_dir.join("backend")) {
                return Ok(found);
            }
            if let Some(found) = check_bundled_dir(&res_dir.join("resources").join("backend")) {
                return Ok(found);
            }
        }
        if let Ok(exe) = std::env::current_exe() {
            if let Some(exe_dir) = exe.parent() {
                for candidate in [
                    exe_dir.join("backend"),
                    exe_dir.join("resources").join("backend"),
                ] {
                    if let Some(found) = check_bundled_dir(&candidate) {
                        return Ok(found);
                    }
                }
            }
        }
    }

    // Development fallback: locate workspace root from exe dir, cwd, or compile-time manifest dir
    let mut probe_dirs: Vec<PathBuf> = Vec::new();
    if let Ok(cwd) = std::env::current_dir() {
        probe_dirs.push(cwd);
    }
    if let Ok(exe) = std::env::current_exe() {
        if let Some(p) = exe.parent() {
            probe_dirs.push(p.to_path_buf());
        }
    }
    probe_dirs.push(PathBuf::from(env!("CARGO_MANIFEST_DIR")));

    for start in &probe_dirs {
        if let Some(root) = find_workspace_root(start) {
            if !prefer_dev {
                let staged = root
                    .join("apps")
                    .join("desktop")
                    .join("src-tauri")
                    .join("resources")
                    .join("backend");
                if let Some(found) = check_bundled_dir(&staged) {
                    return Ok(found);
                }
            }
            let node_cmd = if cfg!(windows) { "node.exe" } else { "node" };
            return Ok(BackendLaunch::WorkspaceDev {
                node_exe: PathBuf::from(node_cmd),
                tsx_cli: root.join("node_modules").join("tsx").join("dist").join("cli.mjs"),
                entry_ts: root.join("apps").join("cli").join("src").join("main.ts"),
                static_dir: root.join("apps").join("web").join("dist"),
                working_dir: root,
            });
        }
    }

    Err("未找到内置 Node 后端目录 (resources/backend/server.mjs)。请先执行 npm run stage:desktop 或重新安装应用。".to_string())
}

fn append_log(log_file: &Arc<Mutex<Option<fs::File>>>, tag: &str, line: &str) {
    if let Ok(mut guard) = log_file.lock() {
        if let Some(file) = guard.as_mut() {
            let _ = writeln!(file, "[{tag}] {line}");
        }
    }
}

fn spawn_child(launch: &BackendLaunch, data_dir: &Path, reset_ports: bool) -> Result<Child, String> {
    let data_dir = clean_path(data_dir);
    let mut cmd = match launch {
        BackendLaunch::Bundled {
            node_exe,
            entry_mjs,
            static_dir,
            working_dir,
        } => {
            let mut c = Command::new(clean_path(node_exe));
            c.arg(clean_path(entry_mjs))
                .current_dir(clean_path(working_dir))
                .env("PROBESTATION_STATIC_DIR", clean_path(static_dir));
            c
        }
        BackendLaunch::WorkspaceDev {
            node_exe,
            tsx_cli,
            entry_ts,
            static_dir,
            working_dir,
        } => {
            let mut c = Command::new(clean_path(node_exe));
            c.arg(clean_path(tsx_cli))
                .arg(clean_path(entry_ts))
                .current_dir(clean_path(working_dir))
                .env("PROBESTATION_STATIC_DIR", clean_path(static_dir));
            c
        }
    };

    if reset_ports {
        // The CLI owns validation and atomic replacement of runtime-config.json.
        cmd.arg("--reset-network-ports");
    }
    cmd.env("PROBESTATION_DATA_DIR", &data_dir)
        .env("PROBESTATION_SUPERVISED", "1")
        .env("PROBESTATION_PARENT_WATCH", "1")
        .stdin(Stdio::piped())
        .stdout(Stdio::piped())
        .stderr(Stdio::piped());

    #[cfg(windows)]
    {
        use std::os::windows::process::CommandExt;
        const CREATE_NO_WINDOW: u32 = 0x0800_0000;
        cmd.creation_flags(CREATE_NO_WINDOW);
    }

    cmd.spawn()
        .map_err(|e| format!("无法启动内置 Node 后台进程：{e}"))
}

fn navigate_main_window(app: &AppHandle, url_str: &str) {
    if let Some(win) = app.get_webview_window("main") {
        if let Ok(url) = url_str.parse::<tauri::Url>() {
            let _ = win.navigate(url);
        }
    }
}

fn navigate_to_splash(app: &AppHandle) {
    let splash_url = if cfg!(windows) {
        "http://tauri.localhost/"
    } else {
        "tauri://localhost/"
    };
    navigate_main_window(app, splash_url);
}

impl BackendSupervisor {
    pub fn start(
        app: AppHandle,
        on_tray_update: Arc<dyn Fn(&BackendStatus) + Send + Sync>,
    ) -> Self {
        let data_dir = resolve_data_dir(&app);
        let _ = fs::create_dir_all(&data_dir);
        let data_dir_str = data_dir.to_string_lossy().to_string();

        let initial = BackendStatus {
            ready: false,
            web_host: "0.0.0.0".to_string(),
            web_port: None,
            mcp_enabled: true,
            mcp_port: None,
            lan_addresses: Vec::new(),
            data_dir: data_dir_str,
            message: "正在启动本地采集引擎、Web 面板与 MCP 服务…".to_string(),
            error: None,
        };

        let inner = Arc::new((
            Mutex::new(InnerState {
                status: initial,
                shutting_down: false,
                restart_requested: false,
                reset_ports: false,
                wake_generation: 0,
                child_stdin: None,
                child_pid: None,
            }),
            Condvar::new(),
        ));

        let supervisor = Self {
            inner: Arc::clone(&inner),
            data_dir: data_dir.clone(),
        };

        let sup_thread = supervisor.clone();
        thread::spawn(move || {
            sup_thread.run_loop(app, on_tray_update);
        });

        supervisor
    }

    pub fn data_dir(&self) -> &Path {
        &self.data_dir
    }

    pub fn current_status(&self) -> BackendStatus {
        let (lock, _) = &*self.inner;
        lock.lock().unwrap().status.clone()
    }

    pub fn primary_local_url(&self) -> String {
        let status = self.current_status();
        let port = status.web_port.unwrap_or(9090);
        format!("http://127.0.0.1:{port}")
    }

    pub fn primary_lan_url(&self) -> String {
        let status = self.current_status();
        let port = status.web_port.unwrap_or(9090);
        if let Some(ip) = status.lan_addresses.first() {
            if status.web_host == "0.0.0.0" {
                return format!("http://{ip}:{port}");
            }
        }
        format!("http://127.0.0.1:{port}")
    }

    pub fn request_restart(&self, reset_ports: bool) {
        let (lock, cvar) = &*self.inner;
        let mut st = lock.lock().unwrap();
        if st.shutting_down {
            return;
        }
        st.restart_requested = true;
        st.reset_ports |= reset_ports;
        st.wake_generation += 1;
        st.status.ready = false;
        st.status.error = None;
        st.status.message = "正在重启本地后台服务…".to_string();
        // Dropping stdin signals EOF to Node (PROBESTATION_PARENT_WATCH=1) for graceful exit.
        st.child_stdin = None;
        cvar.notify_all();
    }

    pub fn shutdown_blocking(&self) {
        let pid = {
            let (lock, cvar) = &*self.inner;
            let mut st = lock.lock().unwrap();
            st.shutting_down = true;
            st.wake_generation += 1;
            // Closing stdin tells Node to flush DuckDB/SQLite, close serial ports, and exit(0).
            st.child_stdin = None;
            let p = st.child_pid;
            cvar.notify_all();
            p
        };

        if pid.is_none() {
            return;
        }
        let deadline = Instant::now() + Duration::from_secs(4);
        let (lock, _) = &*self.inner;
        while Instant::now() < deadline {
            if lock.lock().unwrap().child_pid.is_none() {
                break;
            }
            thread::sleep(Duration::from_millis(80));
        }
    }

    fn emit_status(&self, app: &AppHandle, on_tray_update: &Arc<dyn Fn(&BackendStatus) + Send + Sync>) {
        let snapshot = self.current_status();
        let _ = app.emit("backend-status", &snapshot);
        on_tray_update(&snapshot);
    }

    fn wait_until_woken(&self, seen_gen: u64) -> bool {
        let (lock, cvar) = &*self.inner;
        let mut st = lock.lock().unwrap();
        while !st.shutting_down && st.wake_generation == seen_gen {
            st = cvar.wait(st).unwrap();
        }
        !st.shutting_down
    }

    fn run_loop(
        &self,
        app: AppHandle,
        on_tray_update: Arc<dyn Fn(&BackendStatus) + Send + Sync>,
    ) {
        let job_guard = JobGuard::new();
        let log_path = self.data_dir.join("desktop-backend.log");
        let log_file = Arc::new(Mutex::new(
            OpenOptions::new()
                .create(true)
                .write(true)
                .truncate(true)
                .open(&log_path)
                .ok(),
        ));

        loop {
            let launch = match resolve_backend_launch(&app) {
                Ok(l) => l,
                Err(err) => {
                    let seen_gen = {
                        let (lock, _) = &*self.inner;
                        let mut st = lock.lock().unwrap();
                        st.status.ready = false;
                        st.status.error = Some(err);
                        st.wake_generation
                    };
                    self.emit_status(&app, &on_tray_update);
                    if !self.wait_until_woken(seen_gen) {
                        break;
                    }
                    continue;
                }
            };

            let reset_ports = {
                let (lock, _) = &*self.inner;
                let mut st = lock.lock().unwrap();
                if st.shutting_down {
                    break;
                }
                std::mem::take(&mut st.reset_ports)
            };
            let mut child = match spawn_child(&launch, &self.data_dir, reset_ports) {
                Ok(c) => c,
                Err(err) => {
                    let seen_gen = {
                        let (lock, _) = &*self.inner;
                        let mut st = lock.lock().unwrap();
                        st.status.ready = false;
                        st.status.error = Some(err);
                        st.wake_generation
                    };
                    self.emit_status(&app, &on_tray_update);
                    if !self.wait_until_woken(seen_gen) {
                        break;
                    }
                    continue;
                }
            };

            if let Some(ref job) = job_guard {
                job.assign(&child);
            }

            let pid = child.id();
            let stdin = child.stdin.take();
            let stdout = child.stdout.take();
            let stderr = child.stderr.take();

            {
                let (lock, _) = &*self.inner;
                let mut st = lock.lock().unwrap();
                st.child_stdin = stdin;
                st.child_pid = Some(pid);
                st.restart_requested = false;
                st.status.ready = false;
                st.status.error = None;
                st.status.message = "正在启动本地采集引擎、Web 面板与 MCP 服务…".to_string();
            }
            self.emit_status(&app, &on_tray_update);

            // Stderr reader: capture meaningful error lines for friendly splash screen display
            let stderr_lines = Arc::new(Mutex::new(Vec::<String>::new()));
            let stderr_handle = stderr.map(|err_io| {
                let lines_clone = Arc::clone(&stderr_lines);
                let log_clone = Arc::clone(&log_file);
                thread::spawn(move || {
                    let reader = BufReader::new(err_io);
                    for line in reader.lines().map_while(Result::ok) {
                        append_log(&log_clone, "ERR", &line);
                        let trimmed = line.trim();
                        if !trimmed.is_empty() {
                            if let Ok(mut guard) = lines_clone.lock() {
                                guard.push(trimmed.to_string());
                                if guard.len() > 24 {
                                    guard.remove(0);
                                }
                            }
                        }
                    }
                })
            });
            let stdout_handle = stdout.map(|out| {
                let sup = self.clone();
                let app_clone = app.clone();
                let tray_cb = Arc::clone(&on_tray_update);
                let log_clone = Arc::clone(&log_file);
                thread::spawn(move || {
                    let reader = BufReader::new(out);
                    for line in reader.lines().map_while(Result::ok) {
                        append_log(&log_clone, "OUT", &line);
                        if let Some(json_str) = line.strip_prefix(READY_PREFIX) {
                            if let Ok(payload) = serde_json::from_str::<ReadyPayload>(json_str) {
                                let port = payload.web_port;
                                {
                                    let (lock, _) = &*sup.inner;
                                    let mut st = lock.lock().unwrap();
                                    st.status.ready = true;
                                    st.status.web_host = payload.web_host;
                                    st.status.web_port = Some(port);
                                    st.status.mcp_enabled = payload.mcp_enabled;
                                    st.status.mcp_port = Some(payload.mcp_port);
                                    st.status.lan_addresses = payload.lan_addresses;
                                    if let Some(dd) = payload.data_dir {
                                        st.status.data_dir = dd;
                                    }
                                    st.status.error = None;
                                    st.status.message = format!("服务运行中（端口 {port}）");
                                }
                                sup.emit_status(&app_clone, &tray_cb);
                                navigate_main_window(&app_clone, &format!("http://127.0.0.1:{port}/"));
                            }
                        }
                    }
                })
            });

            // Poll child exit so we can also force-kill if shutting down takes too long
            let exit_code: Option<i32> = loop {
                match child.try_wait() {
                    Ok(Some(status)) => break status.code(),
                    Ok(None) => {
                        let should_stop = {
                            let (lock, _) = &*self.inner;
                            let st = lock.lock().unwrap();
                            st.shutting_down || st.restart_requested
                        };
                        if should_stop {
                            // Wait up to 3.5 seconds for graceful shutdown after stdin EOF, then kill.
                            let grace = Instant::now() + Duration::from_millis(3500);
                            let mut code = None;
                            while Instant::now() < grace {
                                if let Ok(Some(status)) = child.try_wait() {
                                    code = status.code();
                                    break;
                                }
                                thread::sleep(Duration::from_millis(80));
                            }
                            if code.is_none() {
                                let _ = child.kill();
                                code = child.wait().ok().and_then(|s| s.code());
                            }
                            break code;
                        }
                        thread::sleep(Duration::from_millis(100));
                    }
                    Err(_) => break None,
                }
            };

            if let Some(h) = stdout_handle {
                let _ = h.join();
            }
            if let Some(h) = stderr_handle {
                let _ = h.join();
            }

            let (shutting_down, restart_requested, seen_gen) = {
                let (lock, _) = &*self.inner;
                let mut st = lock.lock().unwrap();
                st.child_stdin = None;
                st.child_pid = None;
                st.status.ready = false;
                (st.shutting_down, st.restart_requested, st.wake_generation)
            };

            if shutting_down {
                break;
            }

            if exit_code == Some(RESTART_EXIT_CODE) || restart_requested {
                append_log(&log_file, "HOST", "检测到服务重启请求，正在按最新配置重启后端…");
                thread::sleep(Duration::from_millis(180));
                continue;
            }

            let reason = stderr_lines
                .lock()
                .ok()
                .and_then(|lines| {
                    if let Some(fail_line) = lines.iter().rev().find(|l| l.contains("[启动失败]")) {
                        return Some(fail_line.clone());
                    }
                    if let Some(err_line) = lines.iter().find(|l| l.starts_with("Error:") || l.contains("Error:")) {
                        return Some(err_line.clone());
                    }
                    let summary: Vec<String> = lines
                        .iter()
                        .filter(|l| !l.starts_with("Node.js v"))
                        .cloned()
                        .collect();
                    if summary.is_empty() {
                        None
                    } else {
                        Some(summary.into_iter().rev().take(4).collect::<Vec<_>>().into_iter().rev().collect::<Vec<_>>().join("\n"))
                    }
                })
                .unwrap_or_else(|| {
                    format!(
                        "后台服务异常退出（退出码：{}）。详细日志请查看数据目录下的 desktop-backend.log。",
                        exit_code.map(|c| c.to_string()).unwrap_or_else(|| "未知".to_string())
                    )
                });

            {
                let (lock, _) = &*self.inner;
                let mut st = lock.lock().unwrap();
                st.status.ready = false;
                st.status.error = Some(reason);
                st.status.message = "本地后台服务未能启动".to_string();
            }
            self.emit_status(&app, &on_tray_update);
            navigate_to_splash(&app);

            if !self.wait_until_woken(seen_gen) {
                break;
            }
        }
    }
}
