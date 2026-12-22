#pragma once
#include <QIcon>
#include <QPainter>
#include <QPixmap>
#include <QString>
#include <QSvgRenderer>

struct Theme {
    QString bg, panel, hover, line, text, dim, accent, onAccent, mint;
};

inline Theme theme(const QString &name) {
    if (name == "daylight")
        return {"#ffffff", "#f6f6f5", "#eaeae8", "#dcdcd9", "#1a1a19", "#686762", "#b04e2c", "#ffffff", "#2b7a43"};
    return {"#0a0a0a", "#141414", "#232323", "#2e2e2e", "#ececea", "#96948e", "#d97757", "#160a05", "#83c08a"};
}

inline QString styleSheet(const Theme &t) {
    QString s = R"(
* { color: @text; font-size: 14px; }
QMainWindow, QDialog, QMenu, QMessageBox, #page { background: @bg; }
QToolTip { background: @panel; color: @text; border: 1px solid @line; }
#sidebar { background: @panel; border-right: 1px solid @line; }
#brand, #prompt, #status, #sign { font-family: "JetBrains Mono", "Cascadia Mono", Consolas, monospace; }
#brand { font-size: 15px; font-weight: 700; }
#status { color: @dim; font-size: 13px; }
#sign { color: @accent; font-size: 18px; font-weight: 700; }
#composer { background: @panel; border: 1px solid @line; border-radius: 12px; }
#composer[active="true"] { border-color: @dim; }
#prompt, #prompt:focus { background: transparent; border: none; padding: 6px 4px; }
#tool { background: transparent; border: 1px solid transparent; color: @dim; padding: 6px 9px; border-radius: 7px; }
#tool:hover { background: @hover; color: @text; }
#tool:focus { border-color: @accent; }
#side { background: transparent; border: none; outline: none; }
#side::item { height: 32px; border: none; padding: 0 8px; }
#side::item:hover, #side::item:selected { background: @hover; color: @text; }
#side::item:first:selected, #side::item:first:hover { border-top-left-radius: 7px; border-bottom-left-radius: 7px; }
#side::item:last:selected, #side::item:last:hover { border-top-right-radius: 7px; border-bottom-right-radius: 7px; }
#heading { font-size: 16px; font-weight: 600; }
#subtitle { font-size: 16px; font-weight: 600; }
#drop { background: @panel; border: 3px dashed @accent; border-radius: 20px; font-size: 26px; font-weight: 800; }
#hint { color: @dim; }
#title { font-size: 22px; font-weight: 700; }
QLineEdit, QSpinBox, QComboBox, QKeySequenceEdit { background: @panel; border: 1px solid @line; border-radius: 8px; padding: 9px 12px; }
QLineEdit:focus, QSpinBox:focus, QComboBox:focus { border-color: @accent; }
QComboBox QAbstractItemView { background: @panel; selection-background-color: @hover; selection-color: @text; }
QCheckBox { spacing: 8px; }
QCheckBox::indicator { width: 18px; height: 18px; border: 1px solid @dim; border-radius: 5px; background: @panel; }
QCheckBox::indicator:checked { background: @accent; border-color: @accent; image: url(:/check.svg); }
QCheckBox:focus { color: @accent; }
QComboBox::drop-down { border: none; width: 26px; }
QComboBox::down-arrow { image: url(:/down.svg); width: 12px; height: 12px; }
QSpinBox::up-button, QSpinBox::down-button { border: none; background: transparent; width: 22px; }
QPushButton, QToolButton { background: @panel; border: 1px solid @line; border-radius: 8px; padding: 9px 14px; }
QPushButton:hover, QToolButton:hover { background: @hover; }
QPushButton:focus, QToolButton:focus { border-color: @accent; }
QPushButton:disabled { color: @dim; }
#play { background: @accent; color: @onAccent; border: 1px solid @accent; font-weight: 700; padding: 6px 34px 6px 14px; }
#play::menu-button { border: none; border-left: 1px solid @onAccent; width: 22px; border-top-right-radius: 8px; border-bottom-right-radius: 8px; }
#play:focus { border-color: @text; }
#play:disabled { background: @hover; color: @dim; border-color: @line; }
#primary { background: @accent; color: @onAccent; border: 1px solid @accent; font-weight: 700; padding: 9px 20px; }
#primary:focus { border-color: @text; }
#quiet { background: transparent; border-color: transparent; color: @dim; padding: 9px 0; text-align: left; }
#quiet:hover, #quiet:focus { color: @accent; }
#chip { border-radius: 15px; padding: 5px 13px; min-height: 18px; }
#chip:checked { background: @text; color: @bg; border-color: @text; font-weight: 600; }
#cards { background: @bg; border: none; outline: none; }
QMenu { border: 1px solid @line; padding: 6px; }
QMenu::item { padding: 7px 22px; border-radius: 6px; }
QMenu::item:selected { background: @hover; }
QMenu::item:disabled { color: @dim; }
QSlider::groove:horizontal { height: 4px; border-radius: 2px; background: @line; }
QSlider::sub-page:horizontal { height: 4px; border-radius: 2px; background: @accent; }
QSlider::handle:horizontal { width: 14px; height: 14px; margin: -5px 0; border-radius: 7px; background: @accent; }
QScrollBar:vertical { background: transparent; width: 10px; }
QScrollBar::handle:vertical { background: @line; border-radius: 5px; min-height: 30px; }
QScrollBar::add-line, QScrollBar::sub-line { height: 0; }
)";
    // Longer names first, so that @onAccent is not cut by a shorter match.
    return s.replace("@onAccent", t.onAccent).replace("@accent", t.accent).replace("@panel", t.panel)
        .replace("@hover", t.hover).replace("@line", t.line).replace("@text", t.text).replace("@mint", t.mint)
        .replace("@dim", t.dim).replace("@bg", t.bg);
}

inline QPixmap drawIcon(const QString &name, const QString &color, int size, bool filled = false) {
    static const QHash<QString, QString> paths{
        {"recent", "<circle cx='12' cy='12' r='9'/><path d='M12 7v5l3 2'/>"},
        {"fav", "<path d='M12 3l2.7 5.8 6.3.8-4.6 4.4 1.2 6.3L12 17.2l-5.6 3.1 1.2-6.3L3 9.6l6.3-.8z'/>"},
        {"sounds", "<path d='M9 18V5l11-2v13'/><circle cx='6' cy='18' r='3'/><circle cx='17' cy='16' r='3'/>"},
        {"folder", "<path d='M3 6h6l2 3h10v10H3z'/>"},
        {"channel", "<circle cx='9' cy='8' r='4'/><path d='M2 20c0-4 3-6 7-6s7 2 7 6M16 4a4 4 0 010 8M19 14c2 1 3 3 3 6'/>"},
        {"here", "<circle cx='12' cy='12' r='2'/><path d='M7.8 16.2a6 6 0 010-8.4M16.2 7.8a6 6 0 010 8.4M5 19A10 10 0 015 5M19 5a10 10 0 010 14'/>"},
        {"search", "<circle cx='11' cy='11' r='7'/><path d='M16 16l5 5'/>"},
        {"random", "<path d='M3 7h4l10 10h4M3 17h4l3-3M14 10l3-3h4M18 4l3 3-3 3M18 14l3 3-3 3'/>"},
        {"pause", "<path d='M8 5v14M16 5v14'/>"},
        {"play", "<path d='M7 5l12 7-12 7z'/>"},
        {"plus", "<path d='M12 5v14M5 12h14'/>"},
        {"file", "<path d='M12 16V4M7 9l5-5 5 5M4 16v4h16v-4'/>"},
        {"settings", "<path d='M4 7h9M17 7h3M4 17h3M11 17h9'/><circle cx='15' cy='7' r='2'/><circle cx='9' cy='17' r='2'/>"},
        {"volume", "<path d='M4 9v6h4l5 4V5L8 9z'/><path d='M16.5 8.5a5 5 0 010 7'/>"},
        {"video", "<rect x='3' y='5' width='18' height='14' rx='2'/><path d='M10 9l5 3-5 3z'/>"},
        {"gif", "<rect x='3' y='4' width='18' height='16' rx='2'/><path d='M3 16l5-5 4 4 3-3 6 5'/>"},
    };
    QSvgRenderer svg(QString("<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 24 24' fill='%3' stroke='%1' "
                             "stroke-width='1.8' stroke-linecap='round' stroke-linejoin='round'>%2</svg>")
                         .arg(color, paths.value(name), filled ? color : "none").toUtf8());
    QPixmap px(size, size);
    px.fill(Qt::transparent);
    QPainter p(&px);
    svg.render(&p);
    return px;
}
