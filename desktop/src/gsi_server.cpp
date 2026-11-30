#include "gsi_server.h"

#include <QJsonDocument>
#include <QMap>
#include <QRegularExpression>
#include <QTcpSocket>
#include <QTimer>

namespace {
constexpr qsizetype MaxHeader = 4096;
constexpr qsizetype MaxBody = 256 * 1024;
constexpr qsizetype MaxDevice = 16 * 1024;
constexpr qsizetype ObjectiveEventLimit = 16;

QByteArray encodeDevicePacket(QJsonObject &snapshot)
{
    auto wire = QJsonDocument(snapshot).toJson(QJsonDocument::Compact);
    if (wire.size() > MaxDevice && snapshot.contains("events")) {
        snapshot.remove("events");
        wire = QJsonDocument(snapshot).toJson(QJsonDocument::Compact);
    }
    return wire.size() <= MaxDevice ? wire : QByteArray();
}

QJsonArray objectiveEvents(const QJsonArray &events)
{
    QMap<QPair<int, QString>, QJsonObject> ordered;
    for (const auto entry : events) {
        const auto event = entry.toObject();
        const double seconds = event.value("game_time").toDouble(-1);
        if (!(seconds >= 0 && seconds <= 999999)) continue;
        auto type = event.value("event_type").toString();
        if (type == "generic_event") {
            const auto fields = QJsonDocument::fromJson(event.value("data").toString().toUtf8()).object();
            if (fields.value("type").toString() == "CHAT_MESSAGE_MINIBOSS_KILL") type = "tormentor_killed";
        }
        if (type != "roshan_killed" && type != "aegis_picked_up" && type != "aegis_denied" &&
            type != "tormentor_killed") continue;
        const int time = int(seconds);
        ordered.insert({time, type}, {{"event_type", type}, {"game_time", time}});
    }
    QJsonArray result;
    qsizetype skip = ordered.size() - ObjectiveEventLimit;
    for (auto it = ordered.cbegin(); it != ordered.cend(); ++it) {
        if (skip-- > 0) continue;
        result.append(it.value());
    }
    return result;
}

void reply(QTcpSocket *socket, const QByteArray &status)
{
    socket->write("HTTP/1.1 " + status + "\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
    socket->disconnectFromHost();
}
}

GsiServer::GsiServer(QObject *parent) : QObject(parent)
{
    connect(&server_, &QTcpServer::newConnection, this, &GsiServer::acceptConnections);
    server_.setMaxPendingConnections(8);
}

bool GsiServer::listen(quint16 port)
{
    return server_.listen(QHostAddress::LocalHost, port);
}

quint16 GsiServer::serverPort() const { return server_.serverPort(); }
void GsiServer::setToken(QByteArray token) { token_ = std::move(token); }

QJsonObject GsiServer::snapshotForDevice(const QJsonObject &full)
{
    QJsonObject snapshot;
    for (const auto &key : {QStringLiteral("auth"), QStringLiteral("map"), QStringLiteral("player"),
                           QStringLiteral("hero"), QStringLiteral("abilities"), QStringLiteral("items")}) {
        if (full.contains(key)) {
            snapshot.insert(key, full.value(key));
        }
    }
    auto player = snapshot.value("player").toObject();
    if (player.value("activity").toString() == "spectating" || player.value("team2").isObject() ||
        player.value("team3").isObject()) {
        return {{"auth", snapshot.value("auth")}, {"map", snapshot.value("map")},
                {"player", QJsonObject{{"activity", "spectating"}}}};
    }
    if (player.contains("net_worth_estimate")) {
        player.remove("net_worth_estimate");
        snapshot.insert("player", player);
    }
    const auto events = objectiveEvents(full.value("events").toArray());
    if (!events.isEmpty()) snapshot.insert("events", events);
    return snapshot;
}

QByteArray GsiServer::withNetWorthEstimate(const QJsonObject &snapshot, const QByteArray &packet, int gold)
{
    if (gold < 0) return packet;
    auto player = snapshot.value("player").toObject();
    if (player.isEmpty() || player.value("activity").toString() == "spectating" ||
        player.value("net_worth").toInt(-1) >= 0) return packet;

    auto enriched = snapshot;
    player.insert("net_worth_estimate", gold);
    enriched.insert("player", player);
    const auto wire = QJsonDocument(enriched).toJson(QJsonDocument::Compact);
    return wire.size() <= MaxDevice ? wire : packet;
}

QByteArray GsiServer::forDevice(const QJsonObject &snapshot, const QByteArray &packet,
                              const QByteArray &deviceToken, int estimatedGold)
{
    if (deviceToken.isEmpty()) return {};
    const auto token = QString::fromLatin1(deviceToken);
    if (snapshot.value("auth").toObject().value("token").toString() == token) {
        return withNetWorthEstimate(snapshot, packet, estimatedGold);
    }

    auto outgoing = snapshot;
    outgoing.insert("auth", QJsonObject{{"token", token}});
    const auto frame = encodeDevicePacket(outgoing);
    return frame.isEmpty() ? frame : withNetWorthEstimate(outgoing, frame, estimatedGold);
}

void GsiServer::acceptConnections()
{
    while (auto *socket = server_.nextPendingConnection()) {
        const auto peers = server_.findChildren<QTcpSocket *>(QString(), Qt::FindDirectChildrenOnly);
        if (peers.size() > 12) {
            socket->abort();
            socket->deleteLater();
            continue;
        }
        socket->setReadBufferSize(MaxHeader + MaxBody + 1);
        connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
        QTimer::singleShot(4500, socket, [socket] { socket->abort(); });
        auto consume = [this, socket, buffer = QByteArray(), done = false]() mutable {
            if (done) return;
            auto finish = [&](const QByteArray &status) {
                done = true;
                reply(socket, status);
            };
            buffer += socket->readAll();
            const qsizetype end = buffer.indexOf("\r\n\r\n");
            if (end < 0 && buffer.size() <= MaxHeader) return;
            if (end < 0 || end > MaxHeader) {
                finish("431 Request Header Fields Too Large");
                return;
            }
            const auto lines = buffer.first(end).split('\n');
            const auto target = lines[0].trimmed().split(' ');
            if (target.size() != 3 || target[0] != "POST" || target[1] != "/gsi") {
                finish("404 Not Found");
                return;
            }
            qsizetype length = -1;
            for (const auto &line : lines.sliced(1)) {
                const auto separator = line.indexOf(':');
                if (separator <= 0) {
                    finish("400 Bad Request");
                    return;
                }
                const auto name = line.first(separator).trimmed().toLower();
                if (name == "transfer-encoding") {
                    finish("400 Bad Request");
                    return;
                }
                if (name == "content-length") {
                    bool converted = false;
                    const auto size = line.sliced(separator + 1).trimmed().toLongLong(&converted);
                    if (length != -1 || !converted || size <= 0) {
                        finish("400 Bad Request");
                        return;
                    }
                    if (size > MaxBody) {
                        finish("413 Content Too Large");
                        return;
                    }
                    length = size;
                }
            }
            if (length <= 0) {
                finish("411 Length Required");
                return;
            }
            if (buffer.size() < end + 4 + length) return;
            const auto incoming = QJsonDocument::fromJson(buffer.sliced(end + 4, length));
            if (!incoming.isObject()) {
                finish("400 Bad Request");
                return;
            }
            auto packet = snapshotForDevice(incoming.object());
            if (token_.isEmpty() || packet.value("auth").toObject().value("token").toString().toUtf8() != token_) {
                finish("403 Forbidden");
                return;
            }
            const auto id = packet.value("map").toObject().value("matchid");
            const auto match = id.isString() ? id.toString().toUtf8() : QByteArray::number(id.toInteger());
            if (!match.isEmpty() && match != "0" &&
                packet.value("player").toObject().value("activity").toString() != "spectating") {
                if (match != objectiveMatch_) {
                    objectiveMatch_ = match;
                    objectiveEvents_ = {};
                }
                const auto received = packet.value("events").toArray();
                if (!received.isEmpty()) {
                    auto merged = objectiveEvents_;
                    for (const auto event : received) merged.append(event);
                    objectiveEvents_ = objectiveEvents(merged);
                }
                if (!objectiveEvents_.isEmpty()) packet.insert("events", objectiveEvents_);
            }
            const auto wire = encodeDevicePacket(packet);
            if (wire.isEmpty()) {
                finish("413 Content Too Large");
                return;
            }
            finish("200 OK");
            emit snapshotReceived(packet, wire);
        };
        connect(socket, &QTcpSocket::readyRead, this, consume);
        if (socket->bytesAvailable()) {
            QMetaObject::invokeMethod(socket, &QTcpSocket::readyRead, Qt::QueuedConnection);
        }
    }
}
