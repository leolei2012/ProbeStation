#include "window.h"
#include "sheets.h"
#include <QtWidgets>

namespace ps {
void Window::backupProject() {
    if (backingUp || closing)
        return;
    if (!failedBatches.isEmpty()) {
        notify("有未保存的采样，请先检查存储错误", true);
        return;
    }
    auto folder = root + "/backups/" + QDateTime::currentDateTimeUtc().toString("yyyyMMdd-HHmmss-zzz");
    if (!QDir().mkpath(folder + ".partial")) {
        notify("无法创建备份目录", true);
        return;
    }
    QString error;
    if (!config.backup(folder + ".partial/profiles.sqlite", error)) {
        notify(error, true);
        return;
    }
    // Restored copies run independently with the consolidated history. Do not list closed
    // projects whose external databases were not part of this snapshot.
    {
        Config snapshot;
        if (!snapshot.open(folder + ".partial/profiles.sqlite", error))
            return notify(error, true);
        const auto saved = snapshot.devices(error);
        if (!error.isEmpty())
            return notify(error, true);
        for (const auto &profile : saved)
            if (!devices.contains(profile.id) && !snapshot.remove(profile.id, error))
                return notify(error, true);
    }
    backingUp = true;
    flush();
    work([this, folder] {
        try {
            history.backup(folder + ".partial/history.duckdb");
            if (!QDir().rename(folder + ".partial", folder))
                throw std::runtime_error("备份目录无法完成重命名");
            post([this, folder] {
                backingUp = false;
                QSettings s(root + "/layout.ini", QSettings::IniFormat);
                s.setValue("backup/last", QDateTime::currentMSecsSinceEpoch());
                notify("设备、采样和实验已备份到 " + QDir::toNativeSeparators(folder));
            });
        } catch (...) {
            post([this] { backingUp = false; });
            throw;
        }
    });
}
void Window::maintenanceSettings() {
    QSettings s(root + "/layout.ini", QSettings::IniFormat);
    QDialog dlg(this);
    dlg.setWindowTitle("自动备份和数据保留");
    auto f = new QFormLayout(&dlg);
    auto spin = [&](QString key) {
        auto w = new QSpinBox;
        w->setRange(0, 36500);
        w->setValue(s.value(key, 0).toInt());
        return w;
    };
    auto daily = new QCheckBox("每 24 小时在本机 backups 目录创建数据库副本");
    daily->setChecked(s.value("backup/enabled").toBool());
    f->addRow(daily);
    auto global = spin("retain/all");
    global->setSpecialValueText("永久");
    global->setSuffix(" 天");
    f->addRow("默认保留", global);
    QString key = "retain/" + QString::number(selected);
    auto own = spin(key);
    own->setMinimum(-1);
    own->setValue(s.value(key, -1).toInt());
    own->setSpecialValueText("跟随默认");
    own->setSuffix(" 天");
    if (selected)
        f->addRow(devices.value(selected).name, own);
    else
        own->setParent(&dlg), own->hide();
    f->addRow(new QLabel("0 "
                         "天表示永久。开启清理后每小时清理到期数据，保留锁定实验。\n备份保留在本机 backups 目录，"
                         "建议定期复制到另一块磁盘。"));
    auto box = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    f->addRow(box);
    connect(box, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(box, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    if (!dlg.exec())
        return;
    if ((global->value() > 0 || own->value() > 0) &&
        QMessageBox::warning(this, "确认保留策略", "到期数据会自动删除，请确认已备份。",
                             QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes)
        return;
    s.setValue("backup/enabled", daily->isChecked());
    s.setValue("retain/all", global->value());
    if (selected)
        s.setValue(key, own->value());
    s.sync();
    maintenance();
}
void Window::maintenance() {
    if (closing || !failedBatches.isEmpty() || backingUp)
        return;
    QSettings s(root + "/layout.ini", QSettings::IniFormat);
    const auto now = QDateTime::currentMSecsSinceEpoch();
    if (s.value("backup/enabled").toBool() && now - s.value("backup/last").toLongLong() >= 86400000) {
        backupProject();
        return;
    }
    QMap<int, qint64> cutoffs;
    for (auto &d : devices) {
        int days = s.value("retain/" + QString::number(d.id), -1).toInt();
        if (days < 0)
            days = s.value("retain/all").toInt();
        if (days > 0)
            cutoffs[d.id] = now - days * 86400000LL;
    }
    if (cutoffs.isEmpty())
        return;
    flush();
    work([this, cutoffs] {
        qint64 n = 0;
        for (auto i = cutoffs.begin(); i != cutoffs.end(); ++i)
            n += history.expire(i.key(), i.value());
        if (n)
            post([this, n] { notify(QString("按保留策略清理了 %1 条记录").arg(n)); });
    });
}
void Window::restoreBackup() {
    auto dir = QFileDialog::getExistingDirectory(this, "选择备份目录，以新工程打开", root + "/backups");
    if (dir.isEmpty())
        return;
    auto copy = root + "/restored/" + QUuid::createUuid().toString(QUuid::WithoutBraces);
    if (dir.endsWith(".partial") || !QDir().mkpath(copy) ||
        !QFile::copy(dir + "/profiles.sqlite", copy + "/profiles.sqlite") ||
        !QFile::copy(dir + "/history.duckdb", copy + "/history.duckdb")) {
        notify("请选择完整的备份目录", true);
        return;
    }
    if (!QProcess::startDetached(QCoreApplication::applicationFilePath(), {"--data-dir", copy}))
        notify("无法打开恢复的副本", true);
}
void Window::batchExport() {
    auto r = range();
    if (r.from >= r.to || devices.isEmpty()) {
        notify("请先在历史数据页选择有效时段");
        return;
    }
    QDialog dialog(this);
    dialog.setWindowTitle("批量导出历史");
    dialog.resize(560, 420);
    auto layout = new QVBoxLayout(&dialog);
    layout->addWidget(new QLabel("本地时间   " + clockText(r.from, true) + " → " + clockText(r.to, true)));
    auto options = new QListWidget;
    layout->addWidget(options);
    for (auto &d : devices) {
        auto item =
            new QListWidgetItem(QString("#%1  %2  ·  %3").arg(d.id).arg(d.name, d.endpoint()), options);
        item->setData(Qt::UserRole, d.id);
        item->setCheckState(d.id == selected ? Qt::Checked : Qt::Unchecked);
    }
    auto type = new QComboBox;
    type->addItems({"CSV", "Excel"});
    layout->addWidget(type);
    auto action = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    layout->addWidget(action);
    auto all = action->addButton("全部选择", QDialogButtonBox::ActionRole);
    connect(all, &QPushButton::clicked, &dialog, [options] {
        for (int i = 0; i < options->count(); ++i)
            options->item(i)->setCheckState(Qt::Checked);
    });
    connect(action, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(action, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (!dialog.exec())
        return;
    QList<int> targets;
    for (int i = 0; i < options->count(); ++i)
        if (options->item(i)->checkState() == Qt::Checked)
            targets << options->item(i)->data(Qt::UserRole).toInt();
    if (targets.isEmpty())
        return;
    auto parent = QFileDialog::getExistingDirectory(this, "选择导出位置");
    if (parent.isEmpty())
        return;
    auto dest = parent + "/ProbeStation-" + QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss-zzz");
    if (!QDir(parent).mkdir(QFileInfo(dest).fileName())) {
        notify("无法创建独立导出目录", true);
        return;
    }
    bool excel = type->currentIndex() == 1;
    auto stop = std::make_shared<std::atomic_bool>(false);
    auto bar = new QProgressDialog("正在导出…", "停止后续导出", 0, targets.size(), this);
    bar->setAutoClose(false);
    bar->setAutoReset(false);
    bar->setValue(0);
    bar->show();
    connect(bar, &QProgressDialog::canceled, this, [stop] { *stop = true; });
    flush();
    work([this, targets, stop, dest, r, excel, bar] {
        QStringList errors;
        int finished = 0, i = 0;
        for (auto id : targets) {
            if (*stop)
                break;
            auto path = QString("%1/device-%2").arg(dest).arg(id) + (excel ? ".xlsx" : ".csv");
            Range range{id, r.from, r.to};
            try {
                if (excel)
                    historyBook(history, range, path);
                else
                    history.exportCsv(range, path);
                ++finished;
            } catch (const std::exception &e) {
                errors << QString("#%1 · ").arg(id) + QString::fromUtf8(e.what());
            }
            ++i;
            post([bar, i] { bar->setValue(i); });
        }
        post([this, errors, finished, bar, dest] {
            bar->close();
            bar->deleteLater();
            auto msg = QString("已导出 %1 个文件 · ").arg(finished) + QDir::toNativeSeparators(dest);
            if (!errors.isEmpty())
                msg += "\n" + errors.join("\n");
            notify(msg, !errors.isEmpty());
        });
    });
}
} // namespace ps
