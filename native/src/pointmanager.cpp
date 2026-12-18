#include "pointmanager.h"
#include "editor.h"
#include "polling.h"
#include <QtWidgets>

namespace ps {
namespace {
QString range(const Group &g) {
    return hex(g.start) + " – " + hex(g.start + g.count - 1);
}

QString functionName(int fc) {
    return QStringList{"FC01  线圈", "FC02  离散输入", "FC03  保持寄存器", "FC04  输入寄存器"}.value(fc - 1);
}

// A point's display order is independent of its bus address. Prefer a free word near
// the requested insertion, including holes left by previous removals.
int suggestAddress(const Group &g, int anchor, bool above) {
    QBitArray used(g.count);
    for (const auto &p : g.points) {
        const int offset = p.address - g.start;
        for (int i = 0; i < width(p.type); ++i)
            used.setBit(offset + i);
    }
    int start = 0;
    if (anchor >= 0) {
        const auto &p = g.points.at(anchor);
        start = p.address - g.start + (above ? -1 : width(p.type));
    }
    for (int i = 0; i < g.count; ++i) {
        const int index = (start + (above ? -i : i) + g.count) % g.count;
        if (!used.testBit(index))
            return g.start + index;
    }
    if (above && g.start > 0)
        return g.start - 1;
    if (g.start + g.count <= 65535)
        return g.start + g.count;
    return qMax(0, g.start - 1);
}

class GroupRow final : public QStyledItemDelegate {
  public:
    using QStyledItemDelegate::QStyledItemDelegate;
    QSize sizeHint(const QStyleOptionViewItem &opt, const QModelIndex &) const override {
        return {150, qMax(58, 2 * opt.fontMetrics.height() + 20)};
    }
    void paint(QPainter *p, const QStyleOptionViewItem &opt, const QModelIndex &index) const override {
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        const bool selected = opt.state & QStyle::State_Selected;
        const auto area = opt.rect.adjusted(1, 1, -1, -1);
        if (selected || (opt.state & QStyle::State_MouseOver)) {
            p->setPen(Qt::NoPen);
            p->setBrush(selected ? opt.palette.highlight() : opt.palette.midlight());
            p->drawRoundedRect(area, 7, 7);
        }
        const auto line = area.adjusted(11, 6, -10, -area.height() / 2);
        auto font = opt.font;
        font.setWeight(QFont::DemiBold);
        p->setFont(font);
        p->setPen(opt.palette.color(selected ? QPalette::HighlightedText : QPalette::Text));
        const auto count = index.data(Qt::UserRole + 1).toString();
        const int badge = p->fontMetrics().horizontalAdvance(count) + 12;
        p->drawText(line, Qt::AlignRight | Qt::AlignVCenter, count);
        p->drawText(
            line, Qt::AlignLeft | Qt::AlignVCenter,
            p->fontMetrics().elidedText(index.data().toString(), Qt::ElideRight, line.width() - badge));
        font.setWeight(QFont::Normal);
        font.setPixelSize(12);
        p->setFont(font);
        p->setOpacity(0.72);
        const auto info = index.data(Qt::UserRole).toString();
        p->drawText(area.adjusted(11, area.height() / 2, -8, -6), Qt::AlignLeft | Qt::AlignVCenter,
                    p->fontMetrics().elidedText(info, Qt::ElideRight, line.width()));
        p->restore();
    }
};

QPushButton *button(QHBoxLayout *bar, QString name, QString text) {
    auto b = new QPushButton(text);
    b->setObjectName(name);
    b->setAutoDefault(false);
    b->setCursor(Qt::PointingHandCursor);
    bar->addWidget(b);
    return b;
}

bool confirmRemove(QWidget *owner, QString title, const QString &description) {
    QMessageBox box(QMessageBox::Question, title, description, QMessageBox::NoButton, owner);
    box.setTextFormat(Qt::PlainText);
    auto cancel = box.addButton("取消", QMessageBox::RejectRole);
    auto confirm = box.addButton(title, QMessageBox::DestructiveRole);
    confirm->setObjectName("confirmRemoval");
    box.setDefaultButton(cancel);
    box.exec();
    return box.clickedButton() == confirm;
}
} // namespace

PointManager::PointManager(const Device &device, const QString &initialKey, QWidget *parent)
    : QWidget(parent), draft(device.groups), bus(device) {
    setObjectName("pointManager");
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    setStyleSheet(R"(
        QLabel#sectionTitle { font-size:16px; font-weight:600; }
        QPushButton#addPoint { background:#3275de; color:white; border-color:#3275de; font-weight:600; }
        QPushButton#addPoint:hover { background:#4384ed; }
        QPushButton#removePoint:hover:enabled, QPushButton#removeGroup:hover:enabled { color:#e05656; border-color:#e05656; }
        QTableWidget::item { padding:4px 6px; border:0; }
        QTableWidget::item:selected { background:palette(highlight); color:palette(highlighted-text); }
        QHeaderView::section { padding:8px 6px; }
    )");
    auto layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 16, 0, 0);
    auto splitter = new QSplitter;
    splitter->setChildrenCollapsible(false);
    splitter->setHandleWidth(6);
    splitter->setStyleSheet("QSplitter::handle {background:transparent;} QSplitter::handle:hover "
                            "{background:palette(midlight);}");
    layout->addWidget(splitter);

    auto left = new QWidget;
    auto groupsBox = new QVBoxLayout(left);
    groupsBox->setContentsMargins(0, 0, 5, 0);
    groupsBox->setSpacing(10);
    auto groupTools = new QHBoxLayout;
    auto heading = new QLabel("分组");
    heading->setObjectName("sectionTitle");
    groupTools->addWidget(heading);
    groupTools->addStretch();
    auto create = button(groupTools, "addGroup", "＋ 新建分组");
    groupsBox->addLayout(groupTools);
    list = new QListWidget;
    list->setObjectName("groupList");
    list->setMouseTracking(true);
    list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list->setItemDelegate(new GroupRow(list));
    list->setMinimumWidth(184);
    groupsBox->addWidget(list, 1);
    auto sectionTools = new QHBoxLayout;
    editSection = button(sectionTools, "editGroup", "编辑分组");
    removeSection = button(sectionTools, "removeGroup", "删除分组");
    groupsBox->addLayout(sectionTools);
    splitter->addWidget(left);

    auto right = new QWidget;
    auto content = new QVBoxLayout(right);
    content->setContentsMargins(5, 0, 0, 0);
    content->setSpacing(10);
    auto head = new QHBoxLayout;
    title = new QLabel;
    title->setObjectName("sectionTitle");
    title->setTextFormat(Qt::PlainText);
    title->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    head->addWidget(title, 1);
    search = new QLineEdit;
    search->setObjectName("pointFilter");
    search->setPlaceholderText("搜索组内点位、地址或类型");
    search->setClearButtonEnabled(true);
    search->setFixedWidth(222);
    head->addWidget(search);
    content->addLayout(head);
    detail = new QLabel;
    detail->setObjectName("secondary");
    detail->setWordWrap(true);
    content->addWidget(detail);

    auto tools = new QHBoxLayout;
    tools->setSpacing(6);
    add = button(tools, "addPoint", "＋ 添加点位");
    add->setToolTip("在分组末尾添加一个点位");
    before = button(tools, "insertAbove", "上方插入");
    after = button(tools, "insertBelow", "下方插入");
    tools->addStretch();
    edit = button(tools, "editPoint", "编辑点位");
    remove = button(tools, "removePoint", "删除点位");
    content->addLayout(tools);

    stack = new QStackedWidget;
    table = new QTableWidget(0, 8);
    table->setObjectName("pointTable");
    table->setHorizontalHeaderLabels(
        {"点位名称", "地址 HEX", "十进制", "数据类型", "单位", "换算", "枚举", "告警"});
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setContextMenuPolicy(Qt::CustomContextMenu);
    table->setAlternatingRowColors(true);
    table->setShowGrid(false);
    table->setWordWrap(false);
    table->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    table->verticalHeader()->hide();
    table->verticalHeader()->setDefaultSectionSize(38);
    auto header = table->horizontalHeader();
    header->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    header->setMinimumSectionSize(50);
    const int sizes[] = {150, 86, 74, 106, 66, 104, 54, 54};
    for (int i = 0; i < table->columnCount(); ++i)
        table->setColumnWidth(i, sizes[i]);
    header->setSectionResizeMode(0, QHeaderView::Stretch);
    stack->addWidget(table);
    empty = new QLabel;
    empty->setObjectName("secondary");
    empty->setAlignment(Qt::AlignCenter);
    stack->addWidget(empty);
    content->addWidget(stack, 1);
    summary = new QLabel;
    summary->setObjectName("secondary");
    summary->setMinimumHeight(31);
    summary->setWordWrap(true);
    content->addWidget(summary);
    splitter->addWidget(right);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({227, 759});

    connect(list, &QListWidget::currentRowChanged, this, [this] {
        QSignalBlocker guard(search);
        search->clear();
        showGroup(0);
    });
    connect(create, &QPushButton::clicked, this, [this] { changeGroup(true); });
    connect(editSection, &QPushButton::clicked, this, [this] { changeGroup(false); });
    connect(list, &QListWidget::itemDoubleClicked, this, [this] { changeGroup(false); });
    connect(removeSection, &QPushButton::clicked, this, &PointManager::deleteGroup);
    connect(add, &QPushButton::clicked, this, [this] { changePoint(Position::Append); });
    connect(before, &QPushButton::clicked, this, [this] { changePoint(Position::Before); });
    connect(after, &QPushButton::clicked, this, [this] { changePoint(Position::After); });
    connect(edit, &QPushButton::clicked, this, [this] { changePoint(Position::Current); });
    connect(table, &QTableWidget::cellDoubleClicked, this, [this] { changePoint(Position::Current); });
    connect(remove, &QPushButton::clicked, this, &PointManager::deletePoint);
    connect(table, &QTableWidget::customContextMenuRequested, this, &PointManager::contextMenu);
    connect(table, &QTableWidget::itemSelectionChanged, this, &PointManager::updateActions);
    connect(search, &QLineEdit::textChanged, this, [this] { filter(selectedRow()); });
    new QShortcut(QKeySequence(Qt::Key_Delete), table, [this] { deletePoint(); }, Qt::WidgetShortcut);
    new QShortcut(
        QKeySequence(Qt::Key_Insert), table, [this] { changePoint(Position::Before); }, Qt::WidgetShortcut);

    int group = 0, row = 0;
    if (!initialKey.isEmpty()) {
        for (int i = 0; i < draft.size(); ++i)
            for (int j = 0; j < draft.at(i).points.size(); ++j)
                if (draft.at(i).points.at(j).key == initialKey) {
                    group = i;
                    row = j;
                }
    }
    table->viewport()->installEventFilter(this);
    refreshGroups(group, row);
}

void PointManager::setBus(const Device &device) {
    bus = device;
    updateHeader();
}

int PointManager::selectedRow() const {
    int row = table->currentRow();
    return row >= 0 && !table->isRowHidden(row) && table->selectionModel()->isRowSelected(row) ? row : -1;
}

void PointManager::refreshGroups(int group, int row) {
    QSignalBlocker guard(list);
    list->clear();
    for (const auto &g : std::as_const(draft)) {
        auto item = new QListWidgetItem(g.name, list);
        item->setData(Qt::UserRole, (g.enabled ? "" : "停用 · ") +
                                        QString("FC%1  ·  ").arg(g.fc, 2, 10, QChar('0')) + range(g));
        item->setData(Qt::UserRole + 1, QString::number(g.points.size()) + " 点");
        item->setToolTip(g.name + "\n" + functionName(g.fc) + "  ·  " + range(g));
    }
    list->setCurrentRow(qMin(group, int(draft.size()) - 1));
    showGroup(row);
}

void PointManager::updateHeader() {
    const int index = list->currentRow();
    const bool ready = index >= 0;
    add->setEnabled(ready);
    editSection->setEnabled(ready);
    removeSection->setEnabled(ready && draft.size() > 1);
    removeSection->setToolTip(draft.size() > 1 ? "" : "设备至少需要一个分组");
    search->setEnabled(ready);
    if (!ready) {
        title->setText("尚未创建分组");
        detail->clear();
        return;
    }
    const auto &g = draft.at(index);
    title->setText(g.name + (g.enabled ? "" : "  ·  已停用"));
    title->setToolTip(title->text());
    detail->setText(QString("%1   ·   从站 %2   ·   %3   ·   %4 %5")
                        .arg(functionName(g.fc))
                        .arg(bus.unit(g))
                        .arg(range(g))
                        .arg(g.count)
                        .arg(g.fc <= 2 ? "位" : "个寄存器"));
    if (!bus.slave) {
        const auto frames = planFrames(g);
        if (frames.size() > 1 || g.frameLimit)
            detail->setText(detail->text() + (frames.isEmpty() ? QStringLiteral("   ·   请检查拆包设置")
                                                               : QString("   ·   %1 帧").arg(frames.size())));
        if (frames.size() > 1 && bus.transport != "demo")
            detail->setText(detail->text() + QString("   ·   间隔 %1 ms").arg(chunkGapMs(bus, g.chunkGap)));
    }
}

void PointManager::showGroup(int row) {
    updateHeader();
    QSignalBlocker guard(table);
    table->setRowCount(0);
    if (list->currentRow() >= 0) {
        const auto &points = draft.at(list->currentRow()).points;
        table->setRowCount(points.size());
        for (int i = 0; i < points.size(); ++i) {
            const auto &p = points.at(i);
            QString scale;
            if (p.factor != 1 || p.offset != 0)
                scale = "× " + QString::number(p.factor, 'g', 10);
            if (p.offset != 0)
                scale += (p.offset > 0 ? " + " : " − ") + QString::number(qAbs(p.offset), 'g', 10);
            const QStringList fields{p.name,
                                     hex(p.address),
                                     QString::number(p.address),
                                     p.type,
                                     p.unit,
                                     scale,
                                     p.labels.isEmpty() ? "" : QString::number(p.labels.size()),
                                     p.alarms.isEmpty() ? "" : QString::number(p.alarms.size())};
            for (int j = 0; j < fields.size(); ++j) {
                auto cell = new QTableWidgetItem(fields[j].isEmpty() ? "—" : fields[j]);
                if (fields[j].isEmpty())
                    cell->setForeground(palette().placeholderText());
                if (j == 1 || j == 2)
                    cell->setFont(QFont("Consolas"));
                cell->setToolTip(cell->text());
                table->setItem(i, j, cell);
            }
        }
    }
    filter(row);
}

void PointManager::filter(int prefer) {
    const auto query = search->text().trimmed();
    QSignalBlocker guard(table);
    int chosen = -1;
    matches = 0;
    for (int i = 0; i < table->rowCount(); ++i) {
        bool hit = query.isEmpty();
        for (int j = 0; j < 4 && !hit; ++j)
            hit = table->item(i, j)->text().contains(query, Qt::CaseInsensitive);
        table->setRowHidden(i, !hit);
        if (hit) {
            ++matches;
            if (chosen < 0 || chosen < prefer)
                chosen = i;
        }
    }
    stack->setCurrentWidget(matches ? static_cast<QWidget *>(table) : empty);
    empty->setText(list->currentRow() < 0 ? "点击左侧「新建分组」开始配置"
                   : table->rowCount()    ? "找不到匹配的点位，请修改搜索条件"
                                          : "本组还没有点位，点击「添加点位」开始配置");
    if (matches) {
        table->setCurrentCell(chosen, 0, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
        table->scrollToItem(table->item(chosen, 0));
    } else {
        table->setCurrentCell(-1, -1);
    }
    updateActions();
}

bool PointManager::eventFilter(QObject *object, QEvent *event) {
    if (object == table->viewport() && event->type() == QEvent::Resize) {
        const bool compact = table->viewport()->width() < 680;
        for (int i : {5, 6, 7})
            table->setColumnHidden(i, compact);
        updateActions();
    }
    return QWidget::eventFilter(object, event);
}

void PointManager::updateActions() {
    const int row = selectedRow();
    for (auto b : {before, after, edit, remove})
        b->setEnabled(row >= 0);
    const auto count = search->text().trimmed().isEmpty()
                           ? QString("共 %1 个点位").arg(matches)
                           : QString("匹配 %1 / %2 个点位").arg(matches).arg(table->rowCount());
    if (row >= 0 && table->isColumnHidden(5) && list->currentRow() >= 0 &&
        row < draft.at(list->currentRow()).points.size()) {
        const auto &p = draft.at(list->currentRow()).points.at(row);
        summary->setText(count + QString("    ·    系数 %1    偏移 %2    枚举 %3    告警 %4")
                                     .arg(p.factor)
                                     .arg(p.offset)
                                     .arg(p.labels.size())
                                     .arg(p.alarms.size()));
    } else
        summary->setText(matches ? count + "    ·    双击编辑，右键插入或删除" : count);
}

void PointManager::changeGroup(bool create) {
    const auto index = list->currentRow();
    if (!create && index < 0)
        return;
    Group g = create ? Group{} : draft.at(index);
    if (!editGroup(this, g, bus))
        return;
    if (create) {
        draft << g;
        const QSignalBlocker guard(search);
        search->clear();
        refreshGroups(draft.size() - 1);
    } else {
        const auto &old = draft.at(index);
        if (g.fc != old.fc || g.unit != old.unit)
            for (auto &p : g.points)
                p.key = QUuid::createUuid().toString(QUuid::WithoutBraces);
        draft[index] = g;
        refreshGroups(index, selectedRow());
    }
}

void PointManager::deleteGroup() {
    const int index = list->currentRow();
    if (index < 0 || draft.size() <= 1)
        return;
    const auto &g = draft.at(index);
    if (!confirmRemove(this, "删除分组",
                       QString("删除分组「%1」及其中全部 %2 个点位？\n保存设备后生效，历史数据会保留。")
                           .arg(g.name)
                           .arg(g.points.size())))
        return;
    draft.removeAt(index);
    QSignalBlocker guard(search);
    search->clear();
    refreshGroups(index);
}

void PointManager::changePoint(Position position) {
    int group = list->currentRow();
    const int anchor = selectedRow();
    if (group < 0 || (position != Position::Append && anchor < 0))
        return;
    auto &g = draft[group];
    const bool editing = position == Position::Current;
    const bool append = position == Position::Append;
    const int target = append ? int(g.points.size()) : anchor + (position == Position::After);
    Point p;
    QString caption;
    if (editing) {
        p = g.points.at(target);
        caption = "编辑点位";
    } else {
        p.address = suggestAddress(g, append ? -1 : anchor, position == Position::Before);
        p.name = "点位 " + hex(p.address);
        caption = append ? "添加点位"
                         : QString("在「%1」%2插入点位")
                               .arg(g.points.at(anchor).name, position == Position::Before ? "上方" : "下方");
    }
    if (!editPoint(this, p, g, caption))
        return;
    if (editing)
        g.points[target] = p;
    else
        g.points.insert(target, p);
    refreshGroups(group, target);
    if (table->isRowHidden(target)) {
        search->clear();
        filter(target);
    }
    table->setFocus();
}

void PointManager::deletePoint() {
    const int row = selectedRow();
    if (row < 0)
        return;
    auto &g = draft[list->currentRow()];
    const auto &p = g.points.at(row);
    if (!confirmRemove(this, "删除点位",
                       QString("从「%1」中删除「%2」(%3)？\n其他点位地址和分组范围不变，历史数据会保留。")
                           .arg(g.name, p.name, hex(p.address))))
        return;
    g.points.removeAt(row);
    list->currentItem()->setData(Qt::UserRole + 1, QString::number(g.points.size()) + " 点");
    showGroup(row);
    if (selectedRow() >= 0)
        table->setFocus();
}

void PointManager::contextMenu(const QPoint &pos) {
    int row = table->rowAt(pos.y());
    if (row < 0)
        return;
    table->selectRow(row);
    QMenu menu(this);
    menu.addAction("编辑点位…", edit, &QPushButton::click);
    menu.addSeparator();
    menu.addAction("在上方插入点位…", before, &QPushButton::click);
    menu.addAction("在下方插入点位…", after, &QPushButton::click);
    menu.addSeparator();
    menu.addAction("删除点位…", remove, &QPushButton::click);
    menu.exec(table->viewport()->mapToGlobal(pos));
}
} // namespace ps
