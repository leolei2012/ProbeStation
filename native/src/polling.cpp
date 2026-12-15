#include "polling.h"
#include <algorithm>

namespace ps {
int frameGapMs(const Device &d) {
    if (d.transport == "demo")
        return 0;
    if (d.transport != "rtu")
        return qMax(d.frameGap, 0);
    const int baud = qMax(1, d.baud);
    const int silence = 1 + 38499 / baud;
    return qMax(qMax(4, silence), d.frameGap < 0 ? 20 : d.frameGap);
}

// A single 32/64-bit measurement must come from a single reply. Precompute
// safe cut points once so a large group does not rescan all its points on
// every frame. Overlapping definitions may leave no legal frame boundary.
QHash<int, int> planFrames(const Group &g) {
    if (g.start < 0 || g.start > 65535 || g.count < 1 || g.count > 65536 - g.start)
        return {};
    const int limit = g.fc <= 2 ? 2000 : 125;
    if (g.count <= limit)
        return {{0, g.count}};
    QBitArray forbidden(g.count + 1);
    for (const auto &p : g.points) {
        const int words = width(p.type);
        if (p.address < g.start || p.address > g.start + g.count - words)
            return {};
        for (int j = 1; j < words; ++j)
            forbidden.setBit(p.address - g.start + j);
    }
    QHash<int, int> frames;
    for (int pos = 0; pos < g.count;) {
        int end = qMin(g.count, pos + limit);
        while (end > pos && forbidden.testBit(end))
            --end;
        if (end == pos)
            return {};
        frames.insert(pos, end - pos);
        pos = end;
    }
    return frames;
}
void PollPlan::reset(const Device &d) {
    rows.fill(State{}, d.groups.size());
    order.clear();
    cursor = 0;
    stepAt = 0;
    for (int i = 0; i < d.groups.size(); ++i) {
        order.append(i);
        if (!d.slave && d.transport != "demo")
            rows[i].frames = planFrames(d.groups.at(i));
    }
    std::stable_sort(order.begin(), order.end(),
                     [&d](int a, int b) { return d.groups[a].priority < d.groups[b].priority; });
}
void PollPlan::resume(int i) {
    rows[i].due = 0;
    rows[i].readback = false;
}
void PollPlan::readback(int i) {
    rows[i].readback = true;
}
int PollPlan::next(const Device &d, qint64 now, qint64 &wait) const {
    wait = -1;
    int chosen = -1;
    if (d.slave)
        return -1;
    for (int i : order)
        if (d.groups[i].enabled && rows[i].readback) {
            wait = 0;
            return i;
        }
    const bool step = d.pollMode == "step";
    for (int k = 0; k < order.size(); ++k) {
        int i = step ? order[(cursor + k) % order.size()] : order[k];
        if (!d.groups[i].enabled)
            continue;
        if (chosen < 0 || rows[i].due < rows[chosen].due)
            chosen = i;
        if (step)
            break;
    }
    if (chosen < 0)
        return -1;
    wait = qMax<qint64>(0, (step ? stepAt : rows[chosen].due) - now);
    return wait ? -1 : chosen;
}
void PollPlan::begin(int i, qint64 now) {
    auto &r = rows[i];
    if (!r.readback)
        cursor = (order.indexOf(i) + 1) % order.size();
    r.readback = false;
    if (r.lastStart >= 0)
        r.intervals += now - r.lastStart;
    r.lastStart = now;
    ++r.polls;
}
void PollPlan::finish(const Device &d, int i, qint64 now, bool ok) {
    const auto &g = d.groups.at(i);
    rows[i].due = now + (g.interval ? g.interval : d.interval);
    if (ok)
        ++rows[i].successes;
    stepAt = now + d.interval;
}
void PollPlan::frame(int i, qint64 duration, bool retry, bool succeeded) {
    auto &r = rows[i];
    r.busy += duration;
    if (succeeded) {
        r.response += duration;
        ++r.responses;
    }
    if (retry)
        ++r.retries;
}
QJsonObject PollPlan::stats(qint64 now) const {
    qint64 busy = 0;
    QJsonArray groups;
    for (int i = 0; i < rows.size(); ++i) {
        const auto &r = rows.at(i);
        busy += r.busy;
        groups.append(QJsonObject{
            {"index", i},
            {"polls", r.polls},
            {"successes", r.successes},
            {"retries", r.retries},
            {"meanPeriodMs", r.polls > 1 ? QJsonValue(double(r.intervals) / (r.polls - 1)) : QJsonValue()},
            {"meanResponseMs", r.responses ? QJsonValue(double(r.response) / r.responses) : QJsonValue()}});
    }
    return {{"groups", groups}, {"readLoadPercent", now > 0 ? 100. * busy / now : 0.}};
}
} // namespace ps
