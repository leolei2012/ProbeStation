#include "qmlcheck.h"
#include <QtQml/private/qqmljsengine_p.h>
#include <QtQml/private/qqmljslexer_p.h>
#include <QtQml/private/qqmljsparser_p.h>
#include <QtQml/private/qqmljsast_p.h>

namespace ps {
namespace {
namespace ast = QQmlJS::AST;
[[noreturn]] void reject(const QString &error) {
    throw std::runtime_error(error.toStdString());
}
class Bindings final : public ast::Visitor {
    QHash<QString, QHash<QString, QString>> keys;

  public:
    QJsonArray resolved;
    bool dynamic = false;
    explicit Bindings(const Device &device) {
        auto add = [&](const QString &map, const QString &field, const QString &key) {
            auto &index = keys[map];
            index[field] = index.contains(field) ? QString() : key;
        };
        for (const auto &group : device.groups)
            for (const auto &p : group.points) {
                add("byKey", p.key, p.key);
                add("byName", p.name, p.key);
                add("byAddress", QString::number(p.address), p.key);
            }
    }
    void throwRecursionDepthError() override { reject("QML 嵌套层级过深"); }
    void record(ast::ExpressionNode *base, const QString &field, int line) {
        auto lookup = ast::cast<ast::FieldMemberExpression *>(base);
        if (!lookup)
            return;
        auto object = ast::cast<ast::IdentifierExpression *>(lookup->base);
        if (!object || object->name != u"probe")
            return;
        auto map = lookup->name.toString();
        if (map != "byKey" && map != "byName" && map != "byAddress")
            return;
        if (field.isNull()) {
            dynamic = true;
            return;
        }
        const auto &index = keys[map];
        auto key = index.value(field);
        if (key.isEmpty())
            reject(
                QString("QML 第 %1 行 · probe.%2[%3] %4")
                    .arg(line)
                    .arg(map, field,
                         index.contains(field) ? "有多个同名或同地址点位，请使用 byKey" : "找不到对应点位"));
        resolved.append(QJsonObject{{"line", line}, {"lookup", map}, {"key", key}});
    }
    bool visit(ast::ArrayMemberExpression *node) override {
        QString field;
        if (auto text = ast::cast<ast::StringLiteral *>(node->expression))
            field = text->value.toString();
        else if (auto number = ast::cast<ast::NumericLiteral *>(node->expression))
            field = QString::number(number->value, 'g', 16);
        record(node->base, field, node->firstSourceLocation().startLine);
        return true;
    }
    bool visit(ast::FieldMemberExpression *node) override {
        record(node->base, node->name.toString(), node->firstSourceLocation().startLine);
        if (auto object = ast::cast<ast::IdentifierExpression *>(node->base);
            object && object->name == u"probe" && node->name == u"points")
            dynamic = true;
        return true;
    }
};
} // namespace

QJsonArray checkHmiSource(const QString &source, const Device &device, QStringList &warnings) {
    QQmlJS::Engine engine;
    QQmlJS::Lexer lexer(&engine);
    lexer.setCode(source, 1, true);
    QQmlJS::Parser parser(&engine);
    if (!parser.parse())
        reject(QString("QML 第 %1 行第 %2 列 · %3")
                   .arg(parser.errorLineNumber())
                   .arg(parser.errorColumnNumber())
                   .arg(parser.errorMessage()));
    auto root = parser.ast();
    if (!root || !root->members || root->members->next)
        reject("请提供一个完整的 QML 页面");
    auto item = ast::cast<ast::UiObjectDefinition *>(root->members->member);
    if (!item || !item->qualifiedTypeNameId)
        reject("缺少 QML 根元素");
    auto type = item->qualifiedTypeNameId;
    while (type->next)
        type = type->next;
    if (type->name == u"Window" || type->name == u"ApplicationWindow" || type->name == u"QtObject")
        reject("HMI 根元素必须是可嵌入的 Item、Rectangle 等可视组件");
    Bindings check(device);
    ast::Node::accept(root, &check);
    if (check.dynamic)
        warnings << "动态查找的点位需在运行时核对";
    return check.resolved;
}
} // namespace ps
