// Archipelago checks: watches the game's progress flags once per frame and
// queues the apworld locations whose flag was just set, for the client
// (ap_client.cpp) to send. Each one is also logged.
//
// The flags are the 0xB0-byte block the word at 0x8012C770 points to (one bit
// per flag; see log_flags in cutscene_skip.cpp). The locations come from the
// apworld through tools/gen_ap_locations.py (ap_locations.inc).
//
// BT_APFLAGS=all also logs every other flag in the block that changes, to help
// find the flags of checks the table doesn't cover yet.

#include <array>
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "ap.h"
#include "recomp.h"
#include "tooie_recomp.h"

namespace {

constexpr uint32_t kFlagBlockPointer = 0x8012C770U;
constexpr uint32_t kFlagBlockSize = 0xB0U;
constexpr uint32_t kRdramLimit = 0x80800000U;
// More locations than this appearing in one frame means a save was loaded,
// not that they were all collected at once.
constexpr size_t kLoadThreshold = 8;

struct Location {
    uint32_t id;
    uint8_t byte;
    uint8_t bit;
    const char* category;
    const char* name;
};

constexpr Location kLocations[] = {
#include "ap_locations.inc"
#include "ap_locations_extra.inc"
};

uint32_t rd8(uint8_t* rdram, uint32_t a) {
    return static_cast<uint8_t>(MEM_BU(0, static_cast<gpr>(static_cast<int32_t>(a))));
}
uint32_t rd32(uint8_t* rdram, uint32_t a) {
    return static_cast<uint32_t>(MEM_W(0, static_cast<gpr>(static_cast<int32_t>(a))));
}

// Location indices for each flag (byte * 8 + bit).
const std::array<std::vector<uint16_t>, kFlagBlockSize * 8>& locations_by_flag() {
    static const auto table = [] {
        std::array<std::vector<uint16_t>, kFlagBlockSize * 8> t{};
        for (size_t i = 0; i < std::size(kLocations); ++i) {
            t[kLocations[i].byte * 8U + kLocations[i].bit].push_back(static_cast<uint16_t>(i));
        }
        return t;
    }();
    return table;
}

bool log_all_flags() {
    static const bool all = [] {
        const char* v = std::getenv("BT_APFLAGS");
        return v != nullptr && std::strcmp(v, "all") == 0;
    }();
    return all;
}

struct State {
    bool have_baseline = false;
    uint32_t block = 0;
    std::array<uint8_t, kFlagBlockSize> flags{};
};
State g_state;
std::atomic<bool> g_resend_all{false};

constexpr uint32_t kCurrentMap = 0x80132DC2U;  // u16
constexpr uint32_t kSaveSlot = 0x8012B3F1U;    // u8, 0-2 once a file is picked
// HAG-1 defeated: block byte 0x03 bit 3 (the original client's "H1" flag).
constexpr uint32_t kHag1Byte = 0x03U;
constexpr uint32_t kHag1Bit = 3U;
std::atomic<uint32_t> g_map{0};
std::atomic<bool> g_hag1{false};

std::vector<int64_t> set_locations(const std::array<uint8_t, kFlagBlockSize>& flags) {
    std::vector<int64_t> ids;
    for (const Location& loc : kLocations) {
        if ((flags[loc.byte] & (1U << loc.bit)) && !tooie::ap::location_is_split(loc.id)) ids.push_back(loc.id);
    }
    return ids;
}

} // namespace

namespace tooie::ap {

uint32_t current_map() {
    return g_map.load(std::memory_order_relaxed);
}

bool hag1_defeated() {
    return g_hag1.load(std::memory_order_relaxed);
}

void request_resend_all() {
    g_resend_all.store(true, std::memory_order_release);
}

void on_frame(uint8_t* rdram, recomp_context* ctx) {
    (void)ctx;
    apply_item_flags(rdram, ctx);

    const uint32_t block = rd32(rdram, kFlagBlockPointer);
    if ((block >> 24) != 0x80U || block + kFlagBlockSize > kRdramLimit) {
        return;  // no block during some loads: keep the last values
    }

    std::array<uint8_t, kFlagBlockSize> flags{};
    for (uint32_t i = 0; i < kFlagBlockSize; ++i) {
        flags[i] = static_cast<uint8_t>(rd8(rdram, block + i));
    }
    const uint32_t map = static_cast<uint16_t>(MEM_HU(0, static_cast<gpr>(static_cast<int32_t>(kCurrentMap))));
    g_map.store(map, std::memory_order_relaxed);
    {
        // Logged when either changes: which save file is played, and where.
        static uint32_t last_slot = ~0U;
        static uint32_t last_map = ~0U;
        const uint32_t slot = rd8(rdram, kSaveSlot);
        if (slot != last_slot || (map != last_map && slot < 3)) {
            log_line("save slot %u, map 0x%03X", slot, map);
            last_slot = slot;
            last_map = map;
        }
    }
    g_hag1.store(rd8(rdram, kSaveSlot) < 3 && (flags[kHag1Byte] >> kHag1Bit) & 1U, std::memory_order_relaxed);

    if (!g_state.have_baseline) {
        g_state = {true, block, flags};
        const auto ids = set_locations(flags);
        log_line("flag block at 0x%08X: %zu of %zu locations already set",
                 block, ids.size(), std::size(kLocations));
        queue_checks(ids);
        return;
    }
    if (g_resend_all.exchange(false, std::memory_order_acq_rel)) {
        queue_checks(set_locations(flags));
    }
    // The game reallocates the block on scene loads and copies the flags
    // across, so a move alone isn't a change: keep comparing with the last
    // frame's values, so nothing set in the same frame is lost.
    g_state.block = block;
    if (flags == g_state.flags) {
        return;
    }

    const auto& by_flag = locations_by_flag();
    std::vector<uint16_t> found;
    size_t cleared = 0;
    for (uint32_t byte = 0; byte < kFlagBlockSize; ++byte) {
        const uint8_t set = flags[byte] & static_cast<uint8_t>(~g_state.flags[byte]);
        const uint8_t unset = g_state.flags[byte] & static_cast<uint8_t>(~flags[byte]);
        for (uint32_t bit = 0; bit < 8; ++bit) {
            const uint32_t flag = byte * 8U + bit;
            if (set & (1U << bit)) {
                const auto& locs = by_flag[flag];
                found.insert(found.end(), locs.begin(), locs.end());
                if (locs.empty() && log_all_flags()) {
                    log_line("flag 0x%03X set (byte 0x%02X bit %u), no location", flag, byte, bit);
                }
            }
            if (unset & (1U << bit)) {
                ++cleared;
                if (log_all_flags()) {
                    log_line("flag 0x%03X cleared (byte 0x%02X bit %u)", flag, byte, bit);
                }
            }
        }
    }
    g_state.flags = flags;

    if (found.size() > kLoadThreshold || cleared > kLoadThreshold) {
        // A save was loaded: everything it has set goes to the server (the
        // server ignores locations it already has).
        const auto ids = set_locations(flags);
        log_line("save loaded or reset: %zu of %zu locations now set", ids.size(), std::size(kLocations));
        queue_checks(ids);
        return;
    }
    std::vector<int64_t> ids;
    for (uint16_t i : found) {
        const Location& loc = kLocations[i];
        if (location_is_split(loc.id)) continue;
        log_line("check: %s [%s] (location %u, flag byte 0x%02X bit %u)",
                 loc.name, loc.category, loc.id, loc.byte, loc.bit);
        ids.push_back(loc.id);
    }
    queue_checks(ids);
}

} // namespace tooie::ap
