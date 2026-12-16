#pragma once
#include "history.h"
#include <QQuickPaintedItem>
namespace ps {
class Plot : public QQuickPaintedItem {
    Q_OBJECT
    QList<Trace> curves;
    QVector<double> gaps;
    bool comparison = false;
    bool elapsed = false, zoomed = false, liveMode = false, fixedWindow = false;
    double manualX = 0, manualY = 0;
    double linked = qQNaN();
    void publishTime();
    QSizeF savedTicks{0, 0};
    bool ticksPending = false;
    bool applyTickSpacing(double milliseconds, double value);
    void rememberTicks(QSizeF ticks);
    int xDivisions() const;
    int yDivisions() const;
    enum class Drag { None, Pan, Box };
    Drag drag = Drag::None;
    QRectF bounds, area, fullView, dragView;
    QRectF legendBar, previousPage, nextPage;
    int legendPage = 0, legendPages = 1;
    void turnLegendPage(int direction);
    void panTo(QPointF position);
    void endDrag();
    QPointF cursor{-1, -1}, origin{-1, -1};
    QString stamp(double x) const;

  public:
    explicit Plot(QQuickItem *parent = nullptr);
    static QColor traceColor(int index);
    void setLines(QList<Trace> lines, bool relative = false, bool live = false, qint64 windowMs = 0,
                  QPair<qint64, qint64> timeSpan = {});
    Q_INVOKABLE double timeAt(double x, double y) const;
    double linkedTime() const { return linked; }
    void followTime(double ms) {
        linked = ms;
        update();
    }
    QRectF viewBounds() const { return bounds; }
    QRectF plotArea() const { return area; }
    QSizeF tickSpacing() const;
    bool setTickSpacing(double milliseconds, double value);
    Q_INVOKABLE void editTicks();
    Q_INVOKABLE void fitY();
    void restoreTicks(const QJsonObject &settings);
    void resetDataView() {
        endDrag();
        zoomed = false;
        manualX = manualY = 0;
        bounds = fullView;
        ticksPending = !savedTicks.isNull();
        update();
    }
    Q_INVOKABLE void resetView() {
        rememberTicks({0, 0});
        resetDataView();
    }
    void paint(QPainter *painter) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void hoverEnterEvent(QHoverEvent *event) override { hoverMoveEvent(event); }
    void hoverLeaveEvent(QHoverEvent *) override;
    void hoverMoveEvent(QHoverEvent *) override;
    void mouseUngrabEvent() override;
    void wheelEvent(QWheelEvent *) override;
    void mouseDoubleClickEvent(QMouseEvent *) override { resetView(); }

  signals:
    void inspected(double ms);
    void ticksChanged(const QJsonObject &ticks);
};
} // namespace ps
