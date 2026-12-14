// Archipelago checks: watches the game's progress flags once per frame and
// reports the apworld locations whose flag was just set.
//
// The flags are the 0xB0-byte block the word at 0x8012C770 points to (one bit
// per flag; see log_flags in cutscene_skip.cpp). The locations come from the
// apworld through tools/gen_ap_locations.py (ap_locations.inc).
//
// For now this only logs, to <data folder>/ap_checks.log and stderr, so the
// table can be checked in game before it sends anything. BT_APFLAGS=all also
// logs every other flag in the block that changes, to help find the flags of
// checks the table doesn't cover yet.

#include <array>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <string>
#include <vector>

#include "recomp.h"
#include "tooie_recomp.h"
#include "util/file.h"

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

FILE* log_file() {
    static FILE* file = [] {
        std::error_code ec;
        const std::filesystem::path dir = recompui::file::get_app_folder_path();
        std::filesystem::create_directories(dir, ec);
#ifdef _WIN32
        return _wfopen((dir / "ap_checks.log").c_str(), L"a");
#else
        return std::fopen((dir / "ap_checks.log").c_str(), "a");
#endif
    }();
    return file;
}

void log_line(const char* fmt, ...) {
    char text[512];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(text, sizeof(text), fmt, args);
    va_end(args);

    const std::time_t now = std::time(nullptr);
    char stamp[32];
    std::strftime(stamp, sizeof(stamp), "%Y-%m-%d %H:%M:%S", std::localtime(&now));
    std::fprintf(stderr, "[ap] %s\n", text);
    if (FILE* f = log_file()) {
        std::fprintf(f, "%s %s\n", stamp, text);
        std::fflush(f);
    }
}

struct State {
    bool have_baseline = false;
    uint32_t block = 0;
    std::array<uint8_t, kFlagBlockSize> flags{};
};
State g_state;

size_t count_set_locations(const std::array<uint8_t, kFlagBlockSize>& flags) {
    size_t n = 0;
    for (const Location& loc : kLocations) {
        if (flags[loc.byte] & (1U << loc.bit)) ++n;
    }
    return n;
}

} // namespace

namespace tooie::ap {

// Once per game frame, on the game thread (tooie_rt64_begin_frame).
void on_frame(uint8_t* rdram, recomp_context* ctx) {
    (void)ctx;
    const uint32_t block = rd32(rdram, kFlagBlockPointer);
    if ((block >> 24) != 0x80U || block + kFlagBlockSize > kRdramLimit) {
        return;  // no block during some loads: keep the last values
    }

    std::array<uint8_t, kFlagBlockSize> flags{};
    for (uint32_t i = 0; i < kFlagBlockSize; ++i) {
        flags[i] = static_cast<uint8_t>(rd8(rdram, block + i));
    }

    if (!g_state.have_baseline) {
        g_state = {true, block, flags};
        log_line("flag block at 0x%08X: %zu of %zu locations already set",
                 block, count_set_locations(flags), std::size(kLocations));
        return;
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
        log_line("save loaded or reset: %zu of %zu locations now set",
                 count_set_locations(flags), std::size(kLocations));
        return;
    }
    for (uint16_t i : found) {
        const Location& loc = kLocations[i];
        log_line("check: %s [%s] (location %u, flag byte 0x%02X bit %u)",
                 loc.name, loc.category, loc.id, loc.byte, loc.bit);
    }
}

} // namespace tooie::ap
