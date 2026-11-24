QT += core gui qml quick quickcontrols2

CONFIG += c++17 release
TARGET = stash
TEMPLATE = app

HEADERS += \
    src/disks.h \
    src/backend.h \
    src/cli.h \
    src/job.h \
    src/theme.h \
    src/translator.h

SOURCES += \
    src/main.cpp \
    src/backend.cpp \
    src/cli.cpp \
    src/disks.cpp \
    src/job.cpp \
    src/theme.cpp \
    src/translator.cpp

RESOURCES += src/resources.qrc
