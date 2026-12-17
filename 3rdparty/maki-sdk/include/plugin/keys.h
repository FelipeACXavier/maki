#pragma once

namespace maki
{
namespace plugin
{
static const QString ID = "id";
static const QString NAME = "name";
static const QString VERSION = "version";
#ifdef Q_OS_WIN
static const QString ENTRY_POINT = "entryPointDLL";
#else
static const QString ENTRY_POINT = "entryPointSO";
#endif
static const QString ICON = "icon";
static const QString LIBRARIES = "libraries";
static const QString INSTALLATION = "installation";
static const QString COMMAND = "command";
static const QString ARGUMENTS = "arguments";

// Linux vars
static const QString ENV = "env";
static const QString PATH = "PATH";
}  // namespace plugin
}  // namespace maki
