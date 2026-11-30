#include "atlas_images.h"
#include "profile_settings.h"
#include "steam_config.h"
#include "tracker_session.h"

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFontDatabase>
#include <QIcon>
#include <QLockFile>
#include <QMessageBox>
#include <QMenu>
#include <QLocale>
#include <QQmlApplicationEngine>
#include <QQuickWindow>
#include <QSettings>
#include <QStyleHints>
#include <QSystemTrayIcon>
#include <QWindow>
#include <QStandardPaths>

namespace {
constexpr auto productName = "Ancient Pulse";

#ifdef Q_OS_WIN
int removeProfile()
{
    const auto directory = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    if (directory.isEmpty()) return 1;
    const QFileInfo profileInfo(directory);
    if (profileInfo.isSymLink() || profileInfo.isJunction() || !QDir().mkpath(directory)) return 1;

    const QDir profile(directory);
    QLockFile lock(profile.filePath("tracker.lock"));
    lock.setStaleLockTime(0);
    if (!lock.tryLock() || !SteamConfig::removeInstalled()) return 1;

    QSettings startup("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run",
                      QSettings::NativeFormat);
    startup.remove("AncientPulse");
    startup.sync();
    if (startup.status() != QSettings::NoError) return 1;

    for (const auto &entry : profile.entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot |
                                                   QDir::Hidden | QDir::System)) {
        if (entry.fileName() == "tracker.lock") continue;
        const bool removed = entry.isDir() && !entry.isSymLink() && !entry.isJunction()
            ? QDir(entry.absoluteFilePath()).removeRecursively() : QFile::remove(entry.absoluteFilePath());
        if (!removed) return 1;
    }
    lock.unlock();
    return QDir().rmdir(directory) ? 0 : 1;
}
#endif
}

int main(int argc, char *argv[])
{
#ifdef Q_OS_WIN
    if (argc == 2 && QByteArrayView(argv[1]) == "--installer-check") return 0;
    if (argc == 3 && QByteArrayView(argv[1]) == "--uninstall-cleanup") {
        QCoreApplication app(argc, argv);
        app.setApplicationName(productName);
        // Qt IFW also undoes operations when installation is rolled back.
        if (!QFileInfo(app.arguments().at(2)).isFile()) return 0;
        return removeProfile();
    }
#endif
    QApplication app(argc, argv);
    QLocale::setDefault(QLocale(QLocale::English, QLocale::UnitedStates));
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
    app.styleHints()->setColorScheme(Qt::ColorScheme::Dark);
#endif
    app.setApplicationName(productName);
    app.setApplicationDisplayName(productName);
    const int fontId = QFontDatabase::addApplicationFont(":/assets/gsistat-controls.ttf");
    const auto families = QFontDatabase::applicationFontFamilies(fontId);
    if (families.isEmpty()) qWarning("Could not load the pixel control font");
    QFont controls = families.isEmpty() ? app.font() : QFont(families.first());
    controls.setPixelSize(15);
    controls.setHintingPreference(QFont::PreferFullHinting);
    controls.setStyleStrategy(QFont::NoAntialias);
    app.setFont(controls);
    QQuickWindow::setTextRenderType(QQuickWindow::NativeTextRendering);
    const QIcon icon(":/assets/tracker.ico");
    app.setWindowIcon(icon);
    const auto directory = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    if (directory.isEmpty() || !QDir().mkpath(directory)) {
        QMessageBox::critical(nullptr, productName, QObject::tr("Could not create the application data folder."));
        return 1;
    }
    QLockFile lock(QDir(directory).filePath("tracker.lock"));
    lock.setStaleLockTime(0);
    if (!lock.tryLock()) {
        QMessageBox::information(nullptr, productName, QObject::tr("Tracker is already running or its data folder is unavailable."));
        return 1;
    }
    const bool trayAvailable = QSystemTrayIcon::isSystemTrayAvailable();
    app.setQuitOnLastWindowClosed(!trayAvailable);
    TrackerSession session(directory);
    QQmlApplicationEngine engine;
    engine.addImageProvider("atlas", new AtlasImages);
    engine.setInitialProperties({{"session", QVariant::fromValue(&session)},
        {"canHide", trayAvailable}, {"font", controls},
        {"visible", !trayAvailable || !app.arguments().contains("--tray")}});
    engine.loadFromModule("AncientPulse", "Main");
    if (engine.rootObjects().isEmpty()) return 1;
    auto *window = qobject_cast<QWindow *>(engine.rootObjects().first());
    if (!window) return 1;
    QMenu menu;
    menu.setFont(controls);
    QSystemTrayIcon tray(icon);
    tray.setContextMenu(&menu);
    tray.setToolTip(app.applicationDisplayName());
    const auto open = [window] { window->showNormal(); window->raise(); window->requestActivate(); };
    menu.addAction(QObject::tr("Open"), &app, open);
    menu.addAction(QObject::tr("Quit"), &app, &QApplication::quit);
    QObject::connect(&tray, &QSystemTrayIcon::activated, &app, [open](auto reason) {
        if (reason == QSystemTrayIcon::Trigger || reason == QSystemTrayIcon::DoubleClick) open();
    });
    if (trayAvailable) tray.show();
    return app.exec();
}
