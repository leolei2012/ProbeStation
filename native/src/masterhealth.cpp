#include "masterhealth.h"

namespace ps {
void MasterHealth::reset(int count) {
    link = Link::Opening;
    lostLink = false;
    linkReason.clear();
    groups.fill({}, count);
}
void MasterHealth::opened() {
    link = Link::Ready;
    linkReason.clear();
}
void MasterHealth::disconnected(const QString &reason, bool rebuilding) {
    link = rebuilding ? Link::Rebuilding : Link::Error;
    linkReason = reason;
    // A rebuild also interrupts the other masters on a shared bus.
    lostLink = true;
    // A stale value must not become fresh just because the port has reopened.
    for (auto &group : groups)
        if (group.reply == Reply::Valid)
            group = {};
}
bool MasterHealth::record(int group, Reply outcome, const QString &reason) {
    auto &state = groups[group];
    if (state.reply == outcome && state.reason == reason)
        return false;
    state = {outcome, reason};
    if (outcome == Reply::Valid)
        lostLink = false;
    return true;
}
bool MasterHealth::fresh(int group) const {
    return link == Link::Ready && group >= 0 && group < groups.size() &&
           groups.at(group).reply == Reply::Valid;
}
MasterHealth::Status MasterHealth::describe(const Device &d) const {
    Status s;
    const bool serial = d.transport == "rtu";
    s.ready = link == Link::Ready;
    s.linkError = link == Link::Error;
    switch (link) {
    case Link::Ready:
        s.link = serial ? "串口已打开" : "TCP 已连接";
        break;
    case Link::Opening:
        s.link = serial ? "正在打开串口" : "TCP 连接中";
        break;
    case Link::Rebuilding:
        s.link = serial ? "串口重连中" : "TCP 重连中";
        break;
    case Link::Error:
        s.link = serial ? "串口异常" : "TCP 异常";
        break;
    }
    QStringList issues;
    if (!linkReason.isEmpty())
        issues << linkReason;
    int valid = 0;
    Reply kind = Reply::Waiting;
    for (int i = 0; i < groups.size(); ++i) {
        const auto &group = d.groups.at(i);
        if (!group.enabled)
            continue;
        ++s.enabled;
        const auto &state = groups.at(i);
        if (state.reply == Reply::Waiting)
            continue;
        if (state.reply == Reply::Valid) {
            ++valid;
            continue;
        }
        kind = !s.groupFailures.isEmpty() && kind != state.reply ? Reply::Invalid : state.reply;
        s.groupFailures.append({group.name, state.reason, group.unit, group.fc, group.start, group.count});
        issues << QString("%1 · 从站 %2 / FC%3 · %4")
                      .arg(group.name)
                      .arg(group.unit)
                      .arg(group.fc)
                      .arg(state.reason);
    }
    s.failed = int(s.groupFailures.size());
    if (!s.enabled)
        s.modbus = "Modbus 已暂停";
    else if (s.failed && s.failed < s.enabled)
        s.modbus = QString("Modbus 异常 %1/%2 组").arg(s.failed).arg(s.enabled);
    else if (s.failed)
        s.modbus = kind == Reply::Timeout     ? "Modbus 无响应"
                   : kind == Reply::BadFrame  ? "Modbus 帧校验失败"
                   : kind == Reply::Exception ? "Modbus 异常响应"
                                              : "Modbus 响应异常";
    else if (!s.ready)
        s.modbus = "Modbus 待连接";
    else if (!valid)
        s.modbus = "Modbus 等待响应";
    else if (valid < s.enabled)
        s.modbus = QString("Modbus 已响应 %1/%2 组").arg(valid).arg(s.enabled);
    else
        s.modbus = "Modbus 正常";
    s.awaiting = !s.failed && (!s.ready || !s.enabled || valid < s.enabled);
    // A socket that opens and drops without a reply has not recovered.
    s.recovering = lostLink && (!s.ready || s.enabled > 0);
    // A retry prompted by unanswered requests must not mask the original failure.
    // A genuine open/connect error, on the other hand, needs attention first.
    if (s.linkError)
        s.headline = serial ? "串口异常" : "TCP 连接失败";
    else if (s.partialFailure())
        s.headline = QString("%1/%2 组异常").arg(s.failed).arg(s.enabled);
    else if (s.failed)
        s.headline = s.modbus;
    else if (!s.ready)
        s.headline = s.link;
    else if (!s.enabled)
        s.headline = "已暂停";
    else if (s.awaiting)
        s.headline = "等待响应";
    else
        s.headline = "通信正常";
    s.detail = s.link + " · " + s.modbus;
    if (!issues.isEmpty())
        s.detail += "\n" + issues.join('\n');
    return s;
}
} // namespace ps
