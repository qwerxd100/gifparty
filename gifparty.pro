QT += widgets network websockets multimedia svg
VERSION = 1.7.3
DEFINES += GIFPARTY_VERSION=\\\"$$VERSION\\\"
CONFIG += c++20
TARGET = gifparty
SOURCES = main.cpp
HEADERS = effects.h fetch.h hotkeys.h lang.h library.h net.h overlay.h screen.h server.h signature.h theme.h update.h widgets.h window.h
RESOURCES = gifparty.qrc

linux {
    # .so.6: some distros still ship the Qt 5 build under the same header path
    exists($$[QT_INSTALL_LIBS]/libLayerShellQtInterface.so.6) {
        DEFINES += HAVE_LAYER_SHELL
        LIBS += -lLayerShellQtInterface
    } else {
        warning("layer-shell-qt not found: the overlay will not stay on top on Wayland")
    }
}
win32 {
    RC_ICONS = gifparty.ico
    LIBS += -luser32
}

unix {
    isEmpty(PREFIX): PREFIX = /usr/local
    target.path = $$PREFIX/bin
    desktop.files = gifparty.desktop
    desktop.path = $$PREFIX/share/applications
    icon.files = gifparty.svg
    icon.path = $$PREFIX/share/icons/hicolor/scalable/apps
    INSTALLS += target desktop icon
}
