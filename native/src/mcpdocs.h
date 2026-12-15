#pragma once
#include <QJsonArray>
#include <QJsonObject>

namespace ps {
// The MCP connection determines both discoverability and lookup.
class McpDocs {
  public:
    McpDocs(bool loopback, bool allowWrite) : local(loopback), writable(allowWrite) {}
    static constexpr auto toolName = "get_documentation";
    QString instructions() const;
    QJsonArray tools() const;
    QJsonArray resources() const;
    QJsonArray templates() const;
    QString read(const QString &uri) const;
    QJsonObject call(const QJsonValue &arguments) const;

  private:
    bool local, writable;
    QString index() const;
    QString reference(const QString &name) const;
};
} // namespace ps
