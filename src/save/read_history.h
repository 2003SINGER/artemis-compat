#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace artc {

// Result of merging native BOWG read-node sets into the compatibility store.
struct ImportStats {
    size_t applied = 0;          // new (script, position) pairs inserted
    size_t duplicates = 0;       // resolved pairs already present or repeated
    size_t skipped_scripts = 0;  // sets not imported (unsupported id/mapping/caps)
    size_t skipped_lines = 0;    // entries neither applied nor duplicate
};

// Engine-owned compatibility read-history store.
// Uses a dedicated binary format ("ARD1") completely separate from native
// BOWG saveg.dat. Native read-node sets are merged only through an explicit
// per-script node -> dispatch-position mapping; saveg.dat is never rewritten.
class ReadHistory {
public:
    // Native BOWG field 1 maps a script to 0-based node indices. Compat
    // dispatch identity is the script plus the 1-based position returned by
    // AsbRunner::CurrentDispatchSource. Resolver receives the original BOWG
    // script id and a 0-based native node index, and returns the compat
    // 1-based position (for compiled .asb: AsbLine::lineno) or 0 to skip.
    using Resolver = std::function<uint32_t(const std::string &script,
                                            uint32_t node_index)>;
    // Same bound as the BOWG decoder; no native file can contain more
    // read-line entries. ImportNative also enforces the persisted-format
    // limits so an imported history still Encode/Decode round-trips.
    static constexpr size_t kMaxNativeReadEntries = 262144;

    static std::string NormalizeScriptId(const std::string &script);

    bool Contains(const std::string &script, uint32_t pos) const;
    // Returns true if (script, pos) was newly inserted.
    bool MarkRead(const std::string &script, uint32_t pos);
    // Merges native read-node sets using resolver to translate each 0-based
    // node index into a compat 1-based position. Only normalized ids ending
    // in ".asb" are resolved; text scripts and other ids are skipped without
    // calling resolver. Never removes or overwrites existing entries. Native
    // index 0 is valid and is offered to resolver; a resolved position of 0
    // is what gets skipped. A script set for which resolver maps nothing is
    // counted as skipped. stats, when given, receives the same counts as the
    // returned value.
    ImportStats ImportNative(
        const std::map<std::string, std::vector<uint32_t>> &lines,
        Resolver resolver, ImportStats *stats = nullptr);
    void Clear();
    bool Empty() const { return entries_.empty(); }
    size_t ScriptCount() const { return entries_.size(); }

    bool Encode(std::vector<uint8_t> &out) const;
    static bool Decode(const std::vector<uint8_t> &bytes, ReadHistory &out);

private:
    std::map<std::string, std::set<uint32_t>> entries_;
};

} // namespace artc
