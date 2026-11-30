#pragma once

#include <QStringList>

// Headless commands for scripts and agents. Opening the window is not one of them.
bool isWindowless(const QStringList &arguments);
int runCli(const QStringList &arguments);
