// Crimson Shift - Forza Motorsport 4 on ShiftGlue
//
// Named diagnostic events and optional session JSONL event file.

#pragma once

#include <filesystem>
#include <initializer_list>
#include <span>
#include <string>
#include <string_view>
#include <utility>

namespace crimson::diagnostics {

void Initialize(const std::filesystem::path& user_root);
const std::string& SessionId();
std::filesystem::path StateRoot();
std::filesystem::path LogsDir();

using Field = std::pair<std::string_view, std::string>;
void RecordEvent(std::string_view event, std::initializer_list<Field> fields = {});
void RecordEvent(std::string_view event, std::span<const Field> fields);

}  // namespace crimson::diagnostics
