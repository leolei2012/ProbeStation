#include "editor.h"
#include "pointmanager.h"
#include "polling.h"
#include "protocol.h"
#include <QtWidgets>
#include <QSerialPortInfo>
#include <QHostAddress>

namespace ps {
namespace {
QSpinBox *spin(int n, int lo = 0, int hi = 65535) {
    auto w = new QSpinBox;
    w->setRange(lo, hi);
    w->setValue(n);
    w->setKeyboardTracking(false);
    return w;
}
QComboBox *choices(const QStringList &options, const QString &value) {
    auto w = new QComboBox;
    w->addItems(options);
    w->setCurrentText(value);
    return w;
}
// Match the text origin of a styled QLineEdit (border, padding and editor inset).
constexpr int fieldTextInset = 12;
void alignDeviceInput(QWidget *field) {
    field->setFixedHeight(34);
    if (auto number = qobject_cast<QSpinBox *>(field)) {
        // QSpinBox's internal editor bypasses the application's line-edit padding.
        auto editor = number->findChild<QLineEdit *>();
        editor->setTextMargins(fieldTextInset - 2, 0, 0, 0);
        number->setStyleSheet(R"(
            QSpinBox::up-button, QSpinBox::down-button { width:24px; border:none; }
            QSpinBox::up-button:hover, QSpinBox::down-button:hover { background:palette(midlight); border-radius:5px; }
            QSpinBox::up-arrow { image:url(:/icons/chevron-up.xpm); width:8px; height:5px; }
            QSpinBox::down-arrow { image:url(:/icons/chevron-down.xpm); width:8px; height:5px; }
        )");
    } else if (auto combo = qobject_cast<QComboBox *>(field)) {
        combo->setStyleSheet(QStringLiteral(R"(
            QComboBox:!editable { padding-left:%1px; }
            QComboBox::drop-down { width:26px; border:none; }
            QComboBox::down-arrow { image:url(:/icons/chevron-down.xpm); width:10px; height:6px; }
        )").arg(fieldTextInset - 1));
    }
}

class ConnectionForm final : public QWidget {
    QGridLayout *grid;
    QHash<QWidget *, QLabel *> labels;

  public:
    ConnectionForm() {
        auto body = new QWidget;
        body->setMaximumWidth(760);
        auto layout = new QHBoxLayout(this);
        layout->setContentsMargins(12, 18, 12, 12);
        layout->addWidget(body, 1, Qt::AlignTop);
        layout->addStretch();
        grid = new QGridLayout(body);
        grid->setContentsMargins(0, 0, 0, 0);
        grid->setHorizontalSpacing(10);
        grid->setVerticalSpacing(12);
        grid->setColumnMinimumWidth(2, 16);
        for (int column : {0, 3}) {
            grid->setColumnMinimumWidth(column, qMax(88, fontMetrics().horizontalAdvance("采集周期 (ms)")));
            grid->setColumnStretch(column + 1, 1);
        }
    }

    QLabel *section(int row, const QString &text) {
        auto line = new QHBoxLayout;
        line->setContentsMargins(0, row ? 9 : 0, 0, 0);
        line->setSpacing(12);
        auto title = new QLabel(text);
        title->setStyleSheet("font-weight:600;");
        line->addWidget(title);
        auto rule = new QFrame;
        rule->setFixedHeight(1);
        rule->setStyleSheet("background:palette(midlight);");
        line->addWidget(rule, 1);
        grid->addLayout(line, row, 0, 1, 5);
        return title;
    }

    void field(int row, int column, const QString &caption, QWidget *input) {
        auto label = new QLabel(caption);
        label->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        label->setBuddy(input);
        labels.insert(input, label);
        alignDeviceInput(input);
        input->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        input->setMinimumWidth(164);
        grid->addWidget(label, row, column * 3);
        grid->addWidget(input, row, column * 3 + 1);
    }

    void setRowVisible(QWidget *input, bool visible) {
        labels.value(input)->setVisible(visible);
        input->setVisible(visible);
    }
};

QFormLayout *form(QDialog &dlg, QString caption) {
    dlg.setWindowTitle(caption);
    dlg.resize(470, 150);
    auto layout = new QFormLayout(&dlg);
    layout->setSpacing(10);
    layout->setContentsMargins(20, 20, 20, 20);
    layout->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    return layout;
}
QPushButton *buttons(QDialog &dialog, QFormLayout *layout, std::function<QString()> save,
                     QString label = "保存") {
    auto bar = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    bar->button(QDialogButtonBox::Save)->setText(label);
    bar->button(QDialogButtonBox::Save)->setObjectName("primary");
    bar->button(QDialogButtonBox::Cancel)->setText("取消");
    layout->addRow(bar);
    QObject::connect(bar, &QDialogButtonBox::accepted, &dialog, [&dialog, save] {
        auto msg = save();
        if (msg.isEmpty())
            dialog.accept();
        else
            QMessageBox::warning(&dialog, "请检查输入", msg);
    });
    QObject::connect(bar, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    return bar->button(QDialogButtonBox::Save);
}

QLineEdit *addressBox(int value) {
    auto field = new QLineEdit(QString::number(value));
    field->setObjectName("addressInput");
    field->setPlaceholderText("十进制或 0x 开头的十六进制");
    field->setToolTip("例如 4096 或 0x1000");
    return field;
}

int addressValue(const QLineEdit *field) {
    const auto text = field->text().trimmed();
    bool ok = false;
    const int value = text.toInt(&ok, text.startsWith("0x", Qt::CaseInsensitive) ? 16 : 10);
    return ok && value >= 0 && value <= 65535 ? value : -1;
}
QTableWidget *grid(QStringList headers) {
    auto table = new QTableWidget(0, headers.size());
    table->setHorizontalHeaderLabels(headers);
    table->verticalHeader()->hide();
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setMinimumHeight(92);
    table->setMaximumHeight(145);
    table->setShowGrid(false);
    return table;
}
void addLine(QTableWidget *table, QStringList cells) {
    int i = table->rowCount();
    table->insertRow(i);
    for (int j = 0; j < cells.size(); ++j)
        table->setItem(i, j, new QTableWidgetItem(cells[j]));
}
void actions(QTabWidget *tabs, QTableWidget *table, QString title, QStringList initial) {
    auto page = new QWidget;
    auto layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 10, 0, 0);
    const int index = tabs->addTab(page, title);
    auto update = [=] { tabs->setTabText(index, QString("%1 (%2)").arg(title).arg(table->rowCount())); };
    QObject::connect(table->model(), &QAbstractItemModel::rowsInserted, tabs, update);
    QObject::connect(table->model(), &QAbstractItemModel::rowsRemoved, tabs, update);
    update();
    auto row = new QHBoxLayout;
    auto plus = new QPushButton("＋ " + title);
    auto del = new QPushButton("移除选中行");
    row->addWidget(plus);
    row->addStretch();
    row->addWidget(del);
    del->setEnabled(false);
    QObject::connect(table, &QTableWidget::itemSelectionChanged, del,
                     [=] { del->setEnabled(!table->selectedItems().isEmpty()); });
    layout->addLayout(row);
    layout->addWidget(table);
    QObject::connect(plus, &QPushButton::clicked, table, [=] {
        addLine(table, initial);
        table->setCurrentCell(table->rowCount() - 1, 0);
    });
    QObject::connect(del, &QPushButton::clicked, table, [=] {
        if (table->currentRow() >= 0)
            table->removeRow(table->currentRow());
    });
}
} // namespace

bool editGroup(QWidget *parent, Group &g, const Device &device) {
    const bool slave = device.slave;
    const bool step = device.pollMode == "step";
    QDialog dlg(parent);
    auto l = form(dlg, "分组设置");
    l->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    auto name = new QLineEdit(g.name);
    l->addRow("分组名称", name);
    auto fc = choices({"FC01  线圈", "FC02  离散输入", "FC03  保持寄存器", "FC04  输入寄存器"}, "");
    fc->setCurrentIndex(g.fc - 1);
    l->addRow("数据区", fc);
    auto unit = spin(g.unit, 1, 247);
    l->addRow("从站地址", unit);
    l->setRowVisible(unit, !slave);
    auto start = addressBox(g.start);
    auto count = spin(g.count, 1, 65536);
    l->addRow("起始地址", start);
    l->addRow("连续地址数量", count);
    auto extent = new QLabel;
    extent->setContentsMargins(fieldTextInset, 0, 0, 0);
    extent->setObjectName("secondary");
    auto updateExtent = [=] {
        const int first = addressValue(start), last = first + count->value() - 1;
        extent->setText(
            first < 0 || last > 65535
                ? "地址范围必须在 0 到 65535 之间"
                : QString("%1 – %2    ·    十进制 %3 – %4").arg(hex(first), hex(last)).arg(first).arg(last));
    };
    QObject::connect(start, &QLineEdit::textChanged, extent, updateExtent);
    QObject::connect(count, &QSpinBox::valueChanged, extent, updateExtent);
    updateExtent();
    l->addRow("分组范围", extent);
    auto period = spin(g.interval, 0, 86400000);
    period->setSpecialValueText("跟随设备");
    period->setSuffix(" ms");
    l->addRow("独立周期", period);
    l->setRowVisible(period, !slave && !step);
    auto priority = choices({"高", "普通", "低"}, "");
    priority->setCurrentIndex(g.priority - 1);
    l->addRow("轮询优先级", priority);
    l->setRowVisible(priority, !slave);
    for (auto *field : QList<QWidget *>{name, fc, unit, start, count, period, priority})
        alignDeviceInput(field);

    auto strategy = choices({"自动", "自定义每帧上限"}, "");
    strategy->setObjectName("frameStrategy");
    strategy->setCurrentIndex(g.frameLimit ? 1 : 0);
    auto limit = spin(g.frameLimit ? g.frameLimit : mb::maxReadQuantity(g.fc), 1, mb::maxReadQuantity(g.fc));
    limit->setObjectName("frameLimit");
    limit->setKeyboardTracking(true);
    count->setKeyboardTracking(true);
    alignDeviceInput(strategy);
    alignDeviceInput(limit);
    auto options = new QWidget;
    auto fields = new QHBoxLayout(options);
    fields->setContentsMargins(0, 0, 0, 0);
    fields->addWidget(strategy, 1);
    fields->addWidget(limit, 1);
    l->addRow("拆包策略", options);
    const int inherited = chunkGapMs(device, -1);
    auto gapMode = choices({device.transport == "demo" ? QStringLiteral("跟随工程")
                                                       : QString("跟随工程 · %1 ms").arg(inherited),
                            "自定义"}, "");
    gapMode->setObjectName("chunkGapMode");
    gapMode->setCurrentIndex(g.chunkGap >= 0 ? 1 : 0);
    auto gap = spin(g.chunkGap < 0 ? qMin(inherited, 5000) : g.chunkGap, 0, 5000);
    gap->setObjectName("chunkGap");
    gap->setSuffix(" ms");
    gap->setKeyboardTracking(true);
    alignDeviceInput(gapMode);
    alignDeviceInput(gap);
    auto gapRow = new QWidget;
    auto gapFields = new QHBoxLayout(gapRow);
    gapFields->setContentsMargins(0, 0, 0, 0);
    gapFields->addWidget(gapMode, 1);
    gapFields->addWidget(gap, 1);
    gapRow->setToolTip("从上一帧应答结束算起，只对同组连续读取生效。RTU 仍保留串口静默时间。");
    l->addRow("拆包间隔", gapRow);
    l->setRowVisible(gapRow, !slave);
    auto preview = new QLabel;
    preview->setObjectName("framePreview");
    preview->setContentsMargins(fieldTextInset, 0, 0, 0);
    preview->setTextFormat(Qt::PlainText);
    preview->setWordWrap(true);
    preview->setToolTip("分帧时会避开多寄存器点位。整组读完后才会一起更新。");
    l->addRow("拆包预览", preview);
    l->setRowVisible(options, !slave);
    l->setRowVisible(preview, !slave);
    const auto proposedGroup = [=, &g] {
        auto group = g;
        group.start = addressValue(start);
        group.count = count->value();
        group.fc = fc->currentIndex() + 1;
        group.frameLimit = strategy->currentIndex() ? limit->value() : 0;
        group.chunkGap = gapMode->currentIndex() ? gap->value() : -1;
        return group;
    };
    const auto updatePreview = [=, &device] {
        if (slave)
            return;
        const auto candidate = proposedGroup();
        const auto unitText = candidate.fc <= 2 ? QStringLiteral(" 位") : QStringLiteral(" 个寄存器");
        QString error;
        const auto frames = planFrames(candidate, &error);
        if (frames.isEmpty()) {
            preview->setText(error);
            return;
        }
        QStringList sizes;
        int offset = 0;
        while (offset < candidate.count && sizes.size() < 5) {
            const int size = frames.value(offset);
            sizes << QString::number(size);
            offset += size;
        }
        if (offset < candidate.count)
            sizes << "…";
        auto text = QString("%1 帧  ·  %2%3").arg(frames.size()).arg(sizes.join(" + "), unitText);
        if (frames.size() > 1 && device.transport != "demo") {
            const int effective = chunkGapMs(device, candidate.chunkGap);
            text += QString("  ·  间隔 %1 ms").arg(effective);
            if (candidate.chunkGap >= 0 && candidate.chunkGap < effective)
                text += "（串口最小值）";
        }
        preview->setText(text);
    };
    const auto updateStrategy = [=] {
        const int maximum = mb::maxReadQuantity(fc->currentIndex() + 1);
        const auto unitText = fc->currentIndex() < 2 ? QStringLiteral(" 位") : QStringLiteral(" 个寄存器");
        strategy->setItemText(0, QString("自动 · 每帧最多 %1%2").arg(maximum).arg(unitText));
        limit->setMaximum(maximum);
        limit->setSuffix(unitText);
        limit->setVisible(!slave && strategy->currentIndex() == 1);
        gap->setVisible(!slave && gapMode->currentIndex() == 1);
        updatePreview();
    };
    QObject::connect(fc, &QComboBox::currentIndexChanged, &dlg, updateStrategy);
    QObject::connect(strategy, &QComboBox::currentIndexChanged, &dlg, updateStrategy);
    QObject::connect(gapMode, &QComboBox::currentIndexChanged, &dlg, updateStrategy);
    QObject::connect(gap, &QSpinBox::valueChanged, &dlg, updatePreview);
    QObject::connect(limit, &QSpinBox::valueChanged, &dlg, updatePreview);
    QObject::connect(start, &QLineEdit::textChanged, &dlg, updatePreview);
    QObject::connect(count, &QSpinBox::valueChanged, &dlg, updatePreview);
    updateStrategy();
    auto active = new QCheckBox("启用该组");
    active->setChecked(g.enabled);
    l->addRow(active);
    buttons(dlg, l, [&]() -> QString {
        const int first = addressValue(start);
        if (name->text().trimmed().isEmpty() || first < 0 || first + count->value() > 65536)
            return "请检查名称及地址范围。";
        for (const auto &p : std::as_const(g.points)) {
            if (p.address < first || p.address + width(p.type) > first + count->value())
                return QString("点位「%1」(%2) 超出新范围，请先修改或删除该点位。")
                    .arg(p.name, hex(p.address));
            if (fc->currentIndex() < 2 && width(p.type) > 1)
                return QString("点位「%1」占用多个寄存器，无法切换到位数据区。").arg(p.name);
        }
        if (!slave) {
            const auto candidate = proposedGroup();
            QString error;
            if (planFrames(candidate, &error).isEmpty())
                return error;
            g.frameLimit = candidate.frameLimit;
            g.chunkGap = candidate.chunkGap;
        }
        g.name = name->text().trimmed();
        g.fc = fc->currentIndex() + 1;
        g.enabled = active->isChecked();
        g.unit = unit->value();
        g.count = count->value();
        g.start = first;
        g.interval = period->value();
        g.priority = priority->currentIndex() + 1;
        return {};
    });
    return dlg.exec() == QDialog::Accepted;
}

bool editPoint(QWidget *parent, Point &p, Group &group, const QString &caption) {
    QDialog dlg(parent);
    dlg.setObjectName("pointEditor");
    auto l = form(dlg, caption);
    dlg.resize(540, 570);
    const int end = group.start + group.count;
    auto context = new QLabel(group.name + "    ·    " + hex(group.start) + " – " + hex(end - 1));
    context->setTextFormat(Qt::PlainText);
    context->setWordWrap(true);
    context->setObjectName("secondary");
    l->addRow(context);
    auto name = new QLineEdit(p.name);
    name->setObjectName("pointName");
    auto addr = addressBox(p.address);
    auto available = types();
    if (group.fc <= 2)
        available.removeIf([](const QString &value) { return width(value) != 1; });
    auto type = choices(available, p.type);
    type->setObjectName("pointType");
    l->addRow("点位名称", name);
    auto line = new QHBoxLayout;
    auto equivalent = new QLabel;
    equivalent->setObjectName("secondary");
    line->addWidget(addr, 1);
    line->addWidget(equivalent);
    l->addRow("点位地址", line);
    l->addRow("数据类型", type);
    auto notice = new QLabel;
    notice->setObjectName("rangeNotice");
    notice->setTextFormat(Qt::PlainText);
    notice->setWordWrap(true);
    l->addRow(notice);
    auto unit = new QLineEdit(p.unit), factor = new QLineEdit(QString::number(p.factor, 'g', 17)),
         offset = new QLineEdit(QString::number(p.offset, 'g', 17));
    auto decimals = spin(p.decimals, -1, 8);
    decimals->setSpecialValueText("自动");
    auto conversion = new QHBoxLayout;
    conversion->addWidget(factor);
    conversion->addWidget(new QLabel("＋ 偏移"));
    conversion->addWidget(offset);
    l->addRow("工程单位", unit);
    l->addRow("原始值 × 系数", conversion);
    l->addRow("小数位数", decimals);
    auto tabs = new QTabWidget;
    l->addRow(tabs);
    auto labels = grid({"原始整数", "显示文字"});
    for (auto i = p.labels.begin(); i != p.labels.end(); ++i)
        addLine(labels, {i.key(), i.value().toVariant().toString()});
    actions(tabs, labels, "枚举", {"0", ""});
    auto rules = grid({"条件", "原始值阈值", "提示"});
    for (auto &r : p.alarms)
        addLine(rules, {r.op, QString::number(r.threshold, 'g', 17), r.message});
    actions(tabs, rules, "告警", {">=", "0", ""});
    auto save = buttons(dlg, l, [&]() -> QString {
        Point v = p;
        v.name = name->text().trimmed();
        v.type = type->currentText();
        v.address = addressValue(addr);
        if (v.address < 0 || v.address + width(v.type) > 65536)
            return "请输入有效地址，点位占用范围应在 0 到 65535 之间。";
        if (v.name.isEmpty() || (v.address != p.address && v.name == "点位 " + hex(p.address)))
            v.name = "点位 " + hex(v.address);
        v.unit = unit->text().trimmed();
        v.decimals = decimals->value();
        v.labels = {};
        v.alarms.clear();
        bool ok = false;
        v.factor = factor->text().toDouble(&ok);
        if (!ok || !qIsFinite(v.factor))
            return "系数无效";
        v.offset = offset->text().toDouble(&ok);
        if (!ok || !qIsFinite(v.offset))
            return "偏移无效";
        for (int i = 0; i < labels->rowCount(); ++i) {
            auto k = QString::number(labels->item(i, 0)->text().toLongLong(&ok));
            auto value = labels->item(i, 1)->text().trimmed();
            if (!ok || v.labels.contains(k) || value.isEmpty())
                return "请检查枚举原始值、重复项和显示文字。";
            v.labels.insert(k, value);
        }
        for (int i = 0; i < rules->rowCount(); ++i) {
            auto op = rules->item(i, 0)->text().trimmed();
            auto n = rules->item(i, 1)->text().toDouble(&ok);
            if (!ok || !qIsFinite(n) || !QStringList{">", ">=", "=", "==", "<", "<=", "!="}.contains(op))
                return "条件支持 >、>=、=、!=、<、<=，请填写数字阈值。";
            v.alarms << Rule{op, rules->item(i, 2)->text(), n};
        }
        if (v.address != p.address || v.type != p.type || v.factor != p.factor || v.offset != p.offset ||
            v.unit != p.unit)
            v.key = QUuid::createUuid().toString(QUuid::WithoutBraces);
        group.start = qMin(group.start, v.address);
        group.count = qMax(end, v.address + width(v.type)) - group.start;
        p = v;
        return {};
    });
    auto refresh = [&] {
        const int address = addressValue(addr);
        const int size = width(type->currentText());
        const int limit = address + size;
        const bool valid = address >= 0 && limit <= 65536;
        const bool extend = valid && (address < group.start || limit > end);
        save->setText(extend ? "扩展范围并保存" : "保存");
        equivalent->setText(valid ? QString("%1  ·  %2  ·  占 %3 %4")
                                        .arg(hex(address))
                                        .arg(address)
                                        .arg(size)
                                        .arg(group.fc <= 2 ? "位" : "个寄存器")
                                  : "地址超出范围");
        QStringList warnings;
        if (extend)
            warnings << QString("保存后分组范围将扩展至 %1 – %2，其他点位地址不变。")
                            .arg(hex(qMin(address, group.start)), hex(qMax(limit, end) - 1));
        if (valid)
            for (const auto &other : std::as_const(group.points))
                if (other.key != p.key && other.address < limit &&
                    other.address + width(other.type) > address) {
                    warnings << QString("与「%1」(%2) 共享地址，请确认是否需要同时解析。")
                                    .arg(other.name, hex(other.address));
                    break;
                }
        notice->setText(warnings.join('\n'));
        notice->setVisible(!warnings.isEmpty());
    };
    QObject::connect(addr, &QLineEdit::textChanged, &dlg, refresh);
    QObject::connect(type, &QComboBox::currentIndexChanged, &dlg, refresh);
    refresh();
    return dlg.exec() == QDialog::Accepted;
}

bool editPoints(QWidget *parent, Device &d, const QString &initialPoint) {
    QDialog dialog(parent);
    auto layout = form(dialog, "管理点位 · " + d.name);
    auto manager = new PointManager(d, initialPoint, &dialog);
    layout->addRow(manager);
    dialog.resize(QSize(1040, 670).boundedTo(dialog.screen()->availableGeometry().size() - QSize(32, 48)));
    buttons(dialog, layout, [&]() -> QString {
        auto candidate = d;
        candidate.groups = manager->groups();
        if (auto error = candidate.validate(); !error.isEmpty())
            return error;
        d = std::move(candidate);
        return {};
    });
    return dialog.exec() == QDialog::Accepted;
}

bool editDevice(QWidget *parent, Device &d, DeviceForm formMode) {
    const bool creating = formMode == DeviceForm::NewProject;
    const bool running = formMode == DeviceForm::RunningCommunication;
    QDialog dialog(parent);
    dialog.setObjectName(creating ? "createProject" : "communicationSettings");
    auto l = form(dialog, creating ? "新建工程 · 配置设备" : "通信设置 · " + d.name);
    dialog.resize(660, 530);
    auto tabs = new QTabWidget;
    tabs->setTabBarAutoHide(true);
    auto f = new ConnectionForm;
    f->setObjectName("connectionForm");
    f->section(0, "设备信息");
    auto name = new QLineEdit(d.name);
    f->field(1, 0, "设备名称", name);
    auto role = choices({"主站 · 主动采集", "从站 · 等待主站读写"}, "");
    role->setCurrentIndex(d.slave);
    f->field(1, 1, "设备角色", role);
    f->section(2, "连接参数");
    auto transport = choices({"TCP 网口", "RTU 串口", "本机模拟"}, "");
    transport->setCurrentIndex(d.transport == "demo" ? 2 : d.transport == "rtu" ? 1 : 0);
    f->field(3, 0, "连接方式", transport);
    auto host = new QLineEdit(d.host);
    auto port = spin(d.port, 1);
    port->setObjectName("tcpPort");
    f->field(4, 0, "IP / 监听地址", host);
    f->field(4, 1, "端口", port);
    QStringList ports;
    for (auto &p : QSerialPortInfo::availablePorts())
        ports << p.portName();
    auto path = choices(ports, d.path);
    path->setEditable(true);
    if (!d.path.isEmpty())
        path->setCurrentText(d.path);
    auto baud = spin(d.baud, 1, 12000000), stop = spin(d.stop, 1, 2), bits = spin(d.bits, 5, 8);
    auto parity = choices({"none", "even", "odd"}, d.parity);
    f->field(3, 1, "串口", path);
    f->field(5, 0, "波特率", baud);
    f->field(5, 1, "数据位", bits);
    f->field(6, 0, "校验", parity);
    f->field(6, 1, "停止位", stop);
    auto unit = spin(d.slaveId, 1, 247), period = spin(d.interval, 1, 86400000),
         timeout = spin(d.timeout, 1, 600000);
    period->setObjectName("pollInterval");
    auto timing = f->section(7, "采集参数");
    f->field(8, 0, "从站地址", unit);
    f->field(9, 0, "采集周期 (ms)", period);
    f->field(9, 1, "响应超时 (ms)", timeout);
    tabs->addTab(f, creating ? "基本信息" : "通信参数");
    auto strategy = new QWidget;
    auto schedule = new QFormLayout(strategy);
    schedule->setContentsMargins(12, 18, 12, 12);
    schedule->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    schedule->setSpacing(10);
    auto mode = choices({"整轮扫描", "逐组步进"}, "");
    mode->setCurrentIndex(d.pollMode == "step");
    schedule->addRow("轮询方式", mode);
    auto hint = new QLabel;
    hint->setWordWrap(true);
    schedule->addRow(hint);
    auto ms = [](int n, int lo, int hi) {
        auto box = spin(n, lo, hi);
        box->setSuffix(" ms");
        return box;
    };
    auto gap = ms(d.frameGap, -1, 5000);
    gap->setSpecialValueText("自动");
    auto retries = spin(d.readRetries, 0, 5);
    retries->setSpecialValueText("不重试");
    auto delay = ms(d.retryDelay, 0, 5000), reconnect = ms(d.connectRetry, 1, 60000);
    auto threshold = spin(d.autoResetFailThreshold, 0, 50), cooldown = ms(d.autoResetCooldown, 1, 60000);
    threshold->setSpecialValueText("不自动重建");
    auto readback = new QCheckBox("写入成功后优先回读该分组");
    readback->setChecked(d.readbackAfterWrite);
    schedule->addRow("最小帧间隔", gap);
    schedule->addRow("读失败重试次数", retries);
    schedule->addRow("重试延迟", delay);
    schedule->addRow("断线重连间隔", reconnect);
    schedule->addRow("连续失败重建连接（次）", threshold);
    schedule->addRow("重建冷却时间", cooldown);
    schedule->addRow(readback);
    auto busHint = new QLabel(
        "同一串口上的主站共享总线，串口参数须一致。RTU 自动帧间隔至少 20 ms，手动设置也会保留总线静默时间。");
    busHint->setWordWrap(true);
    schedule->addRow(busHint);
    for (auto field : QList<QWidget *>{mode, gap, retries, delay, reconnect, threshold, cooldown}) {
        alignDeviceInput(field);
        field->setMaximumWidth(260);
        auto label = qobject_cast<QLabel *>(schedule->labelForField(field));
        label->setFixedHeight(field->height());
        label->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    }
    hint->setMaximumWidth(760);
    busHint->setMaximumWidth(760);
    tabs->addTab(strategy, "轮询策略");
    auto toggle = [=] {
        int i = transport->currentIndex();
        bool slave = role->currentIndex() == 1;
        timing->setText(slave ? "从站参数" : "采集参数");
        f->setRowVisible(host, i == 0);
        f->setRowVisible(port, i == 0);
        for (QWidget *w : QList<QWidget *>{path, baud, bits, parity, stop})
            f->setRowVisible(w, i == 1);
        f->setRowVisible(unit, slave);
        f->setRowVisible(period, !slave);
        f->setRowVisible(timeout, !slave && i != 2);
        tabs->setTabVisible(tabs->indexOf(strategy), !slave);
        hint->setText(
            mode->currentIndex()
                ? "每隔一个采集周期读取下一组，按优先级及列表顺序循环。独立周期仅在整轮扫描时生效。"
                : "各分组按独立周期或设备周期采集。先读取最早到期的分组，同时到期时优先读取高优先级分组。");
        delay->setEnabled(retries->value() > 0);
        cooldown->setEnabled(threshold->value() > 0);
        for (QWidget *w : QList<QWidget *>{gap, retries, delay, reconnect, threshold, cooldown, readback})
            schedule->setRowVisible(w, i != 2);
        schedule->setRowVisible(busHint, i == 1);
    };
    QObject::connect(transport, &QComboBox::currentIndexChanged, &dialog, toggle);
    QObject::connect(role, &QComboBox::currentIndexChanged, &dialog, toggle);
    QObject::connect(mode, &QComboBox::currentIndexChanged, &dialog, toggle);
    QObject::connect(retries, &QSpinBox::valueChanged, &dialog, toggle);
    QObject::connect(threshold, &QSpinBox::valueChanged, &dialog, toggle);
    toggle();
    l->addRow(tabs);
    const auto readSource = [=](Device &v) {
        v.slave = role->currentIndex();
        v.transport = QStringList{"tcp", "rtu", "demo"}.at(transport->currentIndex());
        // A discovered COM port must not change point keys when the transport is TCP.
        if (v.transport == "tcp") {
            v.host = host->text().trimmed();
            v.port = port->value();
        } else if (v.transport == "rtu") {
            v.path = path->currentText().trimmed();
            v.baud = baud->value();
            v.bits = bits->value();
            v.stop = stop->value();
            v.parity = parity->currentText();
        }
        if (v.slave)
            v.slaveId = unit->value();
    };
    const auto manager = creating ? new PointManager(d, {}, tabs) : nullptr;
    if (manager) {
        tabs->addTab(manager, "分组和点位");
        QObject::connect(tabs, &QTabWidget::currentChanged, &dialog, [=, &dialog](int) {
            if (tabs->currentWidget() == manager) {
                Device settings;
                readSource(settings);
                settings.pollMode = mode->currentIndex() ? "step" : "cycle";
                settings.interval = period->value();
                settings.frameGap = gap->value();
                manager->setBus(settings);
                auto area = dialog.screen()->availableGeometry().adjusted(16, 24, -16, -24);
                const auto target = dialog.size().expandedTo(QSize(1040, 670)).boundedTo(area.size());
                if (dialog.isVisible()) {
                    QRect box(QPoint(), target);
                    box.moveCenter(dialog.geometry().center());
                    box.moveLeft(qBound(area.left(), box.left(), area.right() - box.width() + 1));
                    box.moveTop(qBound(area.top(), box.top(), area.bottom() - box.height() + 1));
                    dialog.setGeometry(box);
                } else
                    dialog.resize(target);
            }
        });
    } else {
        auto notice = new QLabel;
        notice->setObjectName("connectionNotice");
        notice->setWordWrap(true);
        l->addRow(notice);
        auto updateNotice = [=, &d] {
            QStringList notes;
            if (running)
                notes << (d.slave ? "保存通信变更会重启监听，清空从站内存并取消定时写入。"
                                  : "保存通信变更会重启本工程的连接，并取消定时写入。");
            auto next = d;
            readSource(next);
            if (d.sourceChanged(next))
                notes << "切换数据源后将使用新的点位标识，需重新核对 HMI 绑定。";
            notice->setText(notes.join('\n'));
            notice->setMinimumHeight(notice->fontMetrics().lineSpacing() * notes.size() + 4);
            notice->setVisible(!notes.isEmpty());
        };
        for (auto box : {role, transport, path})
            QObject::connect(box, &QComboBox::currentTextChanged, &dialog, updateNotice);
        QObject::connect(host, &QLineEdit::textChanged, &dialog, updateNotice);
        for (auto box : {unit, port})
            QObject::connect(box, &QSpinBox::valueChanged, &dialog, updateNotice);
        updateNotice();
    }
    buttons(dialog, l, [&]() -> QString {
        Device v = d;
        v.name = name->text().trimmed();
        readSource(v);
        if (manager)
            v.groups = manager->groups();
        if (!v.slave) {
            v.interval = period->value();
            v.pollMode = mode->currentIndex() ? "step" : "cycle";
            if (v.transport != "demo") {
                v.timeout = timeout->value();
                v.frameGap = gap->value();
                v.readRetries = retries->value();
                v.retryDelay = delay->value();
                v.connectRetry = reconnect->value();
                v.autoResetFailThreshold = threshold->value();
                v.autoResetCooldown = cooldown->value();
                v.readbackAfterWrite = readback->isChecked();
            }
        } else if (v.transport == "tcp" && QHostAddress(v.host).isNull())
            return "请输入本机监听 IP 地址。";
        if (const auto error = v.validate(); !error.isEmpty())
            return error;
        if (d.sourceChanged(v)) {
            for (auto &group : v.groups)
                for (auto &point : group.points)
                    point.key = QUuid::createUuid().toString(QUuid::WithoutBraces);
        }
        d = v;
        return {};
    });
    return dialog.exec() == QDialog::Accepted;
}
WriteDialog::WriteDialog(QWidget *parent, const Device &d, const Group &g, const Point &p, bool closeOnSuccess)
    : QDialog(parent), canChooseMode(!d.slave && ps::width(p.type) == 1) {
    setObjectName("writeDialog");
    setAttribute(Qt::WA_DeleteOnClose);
    auto l = form(*this, d.slave ? "修改从站内存" : "写入寄存器");
    l->addRow(new QLabel(d.name + "  ·  " + d.endpoint()));
    l->addRow(new QLabel(
        QString("从站 %1   ·   %2   ·   %3   ·   %4").arg(d.unit(g)).arg(p.name, hex(p.address), p.type)));
    value = new QLineEdit;
    value->setObjectName("writeRawValue");
    l->addRow("原始值", value);
    mode = choices(g.fc == 1 ? QStringList{"FC05  写单个线圈", "FC15  写多个线圈"}
                            : QStringList{"FC06  写单个寄存器", "FC16  写多个寄存器"},
                   "");
    mode->setObjectName("writeMode");
    mode->setCurrentIndex(ps::width(p.type) > 1 ? 1 : 0);
    mode->setEnabled(canChooseMode);
    l->addRow("写入方式", mode);
    l->setRowVisible(mode, !d.slave);

    status = new QLabel;
    status->setObjectName("writeStatus");
    status->setTextFormat(Qt::PlainText);
    status->setWordWrap(true);
    status->hide();
    l->addRow(status);
    auto row = new QHBoxLayout;
    autoClose = new QCheckBox("写入成功后自动关闭");
    autoClose->setObjectName("closeAfterWrite");
    autoClose->setChecked(closeOnSuccess);
    row->addWidget(autoClose);
    row->addStretch();
    auto actions = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Close);
    write = actions->button(QDialogButtonBox::Ok);
    write->setDefault(true);
    write->setText("写入");
    write->setObjectName("primary");
    auto close = actions->button(QDialogButtonBox::Close);
    close->setText("关闭");
    close->setAutoDefault(false);
    row->addWidget(actions);
    l->addRow(row);

    connect(autoClose, &QCheckBox::toggled, this, &WriteDialog::closeOnSuccessChanged);
    connect(actions, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(value, &QLineEdit::textEdited, status, &QLabel::clear);
    connect(mode, &QComboBox::currentIndexChanged, status, &QLabel::clear);
    connect(actions, &QDialogButtonBox::accepted, this, [this, type = p.type, bit = g.fc <= 2] {
        if (!write->isEnabled())
            return;
        const auto encoded = encode(type, value->text());
        if (!encoded || (bit && encoded->first() > 1)) {
            writeFinished("输入值无效或超出范围", false);
            return;
        }
        write->setEnabled(false);
        value->setEnabled(false);
        mode->setEnabled(false);
        status->setStyleSheet({});
        status->setText("正在写入…");
        status->show();
        emit writeRequested(*encoded, mode->currentIndex() == 1);
    });
    value->setFocus();
}

void WriteDialog::writeFinished(const QString &message, bool ok) {
    if (ok && autoClose->isChecked()) {
        accept();
        return;
    }
    write->setEnabled(true);
    value->setEnabled(true);
    mode->setEnabled(canChooseMode);
    status->setStyleSheet(ok ? "color:#219b70;" : "color:#e35b54;");
    status->setText(ok ? "写入成功 · " + message : message);
    status->show();
    value->setFocus();
    value->selectAll();
}
} // namespace ps
