// Crimson Shift - a minidump when the process crashes (src/crash_dump.cpp)

#pragma once

#include <filesystem>

namespace crimson {

// Writes <folder>/crash-<time>.dmp on an unhandled fault (crimson_crash_dump);
// an empty folder is the executable's. Called again to change the folder.
void InstallCrashDump(const std::filesystem::path& folder);

}  // namespace crimson
