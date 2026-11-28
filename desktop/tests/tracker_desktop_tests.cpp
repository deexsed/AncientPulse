#include "gsi_server.h"
#include "match_history.h"

#include <QCoreApplication>
#include <QEventLoop>
#include <QFile>
#include <QJsonDocument>
#include <QTcpSocket>
#include <QTimer>

namespace {
QByteArray post(quint16 port, const QByteArray &body)
{
    QTcpSocket socket;
    QEventLoop loop;
    QByteArray response;
    QObject::connect(&socket, &QTcpSocket::connected, [&] {
        socket.write("POST /gsi HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Length: " +
            QByteArray::number(body.size()) + "\r\n\r\n");
        socket.write(body);
    });
    QObject::connect(&socket, &QTcpSocket::readyRead, [&] { response += socket.readAll(); });
    QObject::connect(&socket, &QTcpSocket::disconnected, &loop, &QEventLoop::quit);
    QTimer::singleShot(2500, &loop, &QEventLoop::quit);
    socket.connectToHost(QHostAddress::LocalHost, port);
    loop.exec();
    return response;
}
}

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    if (argc != 2) return 1;
    QFile fixture(app.arguments().at(1));
    if (!fixture.open(QIODevice::ReadOnly)) return 2;
    const auto original = QJsonDocument::fromJson(fixture.readAll()).object();
    const auto packet = GsiServer::snapshotForDevice(original);
    if (packet.contains("previously") || packet.value("items") != original.value("items")) return 3;
    QJsonObject observer = original;
    observer.insert("player", QJsonObject{{"activity", "spectating"}});
    if (GsiServer::snapshotForDevice(observer).contains("hero")) return 4;

    GsiServer server;
    server.setToken("GSIstatExampleToken");
    if (!server.listen(0)) return 5;
    int received = 0;
    QObject::connect(&server, &GsiServer::snapshotReceived, [&](const QJsonObject &snapshot) {
        if (snapshot == packet) ++received;
    });
    if (!post(server.serverPort(), "{}").startsWith("HTTP/1.1 403") || received) return 6;
    if (!post(server.serverPort(), QJsonDocument(original).toJson()).startsWith("HTTP/1.1 200") || received != 1) return 7;

    MatchHistory history(":memory:");
    if (!history.isOpen()) return 8;
    history.accept(packet, 100);
    if (history.matches().size() != 1 || !history.events("8400526601").isEmpty()) return 9;
    QJsonObject next = packet;
    auto items = packet.value("items").toObject();
    const auto first = items.value("slot0"), second = items.value("slot1");
    items.insert("slot0", second);
    items.insert("slot1", first);
    next.insert("items", items);
    history.accept(next, 750);
    if (!history.events("8400526601").isEmpty()) return 10;
    items.insert("slot4", QJsonObject{{"name", "item_magic_wand"}});
    next.insert("items", items);
    history.accept(next, 1400);
    const auto events = history.events("8400526601");
    if (events.size() != 1 || events.first().detail != "magic_wand") return 11;
    return 0;
}
