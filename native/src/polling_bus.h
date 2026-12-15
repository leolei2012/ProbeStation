#pragma once
#include <QHash>
#include <QQueue>

namespace ps {
class Channel;

// One queue entry per logical master. All time arguments are elapsed ms
// on the shared bus clock, not on an individual station's connection.
class RtuQueue {
    QQueue<Channel *> waiting;
    QHash<Channel *, int> gaps;
    Channel *owner = nullptr;
    qint64 lastEnd = -1;
    int priorGap = 0;

  public:
    Channel *current() const { return owner; }
    bool acquire(Channel *c, int gap) {
        if (owner == c)
            return true;
        if (!gaps.contains(c)) {
            gaps[c] = gap;
            waiting.enqueue(c);
        }
        return false;
    }
    int delay(qint64 now) const {
        if (owner || waiting.isEmpty())
            return -1;
        if (lastEnd < 0)
            return 0;
        const int gap = qMax(priorGap, gaps.value(waiting.head()));
        return int(qMax<qint64>(0, lastEnd + gap - now));
    }
    Channel *grant(qint64 now) {
        if (delay(now) != 0)
            return nullptr;
        owner = waiting.dequeue();
        return owner;
    }
    void release(Channel *c, qint64 now) {
        if (owner == c) {
            owner = nullptr;
            lastEnd = now;
            priorGap = gaps.take(c);
        } else if (gaps.remove(c)) {
            waiting.removeAll(c);
        }
    }
    void strayBytes(qint64 now) { lastEnd = now; }
};
} // namespace ps
