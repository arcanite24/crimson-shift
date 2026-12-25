#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>

namespace {

void Check(bool cond, const char* msg) {
  if (!cond) {
    std::fprintf(stderr, "FAIL: %s\n", msg);
    std::exit(1);
  }
}

}  // namespace

int main() {
  std::ifstream in(CRIMSON_SYMBOLS_PATH);
  Check(in.is_open(), "fm4-symbols.toml must exist and open");
  std::ostringstream ss;
  ss << in.rdbuf();
  const std::string text = ss.str();

  Check(text.find("title_id = \"0x4D530910\"") != std::string::npos,
        "FM4 title_id 0x4D530910 required");
  Check(text.find("media_id = \"0x26FF1101\"") != std::string::npos,
        "FM4 USA media_id 0x26FF1101 required");
  Check(text.find("tu4_package_sha256 = \"bbc7c2317931b3cd74f2f321d9ad98ce6b63b894b5fc2d4a400957ce26654736\"") !=
            std::string::npos,
        "FM4 TU v4 SHA-256 must match verified Urithiru package");
  Check(text.find("fpvs_version = 27") != std::string::npos,
        "FM4 FPVS version 0x1B (27) required");
  Check(text.find("rmb_kind = 6") != std::string::npos,
        "FM4 RMB kind 6 required");
  Check(text.find("fev_version = 4194304") != std::string::npos,
        "FM4 FEV version 0x00400000 required");

  std::printf("PASS: fm4_symbols_tests\n");
  return 0;
}
