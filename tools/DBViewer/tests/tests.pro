QT += sql widgets
CONFIG += c++17 release console
CONFIG -= debug
TARGET = viewer_test
SOURCES += test.cpp ../database.cpp ../viewer.cpp
HEADERS += ../database.h ../viewer.h
