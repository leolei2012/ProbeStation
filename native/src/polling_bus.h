#pragma once
#include <QHash>
#include <QQueue>

namespace ps {
class Channel;

// One queue entry per logical master. All time arguments are elapsed ms
// on the shared bus clock, not on an individual station's connection.
class RtuQueue {
    QQueue<Channel *> waiting;
    struct Timing {
        int project = 0;
        int continuation = -1;
    };
    QHash<Channel *, Timing> gaps;
    Channel *owner = nullptr;
    Channel *lastSender = nullptr;
    qint64 lastEnd = -1;
    int priorGap = 0;

  public:
    Channel *current() const { return owner; }
    bool acquire(Channel *c, int gap, int continuation = -1) {
        if (owner == c)
            return true;
        if (!gaps.contains(c))
            waiting.enqueue(c);
        gaps[c] = {gap, continuation};
        return false;
    }
    int delay(qint64 now) const {
        if (owner || waiting.isEmpty())
            return -1;
        if (lastEnd < 0)
            return 0;
        // A shorter chunk gap is valid only while the same master keeps the wire.
        // After another sender or stray traffic, preserve both projects' normal gaps.
        const auto next = gaps.value(waiting.head());
        const int gap = lastSender == waiting.head() && next.continuation >= 0
                            ? next.continuation
                            : qMax(priorGap, next.project);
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
            lastSender = c;
            priorGap = gaps.take(c).project;
        } else if (gaps.remove(c)) {
            waiting.removeAll(c);
        }
    }
    void forget(Channel *c) {
        if (lastSender == c)
            lastSender = nullptr;
    }
    void strayBytes(qint64 now) {
        lastSender = nullptr;
        lastEnd = now;
    }
};
} // namespace ps
