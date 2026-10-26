QT += core network
QT -= gui

CONFIG += c++17 console
CONFIG -= app_bundle

TARGET = nettest
TEMPLATE = app

SOURCES += main.cpp

win32: LIBS += -lws2_32 -liphlpapi
