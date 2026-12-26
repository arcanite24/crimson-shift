// Crimson Shift - Disc 2 (Content Install Disc) & Marketplace DLC STFS installer
//
// FM4 (4D530910) Disc 2 carries four car-pack STFS packages under
// Content\0000000000000000\4D530910\00000002\, and tools/crimson_setup.py
// stages deduplicated Marketplace DLC STFS packs into <game root>/../dlc-raw.
// Both sources are installed once via ContentManager::InstallContent into
// <content_root>/0000000000000000/4D530910/00000002/, and each package's
// Media\DLCZips\*.zip database patch files (media/db/patch/*.slt and *.sql)
// are unpacked next to the zip once so FM4's SQLite patch loader finds them.
// Unpack algorithm adapted from FM3-ReGPU / Cobalt Shift (MIT).

#include "disc2_content.h"

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/runtime.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xam/content_manager.h>

#include "lzx.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <fstream>
#include <string>
#include <system_error>
#include <vector>

REXCVAR_DEFINE_STRING(crimson_disc2_root, "", "Crimson",
                      "Disc 2 extracted files (empty: <game root>/../disc2-raw); its STFS "
                      "packages are installed once into crimson_content_root");
REXCVAR_DEFINE_STRING(crimson_dlc_raw_root, "", "Crimson",
                      "Staged FM4 Marketplace DLC STFS directory (empty: <game root>/../dlc-raw)");
REXCVAR_DEFINE_BOOL(crimson_disc2_content, true, "Crimson",
                    "Install and list Disc 2 & Marketplace DLC STFS content");
REXCVAR_DEFINE_STRING(crimson_content_root, "", "Crimson",
                      "Shared Marketplace content root for Disc 2 + DLC packages "
                      "(empty: <game root>/../content)");

namespace crimson {
namespace {

constexpr const char* kFm4TitleIdHex = "4D530910";

uint32_t Le16(const uint8_t* p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8; }
uint32_t Le32(const uint8_t* p) { return Le16(p) | Le16(p + 2) << 16; }

bool IsStfsPackageFile(const std::filesystem::path& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return false;
  char magic[4]{};
  if (!in.read(magic, 4)) return false;
  return (std::memcmp(magic, "LIVE", 4) == 0 || std::memcmp(magic, "PIRS", 4) == 0 ||
          std::memcmp(magic, "CON ", 4) == 0);
}

std::vector<std::string> UnpackDbPatches(const std::filesystem::path& zip_path,
                                         const std::filesystem::path& folder) {
  std::vector<std::string> written;
  std::ifstream in(zip_path, std::ios::binary | std::ios::ate);
  if (!in) return written;
  const uint64_t size = uint64_t(in.tellg());
  if (size < 22) return written;
  const uint64_t tail_size = std::min<uint64_t>(size, 0x10000 + 22);
  std::vector<uint8_t> tail(static_cast<size_t>(tail_size));
  in.seekg(std::streamoff(size - tail_size));
  in.read(reinterpret_cast<char*>(tail.data()), std::streamsize(tail_size));
  size_t eocd = tail.size() - 22;
  while (eocd > 0 && Le32(&tail[eocd]) != 0x06054B50) --eocd;
  if (Le32(&tail[eocd]) != 0x06054B50) return written;
  const uint32_t entries = Le16(&tail[eocd + 10]);
  const uint32_t cd_size = Le32(&tail[eocd + 12]);
  const uint32_t cd_offset = Le32(&tail[eocd + 16]);
  if (uint64_t(cd_offset) + cd_size > size) return written;
  std::vector<uint8_t> cd(cd_size);
  in.seekg(cd_offset);
  in.read(reinterpret_cast<char*>(cd.data()), cd_size);
  size_t at = 0;
  for (uint32_t e = 0; e < entries && at + 46 <= cd.size() && Le32(&cd[at]) == 0x02014B50; ++e) {
    const uint32_t method = Le16(&cd[at + 10]);
    const uint32_t csize = Le32(&cd[at + 20]);
    const uint32_t usize = Le32(&cd[at + 24]);
    const uint32_t name_len = Le16(&cd[at + 28]);
    const uint32_t extra_len = Le16(&cd[at + 30]);
    const uint32_t comment_len = Le16(&cd[at + 32]);
    const uint32_t local = Le32(&cd[at + 42]);
    if (at + 46 + name_len > cd.size()) break;
    std::string name(reinterpret_cast<const char*>(&cd[at + 46]), name_len);
    at += 46 + name_len + extra_len + comment_len;
    std::string lower = name;
    std::transform(lower.begin(), lower.end(), lower.begin(),
                   [](char c) { return char(std::tolower(uint8_t(c))); });
    if (lower.rfind("media/db/patch/", 0) != 0 || lower.back() == '/' ||
        lower.find("..") != std::string::npos) {
      continue;
    }
    uint8_t header[30];
    in.seekg(local);
    if (!in.read(reinterpret_cast<char*>(header), 30)) continue;
    const uint64_t start = uint64_t(local) + 30 + Le16(&header[26]) + Le16(&header[28]);
    if (start + csize > size) continue;
    std::vector<uint8_t> raw(csize), data;
    in.seekg(std::streamoff(start));
    in.read(reinterpret_cast<char*>(raw.data()), csize);
    if (method == 0) {
      data = std::move(raw);
    } else if (method != 21 || !LzxDecompress(raw.data(), csize, usize, data)) {
      REXLOG_WARN("Content: {}: cannot unpack {} (method {})", zip_path.filename().string(), name,
                  method);
      continue;
    }
    std::error_code ec;
    const auto out_path = folder / std::filesystem::path(name).make_preferred();
    std::filesystem::create_directories(out_path.parent_path(), ec);
    std::ofstream(out_path, std::ios::binary)
        .write(reinterpret_cast<const char*>(data.data()), std::streamsize(data.size()));
    written.push_back(name);
  }
  return written;
}

void UnpackPackagePatches(const std::filesystem::path& installed_root) {
  std::error_code ec;
  int unpacked = 0;
  for (const auto& package : std::filesystem::directory_iterator(installed_root, ec)) {
    if (!package.is_directory(ec)) continue;
    const auto zips = package.path() / "Media" / "DLCZips";
    if (!std::filesystem::is_directory(zips, ec)) continue;
    for (const auto& zip : std::filesystem::directory_iterator(zips, ec)) {
      if (!zip.is_regular_file(ec) || zip.path().extension() != ".zip") continue;
      const auto folder = zip.path().parent_path() / zip.path().stem();
      const auto stamp = folder / ".crimson-db-patches";
      const std::string want = std::to_string(zip.file_size(ec));
      {
        std::ifstream in(stamp);
        std::string have;
        if (in && std::getline(in, have) && have == want) continue;
      }
      const auto names = UnpackDbPatches(zip.path(), folder);
      std::filesystem::create_directories(folder, ec);
      std::ofstream out(stamp);
      out << want << '\n';
      for (const auto& name : names) out << name << '\n';
      if (!names.empty()) {
        REXLOG_INFO("Content: {}: {} database patch file(s) unpacked",
                    zip.path().filename().string(), names.size());
        unpacked += int(names.size());
      }
    }
  }
  if (unpacked) REXLOG_INFO("Content: {} database patch file(s) unpacked in all", unpacked);
}

void InstallStfsDirectory(rex::system::xam::ContentManager* content,
                          const std::filesystem::path& source_dir,
                          const std::filesystem::path& headers_dir, const char* label,
                          int& installed, int& present) {
  std::error_code ec;
  if (!std::filesystem::is_directory(source_dir, ec)) {
    REXLOG_INFO("{}: no packages in {}", label, source_dir.string());
    return;
  }
  for (const auto& entry : std::filesystem::directory_iterator(source_dir, ec)) {
    if (!entry.is_regular_file(ec)) continue;
    if (!IsStfsPackageFile(entry.path())) continue;
    const auto name = entry.path().filename().string();
    if (std::filesystem::exists(headers_dir / (name + ".header"), ec)) {
      ++present;
      continue;
    }
    REXLOG_INFO("{}: installing {}", label, name);
    const auto result = content->InstallContent(entry.path());
    if (result) {
      REXLOG_WARN("{}: {} failed to install ({:08X})", label, name, result);
    } else {
      ++installed;
    }
  }
}

}  // namespace

void InstallDisc2Content(rex::Runtime* runtime, const std::filesystem::path& game_root) {
  auto* kernel = runtime ? runtime->kernel_state() : nullptr;
  auto* content = kernel ? kernel->content_manager() : nullptr;
  if (!content) return;

  const std::filesystem::path base = game_root.parent_path();
  const std::string content_flag = REXCVAR_GET(crimson_content_root);
  const std::filesystem::path content_root =
      content_flag.empty() ? base / "content" : std::filesystem::path(content_flag);
  content->SetMarketplaceRoot(content_root);

  const auto installed_root =
      content_root / "0000000000000000" / kFm4TitleIdHex / "00000002";
  const auto headers_dir =
      content_root / "0000000000000000" / kFm4TitleIdHex / "Headers" / "00000002";
  std::error_code ec;

  if (!REXCVAR_GET(crimson_disc2_content)) {
    std::vector<std::string> hidden;
    for (const auto& entry : std::filesystem::directory_iterator(installed_root, ec)) {
      hidden.push_back(entry.path().filename().string());
    }
    REXLOG_INFO("Content: Disc 2 & DLC hidden ({} package(s))", hidden.size());
    content->SetHiddenMarketplacePackages(std::move(hidden));
    return;
  }

  const std::string disc2_flag = REXCVAR_GET(crimson_disc2_root);
  const std::filesystem::path disc2 =
      disc2_flag.empty() ? base / "disc2-raw" : std::filesystem::path(disc2_flag);
  const auto disc2_packages =
      disc2 / "Content" / "0000000000000000" / kFm4TitleIdHex / "00000002";

  const std::string dlc_flag = REXCVAR_GET(crimson_dlc_raw_root);
  const std::filesystem::path dlc_packages =
      dlc_flag.empty() ? base / "dlc-raw" : std::filesystem::path(dlc_flag);

  int installed = 0;
  int present = 0;
  InstallStfsDirectory(content, disc2_packages, headers_dir, "Disc 2", installed, present);
  InstallStfsDirectory(content, dlc_packages, headers_dir, "DLC", installed, present);

  REXLOG_INFO("Content: {} package(s) installed, {} already present in {}", installed, present,
              content_root.string());
  UnpackPackagePatches(installed_root);
}

}  // namespace crimson
