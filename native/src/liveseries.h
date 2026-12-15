#pragma once
#include "domain.h"

namespace ps {
// One series per point, including points that are not currently checked.
// Older levels retain progressively fewer samples over the same time span.
class LiveSeries {
    struct Sample {
        qint64 time;
        double raw, physical;
    };
    QList<QList<Sample>> levels;
    static void compact(QList<Sample> &recent, QList<Sample> &older);

  public:
    void append(const Reading &reading);
    qint64 latestTime() const { return levels.isEmpty() ? 0 : levels.first().last().time; }
    QVector<QPointF> points(qint64 from, bool raw) const;
};
} // namespace ps
