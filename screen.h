#pragma once
#include <QBuffer>
#include <QGuiApplication>
#include <QImageReader>
#include <QMediaCaptureSession>
#include <QObject>
#include <QPixmap>
#include <QPointer>
#include <QScreen>
#include <QScreenCapture>
#include <QTimer>
#include <QVideoFrame>
#include <QVideoSink>
#include <functional>
#include <memory>

// Small pictures of this computer's screen, twice a second, for the friend who is placing a GIF on it.
class ScreenSource : public QObject {
public:
    static constexpr int GapMs = 500, Side = 480;
    std::function<void(const QByteArray &jpeg)> onPicture; // only while wanted
    std::function<void()> onRefused;                       // Wayland: the person or the system said no

    // Wayland gives the picture only after its own dialog, so there it is opened once and kept.
    static bool asksFirst() { return QGuiApplication::platformName().startsWith("wayland"); }

    ScreenSource() {
        timer.setInterval(GapMs);
        connect(&timer, &QTimer::timeout, this, [this] {
            if (live) give(live->sink.videoFrame().toImage()); // the newest one: a still screen sends no more
            else if (scr) give(scr->grabWindow(0).toImage());
        });
    }
    void open(QScreen *screen) {
        scr = screen;
        if (!asksFirst()) return;
        live = std::make_unique<Live>();
        live->session.setScreenCapture(&live->capture);
        live->session.setVideoSink(&live->sink);
        connect(&live->capture, &QScreenCapture::errorOccurred, this, [this] {
            QTimer::singleShot(0, this, [this] { close(); if (onRefused) onRefused(); }); // later: it is still reporting
        });
        live->capture.setScreen(screen);
        live->capture.start();
    }
    void close() {
        want(false);
        live.reset();
        scr = nullptr;
    }
    void want(bool on) { on ? timer.start() : timer.stop(); }

    // From the network, so it is measured before it is unpacked.
    static QImage read(const QByteArray &jpeg) {
        QBuffer b;
        b.setData(jpeg);
        b.open(QIODevice::ReadOnly);
        QImageReader r(&b, "jpg");
        const QSize s = r.size();
        return s.isEmpty() || s.width() > 2 * Side || s.height() > 2 * Side ? QImage() : r.read();
    }

private:
    struct Live { QScreenCapture capture; QVideoSink sink; QMediaCaptureSession session; };

    void give(const QImage &img) {
        if (img.isNull() || !onPicture) return;
        QByteArray jpeg;
        QBuffer b(&jpeg);
        b.open(QIODevice::WriteOnly);
        if (img.scaled(Side, Side, Qt::KeepAspectRatio, Qt::SmoothTransformation).convertToFormat(QImage::Format_RGB32).save(&b, "JPG", 55)) onPicture(jpeg);
    }

    QPointer<QScreen> scr;
    QTimer timer;
    std::unique_ptr<Live> live;
};
