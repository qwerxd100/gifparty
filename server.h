#pragma once
#include "net.h"
#include <QCoreApplication>
#include <QDebug>
#include <QHostAddress>

// [--server] [port] [address]; the address is 127.0.0.1 behind a proxy that adds HTTPS.
inline int runServer(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    QStringList args = app.arguments().mid(1);
    args.removeAll("--server");
    bool ok = true;
    const quint16 port = args.isEmpty() ? Server::DefaultPort : args[0].toUShort(&ok);
    const QHostAddress address = args.size() > 1 ? QHostAddress(args[1]) : QHostAddress(QHostAddress::Any);
    Server s;
    if (!ok || address.isNull() || !s.listen(port, address)) {
        qCritical().noquote() << "Cannot listen:" << (ok && !address.isNull() ? s.error() : "bad port or address");
        return 1;
    }
    qInfo() << "Listening on port" << s.port();
    return app.exec();
}
