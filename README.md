# ProbeStation

| 目录 | 用途 | 入口 |
| --- | --- | --- |
| [native](native/README.md) | C++20 后端与 Qt 6 Quick / QML 桌面工作台 | 构建后运行 `native\dist\ProbeStation.exe` |
| [legacy](legacy/README.md) | 原有 TypeScript 工程，保留 Web、命令行、桌面端和服务 | 在 `legacy` 下执行原来的 npm 命令 |

## Windows 快速开始

有便携包时，解压完整目录后双击 `ProbeStation.exe`。从源码构建时，在仓库根目录打开 PowerShell，执行以下命令。

```powershell
.\native\build.ps1
.\native\dist\ProbeStation.exe
```

**文件 → 新建工程** 会为一台设备创建独立文件夹。以其中的 `.psproj` 为入口打开工程，同目录的 `layout.json` 记录界面索引和上次查看的页面，`HMI/` 保存每个界面的 JSON、整页 QML 和小组件，`data/history.duckdb` 保存该工程的采样和实验。迁移时请先关闭工程，再复制整个文件夹。

按 **Ctrl+O** 打开 `examples/WidgetsDemo/WidgetsDemo.psproj`，点击左侧工程名旁的播放图标。可以继续打开其他工程，在左侧展开工程名切换页面。右键工程名进入 **工程设置**，也可以单独打开 **通信设置**。历史数据页默认在上方显示采样明细，通过 **视图 → 历史趋势曲线** 显示或隐藏下方曲线。展开左侧工程可进入 **固件** 页管理和升级设备。进入 HMI 页，通过 **视图 → 添加小组件** [预览组件并绑定点位](native/widgets/README.md)，也可以[导入整页 QML](native/examples/README.md)。点击工程栏底部的齿轮 **设置** 或按 **Ctrl+,** 打开软件设置。可在 **设置 → 关闭窗口时** 选择最小化到系统托盘，后台继续采集和监听。使用说明见[原生版文档](native/README.md)，服务接入见 [Qt API](native/API.md)。

## 继续运行旧版

```powershell
Set-Location .\legacy
npm ci   # 首次安装依赖时执行
npm start
```

旧版原有的应用、包、脚本、文档和本地数据目录现在都位于 `legacy\` 下。原先指向仓库根目录的启动快捷方式、脚本工作目录和自定义路径请相应调整。不要让两个程序同时占用同一串口或监听端口。

仓库只在根目录维护 Git 历史。两份工程独立构建，依赖、运行数据和生成的二进制文件不纳入版本控制。
