#pragma once

#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace artc {

// Engine-owned compatibility read-history store.
// Uses a dedicated binary format ("ARD1") completely separate from native
// BOWG saveg.dat so unverified original line-number mappings are never merged
// or overwritten.
class ReadHistory {
public:
    static std::string NormalizeScriptId(const std::string &script);

    bool Contains(const std::string &script, uint32_t pos) const;
    // Returns true if (script, pos) was newly inserted.
    bool MarkRead(const std::string &script, uint32_t pos);
    void Clear();
    bool Empty() const { return entries_.empty(); }
    size_t ScriptCount() const { return entries_.size(); }

    bool Encode(std::vector<uint8_t> &out) const;
    static bool Decode(const std::vector<uint8_t> &bytes, ReadHistory &out);

private:
    std::map<std::string, std::set<uint32_t>> entries_;
};

} // namespace artc
