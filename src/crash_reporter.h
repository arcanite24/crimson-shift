#pragma once

#include <filesystem>
#include <string>

namespace crimson::diagnostics::crash {

void Install(const std::filesystem::path& crash_root, const std::string& session_id);
void Refresh();
void RaiseAccessViolation();
void ExecuteNull();

}  // namespace crimson::diagnostics::crash
