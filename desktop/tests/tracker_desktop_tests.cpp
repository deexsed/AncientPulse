#include "gsi_server.h"
#include "icon_atlas.h"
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
    if (argc != 3) return 1;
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
    if (events.size() != 1 || events.first().detail != "magic_wand" ||
        history.firstObserved("magic_wand") != 1275 || history.liveEvents().size() != 1) return 11;

    auto demoMap = next.value("map").toObject();
    demoMap.insert("matchid", "0");
    next.insert("map", demoMap);
    history.accept(next, 2000);
    if (history.matches().size() != 1 || !history.liveEvents().isEmpty()) return 12;
    auto player = next.value("player").toObject();
    player.insert("kills", 8);
    next.insert("player", player);
    history.accept(next, 2600);
    if (history.liveEvents().size() != 1 || history.liveEvents().first().kind != "kills" || history.matches().size() != 1) return 13;
    auto hero = next.value("hero").toObject();
    hero.insert("health", 180);
    next.insert("hero", hero);
    items = next.value("items").toObject();
    items.insert("slot0", QJsonObject{{"name", "item_black_king_bar"}, {"cooldown", 7}});
    next.insert("items", items);
    history.accept(next, 3100);
    if (history.liveEvents().size() != 3 || history.liveEvents().at(1).kind != "low_hp") return 16;
    items.insert("slot0", QJsonObject{{"name", "item_black_king_bar"}, {"cooldown", 0}});
    next.insert("items", items);
    history.accept(next, 3600);
    history.accept(next, 4100);
    if (history.liveEvents().size() != 4 || history.liveEvents().first().kind != "item_ready") return 17;

    QFile atlasFile(app.arguments().at(2));
    if (!atlasFile.open(QIODevice::ReadOnly)) return 14;
    const QByteArray atlas = atlasFile.readAll();
    const auto *data = reinterpret_cast<const uint8_t *>(atlas.constData());
    icon_t icon{};
    if (!icon_atlas_find(data, size_t(atlas.size()), icon_id("npc_dota_hero_axe"), &icon) ||
        icon.width != 64 || icon.height != 48 || !icon.title_length ||
        icon_atlas_find(data, 24, icon_id("npc_dota_hero_axe"), &icon) ||
        !icon_atlas_find(data, size_t(atlas.size()), icon_id("item_blink"), &icon)) return 15;
    return 0;
}
