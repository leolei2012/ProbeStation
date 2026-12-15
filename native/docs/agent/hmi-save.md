## 保存与更新

- 首次创建用 `create_hmi_page`，传 `device_id`、`name`、`type` 和完整的 `tiles` 或 `source`。可带上读取页面时的 `expected`。移除预览专用的 `render`、`width`、`height`、`scroll_y`。
- 更新用 `update_hmi_page`，传 `device_id`、`page_id` 和最新的 HMI 版本 `expected`。替换卡片时传完整数组，保留无关组件和未修改定时器的 `timerId`。更换页面类型时新建界面。
- 版本冲突先重读并合并。桌面正在编辑时，等用户完成保存或取消。文件工程保存在自己的 HMI 目录，临时工程返回 `storage: "local"`。
- 核对 `saved` 和返回的 `page.page_id`，用该编号重新读取、截图。设计界面无需启动设备或触发控制。按钮和定时写入使用原始值，定时器需要手动启动。
