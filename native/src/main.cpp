#include "window.h"
#include "runtime_log.h"
#include "panels.h"
#include "projects.h"
#include <QQuickWidget>
#include <QQmlEngine>
#include <QApplication>
#include <QMessageBox>
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    app.setOrganizationName("ProbeStation");
    app.setApplicationName("ProbeStationQt");
    app.setApplicationVersion(QStringLiteral(PROBESTATION_VERSION));
    app.setStyle("Fusion");
    QTranslator zh;
    if (zh.load("qtbase_zh_CN", QLibraryInfo::path(QLibraryInfo::TranslationsPath)))
        app.installTranslator(&zh);
    QCommandLineParser parser;
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addPositionalArgument("projects", "启动后打开一个或多个 .psproj 文件", "[projects...]");
    parser.addOption({"data-dir", "指定独立的本机数据目录", "path"});
    parser.addOption({"self-test", "隔离启动检查，仅使用临时目录"});
    parser.process(app);
    if (parser.isSet("self-test")) {
        QTemporaryDir temp;
        if (!temp.isValid())
            return 2;
        bool valid = true;
        ps::Window test(temp.path());
        QString error;
        if (!test.initialize(error))
            return 3;
        test.setAttribute(Qt::WA_DontShowOnScreen);
        auto view = test.findChild<QQuickWidget *>("workbench");
        auto panels = test.findChild<ps::Panels *>();
        if (!view || !panels)
            return 4;
        QObject::connect(view->engine(), &QQmlEngine::warnings, &test, [&](const QList<QQmlError> &errors) {
            if (!errors.isEmpty())
                valid = false;
        });
        test.show();
        // Exercise the lazy pages and independent QML engines with packaged libraries only.
        test.action("demo");
        panels->select(1);
        test.go(1);
        for (int index : {1, 2}) {
            panels->select(index);
            valid &= panels->loaded() && panels->current() == index;
        }
        panels->select(0);
        for (int page : {2, 3, 4, 5, 0})
            test.go(page);
        auto projects = test.findChild<ps::Projects *>();
        const auto entry = temp.filePath("自检/自检.psproj");
        if (!projects || !projects->saveFile(entry))
            return 6;
        test.go(1);
        if (test.running())
            test.action("toggle");
        projects->closeCurrent();
        if (test.deviceId() || !test.openProject(entry) || test.running() || test.pageIndex() != 1)
            return 7;
        QTimer::singleShot(100, &app, [&] {
            test.close();
            app.exit(valid ? 0 : 5);
        });
        return app.exec();
    }
    const QString root = QDir(parser.isSet("data-dir")
                                  ? parser.value("data-dir")
                                  : QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation))
                             .absolutePath();
    if (!QDir().mkpath(root)) {
        QMessageBox::critical(nullptr, "ProbeStation", "无法创建数据目录 " + root);
        return 1;
    }
    QLockFile lock(root + "/station.lock");
    if (!lock.tryLock(0)) {
        QMessageBox::critical(nullptr, "ProbeStation",
                              "数据目录正被使用或不可写。\n" + root +
                                  "\n如果 ProbeStation 正在后台运行，请单击系统托盘图标恢复窗口。");
        return 1;
    }
    ps::RuntimeLog runtime(root);
    ps::Window window(root);
    QString error;
    if (!window.initialize(error)) {
        ps::RuntimeLog::event("app.init_failed");
        QMessageBox::critical(nullptr, "ProbeStation", error);
        return 1;
    }
    window.enableTray();
    window.show();
    for (const auto &file : parser.positionalArguments())
        if (!window.openProject(file))
            QMessageBox::warning(&window, "无法打开工程", file + "\n请检查文件或从文件菜单打开以查看详情。");
    return app.exec();
}
