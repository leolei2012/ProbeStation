#pragma once
#include <QItemSelectionModel>
#include <QRect>

namespace ps {
class SampleSelection final : public QItemSelectionModel {
    Q_OBJECT
    Q_PROPERTY(QRect block READ block NOTIFY blockChanged)
    Q_PROPERTY(QString summary READ summary NOTIFY summaryChanged)

  public:
    explicit SampleSelection(QAbstractItemModel *table);
    QRect block() const { return selected; }
    QString summary() const;
    QList<QStringList> cells(bool withHeadings, bool wholePreview = false) const;
    Q_INVOKABLE void selectBlock(int firstRow, int firstColumn, int lastRow, int lastColumn);
    Q_INVOKABLE void selectAll();
    Q_INVOKABLE void copy(bool withHeadings) const;
    Q_INVOKABLE int fittedWidth(int column) const;

  signals:
    void blockChanged();
    void summaryChanged();

  private:
    QRect selected;
    void updateBlock();
    QString value(int row, int column) const;
};
} // namespace ps
