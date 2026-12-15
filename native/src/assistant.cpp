#include "assistant.h"
#include "provider.h"
#include <QtWidgets>
#include <QtNetwork>
namespace ps {
namespace {
class Composer : public QPlainTextEdit {
  public:
    std::function<void(QImage)> image;
    std::function<void(QString)> file;
    bool canInsertFromMimeData(const QMimeData *m) const override {
        return m->hasImage() || m->hasUrls() || QPlainTextEdit::canInsertFromMimeData(m);
    }
    void insertFromMimeData(const QMimeData *m) override {
        if (isReadOnly())
            return;
        if (m->hasImage()) {
            image(qvariant_cast<QImage>(m->imageData()));
            return;
        }
        if (m->hasUrls()) {
            bool found = false;
            for (auto u : m->urls())
                if (u.isLocalFile()) {
                    file(u.toLocalFile());
                    found = true;
                }
            if (found)
                return;
        }
        QPlainTextEdit::insertFromMimeData(m);
    }
};
QJsonArray savedProfiles(QString ini) {
    QSettings s(ini, QSettings::IniFormat);
    QJsonArray profiles;
    for (QJsonValue v : QJsonDocument::fromJson(s.value("assistant/profiles").toByteArray()).array()) {
        auto p = v.toObject();
        if (provider::validate(p).isEmpty())
            profiles.append(p);
    }
    return profiles;
}
} // namespace
Assistant::Assistant(QString path, std::function<QString()> context, QWidget *parent)
    : QWidget(parent), ini(path) {
    QSettings s(ini, QSettings::IniFormat);
    auto id = s.value("assistant/selected").toString();
    for (QJsonValue p : savedProfiles(ini))
        if (p["id"] == id)
            profile = p.toObject();
    model = profile.value("model").toString();
    url = profile.value("url").toString();
    auto body = new QVBoxLayout(this);
    auto header = new QHBoxLayout;
    body->addLayout(header);
    tools = new QCheckBox("允许助手查询工程数据");
    tools->setObjectName("allowTools");
    body->addWidget(tools);
    tools->setToolTip("模型可查询设备、历史、日志和配置并接收结果。修改配置或写入前会逐项确认。");
    status = new QLabel(model.isEmpty() ? "未配置模型" : model);
    status->setTextFormat(Qt::PlainText);
    header->addWidget(status, 1);
    settings = new QPushButton("设置");
    header->addWidget(settings);
    messages = new QPlainTextEdit;
    messages->setReadOnly(true);
    messages->setObjectName("conversation");
    messages->setPlaceholderText("粘贴图片、文本文件或插入实时读数。勾选上方选项后可以让模型查数据，写操作需"
                                 "单独确认。输入 /compact 压缩上下文。");
    body->addWidget(messages, 1);
    remember = new QCheckBox("在本机保留对话与附件");
    remember->setToolTip("以明文保存在工程目录，取消后删除保存的对话。密钥不会随对话保存。");
    remember->setChecked(s.value("assistant/remember", false).toBool());
    body->addWidget(remember);
    if (remember->isChecked()) {
        QFile file(QFileInfo(ini).dir().filePath("assistant-chat.json"));
        if (file.open(QIODevice::ReadOnly)) {
            auto data = QJsonDocument::fromJson(file.readAll()).object();
            if (!profile.isEmpty() && data["id"] == profile.value("id") && data["url"] == url &&
                data["model"] == model) {
                conversation = data["messages"].toArray();
                messages->setPlainText(data["text"].toString());
            }
        }
    }
    connect(remember, &QCheckBox::toggled, this, [this](bool on) {
        QSettings(ini, QSettings::IniFormat).setValue("assistant/remember", on);
        saveChat();
    });
    auto compose = new Composer;
    input = compose;
    attach = new QPushButton("＋");
    attach->setToolTip("添加图片或文本附件");
    compose->image = [this](QImage img) {
        if (img.isNull()) {
            status->setText("无法读取图片");
            return;
        }
        QByteArray bytes;
        QBuffer sink(&bytes);
        sink.open(QIODevice::WriteOnly);
        if (!img.save(&sink, "PNG"))
            return;
        images.append(QJsonObject{
            {"type", "image_url"},
            {"image_url",
             QJsonObject{{"url", "data:image/png;base64," + QString::fromLatin1(bytes.toBase64())}}}});
        attach->setText("图 " + QString::number(images.size()));
    };
    compose->file = [this, compose](QString path) {
        QImageReader reader(path);
        if (reader.canRead()) {
            compose->image(reader.read());
            return;
        }
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly)) {
            status->setText("无法打开文件");
            return;
        }
        auto content = f.readAll();
        if (content.contains(char(0)) || !content.isValidUtf8()) {
            status->setText("仅支持图片和 UTF-8 文本");
            return;
        }
        input->appendPlainText("\n[" + QFileInfo(path).fileName() + "]\n" + QString::fromUtf8(content));
    };
    connect(attach, &QPushButton::clicked, this, [this, compose] {
        QMenu menu;
        auto add = menu.addAction("添加图片或文本文件…");
        auto remove = menu.addAction("移除全部图片");
        remove->setEnabled(!images.isEmpty());
        auto choice = menu.exec(QCursor::pos());
        if (choice == add)
            for (auto path : QFileDialog::getOpenFileNames(this, "添加附件"))
                compose->file(path);
        else if (choice == remove) {
            images = {};
            attach->setText("＋");
        }
    });
    input->setObjectName("prompt");
    input->setMaximumHeight(140);
    input->setPlaceholderText("输入问题…");
    body->addWidget(input);
    auto actions = new QHBoxLayout;
    auto insert = new QPushButton("插入读数");
    clear = new QPushButton("清空");
    send = new QPushButton("发送");
    send->setObjectName("primary");
    actions->addWidget(attach);
    actions->addWidget(insert);
    actions->addWidget(clear);
    actions->addStretch();
    actions->addWidget(send);
    body->addLayout(actions);
    connect(settings, &QPushButton::clicked, this, &Assistant::configure);
    connect(send, &QPushButton::clicked, this, &Assistant::submit);
    connect(insert, &QPushButton::clicked, this, [this, context] {
        auto data = context();
        if (data.isEmpty())
            status->setText("当前设备暂无读数");
        else
            input->appendPlainText(data);
    });
    connect(clear, &QPushButton::clicked, this, &Assistant::resetChat);
    setMinimumWidth(300);
}
void Assistant::saveChat() {
    auto path = QFileInfo(ini).dir().filePath("assistant-chat.json");
    if (!remember->isChecked() || conversation.isEmpty()) {
        if (QFile::exists(path) && !QFile::remove(path))
            status->setText("无法移除已保存的对话");
        return;
    }
    QSaveFile file(path);
    auto bytes = QJsonDocument(QJsonObject{{"model", model},
                                           {"id", profile.value("id")},
                                           {"url", url},
                                           {"messages", conversation},
                                           {"text", messages->toPlainText()}})
                     .toJson(QJsonDocument::Compact);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit())
        status->setText("对话未保存");
}
void Assistant::resetChat() {
    lastError.clear();
    conversation = {};
    messages->clear();
    saveChat();
    images = {};
    attach->setText("＋");
    input->clear();
    status->setText(model.isEmpty() ? "未配置模型" : model);
}
void Assistant::activate(QJsonObject selected) {
    lastError.clear();
    bool changed = profile.value("id") != selected.value("id") ||
                   profile.value("url") != selected.value("url") ||
                   profile.value("protocol") != selected.value("protocol") ||
                   profile.value("model") != selected.value("model");
    profile = selected;
    model = profile.value("model").toString();
    url = profile.value("url").toString();
    QSettings s(ini, QSettings::IniFormat);
    s.setValue("assistant/selected", profile.value("id").toString());
    if (changed) {
        conversation = {};
        messages->clear();
        saveChat();
    }
    status->setText(model.isEmpty() ? "未配置模型" : model);
}
void Assistant::stop() {
    ++generation;
    if (!preview.isEmpty())
        messages->appendPlainText("（已停止，未加入上下文）");
    if (active)
        active->abort();
    finish("已停止");
}
void Assistant::service(QString action, QJsonObject args, Reply done) {
    auto profiles = savedProfiles(ini);
    auto id = args.value("id").toString(profile.value("id").toString());
    auto selected = profile;
    if (selected.value("id") != id)
        selected = {};
    QJsonArray saved, rest;
    auto describe = [this](QJsonObject p) {
        p["hasKey"] = !keys.value(p.value("id").toString()).isEmpty();
        return p;
    };
    for (QJsonValue item : profiles) {
        auto p = item.toObject();
        if (p.value("id") == id)
            selected = p;
        else
            rest.append(p);
        saved.append(describe(p));
    }
    if (action == "list_providers")
        return done(QJsonObject{{"providers", provider::catalog()}, {"configured", saved}}, {});
    if (action == "discover_models") {
        if (selected.isEmpty())
            return done({}, "请先保存接口");
        if (selected.value("provider") != "custom") {
            for (QJsonValue p : provider::catalog())
                if (p["id"] == selected.value("provider"))
                    return done(p["models"], {});
            return done({}, "提供商目录不存在");
        }
        // Derive the catalog path exclusively from the saved endpoint. Never
        // forward a saved credential to a URL from a discovery request.
        auto req = provider::encode(selected, keys.value(id), {}, {}).request;
        QUrl base(selected.value("url").toString());
        auto path = base.path();
        if (path.endsWith('/'))
            path.chop(1);
        for (const QString &suffix : QStringList{"/chat/completions", "/responses", "/messages"}) {
            if (path.endsWith(suffix)) {
                path.chop(suffix.size());
                break;
            }
        }
        base.setPath(path + "/models");
        req.setUrl(base);
        req.setRawHeader("Accept", "application/json");
        req.setTransferTimeout(30000);
        auto reply = http.get(req);
        connect(reply, &QNetworkReply::finished, this, [reply, done] {
            reply->deleteLater();
            if (reply->error() != QNetworkReply::NoError ||
                reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() != 200)
                return done({}, "获取模型列表失败，请检查接口地址和密钥");
            auto doc = QJsonDocument::fromJson(reply->readAll()).object();
            auto items = doc.value("data").toArray();
            if (items.isEmpty())
                items = doc.value("models").toArray();
            QJsonArray models;
            for (QJsonValue entry : items) {
                auto id = entry["id"].toString(entry["name"].toString());
                if (id.startsWith("models/"))
                    id.remove(0, 7);
                if (!id.isEmpty())
                    models.append(QJsonObject{{"id", id}});
            }
            if (models.isEmpty())
                return done({}, "接口未返回模型列表，请手填模型 ID");
            done(models, {});
        });
        return;
    }
    if (action == "list_models") {
        auto preset = args.value("provider").toString(selected.value("provider").toString(id));
        for (QJsonValue p : provider::catalog())
            if (p["id"] == preset)
                return done(p["models"], {});
        QJsonArray items;
        for (QJsonValue p : saved)
            if (p["provider"] == "custom")
                items.append(p);
        return done(items, {});
    }
    if (action == "get_settings")
        return done(describe(selected), {});
    if (action == "get_session") {
        QJsonArray rows;
        for (QJsonValue v : conversation) {
            if (v["role"] == "tool")
                continue;
            auto content = v["content"];
            if (content.isArray())
                content = content[0]["text"];
            if (!content.toString().isEmpty())
                rows.append(QJsonObject{{"role", v["role"]}, {"content", content}});
        }
        return done(QJsonObject{{"running", running},
                                {"model", model},
                                {"messages", rows},
                                {"partial", preview},
                                {"error", lastError}},
                    {});
    }
    if (action == "ask" || action == "test") {
        auto prompt = args.value("prompt").toString(action == "test" ? "Reply OK" : "").trimmed();
        if (selected.isEmpty() || prompt.isEmpty())
            return done({}, "请先配置助手模型和问题");
        if (selected.value("provider") != "custom" && keys.value(id).isEmpty())
            return done({}, "请先填写该提供商的 API 密钥");
        if (args.contains("model"))
            selected["model"] = args.value("model");
        if (args.contains("effort"))
            selected["effort"] = args.value("effort");
        if (auto e = provider::validate(selected); !e.isEmpty())
            return done({}, e);
        auto start = QElapsedTimer{};
        start.start();
        complete(selected, {QJsonObject{{"role", "user"}, {"content", prompt}}}, {},
                 [done, selected, start, action](QJsonObject m, QString error) {
                     if (!error.isEmpty())
                         return done({}, error);
                     if (m.value("content").toString().isEmpty())
                         return done({}, "未收到文本回答");
                     if (action == "test")
                         return done(QJsonObject{{"ok", true}, {"elapsedMs", start.elapsed()}}, {});
                     done(QJsonObject{{"model", selected.value("model")}, {"answer", m.value("content")}},
                          {});
                 });
        return;
    }
    auto ok = QJsonObject{{"ok", true}};
    if (action == "stop") {
        if (running)
            stop();
        return done(ok, {});
    }
    if (running)
        return done({}, "请先停止当前回答");
    if (action == "clear_session") {
        resetChat();
        return done(ok, {});
    }
    if (action == "compact" || action == "message") {
        auto prompt = action == "compact" ? QString("/compact") : args.value("prompt").toString().trimmed();
        if (prompt.isEmpty() || profile.isEmpty())
            return done({}, "请先配置助手模型和问题");
        if (profile.value("provider") != "custom" && keys.value(profile.value("id").toString()).isEmpty())
            return done({}, "请先填写该提供商的 API 密钥");
        if (!images.isEmpty() || !input->toPlainText().isEmpty())
            return done({}, "桌面有未发送的草稿");
        if (prompt == "/compact" && conversation.isEmpty())
            return done({}, "还没有可压缩的上下文");
        input->setPlainText(prompt);
        submit();
        return done(ok, {});
    }
    bool remove = action == "delete_provider";
    if (!remove && action != "save_provider" && action != "select_model")
        return done({}, "未知的助手操作");
    if (selected.isEmpty() && action != "save_provider")
        return done({}, "配置不存在");
    if (id.isEmpty())
        return done({}, "请填写配置 ID");
    auto previous = selected;
    if (!remove) {
        if (action == "save_provider") {
            selected = args;
            if (!selected.contains("id"))
                selected["id"] = id;
        } else {
            if (args.contains("model"))
                selected["model"] = args.value("model");
            if (args.contains("effort"))
                selected["effort"] = args.value("effort");
        }
        if (auto e = provider::validate(selected); !e.isEmpty())
            return done({}, e);
        rest.append(selected);
    }
    if (action == "save_provider" && args.contains("apiKey") &&
        (!args.value("apiKey").isString() ||
         args.value("apiKey").toString().contains(QRegularExpression("[\\r\\n]"))))
        return done({}, "无效的密钥");
    QSettings s(ini, QSettings::IniFormat);
    s.setValue("assistant/profiles", QJsonDocument(rest).toJson(QJsonDocument::Compact));
    s.sync();
    if (s.status() != QSettings::NoError)
        return done({}, "无法保存助手配置");
    if (remove || previous.value("provider") != selected.value("provider") ||
        (selected.value("provider") == "custom" && previous.value("url") != selected.value("url")))
        keys.remove(id);
    if (remove) {
        if (id == profile.value("id"))
            activate({});
        return done(ok, {});
    }
    if (action == "save_provider" && args.contains("apiKey"))
        keys[id] = args.value("apiKey").toString().trimmed();
    activate(selected);
    done(describe(profile), {});
}
void Assistant::configure() {
    if (!canConfigure())
        return;
    QDialog dlg(window());
    dlg.setWindowTitle("AI 助手设置");
    dlg.resize(540, 400);
    auto form = new QFormLayout(&dlg);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    auto saved = new QComboBox, preset = new QComboBox, protocol = new QComboBox, models = new QComboBox,
         levels = new QComboBox;
    auto remove = new QPushButton("删除");
    auto test = new QPushButton("测试已保存接口");
    auto discover = new QPushButton("读取模型");
    auto title = new QLineEdit, endpoint = new QLineEdit, secret = new QLineEdit;
    auto stream = new QCheckBox("流式显示回答");
    auto info = new QLabel;
    auto hint = new QLabel("密钥仅本次运行有效。切换配置或模型会清空当前对话。");
    hint->setWordWrap(true);
    saved->addItem("＋ 新增配置");
    for (QJsonValue p : savedProfiles(ini)) {
        saved->addItem(p["name"].toString() + " · " + p["model"].toString(), p.toObject());
        if (p["id"] == profile.value("id"))
            saved->setCurrentIndex(saved->count() - 1);
    }
    auto row = new QHBoxLayout;
    row->addWidget(saved, 1);
    row->addWidget(test);
    row->addWidget(remove);
    form->addRow("已保存接口", row);
    preset->addItem("自定义接口", "custom");
    for (QJsonValue p : provider::catalog())
        preset->addItem(p["name"].toString(), p["id"].toString());
    auto names = QStringList{"OpenAI Chat Completions", "OpenAI Responses", "Anthropic Messages",
                             "Google Gemini", "Mistral Chat"};
    int i = 0;
    for (auto id : provider::protocols())
        protocol->addItem(names[i++], id);
    models->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    models->setMinimumContentsLength(18);
    models->setEditable(true);
    models->setInsertPolicy(QComboBox::NoInsert);
    secret->setEchoMode(QLineEdit::Password);
    form->addRow("提供商", preset);
    form->addRow("显示名称", title);
    auto modelRow = new QHBoxLayout;
    modelRow->addWidget(models, 1);
    modelRow->addWidget(discover);
    form->addRow("模型 ID", modelRow);
    form->addRow("", info);
    form->addRow("协议", protocol);
    form->addRow("接口地址", endpoint);
    form->addRow("推理等级", levels);
    form->addRow("API 密钥", secret);
    form->addRow("", stream);
    form->addRow(hint);
    auto update = [&] {
        auto item = provider::lookup(preset->currentData().toString(), models->currentText());
        levels->clear();
        auto choices =
            item.isEmpty() ? provider::efforts() : item.value("efforts").toVariant().toStringList();
        for (auto level : choices)
            levels->addItem(level == "default" ? "默认" : level, level);
        if (!item.isEmpty()) {
            endpoint->setText(item.value("url").toString());
            protocol->setCurrentIndex(protocol->findData(item.value("protocol").toString()));
            info->setText(QString("上下文 %1 tokens · %2")
                              .arg(item.value("contextWindow").toInt())
                              .arg(item.value("vision").toBool() ? "支持图片" : "仅文本"));
        } else
            info->setText("填写完整接口地址，Gemini 填至 /v1beta");
    };
    auto fill = [&](QJsonObject p) {
        QSignalBlocker block(models);
        auto id = preset->currentData().toString();
        bool custom = id == "custom";
        test->setEnabled(!p.isEmpty());
        discover->setVisible(custom);
        discover->setEnabled(!p.isEmpty());
        discover->setToolTip("从已保存的自定义接口读取模型列表");
        models->clear();
        endpoint->setReadOnly(!custom);
        protocol->setEnabled(custom);
        models->lineEdit()->setReadOnly(!custom);
        for (QJsonValue entry : provider::catalog())
            if (entry["id"] == id)
                for (QJsonValue m : entry["models"].toArray())
                    models->addItem(m["id"].toString());
        if (!p.isEmpty()) {
            if (custom)
                models->setEditText(p.value("model").toString());
            else
                models->setCurrentIndex(models->findText(p.value("model").toString()));
        }
        title->setText(p.value("name").toString(preset->currentText()));
        endpoint->setText(p.value("url").toString());
        protocol->setCurrentIndex(qMax(0, protocol->findData(p.value("protocol").toString())));
        stream->setChecked(p.value("stream").toBool(true));
        secret->clear();
        secret->setPlaceholderText(keys.value(p.value("id").toString()).isEmpty() ? "仅本次运行有效"
                                                                                  : "留空保留本次密钥");
        update();
        levels->setCurrentIndex(qMax(0, levels->findData(p.value("effort").toString())));
    };
    auto load = [&] {
        auto p = saved->currentData().toJsonObject();
        remove->setEnabled(!p.isEmpty());
        preset->setCurrentIndex(qMax(0, preset->findData(p.value("provider").toString())));
        fill(p);
    };
    connect(saved, &QComboBox::activated, &dlg, load);
    connect(models, &QComboBox::activated, &dlg, update);
    connect(preset, &QComboBox::activated, &dlg, [&] { fill({}); });
    connect(endpoint, &QLineEdit::textEdited, secret, &QLineEdit::clear);
    connect(endpoint, &QLineEdit::textEdited, discover, [discover] { discover->setEnabled(false); });
    auto check = [&](bool list) {
        auto id = saved->currentData().toJsonObject().value("id").toString();
        hint->setText(list ? "正在获取模型列表…" : "正在测试已保存的接口…");
        auto guard = QPointer<QDialog>(&dlg);
        service(list ? "discover_models" : "test", {{"id", id}}, [=](QJsonValue data, QString error) {
            if (!guard || saved->currentData().toJsonObject().value("id") != id)
                return;
            if (!error.isEmpty()) {
                hint->setText(error);
                return;
            }
            if (!list) {
                hint->setText(QString("连接成功 · %1 ms").arg(data["elapsedMs"].toInteger()));
                return;
            }
            if (!discover->isEnabled() || preset->currentData().toString() != "custom")
                return;
            auto current = models->currentText();
            models->clear();
            for (QJsonValue entry : data.toArray())
                models->addItem(entry["id"].toString());
            models->setEditText(current);
            hint->setText(QString("已读取 %1 个模型").arg(models->count()));
        });
    };
    connect(test, &QPushButton::clicked, &dlg, [&] { check(false); });
    connect(discover, &QPushButton::clicked, &dlg, [&] { check(true); });
    load();
    auto buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Save)->setText("保存并使用");
    buttons->button(QDialogButtonBox::Cancel)->setText("取消");
    form->addRow(buttons);
    connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    auto done = [&](QJsonValue, QString error) {
        if (error.isEmpty())
            dlg.accept();
        else
            hint->setText(error);
    };
    connect(remove, &QPushButton::clicked, &dlg, [&] {
        if (QMessageBox::question(&dlg, "删除配置", "删除 " + saved->currentText() + "？") !=
            QMessageBox::Yes)
            return;
        service("delete_provider", saved->currentData().toJsonObject(), done);
    });
    connect(buttons, &QDialogButtonBox::accepted, &dlg, [&] {
        auto id = saved->currentData().toJsonObject().value("id").toString(
            QUuid::createUuid().toString(QUuid::Id128));
        QJsonObject p{{"id", id},
                      {"name", title->text().trimmed()},
                      {"provider", preset->currentData().toString()},
                      {"model", models->currentText()},
                      {"url", endpoint->text()},
                      {"protocol", protocol->currentData().toString()},
                      {"effort", levels->currentData().toString()},
                      {"stream", stream->isChecked()}};
        if (!secret->text().isEmpty())
            p["apiKey"] = secret->text();
        service("save_provider", p, done);
    });
    dlg.exec();
}
QNetworkReply *Assistant::complete(QJsonObject config, QJsonArray rows, QJsonArray functions,
                                   std::function<void(QJsonObject, QString)> done,
                                   std::function<void(QString)> progress) {
    auto packet = provider::encode(config, keys.value(config.value("id").toString()), rows, functions);
    auto decoder = std::make_shared<provider::Decoder>(config.value("protocol").toString());
    auto reply = http.post(packet.request, QJsonDocument(packet.body).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::readyRead, this, [reply, decoder, progress] {
        auto old = decoder->text.size();
        decoder->feed(reply->readAll());
        if (progress && decoder->text.size() > old)
            progress(decoder->text.mid(old));
    });
    connect(reply, &QNetworkReply::finished, this, [reply, decoder, done] {
        reply->deleteLater();
        auto code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (reply->error() != QNetworkReply::NoError || code != 200) {
            done({}, code && code != 200 ? "请求失败 HTTP " + QString::number(code) : "连接失败或已中断");
            return;
        }
        decoder->feed(reply->readAll());
        auto result = decoder->finish();
        done(result, decoder->error);
    });
    return reply;
}
void Assistant::submit() {
    if (running) {
        stop();
        return;
    }
    if (profile.isEmpty()) {
        configure();
        return;
    }
    if (profile.value("provider") != "custom" && keys.value(profile.value("id").toString()).isEmpty()) {
        status->setText("请在设置中填写本次运行的 API 密钥");
        return;
    }
    auto prompt = input->toPlainText().trimmed();
    if (prompt.isEmpty() && images.isEmpty())
        return;
    auto caps = provider::lookup(profile.value("provider").toString(), model);
    if (!images.isEmpty() && !caps.value("vision").toBool(true)) {
        status->setText("此模型不支持图片");
        return;
    }
    compact = prompt == "/compact";
    if (compact && conversation.isEmpty()) {
        status->setText("还没有可压缩的上下文");
        return;
    }
    if (compact && !images.isEmpty()) {
        status->setText("请先移除附件");
        return;
    }
    auto next = conversation;
    QJsonValue content = prompt;
    if (compact)
        content =
            "请压缩此前对话为后续可用的中文摘要，保留关键设备、地址、读数及时间、用户意图和未完成操作。";
    else if (!images.isEmpty()) {
        QJsonArray parts{QJsonObject{{"type", "text"}, {"text", prompt}}};
        for (auto pic : images)
            parts.append(pic);
        content = parts;
    }
    next.append(QJsonObject{{"role", "user"}, {"content", content}});
    lastError.clear();
    running = true;
    ++generation;
    staged = prompt;
    send->setText("停止");
    settings->setEnabled(false);
    clear->setEnabled(false);
    input->setReadOnly(true);
    attach->setEnabled(false);
    tools->setEnabled(false);
    request(next, generation);
}
void Assistant::finish(QString message) {
    lastError = message == model || message == "已停止" ? QString() : message;
    preview.clear();
    running = false;
    active = nullptr;
    status->setText(message);
    send->setText("发送");
    settings->setEnabled(true);
    clear->setEnabled(true);
    input->setReadOnly(false);
    attach->setEnabled(true);
    tools->setEnabled(true);
}
void Assistant::request(QJsonArray next, int serial) {
    if (serial != generation)
        return;
    QJsonArray functions;
    if (tools->isChecked() && !compact && invoke) {

        for (QJsonValue v : Operations::tools()) {
            auto name = v["name"].toString();
            if (name == "ask_ai" || name == "export_history" || name == "delete_history" ||
                name == "set_data_retention" || name == "capture_hmi")
                continue;
            functions.append(QJsonObject{{"type", "function"},
                                         {"function", QJsonObject{{"name", name},
                                                                  {"description", v["description"]},
                                                                  {"parameters", v["inputSchema"]}}}});
        }
    }
    status->setText(compact ? "压缩中…" : "等待模型…");
    auto before = messages->toPlainText();
    active = complete(
        profile, next, functions,
        [this, next, serial, before](QJsonObject msg, QString error) mutable {
            if (generation != serial)
                return;
            active = nullptr;
            if (!preview.isEmpty())
                messages->setPlainText(before);
            preview.clear();
            if (!error.isEmpty()) {
                finish(error);
                return;
            }
            auto calls = msg.value("tool_calls").toArray();
            if (!calls.isEmpty()) {
                if (!tools->isChecked() || !invoke || compact) {
                    finish("本轮未授权工具调用");
                    return;
                }
                msg["role"] = "assistant";
                next.append(msg);
                execute(next, calls, serial);
                return;
            }
            auto answer = msg.value("content").toString();
            if (answer.isEmpty()) {
                finish("未收到文本回答");
                return;
            }
            if (compact)
                next = {};
            next.append(QJsonObject{{"role", "assistant"}, {"content", answer}});
            conversation = next;
            messages->appendPlainText(
                (compact
                     ? "已压缩上下文"
                     : "你\n" + staged + (images.isEmpty() ? "" : QString(" [图片 %1]").arg(images.size()))) +
                "\n\n" + model + "\n" + answer + "\n");
            images = {};
            attach->setText("＋");
            input->clear();
            finish(model);
            saveChat();
        },
        [this, serial](QString delta) {
            if (generation != serial)
                return;
            if (preview.isEmpty())
                messages->appendPlainText(model + " · 正在回答…");
            preview += delta;
            messages->moveCursor(QTextCursor::End);
            messages->insertPlainText(delta);
            messages->ensureCursorVisible();
        });
}
void Assistant::execute(QJsonArray next, QJsonArray calls, int serial) {
    if (serial != generation)
        return;
    if (calls.isEmpty()) {
        request(next, serial);
        return;
    }
    auto call = calls.takeAt(0).toObject();
    auto f = call.value("function").toObject();
    auto name = f.value("name").toString();
    bool known = false;
    for (QJsonValue entry : Operations::tools())
        if (entry["name"] == name)
            known = true;
    auto params = QJsonDocument::fromJson(f.value("arguments").toString().toUtf8());
    if (!known || call["id"].toString().isEmpty() || !params.isObject() ||
        QStringList{"ask_ai", "export_history", "delete_history", "set_data_retention", "capture_hmi"}.contains(name)) {
        finish("无效工具调用");
        return;
    }
    auto done = [this, serial, next, calls, call, name](QJsonValue data, QString error) mutable {
        if (serial != generation)
            return;
        QString result =
            error.isEmpty() ? QString::fromUtf8(
                                  QJsonDocument::fromVariant(data.toVariant()).toJson(QJsonDocument::Compact))
                            : error;
        messages->appendPlainText("工具 · " + name + (error.isEmpty() ? " · 完成" : " · " + error));
        next.append(QJsonObject{{"role", "tool"}, {"tool_call_id", call["id"]}, {"content", result}});
        QTimer::singleShot(0, this, [this, next, calls, serial] { execute(next, calls, serial); });
    };
    if (Operations::changes(name)) {
        QMessageBox confirm(QMessageBox::Warning, "助手请求执行操作", "",
                            QMessageBox::Yes | QMessageBox::Cancel, this);
        confirm.setTextFormat(Qt::PlainText);
        confirm.setDefaultButton(QMessageBox::Cancel);
        confirm.setText(name + "\n" + QString::fromUtf8(params.toJson()) + "\n只批准本次操作？");
        if (confirm.exec() != QMessageBox::Yes || generation != serial) {
            finish("已取消操作");
            return;
        }
    }
    status->setText(name);
    invoke(name, params.object(), done);
}
void Assistant::ask(QString prompt, Reply reply) {
    service("ask", {{"prompt", prompt}}, reply);
}
} // namespace ps
