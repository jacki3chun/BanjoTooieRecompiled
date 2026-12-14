// Archipelago items: what the server has sent, applied to the game.
//
// Collectibles the game counts (Jiggies, notes, honeycombs, ...) are counted by
// two game functions, which the hooks below answer from the server's items
// while connected:
//   func_800D035C(kind)    total of one kind, by counting its collected flags
//   func_800D1338(family)  Jinjos collected in one family (0 white .. 8 black)
// So a vanilla pickup still sets its flag (and its check is sent) but no
// longer counts: only what the server sends does. This is what the AP ROM
// patch does too (it replaces the same two functions).
//
// Items that are one flag bit (moves, cheats, magic, train switches, world
// keys, warp pads, silos; ap_items.inc) are set in the flag block each frame.
// They are only ever set: taking away what the save already has (moves learned
// the vanilla way, the BK moves when they're randomized) comes with the moves.
//
// The client (UI thread) publishes the totals; the hooks and on_frame (game
// thread) read them.

#include <array>
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <unordered_map>
#include <vector>

#include "ap.h"
#include "recomp.h"
#include "tooie_recomp.h"

namespace {

constexpr uint32_t kFlagBlockPointer = 0x8012C770U;
constexpr uint32_t kFlagBlockSize = 0xB0U;
constexpr uint32_t kRdramLimit = 0x80800000U;
// The save slot in use (0-2). The game counts other values too (the file
// select's previews); the AP patch only answers for 0-2, and so do we.
constexpr uint32_t kSaveSlot = 0x8012B3F1U;

constexpr int64_t kJiggy = 1230515;
constexpr int64_t kHoneycomb = 1230512;
constexpr int64_t kCheatoPage = 1230513;
constexpr int64_t kDoubloon = 1230514;
constexpr int64_t kTrebleClef = 1230516;
constexpr int64_t kNotes = 1230797;     // "5 Notes"
constexpr int64_t kBassClef = 1230781;  // 10 notes
constexpr int64_t kFirstJinjo = 1230501;  // white .. black, 1230501..1230509

// func_800D035C's kinds that come from the server.
enum Kind : uint32_t {
    kKindJinjos = 0,
    kKindJiggies = 1,
    kKindHoneycombs = 2,
    kKindCheatoPages = 4,
    kKindNotes = 6,  // in notes: 5 per note, 20 per Treble Clef
    kKindDoubloons = 7,
};

struct BitItem {
    int64_t id;
    uint8_t byte;
    uint8_t bit;
    const char* code;
};

constexpr BitItem kBitItems[] = {
#include "ap_items.inc"
};

// Published by the client, read on the game thread.
std::atomic<bool> g_active{false};
std::atomic<bool> g_jinjos_randomized{true};
std::atomic<uint32_t> g_jiggies{0};
std::atomic<uint32_t> g_honeycombs{0};
std::atomic<uint32_t> g_pages{0};
std::atomic<uint32_t> g_doubloons{0};
std::atomic<uint32_t> g_notes{0};
std::array<std::atomic<uint32_t>, 9> g_jinjos{};

std::mutex g_bits_mutex;
std::vector<uint16_t> g_bits;  // flag numbers (byte * 8 + bit) to keep set

uint32_t rd8(uint8_t* rdram, uint32_t a) {
    return static_cast<uint8_t>(MEM_BU(0, static_cast<gpr>(static_cast<int32_t>(a))));
}
uint32_t rd32(uint8_t* rdram, uint32_t a) {
    return static_cast<uint32_t>(MEM_W(0, static_cast<gpr>(static_cast<int32_t>(a))));
}
void wr8(uint8_t* rdram, uint32_t a, uint8_t v) {
    MEM_B(0, static_cast<gpr>(static_cast<int32_t>(a))) = static_cast<int8_t>(v);
}

const std::unordered_map<int64_t, const BitItem*>& bit_items_by_id() {
    static const auto map = [] {
        std::unordered_map<int64_t, const BitItem*> m;
        for (const BitItem& item : kBitItems) m.emplace(item.id, &item);
        return m;
    }();
    return map;
}

// BT_APITEMS=log logs each total the hooks answer, when it changes.
void log_answer(const char* what, uint32_t index, uint32_t value) {
    static const bool enabled = [] {
        const char* v = std::getenv("BT_APITEMS");
        return v != nullptr && std::strcmp(v, "log") == 0;
    }();
    if (!enabled) return;
    static std::mutex mutex;
    static std::unordered_map<uint32_t, uint32_t> last;
    std::lock_guard<std::mutex> lock(mutex);
    const uint32_t key = (what[0] == 'f' ? 0x100U : 0U) | index;
    auto it = last.find(key);
    if (it != last.end() && it->second == value) return;
    last[key] = value;
    tooie::ap::log_line("answered %s %u: %u", what, index, value);
}

bool answering(uint8_t* rdram) {
    return g_active.load(std::memory_order_acquire) && rd8(rdram, kSaveSlot) < 3;
}

} // namespace

namespace tooie::ap {

bool is_applied_item(int64_t id) {
    return id == kJiggy || id == kHoneycomb || id == kCheatoPage || id == kDoubloon ||
           id == kTrebleClef || id == kNotes || id == kBassClef ||
           (id >= kFirstJinjo && id < kFirstJinjo + 9) || bit_items_by_id().count(id) != 0;
}

void set_received_items(const std::vector<int64_t>& items, bool jinjos_randomized) {
    uint32_t jiggies = 0, honeycombs = 0, pages = 0, doubloons = 0, notes = 0;
    std::array<uint32_t, 9> jinjos{};
    std::vector<uint16_t> bits;
    const auto& by_id = bit_items_by_id();
    for (int64_t id : items) {
        if (id == kJiggy) ++jiggies;
        else if (id == kHoneycomb) ++honeycombs;
        else if (id == kCheatoPage) ++pages;
        else if (id == kDoubloon) ++doubloons;
        else if (id == kNotes) notes += 5;
        else if (id == kBassClef) notes += 10;
        else if (id == kTrebleClef) notes += 20;
        else if (id >= kFirstJinjo && id < kFirstJinjo + 9) ++jinjos[static_cast<size_t>(id - kFirstJinjo)];
        else if (auto it = by_id.find(id); it != by_id.end()) {
            bits.push_back(static_cast<uint16_t>(it->second->byte * 8U + it->second->bit));
        }
    }
    g_jiggies.store(jiggies, std::memory_order_relaxed);
    g_honeycombs.store(honeycombs, std::memory_order_relaxed);
    g_pages.store(pages, std::memory_order_relaxed);
    g_doubloons.store(doubloons, std::memory_order_relaxed);
    g_notes.store(notes, std::memory_order_relaxed);
    for (size_t i = 0; i < jinjos.size(); ++i) g_jinjos[i].store(jinjos[i], std::memory_order_relaxed);
    {
        std::lock_guard<std::mutex> lock(g_bits_mutex);
        g_bits = std::move(bits);
    }
    g_jinjos_randomized.store(jinjos_randomized, std::memory_order_relaxed);
    g_active.store(true, std::memory_order_release);

    uint32_t jinjo_total = 0;
    for (uint32_t n : jinjos) jinjo_total += n;
    log_line("items now: %u Jiggies, %u notes, %u honeycombs, %u Cheato pages, %u doubloons, %u Jinjos%s",
             jiggies, notes, honeycombs, pages, doubloons, jinjo_total,
             jinjos_randomized ? "" : " (Jinjos not randomized: the game counts its own)");
}

void clear_received_items() {
    g_active.store(false, std::memory_order_release);
    std::lock_guard<std::mutex> lock(g_bits_mutex);
    g_bits.clear();
}

void apply_item_flags(uint8_t* rdram) {
    if (!g_active.load(std::memory_order_acquire)) {
        return;
    }
    const uint32_t block = rd32(rdram, kFlagBlockPointer);
    if ((block >> 24) != 0x80U || block + kFlagBlockSize > kRdramLimit) {
        return;
    }
    std::lock_guard<std::mutex> lock(g_bits_mutex);
    for (uint16_t flag : g_bits) {
        const uint32_t a = block + flag / 8U;
        const uint8_t mask = static_cast<uint8_t>(1U << (flag % 8U));
        const uint8_t v = static_cast<uint8_t>(rd8(rdram, a));
        if ((v & mask) == 0) {
            wr8(rdram, a, static_cast<uint8_t>(v | mask));
        }
    }
}

} // namespace tooie::ap

// func_800D035C (count one kind of collectible), on entry: a0 = kind.
extern "C" int tooie_ap_item_count(uint8_t* rdram, recomp_context* ctx) {
    if (!answering(rdram)) {
        return 0;
    }
    uint32_t value = 0;
    switch (static_cast<uint32_t>(ctx->r4)) {
    case kKindJinjos:
        if (!g_jinjos_randomized.load(std::memory_order_relaxed)) return 0;
        for (const auto& n : g_jinjos) value += n.load(std::memory_order_relaxed);
        break;
    case kKindJiggies: value = g_jiggies.load(std::memory_order_relaxed); break;
    case kKindHoneycombs: value = g_honeycombs.load(std::memory_order_relaxed); break;
    case kKindCheatoPages: value = g_pages.load(std::memory_order_relaxed); break;
    case kKindNotes: value = g_notes.load(std::memory_order_relaxed); break;
    case kKindDoubloons: value = g_doubloons.load(std::memory_order_relaxed); break;
    default: return 0;  // the rest still counts the game's own flags
    }
    log_answer("kind", static_cast<uint32_t>(ctx->r4), value);
    ctx->r2 = value;
    return 1;
}

// func_800D1338 (Jinjos collected in one family), on entry: a0 = family.
extern "C" int tooie_ap_jinjo_count(uint8_t* rdram, recomp_context* ctx) {
    const uint32_t family = static_cast<uint32_t>(ctx->r4);
    if (!answering(rdram) || family >= 9 || !g_jinjos_randomized.load(std::memory_order_relaxed)) {
        return 0;
    }
    ctx->r2 = g_jinjos[family].load(std::memory_order_relaxed);
    log_answer("family", family, static_cast<uint32_t>(ctx->r2));
    return 1;
}
