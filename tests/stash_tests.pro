QT += core gui quick quickcontrols2 testlib
CONFIG += c++17 testcase
TARGET = stash_tests
TEMPLATE = app

INCLUDEPATH += ../src

HEADERS += ../src/backend.h ../src/disks.h ../src/job.h ../src/theme.h ../src/translator.h
RESOURCES += ../src/resources.qrc
SOURCES += stash_tests.cpp ../src/backend.cpp ../src/disks.cpp ../src/job.cpp ../src/theme.cpp ../src/translator.cpp
