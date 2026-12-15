#include "firmware.h"
#include "window.h"
#include <QtWidgets>
#include "operations.h"
namespace ps::iap {
quint32 checksum(QByteArrayView data) {
    quint32 sum = 0xffffffff;
    for (quint8 b : data) {
        sum ^= b;
        for (int i = 0; i < 8; i++)
            sum = (sum >> 1) ^ (sum & 1 ? 0xedb88320U : 0);
    }
    return ~sum;
}
static QByteArray bytes(quint32 n, int size) {
    QByteArray b;
    for (int i = size - 1; i >= 0; --i)
        b += char(n >> (8 * i));
    return b;
}
void transfer(const QByteArray &image, int chunk, const Exchange &exchange, std::atomic_bool &cancel,
              std::function<void(int)> progress) {
    if (chunk < 1 || chunk > 128 || image.isEmpty() || image.size() > chunk * 65535)
        throw std::invalid_argument("固件为空或分块数量超过协议范围");
    int blocks = (image.size() + chunk - 1) / chunk;
    auto send = [&](int cmd, QByteArray body) {
        if (cancel)
            throw std::runtime_error("已停止后续发送，设备状态请现场核对");
        auto pdu = QByteArray(1, char(0x41)) + char(cmd) + body;
        auto reply = exchange(pdu, cmd == 3 ? 2000 : 8000);
        if (reply.size() != (cmd == 4 ? 5 : 3) || !reply.startsWith(pdu.first(2)))
            throw std::runtime_error("升级回执不匹配，结果未知");
        if (reply[2] != 0 && !(cmd == 2 && reply[2] == 1))
            throw std::runtime_error(
                QString("设备拒绝命令 %1，状态 %2").arg(cmd).arg(quint8(reply[2])).toStdString());
        return reply;
    };
    send(1, bytes(image.size(), 4) + bytes(checksum(image), 4));
    int retried = -1;
    for (int i = 0; i < blocks;) {
        auto ack = send(2, bytes(i, 2) + image.mid(i * chunk, chunk));
        if (ack[2] == 1) {
            auto state = send(4, {});
            int next = quint8(state[3]) * 256 + quint8(state[4]);
            if (next < i || next > i + 1 || (i == next && retried == i))
                throw std::runtime_error("从站返回的续传位置异常");
            if (next == i)
                retried = i;
            i = next;
        } else
            ++i;
        progress(i * 99 / blocks);
    }
    send(3, bytes(blocks, 2));
    progress(100);
}
void flash(const Device &d, int station, const QByteArray &image, int chunk, std::atomic_bool &cancel,
           std::function<void(int)> progress) {
    if (d.slave || d.archived || station < 1 || station > 247 || !d.validate().isEmpty())
        throw std::runtime_error("无效升级目标");
    QTcpSocket tcp;
    QSerialPort serial;
    QIODevice *io = nullptr;
    bool rtu = d.transport == "rtu";
    if (rtu) {
        serial.setPortName(d.path);
        if (!serial.setBaudRate(d.baud) || !serial.setDataBits(QSerialPort::DataBits(d.bits)) ||
            !serial.setParity(d.parity == "odd"    ? QSerialPort::OddParity
                              : d.parity == "even" ? QSerialPort::EvenParity
                                                   : QSerialPort::NoParity) ||
            !serial.setStopBits(d.stop == 2 ? QSerialPort::TwoStop : QSerialPort::OneStop) ||
            !serial.open(QIODevice::ReadWrite))
            throw std::runtime_error(serial.errorString().toStdString());
        io = &serial;
    } else if (d.transport == "tcp") {
        tcp.connectToHost(d.host, d.port);
        if (!tcp.waitForConnected(8000))
            throw std::runtime_error(tcp.errorString().toStdString());
        io = &tcp;
    } else
        throw std::runtime_error("不支持的传输方式");
    int tx = 0;
    transfer(
        image, chunk,
        [&](const QByteArray &pdu, int wait) {
            auto wire = mb::pack({++tx & 65535, station, pdu}, rtu);
            if (io->bytesAvailable() || io->write(wire) != wire.size())
                throw std::runtime_error("升级通道异常，结果未知");
            QDeadlineTimer deadline(wait);
            QByteArray reply;
            const int needed = (rtu ? 6 : 10) + (pdu[1] == 4 ? 2 : 0);
            while (reply.size() < needed) {
                auto remaining = deadline.remainingTime();
                if (remaining <= 0 || (!io->bytesAvailable() && !io->waitForReadyRead(int(remaining))))
                    throw std::runtime_error("等待升级回执超时或连接中断，结果未知");
                reply += io->readAll();
            }
            if (reply.size() != needed || quint8(reply[rtu ? 0 : 6]) != station ||
                (rtu ? mb::crc(reply) != 0 : reply.first(6) != wire.first(4) + bytes(needed - 6, 2)))
                throw std::runtime_error("升级回执校验失败，结果未知");
            return reply.mid(rtu ? 1 : 7, needed - (rtu ? 3 : 7));
        },
        cancel, progress);
}
} // namespace ps::iap
namespace ps {
QVariantList Window::firmwareFiles() const {
    QVariantList files;
    for (const auto &entry : QDir(root + "/firmware").entryInfoList({"*.bin"}, QDir::Files | QDir::NoSymLinks, QDir::Time))
        files << QVariantMap{{"file", entry.fileName()}, {"size", QLocale().formattedDataSize(entry.size())},
                             {"date", entry.lastModified().toString("yyyy-MM-dd HH:mm")}};
    return files;
}
QVariantMap Window::firmwareInfo(const QString &file) {
    QVariantMap result;
    if (!file.isEmpty())
        ops->call("rest.get_firmware", {{"file", file}}, [&](QJsonValue data, QString error) {
            result = data.toObject().toVariantMap();
            if (!error.isEmpty())
                result["error"] = error;
        });
    return result;
}
QVariantMap Window::firmwareStatus() const {
    auto status = ops->upgradeStatus.toVariantMap();
    const auto d = devices.value(selected);
    status["unit"] = d.slaveId;
    status["busy"] = busy;
    status["device"] = devices.value(status.value("device_id").toInt()).name;
    status["reason"] = d.transport == "demo" ? "模拟设备仅支持管理固件文件"
                     : d.slave ? "从站不支持发起升级"
                     : d.archived ? "设备已归档"
                     : running() ? "请先停止采集再升级" : "";
    return status;
}
QString Window::importFirmware() {
    if (busy)
        return {};
    auto file = QFileDialog::getOpenFileName(this, "导入固件", {}, "固件文件 (*.bin)");
    if (file.isEmpty())
        return {};
    QFile input(file);
    if (!input.open(QIODevice::ReadOnly) || !input.size() || input.size() > 128 * 65535) {
        notify("无法读取固件，文件为空或超过协议容量", true);
        return {};
    }
    const auto image = input.readAll();
    if (image.size() != input.size() || input.error() != QFile::NoError) {
        notify("固件文件读取不完整", true);
        return {};
    }
    QString imported;
    ops->call("rest.upload", {{"file", QFileInfo(file).fileName()}, {"base64", QString::fromLatin1(image.toBase64())}},
              [&](QJsonValue info, QString error) {
                  if (error.isEmpty())
                      imported = info["file"].toString();
                  else
                      notify(error, true);
              });
    return imported;
}
void Window::firmwareAction(const QString &operation, QString file, QString hash, int unit, int chunk) {
    auto reply = [this](QJsonValue, QString error) {
        if (!error.isEmpty())
            notify(error, true);
        emit firmwareChanged();
    };
    if (operation == "abort")
        return ops->call("rest.abort", {}, reply);
    if (!selected || busy || file.isEmpty() || hash.isEmpty())
        return;
    QJsonObject args{{"file", file}, {"sha256", hash}};
    if (operation == "remove") {
        if (QMessageBox::question(this, "移除固件", "从本机固件库移除 " + file + "？",
                                  QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) == QMessageBox::Yes)
            ops->call("rest.delete_firmware", args, reply);
        return;
    }
    if (operation != "upgrade")
        return;
    const auto d = devices.value(selected);
    const auto label = QString("%1 · %2 · 站 %3\n%4\nSHA-256  %5").arg(d.name, d.endpoint()).arg(unit).arg(file, hash);
    if (QMessageBox::warning(this, "确认写入固件", label + "\n请核对硬件型号、固件和目标站号，执行时勿断电。",
                             QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes ||
        selected != d.id)
        return;
    args["device_id"] = d.id;
    args["slave_id"] = unit;
    args["chunk"] = chunk;
    args["confirm"] = true;
    args["expected"] = Operations::revision(d);
    ops->call("rest.upgrade", args, reply);
}
} // namespace ps
