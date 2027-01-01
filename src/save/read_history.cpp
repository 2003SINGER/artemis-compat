#include "save/read_history.h"

#include <algorithm>
#include <cctype>
#include <cstring>

namespace artc {
namespace {

constexpr uint8_t kMagic[4] = {'A', 'R', 'D', '1'};
constexpr uint32_t kVersion = 1;
constexpr uint32_t kMaxScripts = 100000;
constexpr uint32_t kMaxLinesTotal = 5000000;

void PutU32(std::vector<uint8_t> &out, uint32_t v) {
    out.push_back(static_cast<uint8_t>(v & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
}

bool GetU32(const std::vector<uint8_t> &in, size_t &pos, uint32_t &v) {
    if (pos + 4 > in.size()) return false;
    v = static_cast<uint32_t>(in[pos]) |
        (static_cast<uint32_t>(in[pos + 1]) << 8) |
        (static_cast<uint32_t>(in[pos + 2]) << 16) |
        (static_cast<uint32_t>(in[pos + 3]) << 24);
    pos += 4;
    return true;
}

uint32_t Fnv1a32(const uint8_t *data, size_t len) {
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < len; ++i) {
        h ^= data[i];
        h *= 16777619u;
    }
    return h;
}

} // namespace

std::string ReadHistory::NormalizeScriptId(const std::string &script) {
    std::string out = script;
    std::replace(out.begin(), out.end(), '\\', '/');
    while (out.size() >= 2 && out[0] == '.' && out[1] == '/') {
        out.erase(0, 2);
    }
    while (!out.empty() && out.front() == '/') {
        out.erase(0, 1);
    }
    for (char &c : out) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return out;
}

bool ReadHistory::Contains(const std::string &script, uint32_t pos) const {
    const auto key = NormalizeScriptId(script);
    if (key.empty() || pos == 0) return false;
    const auto it = entries_.find(key);
    return it != entries_.end() && it->second.count(pos) != 0;
}

bool ReadHistory::MarkRead(const std::string &script, uint32_t pos) {
    const auto key = NormalizeScriptId(script);
    if (key.empty() || pos == 0) return false;
    return entries_[key].insert(pos).second;
}

void ReadHistory::Clear() {
    entries_.clear();
}

bool ReadHistory::Encode(std::vector<uint8_t> &out) const {
    out.clear();
    out.insert(out.end(), kMagic, kMagic + sizeof(kMagic));
    PutU32(out, kVersion);
    PutU32(out, static_cast<uint32_t>(entries_.size()));
    for (const auto &[script, lines] : entries_) {
        PutU32(out, static_cast<uint32_t>(script.size()));
        out.insert(out.end(), script.begin(), script.end());
        PutU32(out, static_cast<uint32_t>(lines.size()));
        for (uint32_t line : lines) PutU32(out, line);
    }
    const uint32_t checksum = Fnv1a32(out.data(), out.size());
    PutU32(out, checksum);
    return true;
}

bool ReadHistory::Decode(const std::vector<uint8_t> &bytes, ReadHistory &out) {
    if (bytes.size() < 16) return false;
    if (std::memcmp(bytes.data(), kMagic, sizeof(kMagic)) != 0) return false;
    const size_t body_end = bytes.size() - 4;
    size_t crc_pos = body_end;
    uint32_t stored_crc = 0;
    if (!GetU32(bytes, crc_pos, stored_crc)) return false;
    if (Fnv1a32(bytes.data(), body_end) != stored_crc) return false;

    size_t pos = 4;
    uint32_t version = 0;
    uint32_t script_count = 0;
    if (!GetU32(bytes, pos, version) || version != kVersion) return false;
    if (!GetU32(bytes, pos, script_count) || script_count > kMaxScripts) return false;

    ReadHistory next;
    uint64_t total_lines = 0;
    for (uint32_t i = 0; i < script_count; ++i) {
        uint32_t name_len = 0;
        if (!GetU32(bytes, pos, name_len) || name_len == 0 || pos + name_len > body_end) {
            return false;
        }
        std::string script(reinterpret_cast<const char *>(bytes.data() + pos), name_len);
        pos += name_len;
        const std::string key = NormalizeScriptId(script);
        if (key.empty()) return false;

        uint32_t line_count = 0;
        if (!GetU32(bytes, pos, line_count)) return false;
        total_lines += line_count;
        if (total_lines > kMaxLinesTotal || pos + static_cast<size_t>(line_count) * 4 > body_end) {
            return false;
        }
        auto &set = next.entries_[key];
        for (uint32_t j = 0; j < line_count; ++j) {
            uint32_t line = 0;
            if (!GetU32(bytes, pos, line) || line == 0) return false;
            set.insert(line);
        }
    }
    if (pos != body_end) return false;
    out = std::move(next);
    return true;
}

} // namespace artc
