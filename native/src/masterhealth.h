#pragma once
#include "domain.h"

namespace ps {
// Transport lifetime belongs to the port/socket. Modbus outcomes belong to logical
// polling groups and survive an automatic port rebuild, including shared RTU buses.
class MasterHealth {
  public:
    enum class Link { Opening, Ready, Rebuilding, Error };
    enum class Reply { Waiting, Valid, Timeout, BadFrame, Exception, Invalid };
    struct GroupFailure {
        QString name, reason;
        int unit, fc, start, count;
        bool operator==(const GroupFailure &) const = default;
    };
    struct Status {
        QString link, modbus, detail, headline;
        QList<GroupFailure> groupFailures;
        int enabled = 0, failed = 0;
        bool ready = false, linkError = false, awaiting = false;
        bool recovering = false;
        bool partialFailure() const { return failed > 0 && failed < enabled; }
        bool bad() const { return linkError || failed > 0 || recovering; }
        bool operator==(const Status &) const = default;
    };

    void reset(int count);
    void opened();
    void disconnected(const QString &reason, bool rebuilding);
    bool record(int group, Reply outcome, const QString &reason = {});
    bool fresh(int group) const;
    Status describe(const Device &device) const;

  private:
    struct GroupState {
        Reply reply = Reply::Waiting;
        QString reason;
    };
    Link link = Link::Opening;
    QString linkReason;
    bool lostLink = false;
    QList<GroupState> groups;
};
} // namespace ps
