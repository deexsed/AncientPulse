#include "gsi_server.h"

#include <QJsonDocument>
#include <QRegularExpression>
#include <QTcpSocket>
#include <QTimer>

namespace {
constexpr qsizetype MaxHeader = 4096;
constexpr qsizetype MaxBody = 256 * 1024;
constexpr qsizetype MaxDevice = 16 * 1024;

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
            const auto packet = snapshotForDevice(incoming.object());
            if (token_.isEmpty() || packet.value("auth").toObject().value("token").toString().toUtf8() != token_) {
                finish("403 Forbidden");
                return;
            }
            const QByteArray wire = QJsonDocument(packet).toJson(QJsonDocument::Compact);
            if (wire.size() > MaxDevice) {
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
