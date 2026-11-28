#include "tracker_session.h"

#include <QApplication>
#include <QDir>
#include <QLockFile>
#include <QMessageBox>
#include <QMenu>
#include <QQmlApplicationEngine>
#include <QStyle>
#include <QSystemTrayIcon>
#include <QWindow>
#include <QStandardPaths>

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    app.setOrganizationName("GSIstat");
    app.setApplicationName("GSIstat Tracker");
    const auto directory = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    if (directory.isEmpty() || !QDir().mkpath(directory)) {
        QMessageBox::critical(nullptr, "GSIstat Tracker", QObject::tr("Не удалось создать папку данных приложения."));
        return 1;
    }
    QLockFile lock(QDir(directory).filePath("tracker.lock"));
    lock.setStaleLockTime(0);
    if (!lock.tryLock()) {
        QMessageBox::information(nullptr, "GSIstat Tracker", QObject::tr("Приложение уже запущено или папка данных недоступна."));
        return 1;
    }
    const bool trayAvailable = QSystemTrayIcon::isSystemTrayAvailable();
    app.setQuitOnLastWindowClosed(!trayAvailable);
    TrackerSession session(directory);
    QQmlApplicationEngine engine;
    engine.setInitialProperties({{"session", QVariant::fromValue(&session)},
        {"canHide", trayAvailable}, {"visible", !trayAvailable || !app.arguments().contains("--tray")}});
    engine.loadFromModule("GSIstat.Tracker", "Main");
    if (engine.rootObjects().isEmpty()) return 1;
    auto *window = qobject_cast<QWindow *>(engine.rootObjects().first());
    if (!window) return 1;
    QMenu menu;
    const auto icon = app.style()->standardIcon(QStyle::SP_ComputerIcon);
    app.setWindowIcon(icon);
    QSystemTrayIcon tray(icon);
    tray.setContextMenu(&menu);
    tray.setToolTip(app.applicationName());
    const auto open = [window] { window->showNormal(); window->raise(); window->requestActivate(); };
    menu.addAction(QObject::tr("Открыть"), &app, open);
    menu.addAction(QObject::tr("Выйти"), &app, &QApplication::quit);
    QObject::connect(&tray, &QSystemTrayIcon::activated, &app, [open](auto reason) {
        if (reason == QSystemTrayIcon::Trigger || reason == QSystemTrayIcon::DoubleClick) open();
    });
    if (trayAvailable) tray.show();
    return app.exec();
}
