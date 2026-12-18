#pragma once
#include "domain.h"
namespace ps {
int frameGapMs(const Device &d);
int chunkGapMs(const Device &d, int configured);
QHash<int, int> planFrames(const Group &g, QString *error = nullptr);

// All deadlines use the Channel's monotonic clock. No wall-clock adjustments
// can change request order or cause a burst of overdue polls.
class PollPlan {
    struct State {
        qint64 due = 0, lastStart = -1, intervals = 0, response = 0, busy = 0;
        qint64 polls = 0, successes = 0, responses = 0, retries = 0;
        QHash<int, int> frames; // group-relative starting offset -> frame length
        bool readback = false;
    };
    QList<State> rows;
    QList<int> order;
    int cursor = 0;
    qint64 stepAt = 0;

  public:
    void reset(const Device &d);
    void resume(int i);
    void readback(int i);
    int next(const Device &d, qint64 now, qint64 &wait) const;
    void begin(int i, qint64 now);
    void finish(const Device &d, int i, qint64 now, bool ok);
    int frameSize(int i, int offset) const { return rows.at(i).frames.value(offset); }
    void frame(int i, qint64 duration, bool retry, bool succeeded);
    QJsonObject stats(qint64 now) const;
};
} // namespace ps
