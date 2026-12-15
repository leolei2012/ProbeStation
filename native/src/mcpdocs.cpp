#include "mcpdocs.h"
#include "operations.h"
#include <QFile>
#include <QJsonDocument>

static void initAgentGuides() {
    Q_INIT_RESOURCE(agentGuides);
}

namespace ps {
namespace {
using J = QJsonObject;
using A = QJsonArray;
const QString base = QStringLiteral("probestation://docs/");
const QString mime = QStringLiteral("text/markdown");
struct Topic {
    QString id, title, description, file;
    enum Access { All, Write, Local } access = All;
    bool available(bool local, bool writable) const {
        return access == All || (access == Write && writable) || (access == Local && local);
    }
};

// Only embedded resources are readable. A client's topic or URI is never a path.
const QList<Topic> topics{
    {"index", "Agent 使用指南", "从这里开始，查看本次连接的权限、任务导航和调用方式", {}},
    {"standards", "Agent 操作规范", "确认授权与设备、处理冲突、区分保存、执行和验证",
     ":/agent/docs/agent/standards.md"},
    {"tips", "使用技巧", "常用任务的最短路径、重名点位、跨午夜导出和多尺寸 HMI 检查",
     ":/agent/docs/agent/tips.md"},
    {"readings", "设备与实时读数", "识别设备、站号、点位和数据区，检查采样质量和通信状态",
     ":/agent/docs/agent/readings.md"},
    {"history", "历史、实验和录制", "北京时间、时间范围、翻页、CSV 或 XLSX 导出及录制结果",
     ":/agent/docs/agent/history.md"},
    {"hmi", "设计 HMI", "按点位设计组件或整页 QML，检查绑定、预览、截图与信任流程",
     ":/agent/docs/agent/hmi.md"},
    {"qml", "整页 QML 示例", "使用 probe.byKey、物理值、枚举、告警、暂停和在线状态",
     ":/agent/examples/README.md"},
    {"widgets", "单个 QML 小组件", "tileData 字段、示例代码和自定义组件用法", ":/agent/widgets/README.md"},
    {"configuration", "工程配置和告警", "编辑设备、分组、点位、枚举和告警，处理版本冲突",
     ":/agent/docs/agent/configuration.md", Topic::Write},
    {"actions", "写值、采集与数据管理", "区分配置修改和设备写入，管理录制、数据保留与模型调用",
     ":/agent/docs/agent/actions.md", Topic::Write},
    {"debug", "本机调试", "读取桌面状态和近期运行事件", ":/agent/docs/agent/debug.md", Topic::Local},
    {"tools", "当前可用工具", "按当前权限生成的工具索引和每个工具的参数文档", {}}};
QString document(const QString &file) {
    static const bool ready = (initAgentGuides(), true);
    Q_UNUSED(ready);
    QFile input(file);
    if (!input.open(QIODevice::ReadOnly | QIODevice::Text))
        return {};
    return QString::fromUtf8(input.readAll()).trimmed();
}
J result(QString text, bool error = false) {
    return {{"isError", error}, {"content", A{J{{"type", "text"}, {"text", text}}}}};
}
} // namespace

QString McpDocs::instructions() const {
    return QString(
               "ProbeStation · %1。使用指南见 probestation://docs/index，或直接调用 get_documentation({})。"
               "请先读 standards 操作规范，常用技巧见 tips。用 list_devices 确认工程，list_registers "
               "核对点位。设计 HMI 前读 hmi，保存后需另行验证。按用户授权操作，回执不明时不要盲目重试。"
               "传工具名作为 topic 可查参数。")
        .arg(writable ? "允许修改" : "当前只读");
}

A McpDocs::tools() const {
    const J topic{
        {"type", "string"},
        {"description",
         "省略时返回导航。可填主题名（standards、tips、hmi、qml、history 等）、工具名或文档 URI。"}};
    const J input{{"type", "object"}, {"properties", J{{"topic", topic}}}, {"additionalProperties", false}};
    A list{
        J{{"name", toolName},
          {"description",
           "查阅 ProbeStation 操作规范、使用技巧、HMI/QML 示例和本连接可用工具参数。省略 topic 获取目录。"},
          {"inputSchema", input},
          {"annotations", J{{"readOnlyHint", true}, {"openWorldHint", false}}}}};
    for (const QJsonValue definition : Operations::tools(local))
        if (writable || !Operations::changes(definition["name"].toString()))
            list.append(definition);
    return list;
}

A McpDocs::resources() const {
    A list;
    for (const auto &topic : topics) {
        if (!topic.available(local, writable))
            continue;
        list.append(J{{"uri", base + topic.id},
                      {"name", topic.id},
                      {"title", topic.title},
                      {"description", topic.description},
                      {"mimeType", mime}});
    }
    return list;
}
A McpDocs::templates() const {
    return {J{{"uriTemplate", base + "tools/{name}"},
              {"name", "tool-reference"},
              {"description", "将 {name} 替换为 tools/list 中的工具名，读取用途、权限和输入结构。"},
              {"mimeType", mime}}};
}
QString McpDocs::index() const {
    QString text = "# ProbeStation Agent 使用指南\n\n" + instructions() +
                   "\n\n在只提供工具的客户端，传入 `get_documentation` 的参数为 `{\"topic\":\"hmi\"}`。"
                   "支持资源的客户端也可以通过 `resources/read` 打开以下链接。\n\n";
    for (const QJsonValue entry : resources()) {
        if (entry["name"] == "index")
            continue;
        text += QString("- [%1 · %2](%3)　%4\n")
                    .arg(entry["name"].toString(), entry["title"].toString(), entry["uri"].toString(),
                         entry["description"].toString());
    }
    text += "\n## 首次调用\n\n```json\n{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"tools/call\","
            "\"params\":{\"name\":\"list_devices\",\"arguments\":{}}}\n```\n\n"
            "先检查 JSON-RPC 的 `error` 和工具结果的 `isError`。业务数据通常是 `content` 中文本块的 JSON，"
            "文档工具直接返回 Markdown。截图可能另有 PNG 图片块。示例中的设备编号、时间和点位标识都需要替换。"
            "缺少目标工程时，请先在桌面打开对应的 .psproj。\n";
    return text;
}

QString McpDocs::reference(const QString &name) const {
    QString listing = "# 当前连接的工具\n\n使用 `get_documentation({\"topic\":\"list_registers\"})` "
                      "可查看完整输入结构。\n\n";
    for (const QJsonValue def : tools()) {
        const auto tool = def["name"].toString();
        const auto access = Operations::changes(tool) ? "需修改权限" : "只读可用";
        if (name.isEmpty()) {
            listing += QString("- [%1](%2tools/%1) · %3 · %4\n")
                           .arg(tool, base, access, def["description"].toString());
        } else if (name == tool) {
            const auto schema = QString::fromUtf8(QJsonDocument(def["inputSchema"].toObject()).toJson());
            return QString("# %1\n\n%2 · %3\n\n## 输入参数\n\n```json\n%4```\n\n[任务指南](%5index)\n")
                .arg(tool, def["description"].toString(), access, schema, base);
        }
    }
    return name.isEmpty() ? listing : QString();
}

QString McpDocs::read(const QString &uri) const {
    const auto prefix = base + "tools/";
    if (uri.startsWith(prefix) && uri.size() > prefix.size())
        return reference(uri.mid(prefix.size()));
    for (const auto &topic : topics) {
        if (!topic.available(local, writable) || uri != base + topic.id)
            continue;
        if (topic.id == "index")
            return index();
        if (topic.id == "tools")
            return reference({});
        auto text = document(topic.file);
        // Share the desktop code samples, omitting local project links and desktop-only setup.
        if (topic.id == "qml" || topic.id == "widgets") {
            const auto reference = text.section("<!-- mcp-reference -->", 1).trimmed();
            if (reference.isEmpty())
                return {};
            const QString hint = topic.id == "qml" ? "用 `preview_hmi` 传 `type: \"qml\"` 和单文件 "
                                                     "`source`。建议将示例改成当前点位的 `probe.byKey` 绑定。"
                                                   : "用 `list_hmi_widgets` 获取 `qml_widgets`。组件页的 "
                                                     "`widget` 仅接受已有文件名，新组件请先在桌面导入。";
            return "# " + topic.title + "\n\n" + hint + " 见 [HMI 设计](probestation://docs/hmi)。\n\n" +
                   reference;
        }
        if (topic.id == "hmi") {
            if (writable)
                text += "\n\n" + document(":/agent/docs/agent/hmi-save.md");
            else
                text += "\n\n当前连接只读，可以校验、预览和截图。保存设计需在桌面启用修改权限。";
        }
        return text;
    }
    return {};
}
J McpDocs::call(const QJsonValue &arguments) const {
    if (!arguments.isUndefined() && !arguments.isObject())
        return result("请传入对象，例如 {\"topic\":\"hmi\"}", true);
    const auto args = arguments.toObject();
    if (!args.isEmpty() && (args.size() != 1 || !args["topic"].isString()))
        return result("仅接受可选字符串参数 topic", true);
    const auto topic = args["topic"].toString("index").trimmed();
    auto text = read(topic.startsWith(base) ? topic : base + topic);
    if (text.isEmpty() && !topic.isEmpty() && !topic.contains('/'))
        text = reference(topic);
    return text.isEmpty()
               ? result("未找到当前连接可用的文档。省略 topic 查看目录，或传 tools 查看工具列表。", true)
               : result(text);
}
} // namespace ps
