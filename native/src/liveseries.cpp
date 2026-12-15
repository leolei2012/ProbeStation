#include "liveseries.h"
#include <algorithm>
#include <array>

namespace ps {
namespace {
constexpr int block = 32;
constexpr int recentSamples = 4096;
} // namespace

// Fold only the oldest complete block. The endpoints, both extrema and any
// interruption are actual samples, kept in chronological order at every level.
void LiveSeries::compact(QList<Sample> &recent, QList<Sample> &older) {
    const auto *s = recent.constData();
    int low = -1, high = -1, lowPhysical = -1, highPhysical = -1, gap = -1;
    for (int i = 0; i < block; ++i) {
        if (!qIsFinite(s[i].raw) || !qIsFinite(s[i].physical)) {
            gap = i;
            continue;
        }
        if (low < 0 || s[i].raw < s[low].raw)
            low = i;
        if (high < 0 || s[i].raw > s[high].raw)
            high = i;
        if (lowPhysical < 0 || s[i].physical < s[lowPhysical].physical)
            lowPhysical = i;
        if (highPhysical < 0 || s[i].physical > s[highPhysical].physical)
            highPhysical = i;
    }
    for (int i = 0; i < block; ++i)
        if (!i || i == block - 1 || i == low || i == high || i == lowPhysical || i == highPhysical || i == gap)
            older.append(s[i]);
    recent.remove(0, block);
}

void LiveSeries::append(const Reading &r) {
    // A backwards system clock must not invalidate the binary search below.
    if (!levels.isEmpty() && r.time < latestTime())
        levels.clear();
    if (levels.isEmpty())
        levels.emplaceBack();
    auto &tail = levels.first();
    // Detect a pause before compaction changes the apparent sampling cadence.
    if (tail.size() >= 6 && r.valid && qIsFinite(tail.last().raw)) {
        const auto *end = tail.constData() + tail.size();
        std::array<qint64, 5> periods;
        for (int i = 0; i < 5; ++i)
            periods[i] = end[-1 - i].time - end[-2 - i].time;
        std::nth_element(periods.begin(), periods.begin() + 2, periods.end());
        if (r.time - tail.last().time > 4 * qMax<qint64>(1, periods[2]))
            tail.append({tail.last().time + 1, qQNaN(), qQNaN()});
    }
    tail.append({r.time, r.valid ? r.number : qQNaN(), r.valid ? r.physical : qQNaN()});
    // Space grows logarithmically with actual samples, independent of the time
    // chosen on the toolbar. Expanding a window can reuse this whole session.
    for (int i = 0; levels.at(i).size() >= recentSamples + block; ++i) {
        if (levels.size() == i + 1)
            levels.emplaceBack();
        compact(levels[i], levels[i + 1]);
    }
}

QVector<QPointF> LiveSeries::points(qint64 from, bool raw) const {
    QVector<QPointF> result;
    for (auto it = levels.crbegin(); it != levels.crend(); ++it) {
        const auto &samples = *it;
        if (samples.isEmpty() || samples.last().time < from)
            continue;
        auto first = std::lower_bound(samples.cbegin(), samples.cend(), from,
                                      [](const Sample &s, qint64 ms) { return s.time < ms; });
        for (; first != samples.cend(); ++first)
            result.append(QPointF(first->time, raw ? first->raw : first->physical));
    }
    return result;
}
} // namespace ps
