#include "runtime_log.h"
#include <QtTest>
#include <QApplication>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif
using ps::RuntimeLog;

class RuntimeTests : public QObject {
    Q_OBJECT
  private slots:
    void localHistory() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        {
            RuntimeLog log(root.path());
            RuntimeLog::event("project.menu", 7, 1);
            qWarning("qrc:/ui/ProjectRail.qml:327: warning not exposed to MCP");
            qWarning("Authorization: Bearer example-secret");
        }
        QFile notes(RuntimeLog::folder(root.path()) + "/crash-notes.txt");
        QVERIFY(notes.open(QIODevice::WriteOnly));
        notes.write("private notes");
        notes.close();
        QFile file(RuntimeLog::folder(root.path()) + "/runtime.jsonl");
        QVERIFY(file.open(QIODevice::ReadOnly));
        auto log = file.readAll();
        QVERIFY(log.contains("warning not exposed to MCP"));
        QVERIFY(!log.contains("example-secret"));
        file.close();
        auto result = RuntimeLog::summary(root.path(), 4);
        QVERIFY(!result.contains("lastCrash"));
        const auto events = result["events"].toArray();
        QCOMPARE(events.size(), 4);
        QCOMPARE(events.first()["event"].toString(), "app.exit");
        QCOMPARE(events.last()["deviceId"].toInt(), 7);
        QVERIFY(!QJsonDocument(result).toJson().contains("warning not exposed"));
        QVERIFY(file.open(QIODevice::Append));
        QVERIFY(file.resize(1024 * 1024));
        file.close();
        { RuntimeLog next(root.path()); }
        QVERIFY(QFileInfo::exists(RuntimeLog::folder(root.path()) + "/runtime.1.jsonl"));
        QVERIFY(file.size() < 1024);
    }
#ifdef Q_OS_WIN
    void postMortem_data() {
        QTest::addColumn<QString>("kind");
        QTest::newRow("Qt fatal") << "qt.fatal";
        QTest::newRow("native error") << "native";
    }
    void postMortem() {
        QFETCH(QString, kind);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QProcess child;
        child.start(QCoreApplication::applicationFilePath(), {"-platform", "offscreen", "--fixture", kind, root.path()});
        QVERIFY(child.waitForFinished(20000));
        QCOMPARE(child.exitCode(), 87);
        RuntimeLog restarted(root.path());
        const auto summary = RuntimeLog::summary(root.path(), 10);
        auto crash = summary["lastCrash"].toObject();
        auto stack = crash["stack"].toArray();
        QVERIFY(stack.size() > 2);
        QVERIFY(stack[0].toString().startsWith(kind));
        QVERIFY(QJsonDocument(stack).toJson().contains("runtime_tests.exe+0x"));
        QVERIFY(crash["hasDump"].toBool());
        QFile dump(RuntimeLog::folder(root.path()) + "/" + QFileInfo(crash["file"].toString()).completeBaseName() + ".dmp");
        QVERIFY(dump.open(QIODevice::ReadOnly));
        QCOMPARE(dump.read(4), "MDMP");
        if (kind == "qt.fatal")
            QCOMPARE(summary["events"][1]["source"].toString(), "qrc:/ui/ProjectRail.qml:327");
    }
#endif
};

#ifdef Q_OS_WIN
static LONG WINAPI stopFixture(EXCEPTION_POINTERS *) {
    std::_Exit(87);
}
#endif
int main(int argc, char **argv) {
    QApplication app(argc, argv);
#ifdef Q_OS_WIN
    const auto args = app.arguments();
    if (args.size() == 4 && args[1] == "--fixture") {
        // Exercise the same handlers as production in an isolated process without
        // showing Windows errors or creating system crash reports for the fixture.
        SetUnhandledExceptionFilter(stopFixture);
        qInstallMessageHandler([](QtMsgType type, const QMessageLogContext &, const QString &) {
            if (type == QtFatalMsg)
                std::_Exit(87);
        });
        RuntimeLog log(args[3]);
        RuntimeLog::event("project.menu", 7, 1);
        if (args[2] == "qt.fatal")
            qFatal("fixture: qrc:/ui/ProjectRail.qml:327: handler was still running");
        RaiseException(0xe0000011, EXCEPTION_NONCONTINUABLE, 0, nullptr);
        return 1;
    }
#endif
    RuntimeTests tests;
    return QTest::qExec(&tests, argc, argv);
}
#include "runtime_tests.moc"
