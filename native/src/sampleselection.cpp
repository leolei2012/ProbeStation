#include "sampleselection.h"
#include "sheets.h"
#include <QClipboard>
#include <QFontMetrics>
#include <QGuiApplication>
#include <QMimeData>
#include <QTimer>

namespace ps {
namespace {
QString plainField(QString text) {
    // Keep text in one cell, including point names from imported projects.
    text.replace('\t', ' ').replace('\r', ' ').replace('\n', ' ');
    auto trimmed = text.trimmed();
    bool numeric = false;
    const auto n = trimmed.toDouble(&numeric);
    if (!trimmed.isEmpty() && QStringLiteral("=+-@").contains(trimmed.front()) && !(numeric && qIsFinite(n)))
        text.prepend('\'');
    return text;
}
} // namespace

SampleSelection::SampleSelection(QAbstractItemModel *table) : QItemSelectionModel(table, table) {
    connect(this, &QItemSelectionModel::selectionChanged, this, &SampleSelection::updateBlock);
    connect(table, &QAbstractItemModel::modelReset, this, &SampleSelection::updateBlock);
    // Coalesce changes while dragging across a large block.
    auto refresh = new QTimer(this);
    refresh->setSingleShot(true);
    refresh->setInterval(45);
    connect(this, &SampleSelection::blockChanged, refresh, [refresh] { refresh->start(); });
    connect(table, &QAbstractItemModel::dataChanged, refresh, [refresh] { refresh->start(); });
    connect(refresh, &QTimer::timeout, this, &SampleSelection::summaryChanged);
}

void SampleSelection::updateBlock() {
    QRect next;
    for (const auto &range : selection())
        next = next.united(QRect(range.left(), range.top(), range.width(), range.height()));
    if (next != selected) {
        selected = next;
        emit blockChanged();
    }
}
void SampleSelection::selectBlock(int firstRow, int firstColumn, int lastRow, int lastColumn) {
    const auto start = model()->index(firstRow, firstColumn);
    const auto end = model()->index(lastRow, lastColumn);
    if (!start.isValid() || !end.isValid())
        return;
    setCurrentIndex(start, NoUpdate);
    select(QItemSelection(start, end), ClearAndSelect);
}
void SampleSelection::selectAll() {
    selectBlock(0, 0, model()->rowCount() - 1, model()->columnCount() - 1);
}
QString SampleSelection::value(int row, int column) const {
    const auto text = model()->index(row, column).data().toString();
    return text == QStringLiteral("—") ? QString() : text;
}
QString SampleSelection::summary() const {
    if (selected.isEmpty())
        return {};
    int count = 0;
    double sum = 0;
    for (int row = selected.top(); row <= selected.bottom(); ++row)
        for (int col = selected.left(); col <= selected.right(); ++col) {
            bool ok = false;
            const double v = value(row, col).toDouble(&ok);
            if (ok && qIsFinite(v)) {
                ++count;
                sum += v;
            }
        }
    auto text = QString("已选 %1 行 × %2 列").arg(selected.height()).arg(selected.width());
    if (count && qIsFinite(sum))
        text += QString("     数值 %1 个     平均值 %2     求和 %3")
                    .arg(count)
                    .arg(sum / count, 0, 'g', 8)
                    .arg(sum, 0, 'g', 12);
    return text;
}
QList<QStringList> SampleSelection::cells(bool withHeadings, bool wholePreview) const {
    const auto rect = wholePreview ? QRect(0, 0, model()->columnCount(), model()->rowCount()) : selected;
    QList<QStringList> result;
    if (rect.isEmpty())
        return result;
    if (withHeadings) {
        QStringList row{"本地时间"};
        for (int c = rect.left(); c <= rect.right(); ++c)
            row << model()->headerData(c, Qt::Horizontal).toString();
        result << row;
    }
    for (int r = rect.top(); r <= rect.bottom(); ++r) {
        QStringList row;
        if (withHeadings)
            row << model()->headerData(r, Qt::Vertical).toString();
        for (int c = rect.left(); c <= rect.right(); ++c)
            row << value(r, c);
        result << row;
    }
    return result;
}
void SampleSelection::copy(bool withHeadings) const {
    const auto rows = cells(withHeadings);
    if (rows.isEmpty())
        return;
    QStringList lines;
    QString html = "<html xmlns:x='urn:schemas-microsoft-com:office:excel'><body><table>";
    for (int r = 0; r < rows.size(); ++r) {
        QStringList line;
        html += "<tr>";
        for (int c = 0; c < rows[r].size(); ++c) {
            const auto &text = rows[r][c];
            line << plainField(text);
            if ((!withHeadings || (r && c)) && spreadsheetNumber(text))
                html += "<td x:num='" + text.toHtmlEscaped() + "'>";
            else
                html += "<td x:str style=\"mso-number-format:'\\@'\">";
            html += text.toHtmlEscaped() + "</td>";
        }
        html += "</tr>";
        lines << line.join('\t');
    }
    auto data = new QMimeData;
    data->setText(lines.join("\r\n"));
    data->setHtml(html + "</table></body></html>");
    QGuiApplication::clipboard()->setMimeData(data);
}
int SampleSelection::fittedWidth(int column) const {
    if (column < 0 || column >= model()->columnCount())
        return 144;
    auto font = QGuiApplication::font();
    font.setPixelSize(12);
    font.setWeight(QFont::DemiBold);
    int width = QFontMetrics(font).horizontalAdvance(model()->headerData(column, Qt::Horizontal).toString());
    font.setFamily("Consolas");
    font.setPixelSize(13);
    const QFontMetrics metrics(font);
    for (int r = 0; r < model()->rowCount(); ++r)
        width = qMax(width, metrics.horizontalAdvance(value(r, column)));
    return qBound(80, width + 32, 600);
}
} // namespace ps
