QT = core gui widgets network websockets multimedia svg
CONFIG += c++20 console
TARGET = uitest
SOURCES = ui.cpp
HEADERS = ../window.h
RESOURCES = ../gifparty.qrc
win32: LIBS += -luser32
