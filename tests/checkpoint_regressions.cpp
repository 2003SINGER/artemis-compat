// checkpoint_regressions.cpp — ARCV v2 container and validation.
#include "save/checkpoint.h"

#include <cmath>
#include <iostream>
#include <limits>
#include <string>
#include <vector>
#include <zlib.h>

namespace {
int g_failures = 0;
void Check(bool ok, const std::string &what) {
    if (!ok) { ++g_failures; std::cerr << "FAIL: " << what << "\n"; }
}
} // namespace

int main() {
    artc::CheckpointV2 input;
    input.variables["lua.scr"] = std::string("a\0b", 3);
    input.flow.current_file = "scenario/main.iet";
    input.flow.pc = 7;
    input.flow.loaded = true;
    input.flow.frames.push_back({"system/ui.iet", 3, false, true,
                                 {true, true, false, true, false, false,
                                  "bgm", "", 125, 40}});
    input.flow.global_labels["game_start"] = "scenario/main.iet";
    input.scopes.push_back({{"time", {true, "1000"}}, {"name", {false, ""}}});
    input.scene.push_back({"lyc", {{"id", "bg"}, {"file", "image/bg"}}});
    input.scene.push_back({"print", {{"data", "restored"}}});
    input.backlog.pages.push_back({{"font,size,30", "print,data,page one", "rt",
                                   "print,data,page two"}, "font,size,30"});
    input.backlog.pages.push_back({{"print,data,page three"}, "font,size,30"});
    input.backlog.write_backlog = true;
    input.backlog.backlog_allowed = true;
    input.backlog.backlog_include_font = false;

    artc::CheckpointV2 output;
    std::vector<uint8_t> bytes;
    std::string error;
    Check(artc::EncodeCheckpointV2(input, bytes, error), error);
    Check(artc::DecodeCheckpointV2(bytes, output, error), error);
    Check(output.variables == input.variables, "binary variable round trip");
    Check(output.flow == input.flow, "runner flow round trip");
    Check(output.scopes == input.scopes, "macro scope round trip");
    Check(output.scene.size() == 2 && output.scene[1].attrs.at("data") == "restored",
          "scene command round trip");
    Check(output.backlog == input.backlog, "backlog history and settings round trip");

    auto rejected = [&](const std::vector<uint8_t>& candidate, const char *name) {
        artc::CheckpointV2 decoded;
        std::string reason;
        Check(!artc::DecodeCheckpointV2(candidate, decoded, reason),
              std::string("reject ") + name);
    };
    auto bad_magic = bytes;
    bad_magic[0] = 'X';
    rejected(bad_magic, "magic");
    auto bad_version = bytes;
    bad_version[4] = 1;
    rejected(bad_version, "version");
    auto future_version = bytes;
    future_version[4] = 4;
    rejected(future_version, "future version");
    auto bad_crc = bytes;
    bad_crc.back() ^= 1;
    rejected(bad_crc, "CRC");
    rejected(std::vector<uint8_t>(bytes.begin(), bytes.end() - 1), "truncation");
    auto trailing = bytes;
    trailing.push_back(0);
    rejected(trailing, "trailing bytes");

    // A previously written version-2 checkpoint (four sections, no backlog)
    // must keep decoding; its backlog starts empty with default settings.
    std::vector<uint8_t> legacy = {'A', 'R', 'C', 'V', 2, 0, 0, 0};
    size_t section_pos = 8;
    for (int section = 0; section < 4; ++section) {
        uint32_t len = static_cast<uint32_t>(bytes[section_pos]) |
                       (static_cast<uint32_t>(bytes[section_pos + 1]) << 8) |
                       (static_cast<uint32_t>(bytes[section_pos + 2]) << 16) |
                       (static_cast<uint32_t>(bytes[section_pos + 3]) << 24);
        legacy.insert(legacy.end(), bytes.begin() + section_pos,
                      bytes.begin() + section_pos + 4 + len);
        section_pos += 4 + len;
    }
    const uint32_t legacy_crc = crc32(0, legacy.data(), legacy.size());
    for (int i = 0; i < 4; ++i)
        legacy.push_back(static_cast<uint8_t>((legacy_crc >> (i * 8)) & 0xFF));
    artc::CheckpointV2 legacy_output;
    std::string legacy_error;
    Check(artc::DecodeCheckpointV2(legacy, legacy_output, legacy_error),
          "legacy version-2 checkpoint decodes: " + legacy_error);
    Check(legacy_output.variables == input.variables &&
          legacy_output.scene.size() == input.scene.size() &&
          legacy_output.scene[1].attrs.at("data") == "restored" &&
          legacy_output.backlog.pages.empty() && !legacy_output.backlog.write_backlog &&
          legacy_output.backlog.backlog_allowed &&
          legacy_output.backlog.backlog_include_font,
          "version-2 checkpoint restores data and defaults an empty backlog");

    artc::CheckpointV2 invalid = input;
    invalid.flow.pc = std::numeric_limits<size_t>::max();
    Check(!artc::EncodeCheckpointV2(invalid, bytes, error), "invalid current PC");
    invalid = input;
    invalid.flow.frames[0].wait.remaining_ms = std::numeric_limits<uint64_t>::max();
    Check(!artc::EncodeCheckpointV2(invalid, bytes, error), "invalid remaining wait");
    invalid = input;
    invalid.scene[0].attrs["left"] = "nan";
    Check(!artc::EncodeCheckpointV2(invalid, bytes, error), "non-finite scene geometry");
    invalid = input;
    invalid.scene[0].attrs["file"] = std::string(16 * 1024 * 1024 + 1, 'x');
    Check(!artc::EncodeCheckpointV2(invalid, bytes, error), "oversized string");
    invalid = input;
    invalid.backlog.pages[0].tags[0] = std::string(16 * 1024 * 1024 + 1, 'x');
    Check(!artc::EncodeCheckpointV2(invalid, bytes, error), "oversized backlog tag");

    if (g_failures == 0) std::cout << "checkpoint_regressions: ok\n";
    return g_failures == 0 ? 0 : 1;
}
