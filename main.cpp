#include "server.h"
#include "window.h"
#include <QCommandLineParser>
#include <QLocalServer>
#include <QLocalSocket>

int main(int argc, char **argv) {
    if (argc > 1 && qstrcmp(argv[1], "--server") == 0) return runServer(argc, argv);

    // A file that looks like a video to Qt can be a playlist to FFmpeg; this stops it from opening
    // local files or network addresses. Must be set before the first QMediaPlayer.
    qputenv("QT_FFMPEG_PROTOCOL_WHITELIST", "data");
#ifdef Q_OS_LINUX
    // GNOME has no layer-shell; through XWayland the overlay can at least stay on top.
    if (qgetenv("XDG_CURRENT_DESKTOP").contains("GNOME") && !qEnvironmentVariableIsSet("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "xcb;wayland");
#endif
    QCoreApplication::setOrganizationName("gifparty");
    QCoreApplication::setApplicationName("gifparty");
    QGuiApplication::setDesktopFileName("gifparty");
    QApplication app(argc, argv);
    app.setApplicationVersion(GIFPARTY_VERSION);
    app.setStyle("Fusion"); // the style sheet looks the same everywhere
    app.setQuitOnLastWindowClosed(false);

    setLanguage(QSettings().value("language").toString());

    QCommandLineParser cli;
    cli.addHelpOption();
    cli.addVersionOption();
    cli.addOptions({{"play", "Play this link in the current channel.", "link"},
                    {"clear", "Remove everything from the screen."},
                    {"update", "Install the newest version if there is one."},
                    {"again", "Send again what you sent last."},
                    {"remove-last", "Take the newest of yours off your friends' screens."},
                    {"random", "Send a random card from this folder; \"\" is Favourites.", "folder"}});
    cli.process(app);

    // One window per user profile; a second start hands its request over and exits.
    const QString name = "gifparty-" + QCryptographicHash::hash(QSettings().fileName().toUtf8() + QDir::homePath().toUtf8(),
                                                                QCryptographicHash::Sha1).toHex().left(16);
    QLocalSocket running;
    running.connectToServer(name);
    if (running.waitForConnected(300)) {
        running.write(pack({{"play", cli.value("play")}, {"clear", cli.isSet("clear")}, {"update", cli.isSet("update")},
                            {"again", cli.isSet("again")}, {"last", cli.isSet("remove-last")}, {"random", cli.isSet("random")}, {"folder", cli.value("random")}}).toUtf8() + '\n');
        running.waitForBytesWritten(1000);
        running.disconnectFromServer();
        if (running.state() != QLocalSocket::UnconnectedState) running.waitForDisconnected(1000);
        return 0;
    }
    if (cli.isSet("clear") || cli.isSet("remove-last")) return 0; // nothing is running, nothing to clear

    MainWindow w;
    QLocalServer second;
    second.setSocketOptions(QLocalServer::UserAccessOption);
    QLocalServer::removeServer(name); // left over from a crash
    second.listen(name);
    QObject::connect(&second, &QLocalServer::newConnection, &w, [&] {
        while (auto *s = second.nextPendingConnection()) {
            QObject::connect(s, &QLocalSocket::disconnected, s, &QObject::deleteLater);
            const auto read = [s, &w] {
                if (!s->canReadLine()) return;
                const auto m = unpack(QString::fromUtf8(s->readLine()));
                if (m["clear"].toBool()) w.clearScreen();
                else if (m["update"].toBool()) w.updater.check(true, true);
                else if (m["again"].toBool()) w.playAgain();
                else if (m["last"].toBool()) w.removeLast();
                else if (m["random"].toBool()) w.playRandom(m["folder"].toString());
                else if (const QString url = m["play"].toString(); !url.isEmpty()) w.playUrl(url);
                else w.bringUp();
            };
            QObject::connect(s, &QLocalSocket::readyRead, &w, read);
            read();
        }
    });
    if (cli.isSet("play")) w.playUrl(cli.value("play"));
    if (cli.isSet("again")) w.playAgain();
    if (cli.isSet("random")) w.playRandom(cli.value("random"));
    w.show();
    w.updater.start(cli.isSet("update"));
    return app.exec();
}
