#include "sheets.h"
#include "window.h"
#include <QtWidgets>
#include <QtCore/private/qzipreader_p.h>
#include <QtCore/private/qzipwriter_p.h>
namespace ps {
namespace {
using Rows = QList<QStringList>;
void require(bool ok, QString error) {
    if (!ok)
        throw std::runtime_error(error.toStdString());
}
QString num(double v) {
    return QString::number(v, 'g', 17);
}
int integer(QString s, int def = -1) {
    if (s.isEmpty())
        return def;
    bool ok;
    int n = s.toInt(&ok);
    require(ok, "无效整数 " + s);
    return n;
}
double real(QString s, double def = 0) {
    if (s.isEmpty())
        return def;
    bool ok;
    auto n = s.toDouble(&ok);
    require(ok && qIsFinite(n), "无效数字 " + s);
    return n;
}
using Sheet = QPair<QString, Rows>;
QString xml(QString s) {
    return s.toHtmlEscaped();
}
const QString ns = "http://schemas.openxmlformats.org/spreadsheetml/2006/main";
const QString rel = "http://schemas.openxmlformats.org/officeDocument/2006/relationships";
const QString pkg = "http://schemas.openxmlformats.org/package/2006/relationships";
enum class SheetType { Text, History, Grid };
constexpr int excelColumns = 16384;

QString columnName(int col) {
    QString name;
    while (col > 0) {
        --col;
        name.prepend(QChar('A' + col % 26));
        col /= 26;
    }
    return name;
}

double excelTime(const QString &text) {
    // The header already expresses local wall time. Do not convert via the host time zone.
    const auto date = QDate::fromString(text.left(10), Qt::ISODate);
    const auto time = QTime::fromString(text.mid(11), "HH:mm:ss.zzz");
    require(date.isValid() && time.isValid(), "采样时间无效 " + text);
    return QDate(1899, 12, 30).daysTo(date) + time.msecsSinceStartOfDay() / 86400000.0;
}
class Book {
    QTemporaryFile tmp;
    std::unique_ptr<QZipWriter> zip;
    QString sheets, links, parts;
    int index = 0;
    bool hasGridStyles = false;
    void add(QString path, QString text) { zip->addFile(path, text.toUtf8()); }

    void addGridStyles() {
        links += "<Relationship Id='rStyles' Type='" + rel + "/styles' Target='styles.xml'/>";
        parts += "<Override PartName='/xl/styles.xml' "
                 "ContentType='application/vnd.openxmlformats-officedocument.spreadsheetml.styles+xml'/>";
        add("xl/styles.xml",
            "<styleSheet xmlns='" + ns +
                "'>"
                "<numFmts count='1'><numFmt numFmtId='164' formatCode='yyyy-mm-dd hh:mm:ss.000'/></numFmts>"
                "<fonts count='2'><font><sz val='11'/><name val='Calibri'/></font>"
                "<font><b/><sz val='11'/><color rgb='FFFFFFFF'/><name val='Calibri'/></font></fonts>"
                "<fills count='3'><fill><patternFill patternType='none'/></fill>"
                "<fill><patternFill patternType='gray125'/></fill>"
                "<fill><patternFill patternType='solid'><fgColor "
                "rgb='FF28527D'/></patternFill></fill></fills>"
                "<borders count='1'><border/></borders>"
                "<cellStyleXfs count='1'><xf numFmtId='0' fontId='0' fillId='0' borderId='0'/></cellStyleXfs>"
                "<cellXfs count='3'><xf xfId='0'/>"
                "<xf xfId='0' numFmtId='164' applyNumberFormat='1'/>"
                "<xf xfId='0' fontId='1' fillId='2' applyFont='1' applyFill='1'/></cellXfs>"
                "<cellStyles count='1'><cellStyle name='Normal' xfId='0' builtinId='0'/></cellStyles>"
                "</styleSheet>");
    }

  public:
    Book() {
        require(tmp.open(), "无法创建临时表格");
        zip = std::make_unique<QZipWriter>(&tmp);
        add("_rels/.rels", "<Relationships xmlns='" + pkg + "'><Relationship Id='rId1' Type='" + rel +
                               "/officeDocument' Target='xl/workbook.xml'/></Relationships>");
    }
    void append(QString name, const Rows &rows, int head = 1, SheetType type = SheetType::Text) {
        const bool grid = type == SheetType::Grid;
        if (grid && !hasGridStyles) {
            addGridStyles();
            hasGridStyles = true;
        }
        auto n = QString::number(++index);
        auto path = "worksheets/sheet" + n + ".xml";
        parts +=
            "<Override PartName='/xl/" + path +
            "' ContentType='application/vnd.openxmlformats-officedocument.spreadsheetml.worksheet+xml'/>";
        sheets += "<sheet name=\"" + xml(name) + "\" sheetId='" + n + "' r:id='rId" + n + "'/>";
        links += "<Relationship Id='rId" + n + "' Type='" + rel + "/worksheet' Target='" + path + "'/>";
        auto top = QString::number(head);
        QByteArray content;
        QXmlStreamWriter x(&content);
        x.writeStartDocument();
        x.writeStartElement("worksheet");
        x.writeDefaultNamespace(ns);
        x.writeStartElement("sheetViews");
        x.writeStartElement("sheetView");
        x.writeAttribute("workbookViewId", "0");
        x.writeEmptyElement("pane");
        x.writeAttribute("state", "frozen");
        x.writeAttribute("ySplit", top);
        if (grid) {
            x.writeAttribute("xSplit", "1");
            x.writeAttribute("activePane", "bottomRight");
        }
        x.writeAttribute("topLeftCell", (grid ? "B" : "A") + QString::number(head + 1));
        x.writeEndElement();
        x.writeEndElement();
        x.writeStartElement("cols");
        const int columns = grid ? rows.first().size() : 19;
        for (int i = 0; i < columns; ++i) {
            x.writeEmptyElement("col");
            x.writeAttribute("min", QString::number(i + 1));
            x.writeAttribute("max", QString::number(i + 1));
            if (grid)
                x.writeAttribute(
                    "width",
                    i == 0 ? "29" : QString::number(qBound(18, int(rows.first()[i].size()) * 2 + 5, 60)));
            else
                x.writeAttribute("width", i == 0 || i == 5 || i == 6 || i == 16 ? "30" : "17");
            x.writeAttribute("customWidth", "1");
        }
        x.writeEndElement();
        x.writeStartElement("sheetData");
        QStringList columnNames;
        int row = 0;
        for (const auto &fields : rows) {
            x.writeStartElement("row");
            x.writeAttribute("r", QString::number(++row));
            int col = 0;
            for (auto text : fields) {
                ++col;
                require(col <= excelColumns && text.size() <= 32767, "单元格超出 XLSX 范围");
                if (col > columnNames.size())
                    columnNames << columnName(col);
                if (text.isEmpty())
                    continue;
                x.writeStartElement("c");
                x.writeAttribute("r", columnNames.at(col - 1) + QString::number(row));
                bool ok = false;
                if (grid && row <= head)
                    x.writeAttribute("s", "2");
                else if (grid && col == 1) {
                    text = num(excelTime(text));
                    x.writeAttribute("s", "1");
                    ok = true;
                } else if (grid)
                    ok = spreadsheetNumber(text);
                else if (type == SheetType::History && row > 1 && (col == 10 || col == 9) && text.size() < 16)
                    text.toDouble(&ok);
                if (ok)
                    x.writeTextElement("v", text);
                else {
                    x.writeAttribute("t", "inlineStr");
                    x.writeStartElement("is");
                    x.writeStartElement("t");
                    x.writeAttribute("xml:space", "preserve");
                    x.writeCharacters(text);
                    x.writeEndElement();
                    x.writeEndElement();
                }
                x.writeEndElement();
            }
            x.writeEndElement();
        }
        x.writeEndElement();
        if (row > head) {
            x.writeEmptyElement("autoFilter");
            x.writeAttribute("ref",
                             "A" + top + ":" + columnName(rows[head - 1].size()) + QString::number(row));
        }
        x.writeEndElement();
        x.writeEndDocument();
        zip->addFile("xl/" + path, content);
    }
    void finish(QString path) {
        add("[Content_Types].xml",
            "<Types xmlns='http://schemas.openxmlformats.org/package/2006/content-types'><Default "
            "Extension='rels' "
            "ContentType='application/vnd.openxmlformats-package.relationships+xml'/><Default "
            "Extension='xml' ContentType='application/xml'/><Override PartName='/xl/workbook.xml' "
            "ContentType='application/vnd.openxmlformats-officedocument.spreadsheetml.sheet.main+xml'/>" +
                parts + "</Types>");
        add("xl/workbook.xml",
            "<workbook xmlns='" + ns + "' xmlns:r='" + rel + "'><sheets>" + sheets + "</sheets></workbook>");
        add("xl/_rels/workbook.xml.rels", "<Relationships xmlns='" + pkg + "'>" + links + "</Relationships>");
        zip->close();
        require(zip->status() == QZipWriter::NoError, "表格生成失败");
        tmp.close();
        QFile in(tmp.fileName());
        QSaveFile target(path);
        require(in.open(QIODevice::ReadOnly) && target.open(QIODevice::WriteOnly), "无法打开表格");
        while (!in.atEnd()) {
            auto chunk = in.read(1024 * 1024);
            require(!chunk.isEmpty() && target.write(chunk) == chunk.size(), "写入表格失败");
        }
        require(target.commit(), "保存失败");
    }
};
QList<Sheet> load(QString path) {
    QZipReader zip(path);
    QStringList strings;
    QMap<QString, QString> links;
    QList<Sheet> sheets;
    QXmlStreamReader ss(zip.fileData("xl/sharedStrings.xml"));
    while (!ss.atEnd()) {
        ss.readNext();
        if (!ss.isStartElement())
            continue;
        if (ss.name() == u"si")
            strings << "";
        if (ss.name() == u"t" && !strings.isEmpty())
            strings.last() += ss.readElementText();
    }
    QXmlStreamReader rels(zip.fileData("xl/_rels/workbook.xml.rels"));
    while (!rels.atEnd()) {
        rels.readNext();
        if (rels.isStartElement() && rels.name() == u"Relationship") {
            auto a = rels.attributes();
            auto file = a.value("Target").toString();
            links[a.value("Id").toString()] = file.startsWith("/") ? file.mid(1) : "xl/" + file;
        }
    }
    QXmlStreamReader wb(zip.fileData("xl/workbook.xml"));
    while (!wb.atEnd()) {
        wb.readNext();
        if (!wb.isStartElement() || wb.name() != u"sheet")
            continue;
        auto title = wb.attributes().value("name").toString();
        if (title == "设备信息")
            continue;
        auto file = links.value(wb.attributes().value(rel, "id").toString());
        QXmlStreamReader x(zip.fileData(file));
        Rows rows;
        int col = -1;
        QString type;
        while (!x.atEnd()) {
            x.readNext();
            if (!x.isStartElement())
                continue;
            if (x.name() == u"row") {
                auto i = integer(x.attributes().value("r").toString(), rows.size() + 1);
                require(i > rows.size() && i <= 1048576, "行号错误");
                rows.resize(i);
                col = -1;
            }
            if (x.name() == u"c") {
                auto ref = x.attributes().value("r").toString();
                col = 0;
                for (auto c : ref) {
                    if (!c.isLetter())
                        break;
                    require(col <= 16384, "列号错误");
                    col = col * 26 + c.unicode() - 64;
                }
                --col;
                type = x.attributes().value("t").toString();
            }
            if (col >= 0 && col < 12 && !rows.isEmpty() && (x.name() == u"v" || x.name() == u"t")) {
                auto v = x.readElementText();
                if (type == "s") {
                    int i = integer(v);
                    require(i >= 0 && i < strings.size(), "共享字符串错误");
                    v = strings[i];
                }
                auto &line = rows.last();
                if (line.size() <= col)
                    line.resize(col + 1);
                line[col] += v;
            }
        }
        require(!x.hasError(), "工作表损坏 " + title);
        sheets.append({title, rows});
    }
    require(!wb.hasError() && !sheets.isEmpty(), "无法读取工作簿");
    return sheets;
}
} // namespace

bool spreadsheetNumber(const QString &value) {
    // Preserve hex words and numbers beyond Excel's 15 significant decimal digits as text.
    bool ok = false;
    const auto n = value.toDouble(&ok);
    if (!ok || !qIsFinite(n))
        return false;
    int digits = 0;
    for (auto c : value) {
        if (c == 'e' || c == 'E')
            break;
        if (c.isDigit() && (digits || c != '0'))
            ++digits;
    }
    return digits <= 15;
}

void sampleBook(const QList<QStringList> &rows, const QString &path) {
    require(rows.size() > 1 && rows.first().size() >= 2, "没有可导出的采样明细");
    Book book;
    if (rows.first().size() <= excelColumns) {
        book.append("采样明细", rows, 1, SheetType::Grid);
    } else {
        // Repeat local time in column A on each worksheet.
        int part = 0;
        for (int col = 1; col < rows.first().size(); col += excelColumns - 1) {
            Rows page;
            page.reserve(rows.size());
            for (const auto &row : rows) {
                auto slice = row.mid(col, excelColumns - 1);
                slice.prepend(row.first());
                page.append(std::move(slice));
            }
            book.append("采样明细 " + QString::number(++part), page, 1, SheetType::Grid);
        }
    }
    book.finish(path);
}
void exportPoints(const Device &d, QString path) {
    Book book;
    Rows info{{"项目", "内容"},
              {"点位表版本", "3"},
              {"设备名", d.name},
              {"连接", d.endpoint()},
              {"设备角色", d.slave ? "从站" : "主站"},
              {"分组数", num(d.groups.size())}};
    if (d.slave)
        info.append(QStringList{"从站地址", num(d.slaveId)});
    else {
        info.append(QStringList{"轮询方式", d.pollMode == "step" ? "逐组步进" : "整轮扫描"});
        info.append(QStringList{"设备周期 (ms)", num(d.interval)});
        info.append(QStringList{"独立周期", "整轮扫描时生效，0 表示跟随设备"});
        info.append(QStringList{"优先级", "1 高、2 普通、3 低"});
        info.append(QStringList{"每帧上限", "0 自动，寄存器 1–125，线圈或离散输入 1–2000"});
        info.append(QStringList{"拆包间隔 (ms)", "-1 跟随工程，0–5000 自定义，仅同组多帧读取生效"});
    }
    book.append("设备信息", info);
    Rows alarms{
        {"分组", "功能码", "起始地址", "告警条件", "原始值阈值", "告警提示", "点位工作表", "点位标识"}};
    int i = 0, k = 0;
    for (auto &g : d.groups) {
        QString title = "G" + QString::number(++i);
        auto fc = num(g.fc);
        QStringList schedule{"启用 (1/0)", g.enabled ? "1" : "0"};
        if (!d.slave)
            schedule << "独立周期 (ms)" << num(g.interval) << "优先级" << num(g.priority)
                     << "每帧上限" << num(g.frameLimit) << "拆包间隔 (ms)" << num(g.chunkGap);
        Rows rows = {{"分组", g.name},
                     {"从站", num(d.unit(g)), "功能码", fc, "起始地址", num(g.start), "数量", num(g.count)},
                     schedule,
                     {"别名", "数据类型", "单位", "系数", "偏移", "枚举", "功能码", "起始地址", "数量",
                      "小数位数", "告警数量", "点位标识"}};
        for (auto &p : g.points) {
            QStringList labels;
            for (auto it = p.labels.begin(); it != p.labels.end(); ++it) {
                auto label = it.value().toString();
                require(!label.contains(';'), "枚举文字含分号，请使用 JSON 备份");
                labels << it.key() + "=" + label;
            }
            auto key = "p" + QString::number(++k);
            rows.append({p.name, p.type, p.unit, num(p.factor), num(p.offset), labels.join(";"), fc,
                         num(p.address), QString::number(p.quantity), p.decimals < 0 ? "" : num(p.decimals),
                         num(p.alarms.size()), key});
            for (auto &r : p.alarms)
                alarms.append({g.name, fc, num(p.address), r.op, num(r.threshold), r.message, title, key});
        }
        book.append(title, rows, 4);
    }
    book.append("告警规则", alarms);
    book.finish(path);
}
QList<Group> importPoints(QString path) {
    auto sheets = load(path);
    QList<Group> groups;
    Rows alarms;
    struct Ref {
        int g, p;
        QString sheet, id;
    };
    QList<Ref> refs;
    QSet<QString> ids;
    for (auto &sheet : sheets) {
        auto &rows = sheet.second;
        if (sheet.first == "告警规则") {
            alarms = rows;
            continue;
        }
        require(rows.size() >= 4 && rows[0].value(0) == "分组" && rows[3].value(1) == "数据类型" &&
                    rows[3].value(7) == "起始地址",
                "无法识别点位页 " + sheet.first);
        Group g;
        g.name = rows[0].value(1);
        g.unit = integer(rows[1].value(1), 1);
        g.fc = integer(rows[1].value(3), 3);
        g.start = integer(rows[1].value(5));
        g.count = integer(rows[1].value(7));
        const auto &schedule = rows[2];
        const int enabled = integer(schedule.value(1));
        require(schedule.value(0) == "启用 (1/0)" && (enabled == 0 || enabled == 1),
                sheet.first + " 需要指定启用状态，1 启用、0 停用");
        g.enabled = enabled == 1;
        if (schedule.size() > 2) {
            require(schedule.value(2) == "独立周期 (ms)" && schedule.value(4) == "优先级",
                    sheet.first + " 轮询设置表头不匹配");
            g.interval = integer(schedule.value(3), 0);
            g.priority = integer(schedule.value(5), 2);
            if (!schedule.value(6).isEmpty() || !schedule.value(7).isEmpty()) {
                require(schedule.value(6) == "每帧上限", sheet.first + " 每帧上限表头不匹配");
                g.frameLimit = integer(schedule.value(7), 0);
            }
            if (!schedule.value(8).isEmpty() || !schedule.value(9).isEmpty()) {
                require(schedule.value(8) == "拆包间隔 (ms)", sheet.first + " 拆包间隔表头不匹配");
                g.chunkGap = integer(schedule.value(9), -1);
            }
        }
        int lo = 65536, hi = 0;
        for (int i = 4; i < rows.size(); ++i) {
            auto &r = rows[i];
            if (r.join("").trimmed().isEmpty())
                continue;
            Point p;
            p.name = r.value(0);
            p.type = r.value(1);
            p.unit = r.value(2);
            p.factor = real(r.value(3), 1);
            p.offset = real(r.value(4));
            p.address = integer(r.value(7));
            p.decimals = integer(r.value(9));
            if (!r.value(8).isEmpty())
                p.quantity = r.value(8).toLongLong();
            require(p.quantity > 0 && p.quantity <= 9007199254740991LL && p.address >= 0 &&
                        p.address <= 65535 && integer(r.value(6), g.fc) == g.fc,
                    "无效点位 " + sheet.first + " 行 " + num(i + 1));
            for (auto pair : r.value(5).split(';', Qt::SkipEmptyParts)) {
                auto pos = pair.indexOf('=');
                auto key = pair.left(pos).trimmed();
                bool ok;
                key.toLongLong(&ok);
                require(ok && pos > 0 && !p.labels.contains(key) && pos + 1 < pair.size(),
                        "无效枚举 " + pair);
                p.labels[key] = pair.mid(pos + 1);
            }
            auto id = r.value(11);
            if (!id.isEmpty()) {
                require(!ids.contains(id), "重复点位标识 " + id);
                ids << id;
            }
            refs.append({int(groups.size()), int(g.points.size()), sheet.first, id});
            g.points << p;
            lo = qMin(lo, p.address);
            hi = qMax(hi, p.address + width(p.type));
        }
        if (g.start == -1 && g.count == -1) {
            g.start = lo;
            g.count = hi - lo;
        }
        groups << g;
    }
    require(!alarms.isEmpty() && alarms.first().value(3) == "告警条件", "缺少告警规则表或表头不匹配");
    for (int i = 1; i < alarms.size(); i++) {
        auto &r = alarms[i];
        if (r.join("").trimmed().isEmpty())
            continue;
        int matches = 0;
        auto op = r.value(3);
        if (op == "≥")
            op = ">=";
        if (op == "≤")
            op = "<=";
        if (op == "≠")
            op = "!=";
        require(QStringList{"<", ">", "<=", ">=", "=", "==", "!="}.contains(op) && !r.value(4).isEmpty(),
                "告警条件无效");
        for (auto &ref : refs) {
            auto &g = groups[ref.g];
            auto &p = g.points[ref.p];
            if (r.value(0) == g.name && integer(r.value(1)) == g.fc && integer(r.value(2)) == p.address &&
                (r.value(6).isEmpty() || r.value(6) == ref.sheet) &&
                (r.value(7).isEmpty() || r.value(7) == ref.id)) {
                p.alarms.append({op, r.value(5), real(r.value(4))});
                ++matches;
            }
        }
        require(matches == 1, "告警规则第 " + num(i + 1) + " 行无法唯一匹配点位");
    }
    Device d;
    d.name = "检查";
    d.groups = groups;
    require(d.validate().isEmpty(), d.validate());
    return groups;
}
QList<Group> importMbp(QString path) {
    QFile f(path);
    require(f.open(QIODevice::ReadOnly), "无法打开 MBP");
    auto data = f.readAll();
    QList<Group> result;
    if (QString::fromUtf8(data).trimmed().startsWith("<")) {
        QXmlStreamReader x(data);
        Group g;
        QMap<int, QString> names;
        QStringList types;
        int idx = -1;
        while (!x.atEnd()) {
            x.readNext();
            if (x.isStartElement()) {
                auto tag = x.name().toString();
                if (tag == "Data") {
                    g = Group();
                    names.clear();
                    types.clear();
                }
                if (tag == "Address")
                    g.start = integer(x.readElementText());
                if (tag == "Function")
                    g.fc = integer(x.readElementText());
                if (tag == "Quantity")
                    g.count = integer(x.readElementText());
                if (tag == "Cell")
                    idx = integer(x.attributes().value("idx").toString());
                if (tag == "Name" && idx >= 0)
                    names[idx] = x.readElementText();
                if (tag == "F")
                    types << (x.attributes().value("f") == u"1" ? "uint16" : "int16");
            }
            if (x.isEndElement() && x.name() == u"Data") {
                require(g.start >= 0 && g.start <= 65535 && g.count > 0 && g.count <= 65536 - g.start,
                        "MBP 地址范围无效");
                g.name = "FC" + num(g.fc) + "_" + hex(g.start);
                for (int i = 0; i < g.count; ++i) {
                    Point p;
                    p.address = g.start + i;
                    p.name = names.value(i, hex(p.address));
                    p.type = types.value(i, "int16");
                    g.points << p;
                }
                result << g;
            }
        }
        require(!x.hasError(), "MBP XML 错误");
    } else {
        QMap<QString, QString> params;
        QString name;
        auto add = [&] {
            if (!name.startsWith("window", Qt::CaseInsensitive))
                return;
            Group g;
            g.name = name;
            g.fc = integer(params["Function"], 3);
            auto addr = params["Address"];
            g.start = integer(addr, 0);
            require(g.start >= 0, "无效地址");
            g.start = addr.startsWith("4")   ? g.start - 40001
                      : addr.startsWith("3") ? g.start - 30001
                                             : qMax(g.start - 1, 0);
            g.count = integer(params["Quantity"], 1);
            Point p;
            p.name = params.value("Alias", hex(g.start));
            p.type = params.value("Data Type", "int16");
            p.quantity = g.count;
            p.address = g.start;
            g.points << p;
            result << g;
        };
        for (QString s : QString::fromUtf8(data).split('\n')) {
            s = s.trimmed();
            if (s.startsWith('[') && s.endsWith(']')) {
                add();
                params.clear();
                name = s.mid(1, s.size() - 2);
            } else if (s.contains('='))
                params[s.section('=', 0, 0).trimmed()] = s.section('=', 1).trimmed();
        }
        add();
    }
    Device d;
    d.name = "检查";
    d.groups = result;
    require(d.validate().isEmpty(), d.validate());
    return result;
}
void historyBook(History &h, Range range, QString path) {
    QTemporaryDir temp;
    require(temp.isValid(), "无法创建临时目录");
    auto src = temp.filePath("rows.csv");
    h.exportCsv(range, src);
    QFile f(src);
    require(f.open(QIODevice::ReadOnly), "无法打开临时 CSV");
    Book book;
    Rows rows;
    int part = 1;
    QStringList row, header;
    bool quoted = false;
    QString field;
    while (!f.atEnd()) {
        auto text = QString::fromUtf8(f.readLine());
        for (int i = 0; i < text.size(); i++) {
            auto c = text[i];
            if (c == '"') {
                if (quoted && i + 1 < text.size() && text[i + 1] == '"') {
                    field += c;
                    ++i;
                } else
                    quoted = !quoted;
            } else if (!quoted && (c == ',' || c == '\n')) {
                row << field;
                field.clear();
                if (c == '\n') {
                    if (header.isEmpty())
                        header = row;
                    rows << row;
                    row.clear();
                    if (rows.size() >= 30001) {
                        book.append("历史 " + num(part++), rows, 1, SheetType::History);
                        rows = {header};
                    }
                }
            } else if (quoted || c != '\r')
                field += c;
        }
    }
    require(!quoted && row.isEmpty(), "CSV 记录不完整");
    if (rows.size() > 1 || part == 1)
        book.append("历史 " + num(part), rows, 1, SheetType::History);
    book.finish(path);
}
void Window::pointFile(bool save) {
    if (!selected) {
        notify("请先选择设备");
        return;
    }
    auto d = devices.value(selected);
    if (!save && (connections.contains(d.id) || d.archived)) {
        notify("请先停止采集并选择未归档设备");
        return;
    }
    auto path = save ? QFileDialog::getSaveFileName(this, "导出点位和告警", "points.xlsx", "Excel (*.xlsx)")
                     : QFileDialog::getOpenFileName(this, "导入点位和告警", {}, "点位表 (*.xlsx *.mbp)");
    if (path.isEmpty())
        return;
    try {
        if (save) {
            require(path.endsWith(".xlsx", Qt::CaseInsensitive), "请使用 xlsx 扩展名");
            exportPoints(d, path);
            notify("已导出点位表");
            return;
        }
        bool mbp = path.endsWith(".mbp", Qt::CaseInsensitive);
        auto groups = mbp ? importMbp(path) : importPoints(path);
        int n = 0;
        for (auto &g : groups)
            n += g.points.size();
        auto choice = QMessageBox::question(
            this, "确认导入",
            QString("设备 %1 · %2 组 · %3 个点位\n%4替换当前分组、点位及告警？历史数据保留。")
                .arg(d.name)
                .arg(groups.size())
                .arg(n)
                .arg(mbp ? "MBP 默认站号 1，请在开始采集前核对。\n" : ""),
            QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel);
        if (choice != QMessageBox::Yes)
            return;
        d.groups = groups;
        QString error;
        if (!saveProfile(d, error))
            throw std::runtime_error(error.toStdString());
        notify("点位已保存");
    } catch (const std::exception &e) {
        notify(QString::fromUtf8(e.what()), true);
    }
}
} // namespace ps
