# The channel server alone: no window, no video, only Qt Core, Network and WebSockets.
QT = core network websockets
CONFIG += c++20 console
TARGET = gifparty-server
SOURCES = main.cpp
HEADERS = ../effects.h ../net.h ../server.h
