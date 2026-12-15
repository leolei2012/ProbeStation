#include "projectfolder.h"
#include "projects.h"
#include "window.h"
#include <QtTest>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>

using namespace ps;

namespace {
QJsonObject readObject(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(file.readAll()).object();
}

enum class Operation { CancelEditor, Create, SaveAs };

// Exercise the real modal dialogs. Always dismiss unexpected prompts, including a
// validation message nested inside the editor's event loop.
QString runDialog(Window &window, Projects &projects, const QString &parent, const QString &name,
                  Operation operation) {
    QString failure;
    bool sawFolder = false, sawEditor = false;
    QTimer input;
    QObject::connect(&input, &QTimer::timeout, &input, [&] {
        auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!dialog)
            return;
        auto reject = [&](const QString &reason) {
            if (failure.isEmpty())
                failure = reason;
            dialog->reject();
        };
        if (auto message = qobject_cast<QMessageBox *>(dialog))
            return reject(message->text());
        auto button = dialog->findChild<QPushButton *>("primary");
        if (!button || !failure.isEmpty())
            return reject("Unexpected dialog: " + dialog->windowTitle());
        if (dialog->objectName() == "projectFolderDialog" && !sawFolder) {
            sawFolder = true;
            auto location = dialog->findChild<QLineEdit *>("projectParent");
            auto field = dialog->findChild<QLineEdit *>("projectName");
            if (!location || !field)
                return reject("Missing folder controls");
            location->setText(QDir::toNativeSeparators(parent));
            field->setText("已有工程");
            if (button->isEnabled())
                return reject("An existing folder was accepted");
            field->setText(name);
            if (!button->isEnabled())
                return reject("A new folder was rejected");
            if (operation == Operation::Create && qEnvironmentVariableIsSet("PS_SCREENSHOTS") &&
                !dialog->grab().save("project-folder.png"))
                return reject("Could not capture project folder dialog");
        } else if (sawFolder && !sawEditor && operation != Operation::SaveAs) {
            sawEditor = true;
            bool suggestedName = false;
            for (auto line : dialog->findChildren<QLineEdit *>())
                suggestedName |= line->text() == name;
            if (!suggestedName)
                return reject("Device name did not default to the project name");
            if (operation == Operation::CancelEditor)
                return dialog->reject();
        } else {
            return reject("Unexpected dialog: " + dialog->windowTitle());
        }
        QTimer::singleShot(0, button, [button] { QTest::mouseClick(button, Qt::LeftButton); });
    });
    input.start(25);
    if (operation == Operation::SaveAs) {
        if (!projects.save(true) && failure.isEmpty())
            failure = "Save As failed: " + projects.error();
    } else {
        window.action("add");
    }
    if (failure.isEmpty() && (!sawFolder || sawEditor != (operation != Operation::SaveAs)))
        return "Missing expected modal dialog";
    return failure;
}
} // namespace

class FoldersTests : public QObject {
    Q_OBJECT
  private slots:
    void folderNames() {
        for (auto name : {"", ".", "..", "../other", "foo\\bar", "COM1.txt", "nul", "bad.", "bad:", "a*"})
            QVERIFY2(!projectFolderError(name).isEmpty(), name);
        QVERIFY(projectFolderError("压缩机 1.2 #A").isEmpty());
    }

    void createAndSaveAs() {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        QVERIFY(QDir(temp.path()).mkdir("已有工程"));
        Window window(temp.path());
        QString error;
        QVERIFY2(window.initialize(error), qPrintable(error));
        window.show();
        auto projects = window.findChild<Projects *>();
        QVERIFY(projects);
        const QString name = "压缩机试验 01";
        const QDir first(temp.filePath(name));
        error = runDialog(window, *projects, temp.path(), name, Operation::CancelEditor);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QVERIFY(!first.exists());
        QVERIFY(window.deviceList().isEmpty());
        QVERIFY(projects->recent().isEmpty());

        error = runDialog(window, *projects, temp.path(), name, Operation::Create);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        const auto entry = first.filePath(name + ".psproj");
        const auto project = readObject(entry);
        auto uuid = project["projectId"].toString();
        QVERIFY(!QUuid(uuid).isNull());
        QCOMPARE(project["device"].toObject()["name"].toString(), name);
        QCOMPARE(project["layout"].toString(), QString("layout.json"));
        QCOMPARE(readObject(first.filePath("layout.json"))["projectId"].toString(), uuid);
        QVERIFY(QDir(first.filePath("HMI/qml")).exists());
        QVERIFY(QDir(first.filePath("HMI/widgets")).exists());
        QCOMPARE(projects->path(), QFileInfo(entry).canonicalFilePath());
        QCOMPARE(window.deviceList().size(), 1);
        QVERIFY(!window.running() && !projects->modified());

        const QString copy = "压缩机试验 02";
        error = runDialog(window, *projects, temp.path(), copy, Operation::SaveAs);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        const QDir second(temp.filePath(copy));
        const auto copyEntry = second.filePath(copy + ".psproj");
        const auto copyId = readObject(copyEntry)["projectId"].toString();
        QVERIFY(!QUuid(copyId).isNull() && copyId != uuid);
        QCOMPARE(readObject(second.filePath("layout.json"))["projectId"].toString(), copyId);
        QCOMPARE(projects->path(), QFileInfo(copyEntry).canonicalFilePath());
        QCOMPARE(window.deviceList().first().toMap()["name"].toString(), copy);
        QCOMPARE(window.deviceName(), name);
        QCOMPARE(readObject(entry), project);
        QVERIFY(!window.running() && !projects->modified());
    }
};

QTEST_MAIN(FoldersTests)
#include "folders_tests.moc"
