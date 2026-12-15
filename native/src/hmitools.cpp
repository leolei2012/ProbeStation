#include "operations.h"
#include "board.h"
#include "panels.h"
#include "projects.h"
#include "qmlcheck.h"
#include "widgets.h"
#include "window.h"
#include <QQuickWidget>
#include <QPainter>
#include <QQuickItemGrabResult>
#include <QQmlComponent>
#include <QQmlContext>
#include <cmath>

namespace ps {
namespace {
using J = QJsonObject;
using A = QJsonArray;
void require(bool condition, const QString &message) {
    if (!condition)
        throw std::runtime_error(message.toStdString());
}
const J kinds{{"value", "数字读数"},
              {"gauge", "圆弧仪表"},
              {"level", "液位柱"},
              {"status", "状态灯"},
              {"trend", "趋势曲线"},
              {"note", "说明文字，无需点位"},
              {"control", "手动输入写入值"},
              {"button", "手动按钮，使用 writeValue 原始值"},
              {"timer", "手动启动的倒计时，默认只提醒"},
              {"qml", "单点 QML 组件，widget 必须是库中的文件名"}};
const J tileFields{
    {"kind", J{{"type", "string"}, {"enum", A::fromStringList(kinds.keys())}}},
    {"key", J{{"type", "string"}, {"description", "本工程 list_registers 返回的点位 key"}}},
    {"register_id",
     J{{"type", "string"}, {"description", "也可用 list_registers 返回的完整 register_id 代替 key"}}},
    {"title", J{{"type", "string"}}},
    {"color", J{{"type", "string"}, {"enum", A{"blue", "green", "purple", "pink", "orange", "neutral"}}}},
    {"raw", J{{"type", "boolean"}}},
    {"span", J{{"type", "integer"}, {"minimum", 1}, {"maximum", 4}}},
    {"minimum", J{{"type", "number"}}},
    {"maximum", J{{"type", "number"}}},
    {"widget", J{{"type", "string"}}},
    {"text", J{{"type", "string"}}},
    {"caption", J{{"type", "string"}}},
    {"seconds", J{{"type", "integer"}, {"minimum", 1}}},
    {"writeOnFinish", J{{"type", "boolean"}}},
    {"writeValue", J{{"type", A{"string", "number"}}, {"description", "按钮或定时写入的原始值"}}},
    {"timerId", J{{"type", "string"}, {"description", "仅供回读，保存时由程序管理"}}}};
const J tileSchema{
    {"type", "object"}, {"properties", tileFields}, {"required", A{"kind"}}, {"additionalProperties", false}};
const J selectors{{"page_id", J{{"type", "string"}, {"description", "list_hmi_pages 返回的界面编号"}}}};
const J designFields{
    {"name", J{{"type", "string"}, {"description", "界面名称，非文件路径"}}},
    {"type", J{{"type", "string"}, {"enum", A{"components", "qml"}}}},
    {"tiles",
     J{{"type", "array"}, {"items", tileSchema}, {"description", "组件界面完整卡片数组，按显示顺序排列"}}},
    {"source",
     J{{"type", "string"}, {"description", "整页 QML，根为 Item 或 Rectangle；通过 probe.byKey 绑定点位"}}}};
const J imageFields{
    {"width", J{{"type", "integer"}, {"minimum", 240}, {"maximum", 4096}}},
    {"height", J{{"type", "integer"}, {"minimum", 160}, {"maximum", 4096}}},
    {"scroll_y", J{{"type", "integer"}, {"minimum", 0}, {"description", "组件页面竖向偏移像素"}}}};
const J revisionField{
    {"expected", J{{"type", "string"}, {"description", "list_hmi_pages 或 get_hmi_page 返回的 expected"}}}};

J tool(const QString &name, const QString &description, std::initializer_list<J> fields, A required = {}) {
    J props{{"device_id", J{{"type", "integer"}, {"minimum", 1}}}};
    for (const auto &group : fields)
        for (auto f = group.begin(); f != group.end(); ++f)
            props.insert(f.key(), f.value());
    required.prepend("device_id");
    return {{"name", name},
            {"description", description},
            {"inputSchema", J{{"type", "object"},
                              {"properties", props},
                              {"required", required},
                              {"additionalProperties", false}}}};
}

struct Page {
    QString id;
    int index;
    bool qml;
    J data;
    bool builtin() const { return qml && index < 3; }
    J info() const {
        J out{{"page_id", id},
              {"name", data["name"]},
              {"type", qml ? "qml" : "components"},
              {"builtin", builtin()}};
        if (!qml)
            out["tile_count"] = data["tiles"].toArray().size();
        return out;
    }
};

QList<Page> catalog(const J &dashboard, const J &panels) {
    QList<Page> pages;
    int index = 0;
    for (const auto &row : dashboard["pages"].toArray()) {
        pages.append({"board:" + QString::number(index), index, false, row.toObject()});
        ++index;
    }
    for (int i = 1; i <= 2; ++i) {
        auto data = panels["templates"][QString::number(i)].toObject();
        pages.append({"qml:" + QString::number(i), i, true, data.isEmpty() ? Panels::example(i) : data});
    }
    index = 3;
    for (const auto &row : panels["interfaces"].toArray()) {
        pages.append({"qml:" + QString::number(index), index, true, row.toObject()});
        ++index;
    }
    return pages;
}

QString version(const Device &device, J board, J panels) {
    // Switching between pages does not invalidate an otherwise unchanged design.
    board.remove("selected");
    panels.remove("selected");
    panels.remove("example");
    auto content = QJsonDocument(A{device.id, device.json(), board, panels}).toJson(QJsonDocument::Compact);
    return QString::fromLatin1(QCryptographicHash::hash(content, QCryptographicHash::Sha256).toHex());
}

QString label(QString name, bool qml) {
    name = name.trimmed();
    if (qml && name.endsWith(".qml", Qt::CaseInsensitive))
        name.chop(4);
    return name.trimmed();
}

A prepareTiles(const A &input, int device, const Widgets &widgets, QStringList &untrusted) {
    A result;
    for (const auto &entry : input) {
        const QString where = QString("第 %1 个组件 · ").arg(result.size() + 1);
        auto tile = entry.toObject();
        require(kinds.contains(tile["kind"].toString()), where + "未知 kind");
        for (auto field = tile.constBegin(); field != tile.constEnd(); ++field) {
            auto type = tileFields[field.key()]["type"];
            auto value = field.value();
            require(!type.isUndefined(), where + "未知属性 " + field.key());
            const bool ok = type == "boolean"   ? value.isBool()
                            : type == "integer" ? value.toInt(-1) > 0
                            : type == "number"  ? value.isDouble()
                                                : value.isString() || (type.isArray() && value.isDouble());
            require(ok, where + "属性类型错误 " + field.key());
        }
        if (tile.contains("register_id")) {
            const auto reg = tile.take("register_id").toString();
            const auto prefix = QString::number(device) + ":";
            require(reg.startsWith(prefix) && !tile.contains("key"),
                    where + "register_id 必须属于当前设备，且不能同时指定 key");
            tile["key"] = reg.mid(prefix.size());
        }
        const auto kind = tile.value("kind").toString();
        if (kind == "qml") {
            const auto widget = tile.value("widget").toString();
            require(widgets.names().contains(widget), where + "找不到 QML 小组件 " + widget);
            if (!widgets.isTrusted(widget))
                untrusted << widget;
        }
        if (kind == "timer")
            require(tile.value("seconds").toInt() > 0, where + "需要正整数 seconds");
        if (kind == "button" || (kind == "timer" && tile.value("writeOnFinish").toBool()))
            require(tile.contains("writeValue"), where + "缺少 writeValue");
        result.append(tile);
    }
    return result;
}

// Loader delegates may have only a visual parent.
QQuickItem *visibleItem(QQuickItem *root, const QString &name) {
    if (!root || !root->isVisible())
        return nullptr;
    if (root->objectName() == name)
        return root;
    for (auto child : root->childItems())
        if (auto found = visibleItem(child, name))
            return found;
    return nullptr;
}

void sendImage(QImage image, J report, const Reply &reply) {
    if (image.isNull())
        return reply({}, "HMI 渲染失败，未得到图像");
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    if (!image.save(&buffer, "PNG"))
        return reply({}, "无法编码 HMI 图像");
    report["width"] = image.width();
    report["height"] = image.height();
    report["png_base64"] = QString::fromLatin1(bytes.toBase64());
    reply(report, {});
}

// A private, non-interactive viewport. Its lifetime includes the frame used by Canvas
// and imported widgets. No desktop pixels or device write callbacks are shared.
class Preview final : public QObject {
    QStringList warnings;
    std::unique_ptr<Widgets> library;
    Probe probe;

  public:
    Board board{QString()};

  private:
    std::unique_ptr<QQuickWidget> viewport;

  public:
    explicit Preview(QObject *parent) : QObject(parent) {}

    void render(Window *station, std::unique_ptr<Widgets> files, const Device &device,
                const QHash<QString, Reading> &latest, bool running, bool online, const QSet<int> &paused,
                const Page &page, const J &args, J report, Reply done) {
        const int width = args["width"].toInt(1080), height = args["height"].toInt(640);
        const int offset = args["scroll_y"].toInt(0);
        require(width >= 240 && width <= 4096 && height >= 160 && height <= 4096,
                "宽度应为 240–4096，高度应为 160–4096 像素");
        require(offset >= 0 && (!page.qml || !offset), "scroll_y 仅适用于组件界面，且不能为负数");
        library = std::move(files);
        viewport = std::make_unique<QQuickWidget>();
        auto &view = *viewport;
        view.setAttribute(Qt::WA_DontShowOnScreen);
        view.setAttribute(Qt::WA_ShowWithoutActivating);
        view.setResizeMode(QQuickWidget::SizeRootObjectToView);
        view.setClearColor(station->palette().color(QPalette::Window));
        view.resize(width, height);
        auto engine = view.engine();
        auto context = view.rootContext();
        connect(engine, &QQmlEngine::warnings, this, [this](const QList<QQmlError> &errors) {
            for (const auto &e : errors)
                warnings << e.toString();
        });
        if (page.qml) {
            // Only reviewed bytes arrive here. As on the desktop, the only injected object is probe.
            probe.refresh(device, latest, running, online, paused, station->isDark());
            context->setContextProperty("probe", &probe);
            auto component = new QQmlComponent(engine, &view);
            QUrl url("qrc:/imported/Dashboard.qml");
            component->setData(page.data["source"].toString().toUtf8(), url);
            require(component->isReady(),
                    component->isError() ? component->errorString() : "请使用本机可用的 QML 模块");
            std::unique_ptr<QObject> item(component->create(context));
            require(!component->isError(), component->errorString());
            auto root = qobject_cast<QQuickItem *>(item.get());
            require(root, "QML 根元素必须是可嵌入的可视组件");
            root->setSize(view.size());
            view.setContent(url, component, item.release());
        } else {
            board.refresh(latest, online, paused);
            context->setContextProperty("station", station);
            context->setContextProperty("board", &board);
            context->setContextProperty("widgets", library.get());
            context->setContextProperty("panels", QVariantMap{{"current", 0}});
            context->setContextProperty("hmi", QVariantMap{{"timers", QVariantMap{}}});
            view.setSource(QUrl("qrc:/ui/Dashboard.qml"));
            require(view.rootObject(),
                    view.errors().isEmpty() ? "组件页加载失败" : view.errors().first().toString());
            view.rootObject()->setProperty("previewOnly", true);
        }
        view.show();
        report["image_source"] = "preview";
        QTimer::singleShot(60, this, [this, report, offset, done]() mutable {
            auto &view = *viewport;
            auto root = view.rootObject();
            if (root && report.value("page")["type"] == "components") {
                auto layout = root->property("layoutInfo");
                const auto packed = layout.value<QJSValue>().toVariant().toMap();
                const int total = qMax(view.height(), packed.value("height").toInt() + 16);
                const int y = qMin(offset, total - view.height());
                root->setProperty("scrollY", y);
                report["scroll_y"] = y;
                report["content_height"] = total;
            }
            auto image = view.grabFramebuffer();
            if (!image.isNull() && image.size() != view.size())
                image = image.scaled(view.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
            auto notices = report["warnings"].toArray();
            for (const auto &warning : std::as_const(warnings))
                notices.append(warning);
            report["warnings"] = notices;
            deleteLater();
            sendImage(image, report, done);
        });
    }
};
} // namespace

A Operations::designTools() {
    return {
        tool("list_hmi_pages", "列出工程的组件界面、整页 QML、内置模板、选中页及版本 expected", {}),
        tool("get_hmi_page", "获取一个界面的完整 tiles 或 QML source，修改时带回 expected", {selectors},
             {"page_id"}),
        tool("list_hmi_widgets", "列出可用组件、QML 文件、点位绑定和设计规则", {}),
        tool("create_hmi_page",
             "新增并保存界面。components 传 tiles，qml 传 source。建议先 "
             "preview_hmi；不会运行新代码或执行设备写入",
             {designFields, revisionField}, {"name", "type"}),
        tool("update_hmi_page", "带回 expected，替换指定界面的完整 tiles 或 source，也可仅改名。保留其他界面",
             {selectors, designFields, revisionField}, {"page_id", "expected"}),
        tool("preview_hmi",
             "不保存，检查草稿或已保存界面的语法、点位绑定与范围。render 默认 true，返回可信页面 PNG。新 QML "
             "需先在桌面信任",
             {selectors, designFields, imageFields, J{{"render", J{{"type", "boolean"}}}}}),
        tool(
            "capture_hmi",
            "截取已保存 HMI 的 PNG，仅截指定工程界面。默认使用当前可见画面，否则按给定尺寸独立渲染，须已信任",
            {selectors, imageFields}, {"page_id"})};
}

void Operations::design(QString name, const J &args, Reply done) {
    const int id = args["device_id"].toInt();
    const bool foreground = id == w->selected;
    require(w->devices.contains(id) && w->projects->isOpen(id), "请指定已打开的工程");
    const auto device = w->devices.value(id);
    const auto file = w->projects->fileFor(id);
    const bool updating = name == "update_hmi_page";
    const bool creating = name == "create_hmi_page";
    const bool writing = creating || updating;
    const bool capture = name == "capture_hmi";
    if (writing) {
        require(!device.archived, "归档工程只允许查看");
        require(!foreground || !w->board->editing(), "请先保存或取消正在编辑的 HMI 界面");
    }
    auto files = std::make_unique<Widgets>(w->root, nullptr);
    files->setProject(file);
    if (name == "list_hmi_widgets") {
        A custom;
        for (const auto &widget : files->names())
            custom.append(J{{"widget", widget}, {"trusted", files->isTrusted(widget)}});
        return done(J{{"device_id", id},
                      {"kinds", kinds},
                      {"qml_widgets", custom},
                      {"tile_schema", tileSchema},
                      {"binding", "list_registers 获取 key；组件填 key 或 register_id，整页使用 "
                                  "probe.byKey[点位key]。同名或同地址必须用 key。"},
                      {"probe", "支持 byKey/byAddress(十进制)/byName/points，字段 "
                                "raw/value/display/unit/valid/paused/alarm/time。实时显示请检查 "
                                "probe.running 和 probe.online。"},
                      {"layout", "按数组顺序自动排布，span 1–4。量程默认 0–100。note 填 text。timer 填 "
                                 "seconds，仅 writeOnFinish 为 true 时需要 key 与 writeValue。"}},
                    {});
    }
    // Use the target project's persisted session without navigating the foreground workspace.
    std::unique_ptr<Board> backgroundBoard;
    std::unique_ptr<Panels> backgroundPanels;
    if (!foreground) {
        backgroundBoard = std::make_unique<Board>(w->root);
        backgroundBoard->setDevice(device);
        backgroundPanels = std::make_unique<Panels>(w->root, w);
        backgroundPanels->setDevice(device);
    }
    auto &board = foreground ? *w->board : *backgroundBoard;
    auto &panels = foreground ? *w->panels : *backgroundPanels;
    auto dashboard = board.projectData(), qml = panels.projectData();
    require(!dashboard.isEmpty(), "无法读取目标工程的 HMI 配置");
    auto pages = catalog(dashboard, qml);
    const auto current = panels.current() ? "qml:" + QString::number(panels.current())
                                          : "board:" + QString::number(board.current());
    auto expected = version(device, dashboard, qml);
    J report{{"device_id", id}, {"expected", expected}, {"storage", file.isEmpty() ? "local" : "project"}};
    if (name == "list_hmi_pages") {
        A entries;
        for (const auto &page : pages) {
            auto item = page.info();
            if (page.qml)
                item["trusted"] = panels.trusted(page.data["source"].toString());
            entries.append(item);
        }
        report["pages"] = entries;
        report["available"] = panels.available();
        report["current"] = panels.available() ? current : QString();
        report["editing"] = board.editing();
        return done(report, {});
    }
    auto target = args["page_id"].toString();
    const bool hasTarget = !target.isEmpty();
    Page page{};
    if (hasTarget) {
        auto it = std::find_if(pages.cbegin(), pages.cend(), [&](const Page &p) { return p.id == target; });
        require(it != pages.cend(), "界面不存在，请重新 list_hmi_pages");
        page = *it;
    }
    if (name == "get_hmi_page") {
        report["page"] = page.info();
        if (page.qml) {
            report["source"] = page.data["source"];
            report["trusted"] = panels.trusted(page.data["source"].toString());
        } else
            report["tiles"] = page.data["tiles"];
        return done(report, {});
    }
    if (writing && args.contains("expected"))
        require(args["expected"] == expected, "工程点位或界面已改变，请重新读取 expected 并合并修改");
    const auto type = args["type"].toString(hasTarget ? (page.qml ? "qml" : "components") : "");
    require(type == "components" || type == "qml", "新界面或草稿请指定 type 为 components 或 qml");
    require(!hasTarget || page.qml == (type == "qml"), "更换界面类型请新建界面");
    if (updating)
        require(args.contains("name") || args.contains("tiles") || args.contains("source"),
                "请提供要修改的界面内容");
    if (!hasTarget) {
        page.qml = type == "qml";
        page.index = page.qml ? qml["interfaces"].toArray().size() + 3 : dashboard["pages"].toArray().size();
        page.id = (page.qml ? "qml:" : "board:") + QString::number(page.index);
    }
    auto title = args["name"].toString(page.data.value("name").toString(writing ? "" : "预览")).trimmed();
    if (writing || args.contains("name")) {
        const auto text = label(title, page.qml);
        require(!text.isEmpty() && !text.contains(QRegularExpression(R"([/\\:\x00-\x1f])")),
                "请指定有效界面名称，不要使用文件路径");
        if (page.builtin())
            require(title == page.data.value("name").toString(), "内置模板不可改名，可新建副本");
        if (!hasTarget || title != page.data.value("name").toString())
            for (const auto &other : pages)
                require(
                    other.id == page.id ||
                        label(other.data["name"].toString(), other.qml).compare(text, Qt::CaseInsensitive) !=
                            0,
                    "已有同名界面，请改名或更新已有界面");
    }
    page.data["name"] = title;
    QStringList warnings, untrusted;
    auto shot = std::make_unique<Preview>(this);
    if (page.qml) {
        require(!args.contains("tiles"), "整页 QML 请使用 source");
        const auto source = args.value("source").toString(page.data.value("source").toString());
        require(!source.trimmed().isEmpty(), "请提供整页 QML source");
        page.data["source"] = source;
        // Saved generic examples can contain optional bindings to points on other devices.
        // Validate new code strictly, but permit screenshots of such existing pages.
        try {
            report["bindings"] = checkHmiSource(source, device, warnings);
        } catch (const std::exception &e) {
            if (!capture)
                throw;
            warnings << QString::fromUtf8(e.what());
        }
        if (!panels.trusted(source))
            untrusted << title;
        report["validation"] = "syntax_and_literal_bindings";
    } else {
        require(!args.contains("source"), "组件界面请使用 tiles");
        const auto input = args.value("tiles").toArray(page.data.value("tiles").toArray());
        require(!input.isEmpty(), "请提供非空的 tiles 数组");
        const auto prepared = prepareTiles(input, id, *files, untrusted);
        if (!shot->board.previewLayout(device, prepared))
            throw std::runtime_error(shot->board.error().toStdString());
        if (!hasTarget || args.contains("tiles")) {
            auto normalized = A::fromVariantList(shot->board.tiles());
            // Reordering must not stop an unchanged timer. New or edited timers get
            // new IDs, so an existing countdown can never acquire a different action.
            QHash<QString, J> timers;
            for (const auto &v : page.data.value("tiles").toArray()) {
                auto tile = v.toObject();
                if (tile.value("kind") == "timer") {
                    const auto timerId = tile.take("timerId").toString();
                    timers.insert(timerId, tile);
                }
            }
            for (int i = 0; i < normalized.size() && !timers.isEmpty(); ++i) {
                const auto prior = input.at(i)["timerId"].toString();
                if (!timers.contains(prior))
                    continue;
                auto tile = normalized.at(i).toObject();
                tile.remove("timerId");
                if (timers.value(prior) == tile) {
                    tile["timerId"] = prior;
                    normalized[i] = tile;
                    timers.remove(prior);
                }
            }
            page.data["tiles"] = normalized;
        }
        if (!writing)
            report["tiles"] = page.data["tiles"];
        report["validation"] = "components_and_bindings";
    }
    report["page"] = page.info();
    report["warnings"] = A::fromStringList(warnings);
    report["requires_trust"] = !untrusted.isEmpty();
    if (!untrusted.isEmpty()) {
        report["untrusted"] = A::fromStringList(untrusted);
        report["next_step"] = page.qml
                                  ? "保存后，在桌面 HMI → 切换界面 中选择此页，审阅并信任对应源码后再截图。"
                                  : "请在桌面审阅并信任列出的小组件。";
    }
    if (writing) {
        if (page.qml) {
            if (page.builtin()) {
                auto templates = qml["templates"].toObject();
                templates[QString::number(page.index)] = page.data;
                qml["templates"] = templates;
                if (!panels.available())
                    qml["selected"] = page.index;
            } else {
                auto entries = qml["interfaces"].toArray();
                if (creating)
                    entries.append(page.data);
                else
                    entries[page.index - 3] = page.data;
                qml["interfaces"] = entries;
                if (!panels.available())
                    qml["selected"] = page.index;
            }
        } else {
            auto entries = dashboard["pages"].toArray();
            if (creating)
                entries.append(page.data);
            else
                entries[page.index] = page.data;
            dashboard["pages"] = entries;
            if (!panels.available())
                dashboard["selected"] = page.index;
            qml["components"] = true;
        }
        QString error;
        if (!w->projects->saveDesign(id, dashboard, qml, board, panels, *files, error))
            throw std::runtime_error(error.toStdString());
        report["expected"] = version(device, board.projectData(), panels.projectData());
        report["saved"] = true;
        return done(report, {});
    }

    if (!untrusted.isEmpty()) {
        if (capture)
            return done({}, report["next_step"].toString());
        return done(report, {});
    }
    if (!capture && !args["render"].toBool(true))
        return done(report, {});
    if (capture && foreground && w->page == 1 && current == page.id && !board.editing() &&
        (!page.qml || panels.loaded()) && w->surface->isVisible() && !w->isMinimized() &&
        !args.contains("width") && !args.contains("height") && !args.contains("scroll_y")) {
        // Grab only the item's subtree, never the main window or any overlaid dialogs.
        auto host = visibleItem(w->surface->rootObject(), page.qml ? "panelHost" : "dashboard");
        if (host && host->isVisible()) {
            if (auto frame = host->grabToImage()) {
                auto wait = new QTimer(this);
                wait->setSingleShot(true);
                connect(wait, &QTimer::timeout, wait, [wait, done] {
                    wait->deleteLater();
                    done({}, "当前 HMI 尚未渲染，请指定 width 和 height 独立渲染");
                });
                connect(frame.get(), &QQuickItemGrabResult::ready, wait,
                        [this, wait, frame, report, done, id, current]() mutable {
                            if (!wait->isActive())
                                return;
                            wait->stop();
                            wait->deleteLater();
                            const auto active = w->panels->current()
                                                    ? "qml:" + QString::number(w->panels->current())
                                                    : "board:" + QString::number(w->board->current());
                            if (w->selected != id || w->page != 1 || active != current ||
                                w->board->editing() ||
                                version(w->devices.value(id), w->board->projectData(),
                                        w->panels->projectData()) != report["expected"])
                                return done({}, "截图期间界面已变化，请重新获取");
                            report["image_source"] = "visible";
                            auto image = frame->image();
                            if (image.hasAlphaChannel()) {
                                QPainter painter(&image);
                                painter.setCompositionMode(QPainter::CompositionMode_DestinationOver);
                                painter.fillRect(image.rect(), w->palette().color(QPalette::Window));
                            }
                            sendImage(image, report, done);
                        });
                wait->start(4000);
                return;
            }
        }
    }
    const auto channel = w->connections.value(id);
    QSet<int> paused;
    if (channel)
        for (int i = 0; i < device.groups.size(); ++i)
            if (channel->paused(i))
                paused.insert(i);
    shot->render(w, std::move(files), device, w->latest.value(id), channel != nullptr,
                 channel && !w->failed.contains(id), paused, page, args, report, done);
    shot.release(); // render schedules deletion after the frame
}
} // namespace ps
