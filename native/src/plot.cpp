#include "plot.h"
#include <QGuiApplication>
#include <QPalette>
#include <QPainter>
#include <QPainterPath>
#include <QMouseEvent>
#include <QtWidgets>
#include <cmath>
namespace ps {
namespace {
constexpr qint64 dayMs = 86400000;
// Manual intervals can outlive a resize. Bound grid generation by the largest view.
constexpr int maxXDivisions = 14;
constexpr int maxYDivisions = 12;
double niceValue(double target) {
    if (!(target > 0) || !qIsFinite(target))
        return 1;
    const double scale = std::pow(10., std::floor(std::log10(target)));
    if (scale == 0)
        return target;
    for (double factor : {1., 2., 5.})
        if (target <= factor * scale)
            return factor * scale;
    return 10 * scale;
}
double niceTime(double target) {
    for (int ms : {1,      2,      5,       10,      20,      50,       100,      200,      500,
                   1000,   2000,   5000,    10000,   15000,   30000,    60000,    120000,   300000,
                   600000, 900000, 1800000, 3600000, 7200000, 10800000, 21600000, 43200000, 86400000})
        if (target <= ms)
            return ms;
    return dayMs * niceValue(target / dayMs);
}
double padding(double low, double high) {
    return low == high ? qMax(1., std::abs(low) * .08) : (high - low) * .1;
}
} // namespace
Plot::Plot(QQuickItem *parent) : QQuickPaintedItem(parent) {
    setAcceptedMouseButtons(Qt::LeftButton);
    setAcceptHoverEvents(true);
    setCursor(Qt::CrossCursor);
    setOpaquePainting(true);
}
QString Plot::stamp(double x) const {
    if (!elapsed)
        return clockText(qRound64(x), bounds.width() >= dayMs);
    const auto signedMs = qRound64(x);
    const auto ms = qAbs(signedMs);
    return (signedMs < 0 ? QStringLiteral("-") : QStringLiteral("+")) + QString("%1:%2:%3.%4")
        .arg(ms / 3600000, 2, 10, QChar('0'))
        .arg(ms / 60000 % 60, 2, 10, QChar('0'))
        .arg(ms / 1000 % 60, 2, 10, QChar('0'))
        .arg(ms % 1000, 3, 10, QChar('0'));
}
QColor Plot::traceColor(int index) {
    static const QColor colors[]{"#4695f6", "#18b589", "#f69b42", "#ca86ff", "#ef637e", "#25c6d4",
                                 "#e2c353", "#8192ff", "#86c94b", "#ec80c3", "#d38455", "#79bcd8"};
    if (index < 0)
        return {};
    if (index < int(std::size(colors)))
        return colors[index];
    // The golden angle keeps consecutive traces apart even after the initial palette.
    const double hue = std::fmod(0.03 + (index - std::size(colors)) * 0.618033988749895, 1.);
    return QColor::fromHsvF(hue, index % 2 ? .53 : .78, index % 3 ? .95 : .79);
}

double Plot::timeAt(double x, double y) const {
    if (area.isEmpty() || !area.contains(x, y))
        return qQNaN();
    return bounds.left() + (x - area.left()) * bounds.width() / area.width();
}

void Plot::setLines(QList<Trace> lines, bool relative, bool live, qint64 windowMs,
                    QPair<qint64, qint64> timeSpan) {
    comparison = timeSpan.second > timeSpan.first;
    if (comparison) {
        linked = qQNaN();
        cursor = {-1, -1};
    }
    if (lines.size() != curves.size())
        legendPage = 0;
    curves = std::move(lines);
    elapsed = relative;
    liveMode = live;
    fixedWindow = live && windowMs > 0;
    // The data range and discontinuities change with samples, never with mouse motion.
    double x0 = INFINITY, x1 = -INFINITY, y0 = INFINITY, y1 = -INFINITY;
    gaps.clear();
    for (const auto &line : std::as_const(curves)) {
        QVector<double> cadence;
        if (fixedWindow && !line.points.isEmpty())
            x1 = qMax(x1, line.points.last().x());
        if (!fixedWindow)
            cadence.reserve(line.points.size());
        for (int i = 0; i < line.points.size(); ++i) {
            const auto v = line.points[i];
            if (i && !fixedWindow)
                cadence << v.x() - line.points[i - 1].x();
            if (qIsFinite(v.y())) {
                x0 = qMin(x0, v.x());
                x1 = qMax(x1, v.x());
                y0 = qMin(y0, v.y());
                y1 = qMax(y1, v.y());
            }
        }
        if (!cadence.isEmpty())
            std::nth_element(cadence.begin(), cadence.begin() + cadence.size() / 2, cadence.end());
        gaps << (cadence.isEmpty() ? 1. : qMax(1., cadence[cadence.size() / 2] * 4));
    }
    fullView = {};
    if (qIsFinite(x0)) {
        if (comparison) {
            x0 = timeSpan.first;
            x1 = timeSpan.second;
        } else if (fixedWindow)
            x0 = x1 - double(windowMs);
        const double pad = padding(y0, y1);
        fullView = QRectF(x0, y0 - pad, qMax(1., x1 - x0), y1 - y0 + 2 * pad);
    }
    if (!live || fullView.isEmpty())
        resetDataView();
    else if (!zoomed && drag == Drag::None) {
        const auto previous = bounds;
        bounds = fullView;
        if (manualX && !fixedWindow) {
            bounds.setWidth(previous.width());
            bounds.moveRight(fullView.right());
        }
        if (manualY) {
            bounds.moveTop(previous.top());
            bounds.setHeight(previous.height());
        }
    }
    update();
}
int Plot::xDivisions() const {
    return qBound(1, int(area.width() / (bounds.width() >= dayMs && !elapsed ? 148 : 110)), maxXDivisions);
}
int Plot::yDivisions() const {
    return qBound(2, qRound(area.height() / 44), maxYDivisions);
}
QSizeF Plot::tickSpacing() const {
    return {manualX ? manualX : niceTime(bounds.width() / xDivisions()),
            manualY ? manualY : niceValue(bounds.height() / yDivisions())};
}
void Plot::rememberTicks(QSizeF ticks) {
    if (savedTicks == ticks)
        return;
    savedTicks = ticks;
    emit ticksChanged({{"milliseconds", ticks.width()}, {"value", ticks.height()}});
}
void Plot::restoreTicks(const QJsonObject &settings) {
    savedTicks = {settings["milliseconds"].toDouble(), settings["value"].toDouble()};
    resetDataView();
}
bool Plot::setTickSpacing(double milliseconds, double value) {
    if (!milliseconds && !value) {
        resetView();
        return true;
    }
    if (!applyTickSpacing(milliseconds, value))
        return false;
    ticksPending = false;
    rememberTicks({milliseconds, value});
    update();
    return true;
}
bool Plot::applyTickSpacing(double milliseconds, double value) {
    if (bounds.isEmpty() || area.isEmpty() || !qIsFinite(milliseconds) || milliseconds < 0 ||
        std::floor(milliseconds) != milliseconds || milliseconds * xDivisions() > 1e13 ||
        !qIsFinite(value * yDivisions()) || value < 0 ||
        (value && (value < 1e-12 || bounds.center().y() + value == bounds.center().y())))
        return false;
    const auto center = bounds.center();
    if (milliseconds && !fixedWindow) {
        bounds.setWidth(milliseconds * xDivisions());
        bounds.moveLeft(liveMode && !zoomed ? fullView.right() - bounds.width()
                                            : center.x() - bounds.width() / 2);
        if (elapsed && !comparison && bounds.left() < 0)
            bounds.moveLeft(0);
    } else if (manualX && !fixedWindow) {
        bounds.moveLeft(fullView.left());
        bounds.setWidth(fullView.width());
    }
    if (value) {
        bounds.setHeight(value * yDivisions());
        bounds.moveTop(center.y() - bounds.height() / 2);
    } else if (manualY) {
        bounds.moveTop(fullView.top());
        bounds.setHeight(fullView.height());
    }
    manualX = milliseconds;
    manualY = value;
    return true;
}
void Plot::editTicks() {
    if (bounds.isEmpty() || area.isEmpty())
        return;
    auto dialog = new QDialog(QApplication::activeWindow());
    dialog->setObjectName("axisSettings");
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle("曲线刻度");
    dialog->setMinimumWidth(390);
    connect(this, &QObject::destroyed, dialog, &QDialog::reject);
    auto form = new QFormLayout(dialog);
    form->setContentsMargins(20, 18, 20, 18);
    form->setSpacing(12);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    const auto spacing = tickSpacing();
    auto time = new QLineEdit;
    time->setObjectName("xTick");
    auto unit = new QComboBox;
    unit->setObjectName("tickUnit");
    unit->addItem("毫秒", 1);
    unit->addItem("秒", 1000);
    unit->addItem("分钟", 60000);
    unit->addItem("小时", 3600000);
    unit->addItem("天", int(dayMs));
    for (int i = unit->count() - 1; i >= 0; --i)
        if (qRound64(spacing.width()) % unit->itemData(i).toInt() == 0) {
            unit->setCurrentIndex(i);
            break;
        }
    if (manualX)
        time->setText(QString::number(manualX / unit->currentData().toInt(), 'g', 15));
    time->setPlaceholderText("自动");
    auto row = new QHBoxLayout;
    row->addWidget(time, 1);
    row->addWidget(unit);
    form->addRow("X 轴每格时间", row);
    auto value = new QLineEdit;
    value->setObjectName("yTick");
    value->setPlaceholderText("自动");
    if (manualY)
        value->setText(QString::number(manualY, 'g', 15));
    form->addRow("Y 轴每格数值", value);
    auto hint = new QLabel(
        QString("当前每格 %1 %2，纵轴 %3。留空使用自动刻度。\n拖动保留刻度，滚轮和框选会让缩放的轴恢复自动。")
            .arg(spacing.width() / unit->currentData().toInt())
            .arg(unit->currentText())
            .arg(spacing.height()));
    if (fixedWindow)
        hint->setText(hint->text() + "\n时间窗口决定横轴范围。网格过密时按倍数间隔显示。");
    hint->setWordWrap(true);
    form->addRow(hint);
    auto buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Ok)->setText("应用");
    buttons->button(QDialogButtonBox::Cancel)->setText("取消");
    auto reset = buttons->addButton("恢复自动", QDialogButtonBox::ResetRole);
    form->addRow(buttons);
    connect(reset, &QPushButton::clicked, dialog, [time, value] {
        time->clear();
        value->clear();
    });
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    connect(buttons, &QDialogButtonBox::accepted, this, [this, dialog, time, unit, value, hint] {
        const auto x = time->text().trimmed();
        const auto y = value->text().trimmed();
        const double ms = x.toDouble() * unit->currentData().toInt();
        const double step = y.toDouble();
        if (!x.isEmpty() && (!qIsFinite(ms) || ms < 1 || std::abs(ms - std::round(ms)) > 1e-6)) {
            hint->setText("每格时间应能换算成正整数毫秒。");
            time->setFocus();
            return;
        }
        if ((!y.isEmpty() && !(step > 0)) || !setTickSpacing(std::round(ms), step)) {
            hint->setText("请检查刻度范围。每格数值应为正数，也可留空。");
            value->setFocus();
            return;
        }
        dialog->accept();
    });
    dialog->open();
}
void Plot::fitY() {
    if (bounds.isEmpty())
        return;
    double low = INFINITY, high = -INFINITY;
    for (const auto &line : std::as_const(curves))
        for (auto v : line.points)
            if (v.x() >= bounds.left() && v.x() <= bounds.right() && qIsFinite(v.y())) {
                low = qMin(low, v.y());
                high = qMax(high, v.y());
            }
    manualY = 0;
    rememberTicks({savedTicks.width(), 0});
    if (qIsFinite(low)) {
        const auto pad = padding(low, high);
        bounds.moveTop(low - pad);
        bounds.setHeight(high - low + 2 * pad);
    } else {
        bounds.moveTop(fullView.top());
        bounds.setHeight(fullView.height());
    }
    update();
}
void Plot::paint(QPainter *painter) {
    auto &p = *painter;
    p.setFont(QGuiApplication::font());
    p.setRenderHint(QPainter::Antialiasing);
    auto bg = QGuiApplication::palette().base().color(), fg = QGuiApplication::palette().text().color();
    auto muted = fg;
    muted.setAlpha(165);
    auto grid = fg;
    grid.setAlpha(32);
    p.fillRect(boundingRect(), bg);
    previousPage = nextPage = legendBar = {};
    if (bounds.isEmpty() || curves.isEmpty()) {
        area = {};
        p.setPen(muted);
        p.drawText(boundingRect(), Qt::AlignCenter, "等待有效采样");
        return;
    }
    // Page the readouts only. Every trace stays visible on every page.
    const int count = int(curves.size());
    const int maxRows = qBound(1, int((height() - 80) / 65), 3);
    const double availableWidth = qMax(0., width() - 16);
    const bool paged = count > maxRows * qMax(1, int(availableWidth / 178));
    const int digits = QString::number(count).size();
    const int controlsWidth =
        paged ? 64 + p.fontMetrics().horizontalAdvance(QString(2 * digits + 1, '8')) : 0;
    const double labelsWidth = qMax(0., availableWidth - controlsWidth);
    const int capacity = qMax(1, int(labelsWidth / 178));
    const int rows = qMin((count + capacity - 1) / capacity, maxRows);
    const int columns = qMin(capacity, (count + rows - 1) / rows);
    const int perPage = rows * columns;
    legendPages = (count + perPage - 1) / perPage;
    legendPage = qBound(0, legendPage, legendPages - 1);
    const int firstLabel = legendPage * perPage;
    const double cellWidth = labelsWidth / columns;
    area = QRectF(82, 12, width() - 102, height() - 53 - 24 * rows);
    if (area.height() < 20 || area.width() < 80) {
        area = {};
        return;
    }
    // The number of divisions is known only once the legend and plot have their final sizes.
    if (ticksPending) {
        ticksPending = false;
        applyTickSpacing(savedTicks.width(), savedTicks.height());
    }
    auto point = [&](QPointF v) {
        return QPointF(area.left() + (v.x() - bounds.left()) / bounds.width() * area.width(),
                       area.bottom() - (v.y() - bounds.top()) / bounds.height() * area.height());
    };
    // Read other experiment plots at the very same time, even when individually zoomed.
    const bool following = qIsFinite(linked);
    const double hovered = following ? linked : timeAt(cursor.x(), cursor.y());
    const bool hover = qIsFinite(hovered) && hovered >= bounds.left() && hovered <= bounds.right();
    const double marker = following ? point({hovered, 0}).x() : cursor.x();
    const auto readout = hover ? stamp(hovered) : QString();
    const double badgeWidth = qMin(width(), double(p.fontMetrics().horizontalAdvance(readout) + 24));
    const QRectF badge(qBound(0., marker - badgeWidth / 2, width() - badgeWidth), area.bottom() + 4,
                       badgeWidth, 24);

    // Index ticks from the clock (local midnight) or zero elapsed time, never from the viewport.
    auto step = tickSpacing();
    // A fixed live window can contain many more manual ticks than fit on screen.
    // Thin dense lines by a whole multiple and keep them aligned to the clock.
    int xLimit = maxXDivisions;
    if (fixedWindow && manualX) {
        xLimit = qMax(xLimit, int(area.width() / 12));
        step.setWidth(manualX * qMax(1., std::ceil(bounds.width() / (xLimit * manualX))));
    }
    const double offset = elapsed ? 0 : QDateTime::fromMSecsSinceEpoch(qRound64(bounds.left())).offsetFromUtc() * 1000.;
    const double xFirst = std::ceil((bounds.left() + offset) / step.width());
    double labelEnd = -1;
    for (int i = 0; i <= xLimit; ++i) {
        const double ms = (xFirst + i) * step.width() - offset;
        if (ms > bounds.right())
            break;
        const double x = area.left() + (ms - bounds.left()) * area.width() / bounds.width();
        p.setPen(elapsed && ms == 0 ? muted : grid);
        p.drawLine(QPointF(x, area.top()), QPointF(x, area.bottom()));
        auto text = stamp(ms);
        if (qRound64(step.width()) % 1000 == 0)
            text.chop(4);
        if (!elapsed && qRound64(step.width()) % 60000 == 0)
            text.chop(3);
        const double size = p.fontMetrics().horizontalAdvance(text) + 2;
        const QRectF label(qBound(0., x - size / 2., qMax(0., width() - size - 2)), area.bottom() + 5, size,
                           22);
        if (label.left() < labelEnd || (hover && label.intersects(badge.adjusted(-4, 0, 4, 0))))
            continue;
        p.setPen(muted);
        p.drawText(label, Qt::AlignCenter, text);
        labelEnd = label.right() + 6;
    }
    const double yFirst = std::ceil(bounds.top() / step.height() - 1e-10);
    double previousY = INFINITY;
    for (int i = 0; i <= maxYDivisions; ++i) {
        const double value = (yFirst + i) * step.height();
        if (value > bounds.bottom() + step.height() * 1e-10)
            break;
        const double y = area.bottom() - (value - bounds.top()) * area.height() / bounds.height();
        p.setPen(grid);
        p.drawLine(QPointF(area.left(), y), QPointF(area.right(), y));
        if (previousY - y < 20)
            continue;
        p.setPen(muted);
        auto text = QString::number(value == 0 ? 0 : value, 'g', 12);
        if (p.fontMetrics().horizontalAdvance(text) > 74)
            text = QString::number(value, 'g', 6);
        p.drawText(QRectF(0, y - 10, 74, 20), Qt::AlignVCenter | Qt::AlignRight, text);
        previousY = y;
    }
    if (paged) {
        legendBar = QRectF(0, area.bottom() + 30, width(), 24 * rows);
        const double y = legendBar.center().y() - 12;
        previousPage = QRectF(12 + labelsWidth, y, 24, 24);
        nextPage = QRectF(width() - 32, y, 24, 24);
        p.save();
        p.setPen(muted);
        p.drawText(QRectF(previousPage.right(), y, nextPage.left() - previousPage.right(), 24),
                   Qt::AlignCenter, QString("%1/%2").arg(legendPage + 1).arg(legendPages));
        auto arrow = [&](QRectF rect, int direction, bool enabled) {
            if (enabled && rect.contains(cursor)) {
                p.setPen(Qt::NoPen);
                p.setBrush(grid);
                p.drawRoundedRect(rect, 5, 5);
            }
            const auto center = rect.center();
            p.setPen(QPen(enabled ? fg : grid, 1.6, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(center + QPointF(-2 * direction, -4), center + QPointF(2 * direction, 0));
            p.drawLine(center + QPointF(-2 * direction, 4), center + QPointF(2 * direction, 0));
        };
        arrow(previousPage, -1, legendPage > 0);
        arrow(nextPage, 1, legendPage + 1 < legendPages);
        p.restore();
    }
    for (int j = 0; j < curves.size(); ++j) {
        const auto &l = curves[j];
        p.save();
        p.setClipRect(area.adjusted(-2, -2, 2, 2));
        QPainterPath path;
        bool connected = false;
        QPointF prev;
        const double gap = gaps[j];
        p.setPen(QPen(l.color, 1.9, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        for (auto v : l.points) {
            if (!qIsFinite(v.y())) {
                connected = false;
                continue;
            }
            // LiveSeries inserted explicit gap markers before thinning older samples.
            if (connected && (fixedWindow || v.x() - prev.x() <= gap))
                path.lineTo(point(v));
            else {
                path.moveTo(point(v));
                p.drawEllipse(point(v), 1.6, 1.6);
            }
            connected = true;
            prev = v;
        }
        p.drawPath(path);
        QString value = "—";
        if (!l.points.isEmpty() && (!following || hover) && (!comparison || !hover ||
            (hovered >= l.points.first().x() && hovered <= l.points.last().x()))) {
            auto it = std::lower_bound(l.points.cbegin(), l.points.cend(), hover ? hovered : fullView.right(),
                                       [](QPointF v, double x) { return v.x() < x; });
            if (it == l.points.cend() ||
                (it != l.points.cbegin() && std::abs((it - 1)->x() - hovered) < std::abs(it->x() - hovered) &&
                 hover))
                --it;
            if (qIsFinite(it->y()) && (!comparison || !hover || qAbs(it->x() - hovered) <= gap)) {
                value = QString::number(it->y(), 'g', 10);
                if (!l.unit.isEmpty())
                    value += " " + l.unit;
                if (hover) {
                    p.setBrush(l.color);
                    p.drawEllipse(point(*it), 3.5, 3.5);
                }
            }
        }
        p.restore();
        // The cursor time belongs on the axis. The dots show each trace's nearest actual sample.
        const int slot = j - firstLabel;
        if (slot < 0 || slot >= perPage)
            continue;
        const double left = 12 + (slot % columns) * cellWidth;
        const double top = area.bottom() + 30 + (slot / columns) * 24;
        const auto metrics = p.fontMetrics();
        const int valueWidth = metrics.horizontalAdvance(value);
        const int titleSpace = qMax(0, int(cellWidth) - valueWidth - 38);
        const auto title = metrics.elidedText(l.title, Qt::ElideRight, titleSpace);
        p.save();
        p.setClipRect(QRectF(left, top, cellWidth - 8, 23));
        p.setPen(QPen(l.color, 3, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(left + 2, top + 12), QPointF(left + 13, top + 12));
        p.setPen(fg);
        p.drawText(QRectF(left + 21, top, titleSpace, 23), Qt::AlignVCenter, title);
        const double valueX = left + 21 + (title.isEmpty() ? 0 : metrics.horizontalAdvance(title) + 9);
        p.setPen(l.color);
        p.drawText(QRectF(valueX, top, valueWidth + 2, 23), Qt::AlignVCenter, value);
        p.restore();
    }
    if (hover) {
        p.setPen(QPen(muted, 1, Qt::DashLine));
        p.drawLine(QPointF(marker, area.top()), QPointF(marker, area.bottom()));
        p.setPen(Qt::NoPen);
        p.setBrush(fg);
        p.drawRoundedRect(badge, 6, 6);
        p.setPen(bg);
        p.drawText(badge, Qt::AlignCenter, readout);
    }
    if (drag == Drag::Box) {
        auto c = QGuiApplication::palette().highlight().color();
        p.setPen(c);
        c.setAlpha(50);
        p.setBrush(c);
        p.drawRect(QRectF(origin, cursor).normalized().intersected(area));
    }
}
void Plot::panTo(QPointF position) {
    if (area.isEmpty())
        return;
    const auto delta = position - origin;
    if (delta.isNull() && !zoomed)
        return;
    bounds = dragView.translated(-delta.x() * dragView.width() / area.width(),
                                 delta.y() * dragView.height() / area.height());
    // Keep a portion of the data in reach while allowing panning even at the initial scale.
    const double dx = qMin(bounds.width(), fullView.width()) * .05;
    const double dy = qMin(bounds.height(), fullView.height()) * .05;
    bounds.moveLeft(qBound(fullView.left() + dx - bounds.width(), bounds.left(), fullView.right() - dx));
    if (elapsed && !comparison && bounds.left() < 0)
        bounds.moveLeft(0);
    bounds.moveTop(qBound(fullView.top() + dy - bounds.height(), bounds.top(), fullView.bottom() - dy));
    zoomed = true;
}
void Plot::endDrag() {
    if (drag == Drag::None)
        return;
    drag = Drag::None;
    setCursor(Qt::CrossCursor);
    setKeepMouseGrab(false);
}
void Plot::publishTime() {
    if (!comparison)
        return;
    linked = qQNaN();
    emit inspected(timeAt(cursor.x(), cursor.y()));
}
void Plot::mouseMoveEvent(QMouseEvent *e) {
    cursor = e->position();
    if (drag == Drag::Pan)
        panTo(cursor);
    publishTime();
    update();
}
void Plot::turnLegendPage(int direction) {
    legendPage = qBound(0, legendPage + direction, legendPages - 1);
    update();
}
void Plot::hoverMoveEvent(QHoverEvent *e) {
    cursor = e->position();
    publishTime();
    setCursor(previousPage.contains(cursor) || nextPage.contains(cursor) ? Qt::PointingHandCursor
                                                                         : Qt::CrossCursor);
    update();
}
void Plot::mouseUngrabEvent() {
    endDrag();
    update();
}
void Plot::hoverLeaveEvent(QHoverEvent *) {
    cursor = {-1, -1};
    publishTime();
    update();
}
void Plot::mousePressEvent(QMouseEvent *e) {
    if (e->button() == Qt::LeftButton &&
        (previousPage.contains(e->position()) || nextPage.contains(e->position()))) {
        turnLegendPage(nextPage.contains(e->position()) ? 1 : -1);
        e->accept();
        return;
    }
    if (e->button() != Qt::LeftButton || area.isEmpty() || !area.contains(e->position())) {
        e->ignore();
        return;
    }
    cursor = origin = e->position();
    dragView = bounds;
    drag = e->modifiers().testFlag(Qt::ShiftModifier) ? Drag::Box : Drag::Pan;
    if (drag == Drag::Pan)
        setCursor(Qt::ClosedHandCursor);
    setKeepMouseGrab(true);
    e->accept();
    update();
}
void Plot::mouseReleaseEvent(QMouseEvent *e) {
    cursor = e->position();
    if (drag == Drag::Pan)
        panTo(cursor);
    if (drag == Drag::Box && !area.isEmpty()) {
        const auto r = QRectF(origin, cursor).normalized().intersected(area);
        const auto w = dragView.width() * r.width() / area.width();
        const auto h = dragView.height() * r.height() / area.height();
        if (r.width() > 8 && w >= 1.) {
            bounds.moveLeft(dragView.left() + (r.left() - area.left()) * dragView.width() / area.width());
            bounds.setWidth(w);
            manualX = 0;
            zoomed = true;
        }
        if (r.height() > 8 && h >= 1e-12) {
            bounds.moveTop(dragView.top() + (area.bottom() - r.bottom()) * dragView.height() / area.height());
            bounds.setHeight(h);
            manualY = 0;
            zoomed = true;
        }
    }
    endDrag();
    publishTime();
    update();
}
void Plot::wheelEvent(QWheelEvent *e) {
    const auto pos = e->position();
    const bool plot = area.contains(pos);
    const bool xAxis = pos.x() >= area.left() && pos.x() <= area.right() && pos.y() > area.bottom() &&
                       pos.y() <= area.bottom() + 29;
    const bool yAxis = pos.x() < area.left() && pos.y() >= area.top() && pos.y() <= area.bottom();
    const int delta = e->angleDelta().y() ? e->angleDelta().y() : e->angleDelta().x();
    if (drag == Drag::None && legendBar.contains(pos) && delta) {
        turnLegendPage(delta < 0 ? 1 : -1);
        e->accept();
        return;
    }
    if (drag != Drag::None || area.isEmpty() || (!plot && !xAxis && !yAxis) || !delta) {
        e->ignore();
        return;
    }
    e->accept();
    cursor = pos;
    const double factor = std::pow(.8, qBound(-8., delta / 120., 8.));
    const bool onlyY = yAxis || (plot && e->modifiers().testFlag(Qt::ControlModifier));
    const bool onlyX = xAxis || (plot && !onlyY && e->modifiers().testFlag(Qt::ShiftModifier));
    // Keep the data coordinate under the pointer fixed on each scaled axis.
    if (!onlyY) {
        manualX = 0;
        const double w = qBound(1., bounds.width() * factor, 1e13);
        bounds.moveLeft(bounds.left() + (bounds.width() - w) * (pos.x() - area.left()) / area.width());
        if (elapsed && !comparison && bounds.left() < 0)
            bounds.moveLeft(0);
        bounds.setWidth(w);
    }
    if (!onlyX) {
        const double h = bounds.height() * factor;
        if (h >= 1e-12 && qIsFinite(h)) {
            manualY = 0;
            bounds.moveTop(bounds.top() + (bounds.height() - h) * (area.bottom() - pos.y()) / area.height());
            bounds.setHeight(h);
        }
    }
    zoomed = true;
    publishTime();
    update();
}
} // namespace ps
