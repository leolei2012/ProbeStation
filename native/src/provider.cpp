#include "provider.h"
#include <QHostAddress>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QUuid>

namespace ps::provider {
using Obj = QJsonObject;
using Arr = QJsonArray;
namespace {
const QString chat = "openai-completions", responses = "openai-responses", claude = "anthropic-messages",
              gemini = "google-generative-ai", mistral = "mistral-conversations";
struct Model {
    const char *id, *name, *model, *protocol, *base;
    int contextWindow, maxTokens;
    bool vision;
    const char *levels, *format;
};
constexpr Model models[] = {
#include "provider_catalog.inc"
};
Obj describe(const Model &m) {
    QString protocol = m.protocol, url = m.base;
    if (protocol == claude)
        url += "/v1/messages";
    else if (protocol == responses)
        url += "/responses";
    else if (protocol == mistral)
        url += "/v1/chat/completions";
    else if (protocol == chat)
        url += "/chat/completions";
    return {{"id", m.model},
            {"protocol", protocol},
            {"url", url},
            {"contextWindow", m.contextWindow},
            {"maxTokens", m.maxTokens},
            {"vision", m.vision},
            {"efforts", Arr::fromStringList(QString(m.levels).split(','))},
            {"format", m.format}};
}
QString json(QJsonValue v) {
    return QString::fromUtf8(QJsonDocument(v.toObject()).toJson(QJsonDocument::Compact));
}
Arr blocks(QJsonValue content, const QString &protocol, bool assistant) {
    Arr out;
    auto values = content.isArray() ? content.toArray() : Arr{Obj{{"type", "text"}, {"text", content}}};
    for (QJsonValue v : values) {
        auto text = v["text"].toString();
        if (v["type"] == "text" && !text.isEmpty()) {
            Obj t{{"text", text}};
            if (protocol == claude)
                t["type"] = "text";
            if (protocol == responses)
                t["type"] = assistant ? "output_text" : "input_text";
            out.append(t);
        } else if (v["type"] == "image_url") {
            auto u = v["image_url"]["url"].toString();
            auto mime = u.section(';', 0, 0).mid(5), bytes = u.section(',', 1);
            if (protocol == responses)
                out.append(Obj{{"type", "input_image"}, {"image_url", u}});
            else if (protocol == claude)
                out.append(Obj{{"type", "image"},
                               {"source", Obj{{"type", "base64"}, {"media_type", mime}, {"data", bytes}}}});
            else
                out.append(Obj{{"inlineData", Obj{{"mimeType", mime}, {"data", bytes}}}});
        }
    }
    return out;
}
void reasoning(Obj &body, const Obj &profile, const Obj &info) {
    auto level = profile["effort"].toString();
    if (level.isEmpty() || level == "default")
        return;
    auto p = profile["protocol"].toString(), format = info["format"].toString();
    bool off = level == "off";
    int budget = off                  ? 0
                 : level == "minimal" ? 1024
                 : level == "low"     ? 2048
                 : level == "medium"  ? 8192
                                      : 16384;
    if (p == claude) {
        if (off)
            body["thinking"] = Obj{{"type", "disabled"}};
        else if (format == "adaptive") {
            body["thinking"] = Obj{{"type", "adaptive"}};
            body["output_config"] = Obj{{"effort", level}};
        } else {
            body["thinking"] =
                Obj{{"type", "enabled"}, {"budget_tokens", qMin(budget, body["max_tokens"].toInt() - 1)}};
        }
    } else if (p == gemini) {
        Obj thinking;
        if (profile["model"].toString().startsWith("gemini-3"))
            thinking["thinkingLevel"] = off ? "MINIMAL" : level.toUpper();
        else
            thinking["thinkingBudget"] = budget;
        body["generationConfig"] = Obj{{"thinkingConfig", thinking}};
    } else if (p == responses || format == "openrouter")
        body["reasoning"] = Obj{{"effort", off ? "none" : level}};
    else if (format == "zai" || format == "deepseek") {
        body["thinking"] = Obj{{"type", off ? "disabled" : "enabled"}};
        if (!off && (format == "deepseek" || !info["efforts"].toArray().contains("minimal")))
            body["reasoning_effort"] = level;
    } else if (format == "together")
        body["reasoning"] = Obj{{"enabled", !off}};
    else if (format == "prompt") {
        if (!off)
            body["prompt_mode"] = "reasoning";
    } else
        body["reasoning_effort"] = off ? "none" : level;
}
} // namespace

QStringList protocols() {
    return {chat, responses, claude, gemini, mistral};
}
QStringList efforts() {
    return {"default", "off", "minimal", "low", "medium", "high", "xhigh", "max"};
}
Arr catalog() {
    static const Arr entries = [] {
        Arr out, group;
        QString id, name;
        auto append = [&] {
            if (!id.isEmpty())
                out.append(Obj{{"id", id}, {"name", name}, {"models", group}});
        };
        for (const auto &m : models) {
            if (id != m.id) {
                append();
                group = {};
                id = m.id;
                name = m.name;
            }
            group.append(describe(m));
        }
        append();
        return out;
    }();
    return entries;
}
Obj lookup(const QString &id, const QString &model) {
    for (const auto &m : models)
        if (id == m.id && model == m.model)
            return describe(m);
    return {};
}
QString validate(Obj &c) {
    auto id = c.value("id").toString(), model = c.value("model").toString().trimmed(),
         preset = c.value("provider").toString("custom");
    static const QRegularExpression safeId("^[a-zA-Z0-9_-]+$");
    if (!safeId.match(id).hasMatch() || model.isEmpty())
        return "请填写配置 ID 和模型 ID";
    auto info = lookup(preset, model);
    if (preset != "custom" && info.isEmpty())
        return "请选择该提供商的模型或使用自定义接口";
    auto protocol = info.value("protocol").toString(c.value("protocol").toString(chat));
    auto endpoint = info.value("url").toString(c.value("url").toString()).trimmed();
    QUrl u(endpoint, QUrl::StrictMode);
    if (!protocols().contains(protocol))
        return "不支持的模型协议";
    if (!u.isValid() || u.host().isEmpty() || !u.userInfo().isEmpty() || u.hasQuery() || u.hasFragment() ||
        !(u.scheme() == "https" ||
          (u.scheme() == "http" && (u.host() == "localhost" || QHostAddress(u.host()).isLoopback()))))
        return "请填写完整 HTTPS 接口，本机可用 HTTP";
    if (protocol == gemini && !QRegularExpression("^[A-Za-z0-9._-]+$").match(model).hasMatch())
        return "无效的 Gemini 模型 ID";
    auto level = c.value("effort").toString("default");
    if (level.isEmpty())
        level = "default";
    if (!efforts().contains(level) || (!info.isEmpty() && !info.value("efforts").toArray().contains(level)))
        return "该模型不支持所选推理等级";
    if (c.contains("stream") && !c.value("stream").isBool())
        return "stream 必须为布尔值";
    c = Obj{{"id", id},
            {"name", c.value("name").toString(id)},
            {"provider", preset},
            {"model", model},
            {"protocol", protocol},
            {"url", endpoint},
            {"effort", level},
            {"stream", c.value("stream").toBool(true)}};
    return {};
}

Packet encode(const Obj &profile, const QString &key, const Arr &messages, const Arr &tools) {
    auto p = profile["protocol"].toString(), url = profile["url"].toString(),
         model = profile["model"].toString();
    bool stream = profile["stream"].toBool();
    auto info = lookup(profile["provider"].toString(), model);
    if (p == gemini) {
        if (url.endsWith('/'))
            url.chop(1);
        url += "/models/" + model + (stream ? ":streamGenerateContent?alt=sse" : ":generateContent");
    }
    QNetworkRequest req{QUrl(url)};
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    req.setTransferTimeout(180000);
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    req.setRawHeader("Accept", stream ? "text/event-stream" : "application/json");
    if (p == claude)
        req.setRawHeader("anthropic-version", "2023-06-01");
    if (!key.isEmpty()) {
        if (p == gemini)
            req.setRawHeader("x-goog-api-key", key.toUtf8());
        else if (p == claude && profile["provider"] != "openrouter" && profile["provider"] != "fireworks")
            req.setRawHeader("x-api-key", key.toUtf8());
        else
            req.setRawHeader("Authorization", "Bearer " + key.toUtf8());
    }
    Obj body{{"model", model}, {"stream", stream}};
    if (p == gemini)
        body = {};
    if (p == claude)
        body["max_tokens"] = info["maxTokens"].toInt(32768);
    if (p == responses) {
        body["store"] = false;
        body["include"] = Arr{"reasoning.encrypted_content"};
    }
    reasoning(body, profile, info);
    Arr functions;
    for (QJsonValue t : tools) {
        auto f = t["function"].toObject();
        if (p == claude)
            f["input_schema"] = f.take("parameters");
        else if (p == gemini)
            f["parametersJsonSchema"] = f.take("parameters");
        else if (p == responses) {
            f["type"] = "function";
            f["strict"] = false;
        } else
            f = t.toObject();
        functions.append(f);
    }
    if (!functions.isEmpty())
        body["tools"] = p == gemini ? Arr{Obj{{"functionDeclarations", functions}}} : functions;
    Arr rows;
    QHash<QString, QString> names;
    for (QJsonValue v : messages) {
        auto role = v["role"].toString();
        if (p == chat || p == mistral) {
            rows.append(v);
            continue;
        }
        if (role == "system" && p != responses) {
            if (p == gemini)
                body["systemInstruction"] = Obj{{"parts", blocks(v["content"], p, false)}};
            else
                body["system"] = v["content"];
            continue;
        }
        bool assistant = role == "assistant";
        for (QJsonValue tool : v["tool_calls"].toArray())
            names[tool["id"].toString()] = tool["function"]["name"].toString();
        auto parts = v["_parts"].toArray();
        if (p == responses && !parts.isEmpty()) {
            for (QJsonValue part : parts)
                rows.append(part);
            continue;
        }
        if (role == "tool") {
            auto id = v["tool_call_id"].toString();
            if (p == responses) {
                rows.append(Obj{{"type", "function_call_output"}, {"call_id", id}, {"output", v["content"]}});
                continue;
            }
            role = "user";
            if (p == claude)
                parts.append(Obj{{"type", "tool_result"}, {"tool_use_id", id}, {"content", v["content"]}});
            else {
                Obj result{{"name", names[id]}, {"response", Obj{{"result", v["content"]}}}};
                if (!id.startsWith("local-"))
                    result["id"] = id;
                parts.append(Obj{{"functionResponse", result}});
            }
        } else if (parts.isEmpty())
            parts = blocks(v["content"], p, assistant);
        auto field = p == gemini ? "parts" : "content";
        if (p == gemini && assistant)
            role = "model";
        if (p != responses && !rows.isEmpty() && rows.last().toObject().value("role") == role) {
            auto prev = rows.takeAt(rows.size() - 1).toObject().value(field).toArray();
            for (QJsonValue part : parts)
                prev.append(part);
            parts = prev;
        }
        rows.append(Obj{{"role", role}, {field, parts}});
    }
    body[p == gemini ? "contents" : p == responses ? "input" : "messages"] = rows;
    return {req, body};
}
void Decoder::feed(QByteArray chunk) {
    buffer += chunk;
    if (!sse) {
        auto prefix = buffer.left(32).trimmed();
        if (prefix.startsWith('{') || prefix.startsWith('[') || prefix.isEmpty())
            return;
        sse = true;
    }
    qsizetype start = 0, end;
    while ((end = buffer.indexOf('\n', start)) >= 0) {
        line(buffer.mid(start, end - start));
        start = end + 1;
    }
    buffer.remove(0, start);
}
void Decoder::line(QByteArray data) {
    if (data.endsWith('\r'))
        data.chop(1);
    if (data.startsWith("data:")) {
        if (!event.isEmpty())
            event += '\n';
        event += data.mid(5).trimmed();
    } else if (data.isEmpty() && !event.isEmpty()) {
        auto frame = std::exchange(event, QByteArray{});
        if (frame == "[DONE]") {
            ended = true;
            return;
        }
        auto doc = QJsonDocument::fromJson(frame);
        if (!doc.isObject())
            error = "流式响应格式错误";
        else
            consume(doc.object());
    }
}
void Decoder::tool(int index, QString id, QString name, QJsonValue args) {
    auto &call = calls[index];
    if (!id.isEmpty())
        call["id"] = id;
    if (!name.isEmpty())
        call["name"] = name;
    if (args.isString())
        arguments[index] += args.toString();
    else if (args.isObject())
        arguments[index] = json(args);
}
void Decoder::consume(const Obj &o) {
    auto type = o["type"].toString();
    if ((o.contains("error") && !o["error"].isNull()) || type == "error" || type == "response.failed" ||
        type == "response.incomplete") {
        error = "模型响应失败或未完成";
        return;
    }
    if (protocol == claude) {
        int i = o["index"].toInt();
        auto delta = o["delta"].toObject();
        if (o["stop_reason"] == "max_tokens" || delta.value("stop_reason") == "max_tokens")
            error = "回答达到模型输出上限";
        if (type == "message_stop")
            ended = true;
        if (type == "content_block_start")
            parts[i] = o["content_block"].toObject();
        if (type == "content_block_delta") {
            auto d = delta.value("type");
            if (d == "input_json_delta")
                arguments[i] += delta.value("partial_json").toString();
            else {
                QString field = d == "thinking_delta"    ? "thinking"
                                : d == "signature_delta" ? "signature"
                                                         : "text";
                auto value = delta.value(field).toString();
                parts[i][field] = parts[i].value(field).toString() + value;
                if (field == "text")
                    text += value;
            }
        }
        if (!sse)
            for (QJsonValue v : o["content"].toArray())
                parts[parts.size()] = v.toObject();
    } else if (protocol == gemini) {
        auto candidate = o["candidates"][0];
        auto reason = candidate["finishReason"].toString();
        if (!reason.isEmpty()) {
            ended = true;
            if (reason != "STOP")
                error = "Gemini 响应未完成 · " + reason;
        }
        for (QJsonValue part : candidate["content"]["parts"].toArray()) {
            auto f = part["functionCall"];
            if (f.isObject()) {
                QString id = f["id"].toString();
                if (id.isEmpty())
                    id = "local-" + QUuid::createUuid().toString(QUuid::Id128);
                tool(parts.size(), id, f["name"].toString(), f["args"].toObject());
            } else if (!part["thought"].toBool())
                text += part["text"].toString();
            parts[parts.size()] = part.toObject();
        }
    } else if (protocol == responses) {
        if (type == "response.output_text.delta")
            text += o["delta"].toString();
        if (type == "response.output_item.done")
            parts[o["output_index"].toInt()] = o["item"].toObject();
        if (!sse || type == "response.completed") {
            auto final = sse ? o["response"].toObject() : o;
            ended = true;
            if (final.contains("status") && final.value("status") != "completed")
                error = "模型回答未完成";
            auto output = final.value("output").toArray();
            if (!output.isEmpty()) {
                parts.clear();
                for (QJsonValue v : output)
                    parts[parts.size()] = v.toObject();
            }
        }
    } else {
        auto c = o["choices"][0];
        if (c["finish_reason"] == "length" || c["finish_reason"] == "content_filter" ||
            c["finish_reason"] == "error")
            error = "模型回答不完整";
        auto msg = c[sse ? "delta" : "message"];
        if (msg["content"].isArray()) {
            for (QJsonValue b : msg["content"].toArray())
                if (b["type"] == "text")
                    text += b["text"].toString();
        } else
            text += msg["content"].toString();
        reasoning += msg["reasoning_content"].toString();
        int index = 0;
        for (QJsonValue t : msg["tool_calls"].toArray()) {
            auto f = t["function"];
            tool(t["index"].toInt(index++), t["id"].toString(), f["name"].toString(), f["arguments"]);
        }
    }
}

Obj Decoder::finish() {
    if (sse) {
        line(buffer);
        line({});
        if (!ended && error.isEmpty())
            error = "流式响应中断，未执行工具";
    } else {
        auto doc = QJsonDocument::fromJson(buffer);
        if (!doc.isObject())
            error = "模型未返回有效 JSON";
        else
            consume(doc.object());
    }
    if (!error.isEmpty())
        return {};
    Arr native, functions;
    QString answer;
    for (auto [i, b] : parts.asKeyValueRange()) {
        auto type = b.value("type").toString();
        if (protocol == claude) {
            if (type == "text")
                answer += b.value("text").toString();
            if (type == "tool_use") {
                if (!arguments.contains(i))
                    arguments[i] = json(b.value("input"));
                tool(i, b.value("id").toString(), b.value("name").toString(), QJsonValue());
                b["input"] = QJsonDocument::fromJson(arguments[i].toUtf8()).object();
            }
        } else if (protocol == responses) {
            if (type == "function_call")
                tool(i, b.value("call_id").toString(), b.value("name").toString(), b.value("arguments"));
            if (type == "message")
                for (QJsonValue part : b.value("content").toArray())
                    answer += part["text"].toString();
            b.remove("id");
        }
        native.append(b);
    }
    if (!answer.isEmpty())
        text = answer;
    QSet<QString> ids;
    for (auto [i, t] : calls.asKeyValueRange()) {
        auto id = t.value("id").toString();
        if (id.isEmpty() || ids.contains(id) || t.value("name").toString().isEmpty() ||
            !QJsonDocument::fromJson(arguments[i].toUtf8()).isObject()) {
            error = "模型返回了不完整的工具调用";
            return {};
        }
        ids.insert(id);
        functions.append(Obj{{"type", "function"},
                             {"id", id},
                             {"function", Obj{{"name", t.value("name")}, {"arguments", arguments[i]}}}});
    }
    if (functions.isEmpty() && text.isEmpty()) {
        error = "未收到模型回答";
        return {};
    }
    Obj out{{"role", "assistant"}, {"content", text}};
    if (!functions.isEmpty()) {
        out["tool_calls"] = functions;
        if (!native.isEmpty())
            out["_parts"] = native;
        if (!reasoning.isEmpty())
            out["reasoning_content"] = reasoning;
    }
    return out;
}
} // namespace ps::provider
