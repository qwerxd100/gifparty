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
    const QCommandLineOption playOpt("play", "Play this link in the current channel.", "link");
    const QCommandLineOption clearOpt("clear", "Remove everything from the screen.");
    const QCommandLineOption updateOpt("update", "Install the newest version if there is one.");
    const QCommandLineOption againOpt("again", "Send again what you sent last.");
    const QCommandLineOption lastOpt("remove-last", "Take the newest of yours off your friends' screens.");
    const QCommandLineOption randomOpt("random", "Send a random card from this folder; \"\" is Favourites.", "folder");
    cli.addOptions({playOpt, clearOpt, updateOpt, againOpt, lastOpt, randomOpt});
    cli.process(app);

    // One window per user profile; a second start hands its request over and exits.
    const QString name = "gifparty-" + QCryptographicHash::hash(QSettings().fileName().toUtf8() + QDir::homePath().toUtf8(),
                                                                QCryptographicHash::Sha1).toHex().left(16);
    QLocalSocket running;
    running.connectToServer(name);
    if (running.waitForConnected(300)) {
        running.write(pack({{"play", cli.value(playOpt)}, {"clear", cli.isSet(clearOpt)}, {"update", cli.isSet(updateOpt)},
                            {"again", cli.isSet(againOpt)}, {"last", cli.isSet(lastOpt)}, {"random", cli.isSet(randomOpt)}, {"folder", cli.value(randomOpt)}}).toUtf8() + '\n');
        running.waitForBytesWritten(1000);
        running.disconnectFromServer();
        if (running.state() != QLocalSocket::UnconnectedState) running.waitForDisconnected(1000);
        return 0;
    }
    if (cli.isSet(clearOpt) || cli.isSet(lastOpt)) return 0; // nothing is running, nothing to clear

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
                else if (m["update"].toBool()) {
                    w.updater.installNow = true;
                    w.updater.check(true);
                }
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
    if (cli.isSet(playOpt)) w.playUrl(cli.value(playOpt));
    if (cli.isSet(againOpt)) w.playAgain();
    if (cli.isSet(randomOpt)) w.playRandom(cli.value(randomOpt));
    w.show();
    w.updater.installNow = cli.isSet(updateOpt);
    w.updater.start();
    return app.exec();
}
