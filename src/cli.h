#pragma once

#include <QStringList>

// Commands that need no display, so agents and scripts can read, fill, and
// sign PDFs: each takes --json, exits 0 or 1, and writes errors to stderr.
namespace Cli {

// True when args (without the program name) name a headless command.
bool isCommand(const QStringList &args);
int run(const QStringList &args);

} // namespace Cli
