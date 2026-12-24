#pragma once

#include <QStringList>
#include <string>

namespace nvwayland {

// Performs a single privileged GPU operation, intended to run as root via
// `--apply <operation> <args...>` (see main.cpp). Returns true on success;
// otherwise sets `error` to a human-readable description.
bool applyElevatedOperation(const QStringList& args, std::string& error);

} // namespace nvwayland
