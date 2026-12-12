mod backend;
mod win_job;

use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::Arc;
use tauri::menu::{Menu, MenuItem, PredefinedMenuItem};
use tauri::tray::{MouseButton, MouseButtonState, TrayIconBuilder, TrayIconEvent};
use tauri::{AppHandle, Manager, State, WindowEvent};

use backend::{BackendStatus, BackendSupervisor};
use win_job::{copy_text_to_clipboard, open_path_in_shell, open_url_in_browser};

struct AppState {
    supervisor: BackendSupervisor,
    quitting: Arc<AtomicBool>,
}

fn show_main_window(app: &AppHandle) {
    if let Some(win) = app.get_webview_window("main") {
        let _ = win.unminimize();
        let _ = win.show();
        let _ = win.set_focus();
    }
}

#[tauri::command]
fn get_backend_status(state: State<'_, AppState>) -> BackendStatus {
    state.supervisor.current_status()
}

#[tauri::command]
fn retry_backend(state: State<'_, AppState>) {
    state.supervisor.request_restart();
}

#[tauri::command]
fn reset_network_config(state: State<'_, AppState>) -> Result<(), String> {
    state.supervisor.reset_network_config_and_restart()
}

#[tauri::command]
fn open_data_dir(state: State<'_, AppState>) -> Result<(), String> {
    open_path_in_shell(&state.supervisor.data_dir().to_string_lossy())
}

fn format_status_label(status: &BackendStatus) -> String {
    if status.error.is_some() {
        return "状态：启动失败（点击主界面查看）".to_string();
    }
    match (status.ready, status.web_port) {
        (true, Some(web_port)) => {
            if status.mcp_enabled {
                if let Some(mcp_port) = status.mcp_port {
                    return format!("运行中 · Web :{web_port} · MCP :{mcp_port}");
                }
            }
            format!("运行中 · Web :{web_port}")
        }
        _ => "状态：后台服务启动中…".to_string(),
    }
}

#[cfg_attr(mobile, tauri::mobile_entry_point)]
pub fn run() {
    let quitting = Arc::new(AtomicBool::new(false));
    let quitting_for_window = Arc::clone(&quitting);

    tauri::Builder::default()
        .plugin(tauri_plugin_single_instance::init(|app, _args, _cwd| {
            show_main_window(app);
        }))
        .invoke_handler(tauri::generate_handler![
            get_backend_status,
            retry_backend,
            reset_network_config,
            open_data_dir
        ])
        .setup(move |app| {
            let open_item = MenuItem::with_id(app, "open", "打开 ProbeStation", true, None::<&str>)?;
            let status_item = MenuItem::with_id(app, "status", "状态：后台服务启动中…", false, None::<&str>)?;
            let sep1 = PredefinedMenuItem::separator(app)?;
            let open_browser_item = MenuItem::with_id(app, "open_browser", "在默认浏览器中打开", true, None::<&str>)?;
            let copy_lan_item = MenuItem::with_id(app, "copy_lan", "复制局域网访问地址", true, None::<&str>)?;
            let open_data_item = MenuItem::with_id(app, "open_data", "打开数据目录", true, None::<&str>)?;
            let sep2 = PredefinedMenuItem::separator(app)?;
            let restart_item = MenuItem::with_id(app, "restart", "重启后台服务", true, None::<&str>)?;
            let quit_item = MenuItem::with_id(app, "quit", "退出 ProbeStation", true, None::<&str>)?;

            let tray_menu = Menu::with_items(
                app,
                &[
                    &open_item,
                    &status_item,
                    &sep1,
                    &open_browser_item,
                    &copy_lan_item,
                    &open_data_item,
                    &sep2,
                    &restart_item,
                    &quit_item,
                ],
            )?;

            let status_item_cb = status_item.clone();
            let on_tray_update = Arc::new(move |status: &BackendStatus| {
                let _ = status_item_cb.set_text(format_status_label(status));
            });

            let supervisor = BackendSupervisor::start(app.handle().clone(), on_tray_update);

            app.manage(AppState {
                supervisor: supervisor.clone(),
                quitting: Arc::clone(&quitting),
            });

            let mut tray_builder = TrayIconBuilder::with_id("main-tray")
                .menu(&tray_menu)
                .tooltip("ProbeStation — 本地 Modbus / 可视化 / MCP 服务")
                .show_menu_on_left_click(false)
                .on_tray_icon_event(|tray, event| {
                    if let TrayIconEvent::Click {
                        button: MouseButton::Left,
                        button_state: MouseButtonState::Up,
                        ..
                    } = event
                    {
                        show_main_window(tray.app_handle());
                    }
                })
                .on_menu_event(|app, event| {
                    let state = app.state::<AppState>();
                    match event.id.as_ref() {
                        "open" => show_main_window(app),
                        "open_browser" => {
                            let url = state.supervisor.primary_local_url();
                            let _ = open_url_in_browser(&url);
                        }
                        "copy_lan" => {
                            let url = state.supervisor.primary_lan_url();
                            let _ = copy_text_to_clipboard(&url);
                        }
                        "open_data" => {
                            let _ = open_path_in_shell(&state.supervisor.data_dir().to_string_lossy());
                        }
                        "restart" => {
                            state.supervisor.request_restart();
                        }
                        "quit" => {
                            state.quitting.store(true, Ordering::SeqCst);
                            state.supervisor.shutdown_blocking();
                            app.exit(0);
                        }
                        _ => {}
                    }
                });

            if let Some(icon) = app.default_window_icon() {
                tray_builder = tray_builder.icon(icon.clone());
            }
            let _tray = tray_builder.build(app)?;

            Ok(())
        })
        .on_window_event(move |window, event| {
            if let WindowEvent::CloseRequested { api, .. } = event {
                if !quitting_for_window.load(Ordering::SeqCst) {
                    // Hide to system tray so polling, LAN Web UI, and MCP stay alive in the background.
                    api.prevent_close();
                    let _ = window.hide();
                }
            }
        })
        .run(tauri::generate_context!())
        .expect("error while running ProbeStation desktop application");
}
