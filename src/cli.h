#pragma once

#include <QStringList>

// True when argv asks for a command rather than the window (`stash`,
// `stash open`). Checked before QGuiApplication exists, so the commands can
// run with the offscreen platform and need no display.
bool isCliCommand(int argc, char *argv[]);
int runCli(const QStringList &arguments);
