#include "runtime_log.h"
#include <QtCore>
#include <cstdio>
#include <cstring>
#include <exception>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <dbghelp.h>
#endif

namespace ps {
namespace {
QMutex logMutex;
QString directory, buildId;
QtMessageHandler previousHandler = nullptr;
std::terminate_handler previousTerminate = nullptr;
constexpr qint64 logBytes = 1024 * 1024;

QString fileId() {
    QFile binary(QCoreApplication::applicationFilePath());
    QCryptographicHash sha(QCryptographicHash::Sha256);
    if (!binary.open(QIODevice::ReadOnly) || !sha.addData(&binary))
        return "unknown";
    return QString::fromLatin1(sha.result().toHex().left(16));
}

// Ignore unrelated files in the logs directory, including similarly named user notes.
QFileInfoList crashFiles(const QDir &dir, const QString &extension) {
    static const QRegularExpression pattern(R"(^crash-\d{8}-\d{9}-\d+-(?:[0-9a-f]{16}|unknown)\.(?:txt|dmp)$)");
    auto files = dir.entryInfoList({"crash-*" + extension}, QDir::Files | QDir::NoSymLinks, QDir::Time);
    files.removeIf([](const QFileInfo &info) { return !pattern.match(info.fileName()).hasMatch(); });
    return files;
}

#ifdef Q_OS_WIN
// Avoid Qt, log locks and dynamic path building in the native exception filter.
// A text stack is useful even when DbgHelp cannot finish a dump.
std::wstring tracePath, dumpPath;
LONG started = 0;
LPTOP_LEVEL_EXCEPTION_FILTER previousFilter = nullptr;

void capture(const char *kind, EXCEPTION_POINTERS *exception = nullptr) {
    if (InterlockedExchange(&started, 1))
        return;
    auto thread = GetCurrentThreadId();
    auto trace = CreateFileW(tracePath.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                             CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (trace != INVALID_HANDLE_VALUE) {
        DWORD written;
        char line[512];
        auto write = [&] { WriteFile(trace, line, DWORD(std::strlen(line)), &written, nullptr); };
        std::snprintf(line, sizeof(line), "%s thread=%lu code=0x%08lx\n", kind, thread,
                      exception ? exception->ExceptionRecord->ExceptionCode : 0UL);
        write();
        auto frame = [&](void *address) {
            HMODULE module = nullptr;
            if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                    reinterpret_cast<LPCWSTR>(address), &module))
                return;
            char path[MAX_PATH] = {};
            const DWORD length = GetModuleFileNameA(module, path, MAX_PATH);
            if (!length || length >= MAX_PATH)
                return;
            const char *name = std::strrchr(path, '\\');
            auto offset = reinterpret_cast<quintptr>(address) - reinterpret_cast<quintptr>(module);
            std::snprintf(line, sizeof(line), "%s+0x%llx\n", name ? name + 1 : path,
                          static_cast<unsigned long long>(offset));
            write();
        };
        if (exception)
            frame(exception->ExceptionRecord->ExceptionAddress);
        void *frames[48];
        auto count = CaptureStackBackTrace(1, 48, frames, nullptr);
        for (unsigned i = 0; i < count; ++i)
            frame(frames[i]);
        CloseHandle(trace);
    }
    auto file = CreateFileW(dumpPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file != INVALID_HANDLE_VALUE) {
        MINIDUMP_EXCEPTION_INFORMATION info{thread, exception, FALSE};
        bool ok = MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), file, MiniDumpNormal,
                                    exception ? &info : nullptr, nullptr, nullptr);
        CloseHandle(file);
        if (!ok)
            DeleteFileW(dumpPath.c_str());
    }
}

LONG WINAPI exceptionFilter(EXCEPTION_POINTERS *info) {
    capture("native", info);
    return previousFilter ? previousFilter(info) : EXCEPTION_CONTINUE_SEARCH;
}
#else
void capture(const char *) {}
#endif

void terminated() {
    capture("terminate");
    if (previousTerminate)
        previousTerminate();
    std::abort();
}

void append(QJsonObject row) {
    QMutexLocker lock(&logMutex);
    if (directory.isEmpty())
        return;
    row["utc"] = QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
    row["pid"] = QCoreApplication::applicationPid();
    row["build"] = buildId;
    QFile file(directory + "/runtime.jsonl");
    if (file.size() >= logBytes) {
        const auto older = directory + "/runtime.1.jsonl";
        if (QFile::exists(older) && !QFile::remove(older))
            return;
        if (!file.rename(older))
            return;
        file.setFileName(directory + "/runtime.jsonl");
    }
    if (file.open(QIODevice::Append | QIODevice::WriteOnly))
        file.write(QJsonDocument(row).toJson(QJsonDocument::Compact) + '\n');
}

void qtMessage(QtMsgType type, const QMessageLogContext &context, const QString &message) {
    if (type == QtWarningMsg || type == QtCriticalMsg || type == QtFatalMsg) {
        // Do not copy request payloads, credentials or AI conversations into diagnostics.
        static const QRegularExpression secrets(R"(authorization|bearer\s|api[_-]?key|password|token[=:\s]|://\S+@)",
                                                QRegularExpression::CaseInsensitiveOption);
        auto text = message.left(2048);
        if (text.contains(secrets))
            text = "[已省略可能含凭据的消息]";
        QJsonObject row{{"event", type == QtFatalMsg ? "qt.fatal" : type == QtCriticalMsg ? "qt.critical" : "qt.warning"},
                        {"message", text}};
        static const QRegularExpression ui(R"(qrc:/ui/[\w.-]+\.qml:\d+)");
        const auto match = ui.match(text);
        if (match.hasMatch())
            row["source"] = match.captured();
        else if (context.file && context.line > 0)
            row["source"] = QFileInfo(QString::fromUtf8(context.file)).fileName() + ":" + QString::number(context.line);
        append(row);
        // Qt may terminate with RaiseFailFastException, bypassing the native filter.
        if (type == QtFatalMsg)
            capture("qt.fatal");
    }
    if (previousHandler)
        previousHandler(type, context, message);
}
} // namespace

QString RuntimeLog::folder(const QString &root) {
    return QDir(root).filePath("logs");
}

RuntimeLog::RuntimeLog(const QString &root) {
    QDir dir(folder(root));
    if (!dir.mkpath("."))
        return;
    directory = dir.absolutePath();
    buildId = fileId();
#ifdef Q_OS_WIN
    for (const auto &ext : {".txt", ".dmp"}) {
        const auto files = crashFiles(dir, ext);
        for (int i = 5; i < files.size(); ++i)
            dir.remove(files[i].fileName());
    }
    const auto prefix = dir.filePath("crash-" + QDateTime::currentDateTimeUtc().toString("yyyyMMdd-HHmmsszzz") +
                                     "-" + QString::number(QCoreApplication::applicationPid()) + "-" + buildId);
    tracePath = QDir::toNativeSeparators(prefix + ".txt").toStdWString();
    dumpPath = QDir::toNativeSeparators(prefix + ".dmp").toStdWString();
    InterlockedExchange(&started, 0);
    previousFilter = SetUnhandledExceptionFilter(exceptionFilter);
#endif
    previousTerminate = std::set_terminate(terminated);
    previousHandler = qInstallMessageHandler(qtMessage);
    event("app.start");
}
RuntimeLog::~RuntimeLog() {
    if (directory.isEmpty())
        return;
    event("app.exit");
    qInstallMessageHandler(previousHandler);
    std::set_terminate(previousTerminate);
#ifdef Q_OS_WIN
    SetUnhandledExceptionFilter(previousFilter);
#endif
    QMutexLocker lock(&logMutex);
    directory.clear();
}

void RuntimeLog::event(const QString &name, int device, int page) {
    QJsonObject row{{"event", name}};
    if (device > 0)
        row["deviceId"] = device;
    if (page >= 0)
        row["page"] = page;
    append(row);
}

QJsonObject RuntimeLog::summary(const QString &root, int limit) {
    QDir dir(folder(root));
    QJsonArray events;
    // The MCP response is intentionally smaller than the local logs. Never read a
    // caller-supplied path, return message bodies or transfer process memory.
    for (const auto &name : {"runtime.jsonl", "runtime.1.jsonl"}) {
        QFile file(dir.filePath(name));
        if (events.size() >= limit || QFileInfo(file).isSymLink() || !file.open(QIODevice::ReadOnly))
            continue;
        if (file.size() > 65536)
            file.seek(file.size() - 65536);
        const auto lines = file.read(65536).split('\n');
        for (auto it = lines.crbegin(); it != lines.crend() && events.size() < limit; ++it) {
            auto row = QJsonDocument::fromJson(*it).object();
            if (row.isEmpty())
                continue;
            QJsonObject safe;
            for (auto key : {"utc", "build", "pid", "event", "deviceId", "page", "source"})
                if (row.contains(key))
                    safe[key] = row.value(key);
            events.append(safe);
        }
    }
    QJsonObject result{{"build", buildId}, {"events", events}};
    const auto crashes = crashFiles(dir, ".txt");
    if (!crashes.isEmpty()) {
        const auto &last = crashes.first();
        QFile trace(last.absoluteFilePath());
        if (trace.open(QIODevice::ReadOnly)) {
            auto lines = QString::fromLatin1(trace.read(16384)).split('\n', Qt::SkipEmptyParts);
            static const QRegularExpression frame(
                R"(^(?:(?:qt\.fatal|native|terminate) thread=\d+ code=0x[0-9a-f]+|[\w.-]+\+0x[0-9a-f]+)$)");
            lines.removeIf([](const QString &line) { return !frame.match(line).hasMatch(); });
            result["lastCrash"] = QJsonObject{{"file", last.fileName()},
                                             {"utc", last.lastModified().toUTC().toString(Qt::ISODateWithMs)},
                                             {"hasDump", dir.exists(last.completeBaseName() + ".dmp")},
                                             {"stack", QJsonArray::fromStringList(lines.mid(0, 50))}};
        }
    }
    return result;
}
} // namespace ps
