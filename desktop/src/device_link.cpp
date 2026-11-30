#include "device_link.h"
#include "profile_settings.h"

#include <QFile>
#include <QJsonDocument>
#include <QLoggingCategory>
#include <QMessageAuthenticationCode>
#include <QNetworkDatagram>
#include <QNetworkInterface>
#include <QNetworkProxy>
#include <QNetworkReply>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSerialPortInfo>
#include <QUrl>
#include <utility>

Q_LOGGING_CATEGORY(deviceLog, "ancientpulse.device")

namespace {
QNetworkRequest requestFor(const QHostAddress &address, const QString &path, int timeout,
                           const QByteArray &token = {})
{
    QUrl url;
    url.setScheme("http");
    url.setHost(address.toString());
    url.setPort(8080);
    url.setPath(path);
    QNetworkRequest request(url);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setTransferTimeout(timeout);
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    if (!token.isEmpty()) request.setRawHeader("Authorization", "Bearer " + token);
    return request;
}

bool validToken(const QByteArray &token)
{
    static const QRegularExpression pattern("^[A-Za-z0-9]{16,64}$");
    return pattern.match(QString::fromLatin1(token)).hasMatch();
}
}

DeviceLink::DeviceLink(QObject *parent) : QObject(parent)
{
    clock_.start();
    serial_.setBaudRate(QSerialPort::Baud115200);
    serial_.setReadBufferSize(2048);
    network_.setProxy(QNetworkProxy::NoProxy);
    hint_ = QHostAddress(profileSettings().value("device/ip").toString());
    discoveryEnabled_ = !qEnvironmentVariableIsSet("GSISTAT_TEST_NO_WIFI");
    if (discoveryEnabled_) udp_.bind(QHostAddress(QHostAddress::AnyIPv4), quint16(0));
    connect(&udp_, &QUdpSocket::readyRead, this, &DeviceLink::readDiscovery);
    connect(&serial_, &QSerialPort::readyRead, this, &DeviceLink::readSerial);
    connect(&serial_, &QSerialPort::errorOccurred, this, [this](QSerialPort::SerialPortError error) {
        if (error == QSerialPort::ResourceError && serial_.isOpen()) serialFailed();
    }, Qt::QueuedConnection);
    serialTimeout_.setSingleShot(true);
    connect(&serialTimeout_, &QTimer::timeout, this, &DeviceLink::serialFailed);
    connect(&cadence_, &QTimer::timeout, this, &DeviceLink::tick);
    cadence_.start(600);
}

void DeviceLink::setToken(const QByteArray &token)
{
    if (token_ == token || !validToken(token)) return;
    token_ = token;
    pending_.clear();
    wifiSeen_ = -20000;
    nextProbe_ = 0;
    challenge_.clear();
}

bool DeviceLink::wifiReady() const
{
    return !wifi_.isNull() && clock_.elapsed() - wifiSeen_ < 13000;
}

QString DeviceLink::status() const
{
    if (!usbToken_.isEmpty() && usbToken_ == token_) return tr("USB · %1").arg(serial_.portName());
    if (wifiReady()) return tr("Wi-Fi · %1").arg(wifi_.toString());
    if (!usbToken_.isEmpty()) return tr("USB device pairing does not match");
    return tr("Device offline");
}

QString DeviceLink::selectedChannel() const
{
    if (!usbToken_.isEmpty() && usbToken_ == token_) return "USB";
    if (wifiReady()) return "Wi-Fi";
    return {};
}

QString DeviceLink::address() const
{
    return wifiReady() ? wifi_.toString() :
        hint_.isNull() ? QString() : hint_.toString();
}

qint64 DeviceLink::lastDeliveredAge() const
{
    return delivered_ < 0 ? -1 : (clock_.elapsed() - delivered_) / 1000;
}

void DeviceLink::tick()
{
    retryUsb();
    if (discoveryEnabled_ && clock_.elapsed() >= nextProbe_ && !token_.isEmpty()) discover();
    pump();
    emit changed();
}

void DeviceLink::retryUsb()
{
    if (serial_.isOpen() || clock_.elapsed() < nextUsb_) return;
    nextUsb_ = clock_.elapsed() + 2500;
    QList<QSerialPortInfo> candidates;
    for (const auto &port : QSerialPortInfo::availablePorts()) {
        if (port.vendorIdentifier() == 0x303a && port.productIdentifier() == 0x1001) {
            candidates.append(port);
        }
    }
    if (candidates.size() != 1) return;
    serial_.setPort(candidates.first());
    if (serial_.open(QIODevice::ReadWrite)) {
        serial_.setDataTerminalReady(false);
        serial_.setRequestToSend(false);
        receive_.clear();
        sendSerial(Job::Claim, "@claim");
    }
}

void DeviceLink::discover()
{
    nextProbe_ = clock_.elapsed() + (wifiReady() ? 6500 : 2600);
    challenge_ = "GSI?";
    for (int i = 0; i < 4; ++i) {
        const quint32 n = QRandomGenerator::system()->generate();
        challenge_.append(reinterpret_cast<const char *>(&n), sizeof(n));
    }
    if (!hint_.isNull()) udp_.writeDatagram(challenge_, hint_, 8081);
    for (const auto &iface : QNetworkInterface::allInterfaces()) {
        if (!(iface.flags() & QNetworkInterface::IsUp) ||
            !(iface.flags() & QNetworkInterface::CanBroadcast) ||
            (iface.flags() & QNetworkInterface::IsLoopBack)) continue;
        for (const auto &entry : iface.addressEntries()) {
            if (entry.ip().protocol() == QAbstractSocket::IPv4Protocol && !entry.broadcast().isNull()) {
                udp_.writeDatagram(challenge_, entry.broadcast(), 8081);
            }
        }
    }
    udp_.writeDatagram(challenge_, QHostAddress::Broadcast, 8081);
}

void DeviceLink::readDiscovery()
{
    while (udp_.hasPendingDatagrams()) {
        const auto datagram = udp_.receiveDatagram(256);
        const auto body = datagram.data();
        if (challenge_.size() != 20 || datagram.senderPort() != 8081 || body.size() != 52 ||
            !body.startsWith("GSI!") || body.sliced(4, 16) != challenge_.sliced(4)) continue;
        const auto mac = QMessageAuthenticationCode::hash(challenge_, token_, QCryptographicHash::Sha256);
        if (mac != body.sliced(20)) continue;
        wifi_ = datagram.senderAddress();
        wifiSeen_ = clock_.elapsed();
        if (hint_ != wifi_) {
            hint_ = wifi_;
            profileSettings().setValue("device/ip", wifi_.toString());
        }
        pump();
        emit changed();
    }
}

void DeviceLink::submit(QByteArray packet)
{
    snapshotAt_ = clock_.elapsed();
    pending_ = std::move(packet);
    pump();
}

void DeviceLink::sendSerial(Job job, const QByteArray &data)
{
    serialJob_ = job;
    serialTimeout_.start(1800);
    if (serial_.write("\r" + data + '\n') < 0) serialFailed();
}

void DeviceLink::serialFailed()
{
    const auto job = serialJob_;
    serialJob_ = Job::Idle;
    serialTimeout_.stop();
    if (serial_.isOpen()) serial_.close();
    usbToken_.clear();
    nextUsb_ = clock_.elapsed() + 2500;
    if (job == Job::Send && pending_.isEmpty()) pending_ = std::move(inFlight_);
    inFlight_.clear();
    if (job == Job::ReadSettings || job == Job::SaveSettings || queuedJob_ != Job::Idle) {
        queuedJob_ = Job::Idle;
        queued_.clear();
        emit operationFinished(false, tr("USB connection lost"));
    }
    pump();
    emit changed();
}

void DeviceLink::readSerial()
{
    receive_ += serial_.readAll();
    for (qsizetype end; (end = receive_.indexOf('\n')) >= 0;) {
        const QByteArray line = receive_.first(end).trimmed();
        receive_.remove(0, end + 1);
        const auto job = serialJob_;
        bool consumed = false;
        if (job == Job::Claim && line.startsWith("TOKEN ") && validToken(line.sliced(6))) {
            usbToken_ = line.sliced(6);
            consumed = true;
            if (token_.isEmpty()) emit claimed(usbToken_);
        } else if (job == Job::Send && line.startsWith("GSI ")) {
            consumed = true;
            if (line == "GSI 200") recordDelivery("USB");
            inFlight_.clear();
        } else if (job == Job::ReadSettings && line.startsWith("SET ")) {
            consumed = true;
            emit settingsLoaded(QJsonDocument::fromJson(line.sliced(4)).object());
        } else if (job == Job::SaveSettings && line == "SET OK") {
            consumed = true;
            emit operationFinished(true, tr("Settings saved"));
        } else if ((job == Job::ReadSettings || job == Job::SaveSettings) && line.startsWith("ERR ")) {
            consumed = true;
            emit operationFinished(false, tr("ESP32 rejected settings (%1)").arg(QString::fromLatin1(line)));
        }
        if (consumed) {
            serialTimeout_.stop();
            serialJob_ = Job::Idle;
            emit changed();
        }
    }
    if (receive_.size() > 1024) receive_.clear();
    pump();
}

void DeviceLink::pump()
{
    if (networkBusy_ || serialJob_ != Job::Idle) return;
    if (queuedJob_ != Job::Idle && !usbToken_.isEmpty()) {
        const auto job = queuedJob_;
        queuedJob_ = Job::Idle;
        sendSerial(job, std::exchange(queued_, {}));
        return;
    }
    if (pending_.isEmpty()) return;
    if (clock_.elapsed() - snapshotAt_ >= 7000) {
        pending_.clear();
        return;
    }
    if (!usbToken_.isEmpty() && usbToken_ == token_) {
        inFlight_ = std::exchange(pending_, {});
        sendSerial(Job::Send, inFlight_);
    } else if (wifiReady()) {
        wifiData();
    }
}

void DeviceLink::wifiData()
{
    networkBusy_ = true;
    const auto frame = std::exchange(pending_, {});
    auto *reply = network_.post(requestFor(wifi_, "/gsi", 1100), frame);
    connect(reply, &QNetworkReply::finished, this, [this, reply, frame, token = token_] {
        networkBusy_ = false;
        if (token != token_) {
            reply->deleteLater();
            pump();
            return;
        }
        if (reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 200) {
            recordDelivery("Wi-Fi");
        } else {
            wifiSeen_ = -20000;
            nextProbe_ = 0;
            if (pending_.isEmpty()) pending_ = frame;
        }
        reply->deleteLater();
        pump();
        emit changed();
    });
}

void DeviceLink::recordDelivery(const QString &channel)
{
    if (lastChannel_ != channel) qCInfo(deviceLog).noquote() << "ESP32 confirmed GSI via" << channel;
    delivered_ = clock_.elapsed();
    ++deliveredCount_;
    lastChannel_ = channel;
}

void DeviceLink::settings(const QJsonObject &changes, const QByteArray &recoveryKey)
{
    if (queuedJob_ != Job::Idle || serialJob_ == Job::ReadSettings || serialJob_ == Job::SaveSettings ||
        networkBusy_) {
        emit operationFinished(false, tr("ESP32 is busy. Try again in a moment."));
        return;
    }
    const bool write = !changes.isEmpty();
    const auto data = QJsonDocument(changes).toJson(QJsonDocument::Compact);
    if (!usbToken_.isEmpty() && recoveryKey.isEmpty()) {
        queuedJob_ = write ? Job::SaveSettings : Job::ReadSettings;
        queued_ = write ? "@set " + usbToken_ + ' ' + data : "@get " + usbToken_;
        pump();
        return;
    }
    if (!wifiReady() && recoveryKey.isEmpty()) {
        emit operationFinished(false, tr("Connect over USB or join the ESP32 recovery network"));
        return;
    }
    const auto ip = recoveryKey.isEmpty() ? wifi_ : QHostAddress("192.168.4.1");
    const auto key = recoveryKey.isEmpty() ? token_ : recoveryKey;
    const auto request = requestFor(ip, "/api/settings", 2100, key);
    networkBusy_ = true;
    auto *reply = write ? network_.post(request, data) : network_.get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply, write] {
        networkBusy_ = false;
        if (reply->error() != QNetworkReply::NoError) {
            emit operationFinished(false, tr("Could not read or save settings: %1").arg(reply->errorString()));
        } else if (write) {
            emit operationFinished(true, tr("Settings saved"));
        } else {
            emit settingsLoaded(QJsonDocument::fromJson(reply->readAll()).object());
        }
        reply->deleteLater();
        pump();
    });
}

void DeviceLink::uploadFirmware(const QString &file)
{
    if (!wifiReady() || networkBusy_) {
        emit operationFinished(false, tr("Firmware updates require a Wi-Fi connection to your ESP32"));
        return;
    }
    QFile image(file);
    if (!image.open(QIODevice::ReadOnly) || image.size() < 256 || image.size() > 0x1f0000) {
        emit operationFinished(false, tr("Select an ESP32-C3 app image that fits the OTA slot"));
        return;
    }
    const QByteArray binary = image.readAll();
    auto request = requestFor(wifi_, "/api/update", 30000, token_);
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/octet-stream");
    request.setRawHeader("X-Image-SHA256", QCryptographicHash::hash(binary, QCryptographicHash::Sha256).toHex());
    networkBusy_ = true;
    auto *reply = network_.post(request, binary);
    connect(reply, &QNetworkReply::uploadProgress, this, [this](qint64 sent, qint64 size) {
        if (size > 0) emit uploadProgress(int(sent * 100 / size));
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        networkBusy_ = false;
        const bool ok = reply->error() == QNetworkReply::NoError;
        if (ok) {
            wifiSeen_ = -20000;
            nextProbe_ = 0;
        }
        emit operationFinished(ok, ok ? tr("Image accepted. ESP32 is restarting.") :
            tr("Firmware update failed: %1").arg(reply->errorString()));
        reply->deleteLater();
        pump();
    });
}
