#pragma once
#include "lang.h"
#include "net.h"
#include "signature.h"
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QProcess>
#include <QRegularExpression>
#include <QSysInfo>
#include <QTemporaryDir>
#include <QTimer>
#include <QVersionNumber>
#include <cstdio>
#include <functional>

// Looks for a newer release on GitHub and, when asked, puts it in place of this program and starts it.
class Updater : public QObject {
public:
    std::function<void()> onChange;               // found or progress
    std::function<void(const QString &)> onSay;   // for the status line
    QString version;                              // the newer one; empty: none known
    int percent = -1;                             // of the download; -1: not downloading

    void start(bool installNow) {
        connect(&timer, &QTimer::timeout, this, [this] { check(false); });
        timer.start(6 * 3600 * 1000);
        QTimer::singleShot(installNow ? 0 : 4000, this, [=, this] { check(installNow, installNow); });
    }
    void check(bool loud, bool installNow = false) { // installNow, from --update: do not wait for the button
        if (percent >= 0) return;
        auto *r = get(QUrl(qEnvironmentVariable("GIFPARTY_UPDATE_URL", "https://api.github.com/repos/qwerxd100/gifparty/releases/latest")));
        connect(r, &QNetworkReply::finished, this, [=, this] {
            r->deleteLater();
            const auto o = QJsonDocument::fromJson(r->readAll()).object();
            const auto found = QVersionNumber::fromString(o["tag_name"].toString().mid(1));
            if (r->error() || found.isNull()) {
                if (loud) onSay(T("Не удалось проверить обновления", "Could not check for updates", "Не вдалося перевірити оновлення"));
                return;
            }
            if (found <= QVersionNumber::fromString(QCoreApplication::applicationVersion())) {
                if (loud) onSay(T("У тебя последняя версия", "You have the latest version", "У тебе остання версія"));
                return;
            }
            version = found.toString();
            file.clear();
            for (const auto &v : o["assets"].toArray()) {
                const auto a = v.toObject();
                if (a["name"].toString() != fileName()) continue;
                file = QUrl(a["browser_download_url"].toString());
                digest = a["digest"].toString();
            }
            // The author signs each file, so a stolen GitHub account is not enough to send everyone a program.
            const QString signature = QRegularExpression("<!-- " + QRegularExpression::escape(fileName()) + " ([\\w+/=]+) -->").match(o["body"].toString()).captured(1);
            static const QByteArray key = QByteArray::fromBase64(qEnvironmentVariable("GIFPARTY_UPDATE_KEY", Signature::ReleaseKey).toLatin1()); // local testing
            if (inPlace() && !file.isEmpty() && !Signature::genuine((o["tag_name"].toString() + ' ' + fileName() + ' ' + digest).toUtf8(), QByteArray::fromBase64(signature.toLatin1()), key)) {
                version.clear();
                onChange();
                if (loud) onSay(T("Новая версия не подписана автором, не ставлю", "The new version is not signed by the author, not installing it", "Нова версія не підписана автором, не встановлюю"));
                return;
            }
            onChange();
            if (installNow) install();
        });
    }
    void install() {
        if (version.isEmpty() || percent >= 0) return;
        if (!inPlace() || !urlAllowed(file) || !digest.startsWith("sha256:")) { // unpacked from the zip, or owned by the system's package manager
            QDesktopServices::openUrl(QUrl("https://github.com/qwerxd100/gifparty/releases/latest"));
            return;
        }
        percent = 0;
        onChange();
        auto *r = get(file);
        connect(r, &QNetworkReply::downloadProgress, this, [this](qint64 got, qint64 all) {
            if (const int now = all > 0 ? int(got * 100 / all) : 0; now != percent) percent = now, onChange();
        });
        connect(r, &QNetworkReply::finished, this, [=, this] {
            r->deleteLater();
            const QByteArray bytes = r->readAll();
            const QString sum = "sha256:" + QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex();
            const bool ok = !r->error() && sum == digest && replace(bytes);
            percent = -1;
            onChange();
            if (ok) QCoreApplication::exit(); // quit() asks the window, which would rather stay in the tray
            else onSay(T("Обновление не установилось, программа осталась прежней", "The update was not installed, the program is unchanged", "Оновлення не встановилося, програма лишилася попередньою"));
        });
    }

private:
#ifdef Q_OS_WIN
    static QString fileName() { return "gifparty-setup.exe"; }
    static bool inPlace() { return QFile::exists(QCoreApplication::applicationDirPath() + "/unins000.exe"); }
    static bool replace(const QByteArray &setup) {
        const QDir dir(QDir::tempPath() + "/gifparty-update"); // stays: the installer runs from there after this program is gone
        QFile f(dir.filePath(fileName()));
        if (!dir.mkpath(".") || !f.open(QIODevice::WriteOnly) || f.write(setup) != setup.size()) return false;
        f.close();
        return QProcess::startDetached(f.fileName(), {"/SILENT", "/SP-", "/SUPPRESSMSGBOXES", "/NORESTART", "/UPDATE=1"});
    }
#else
    static QString fileName() { return "gifparty-linux-" + QSysInfo::currentCpuArchitecture() + ".tar.gz"; }
    static bool inPlace() { return QFileInfo(QCoreApplication::applicationDirPath()).isWritable(); }
    bool replace(const QByteArray &tar) const {
        const QString here = QCoreApplication::applicationFilePath(), fresh = here + ".new";
        QTemporaryDir dir;
        QFile f(dir.filePath("a.tar.gz"));
        if (!f.open(QIODevice::WriteOnly) || f.write(tar) != tar.size()) return false;
        f.close();
        if (QProcess::execute("tar", {"-xzf", f.fileName(), "-C", dir.path(), "usr/bin/gifparty"})) return false;
        QFile::remove(fresh);
        if (!QFile::copy(dir.filePath("usr/bin/gifparty"), fresh)) return false;
        // It was built on Arch: make sure it starts with this system's libraries before it takes our place.
        QProcess trial;
        auto env = QProcessEnvironment::systemEnvironment();
        env.insert("QT_QPA_PLATFORM", "offscreen");
        trial.setProcessEnvironment(env);
        trial.start(fresh, {"--version"});
        if (!trial.waitForFinished(8000) || trial.exitStatus() != QProcess::NormalExit || trial.exitCode() || !trial.readAllStandardOutput().contains(version.toUtf8())
            || std::rename(QFile::encodeName(fresh).constData(), QFile::encodeName(here).constData())) {
            trial.kill();
            QFile::remove(fresh);
            return false;
        }
        return QProcess::startDetached("sh", {"-c", "sleep 2; exec \"$0\"", here}); // after this copy has let go of its place
    }
#endif
    QNetworkReply *get(const QUrl &url) {
        QNetworkRequest q(url);
        q.setHeader(QNetworkRequest::UserAgentHeader, "gifparty");
        q.setTransferTimeout(30000); // of silence
        return net.get(q);
    }

    QNetworkAccessManager net;
    QTimer timer;
    QUrl file;
    QString digest;
};
