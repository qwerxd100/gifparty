#pragma once
#include <QPointF>
#include <QRectF>
#include <algorithm>
#include <cmath>
#include <numbers>

// How a GIF appears or moves. The numbers travel over the network: add new ones at the end, before Count.
// The server is built without Qt Gui, so nothing from there is included.
struct Effect {
    enum Id { None, Fly, Drop, Pop, Spin, Fade, Shake, Bounce, Hop, Swing, Pulse, Count };

    // At one moment, compared with the GIF standing still.
    struct Pose {
        QPointF shift;              // in pixels
        double scale = 1, angle = 0, opacity = 1;
    };
    static constexpr double EntrySeconds = 0.8;
    static bool lasts(int id) { return id >= Shake; } // the others are over after EntrySeconds

    // `at` is the place of the GIF on a screen of this size, `s` the seconds since it appeared.
    static Pose pose(int id, double s, const QRectF &at, const QSizeF &screen) {
        const double t = std::clamp(s / EntrySeconds, 0.0, 1.0), left = 1 - t, turn = 2 * std::numbers::pi * s;
        Pose p;
        switch (id) {
        case Fly: { // from the nearer side
            const double way = at.center().x() < screen.width() / 2 ? -at.right() : screen.width() - at.left();
            p.shift.setX(way * left * left * left);
            break;
        }
        case Drop: p.shift.setY(-at.bottom() * (1 - landing(t))); break;
        case Pop: p.scale = 1 - left * left * (1 - 2.7 * t); break; // a little too big for a moment
        case Spin:
            p.scale = 1 - left * left * left;
            p.angle = -720 * left * left * left;
            break;
        case Fade: p.opacity = t; break;
        case Shake: p.shift = {std::sin(turn * 9) * at.width() * 0.03, std::sin(turn * 7 + 1) * at.height() * 0.03}; break;
        case Hop: p.shift.setY(-std::abs(std::sin(turn * 0.8)) * at.height() * 0.35); break;
        case Swing: p.angle = std::sin(turn * 0.7) * 14; break;
        case Pulse: p.scale = 1 + 0.12 * std::sin(turn * 1.2); break;
        default: break; // Bounce changes the place itself
        }
        return p;
    }
    // Where a GIF that flies around the screen is by now, from 0 to 1 of the free room each way.
    static QPointF bounce(QPointF from, double s) {
        const auto fold = [](double v) { return 1 - std::abs(1 - std::fmod(v, 2.0)); };
        return {fold(from.x() + s / 5), fold(from.y() + s / 3.7)};
    }
    template <class Painter> static void draw(Painter &p, const Pose &pose, QPointF centre) {
        p.setOpacity(pose.opacity);
        p.translate(centre);
        p.rotate(pose.angle);
        p.scale(pose.scale, pose.scale);
        p.translate(-centre);
    }

private:
    static double landing(double t) { // falls, then two smaller jumps
        if (t < 0.45) return t * t / (0.45 * 0.45);
        if (t < 0.8) return 1 - 0.18 * (1 - std::pow((t - 0.625) / 0.175, 2));
        return 1 - 0.05 * (1 - std::pow((t - 0.9) / 0.1, 2));
    }
};
