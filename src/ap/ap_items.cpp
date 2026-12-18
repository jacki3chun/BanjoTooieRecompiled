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
// The progressive moves give the bits of their sequence in order.
//
// Moves are the server's to give ("managed"): their bits are kept exactly as
// received, set or cleared, and the game's own writes to them are dropped
// (func_800DA3B8, every flag write). That takes away moves a save learned the
// vanilla way, and the BK moves a new game starts with when they're
// randomized. Managed: the BT moves (silos the seed doesn't randomize hold
// their own move, so those come from the server too), Roysten's two, Blue Eggs
// when moves are randomized, and the BK moves per randomize_bk_moves. Not yet:
// Amaze-O-Gaze, the Dino roar and Breegull Bash, whose locations the port
// can't see yet; their items are only ever set.
//
// Jamjars' silos teach a move by setting its bit, and Cheato gives a cheat
// the same way, so in the game "given here" and "have it" are one flag
// (ap_splits.inc). The AP patch splits them, and so do we: the giver's write
// of the bit is its location's check (and is dropped), and while the giver
// runs (chsilo, chcheato and chcheatomenu, bracketed by tooie_ap_scope_begin
// and _end), reading the bit answers whether its location is checked, so an
// item received before its location was visited can still be given there.
// The cheats are managed like the moves (Cheato's rewards the seed doesn't
// randomize hold their own cheat).
//
// The collectibles that are also spent (honeycombs, Cheato pages, tickets,
// doubloons, beans) are an inventory too, kept obfuscated in the block at
// *0x8012B250; it is kept at what was received minus what was spent (read from
// the flags the spending sets), as the AP patch does. Cheato's pages are spent
// by his rewards, so 5 per Cheato location checked.
//
// The client (UI thread) publishes the items; the hooks and on_frame (game
// thread) read them.

#include <algorithm>
#include <array>
#include <chrono>
#include <string>
#include <iterator>
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <unordered_map>
#include <vector>

#include "ap.h"
#include "funcs.h"
#include "recomp.h"
#include "tooie_recomp.h"
#include "ultramodern/ultramodern.hpp"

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
constexpr int64_t kIceKey = 1230799;
// Chuffy, when the seed randomizes him: beating Old King Coal (chboilerboss
// sets flag 0x86) is the location; the item is that flag outside the boss
// (calling Chuffy at a station, chtimetable) and the train raised in Glitter
// Gulch Mine (0x95, which Mumbo's Levitate sets in vanilla).
constexpr int64_t kChuffy = 1230796;
constexpr uint16_t kChuffyFreedBit = 0x86 - 0x28, kTrainRaisedBit = 0x95 - 0x28;
// Stop 'n' Swop items that are flag bits: the two Mystery Eggs, and what
// Heggy hatches from them (Breegull Bash, Homing Eggs). Always the server's:
// a seed that doesn't randomize them still places them where they belong.
constexpr int64_t kStopNSwapBits[] = {1230803, 1230804, 1230800, 1230802};
// The BK cartridges by kind (chbkcart): what hitting each one checks.
constexpr int64_t kCartLocations[] = {1230958 /* Ice Key */, 1230957 /* Blue Egg */, 1230956 /* Pink Egg */};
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

// kScopeAny: the giver isn't known, any write by the game is the check (and
// reads stay the item's).
enum Scope : int { kScopeAny = -1, kScopeNone = 0, kScopeSilo = 1, kScopeCheato = 2, kScopeHoneyB = 3, kScopeWarp = 4, kScopeSwitch = 5, kScopeCart = 6, kScopeBoiler = 7,
                   kScopeRelicStatue = 8, kScopeRelicLobby = 9 };

struct Split {
    int64_t location;
    uint8_t byte;
    uint8_t bit;
    const char* name;
    int scope;
};

constexpr Split kSplits[] = {
#include "ap_splits.inc"
};
constexpr size_t kSplitCount = std::size(kSplits);

// Progressive moves: each one received gives the next item of its sequence
// (the original client's AP_PROGRESSIVE_SEQUENCE).
struct Progressive {
    int64_t id;
    std::array<int64_t, 5> sequence;  // 0 ends it
};
constexpr Progressive kProgressive[] = {
    {1230828, {1230820, 1230757}},                            // Beak Buster: Bill Drill
    {1230829, {1230756, 1230759, 1230763, 1230767}},          // eggs: fire, grenade, ice, clockwork
    {1230830, {1230826, 1230821, 1230768, 1230773}},          // shoes
    {1230831, {1230810, 1230778, 1230777}},                   // swimming: dive, air, faster
    {1230832, {1230824, 1230800}},                            // bash: rat-a-tat, Breegull Bash
    {1230782, {1230811, 1230827, 1230760}},                   // flight
    {1230783, {1230813, 1230755}},                            // egg aim
    {1230784, {1230810, 1230766, 1230765, 1230778, 1230777}}, // adv. water training
    {1230785, {1230813, 1230779, 1230755, 1230754}},          // adv. egg aiming
};

// Moves whose bits are the server's (see the top of the file).
constexpr int64_t kManagedBtMoves[] = {
    1230753, 1230754, 1230755, 1230756, 1230757, 1230758, 1230759, 1230760, 1230761,
    1230762, 1230763, 1230764, 1230765, 1230766, 1230767, 1230768, 1230769, 1230770,
    1230771, 1230772, 1230773, 1230774, 1230775, 1230776,  // the 24 silo moves
    1230777, 1230778,                                      // Roysten: faster swimming, double air
    1230917, 1230918, 1230919, 1230920, 1230921,           // Cheato's cheats
    1230779, 1230780,                                      // Amaze-O-Gaze, the Baby T-Rex roar
};
constexpr int64_t kBlueEggs = 1230823;
constexpr int64_t kTalonTrot = 1230815;
constexpr int64_t kTallJump = 1230816;
constexpr int64_t kBkMoves[] = {
    1230810, 1230811, 1230812, 1230813, 1230814, 1230815, 1230816, 1230817, 1230818,
    1230819, 1230820, 1230821, 1230822, 1230824, 1230825, 1230826, 1230827,
};
// randomize_bk_moves
constexpr int64_t kBkNone = 0;
constexpr int64_t kBkMcJiggySpecial = 1;

// Published by the client, read on the game thread.
std::atomic<bool> g_active{false};
std::atomic<bool> g_jinjos_randomized{true};
std::atomic<uint32_t> g_jiggies{0};
std::atomic<uint32_t> g_honeycombs{0};
std::atomic<uint32_t> g_pages{0};
std::atomic<uint32_t> g_doubloons{0};
std::atomic<uint32_t> g_notes{0};
std::array<std::atomic<uint32_t>, 9> g_jinjos{};

constexpr uint32_t kFlagCount = kFlagBlockSize * 8U;
// Bits are numbered byte * 8 + bit; the game numbers flags in this block from
// 0x28 more (func_800DA298 reads flags 0x29-0x5A4 here as flag - 0x28).
constexpr int32_t kFirstBlockFlag = 0x28;

std::mutex g_bits_mutex;
std::vector<uint16_t> g_set_bits;    // received: keep set
std::vector<uint16_t> g_clear_bits;  // managed and not received: keep clear
std::array<bool, kFlagCount> g_managed{};

std::array<std::atomic<bool>, kSplitCount> g_split_checked{};

// Honey B's level and the extra health are one value in the game (3 bits at
// flag 0x4EA, block byte 0x98 bits 2-4, read and raised through the gcextra
// overlay's entries 0 and 2; 5 at most). With her rewards randomized, health is
// the Health Upgrades received, and while she runs (chhoneyb) her level is how
// many of her rewards are checked; raising it checks the next ones instead.
constexpr int64_t kHoneyBRewards[] = {1230997, 1230998, 1230999, 1231000, 1231001};
constexpr size_t kHoneyBCount = std::size(kHoneyBRewards);
constexpr int64_t kHealthUp = 1230916;
constexpr int64_t kRelic = 1230923;
constexpr uint32_t kKindRelics = 5;
std::atomic<uint32_t> g_relics{0};
// The options the original ROM patch applies to the game (see SlotOptions).
std::atomic<bool> g_relics_randomized{false};
std::atomic<int32_t> g_relics_chamber{10};
std::atomic<int32_t> g_relics_boss{20};
std::atomic<int32_t> g_tower_of_tragedy{0};
std::atomic<bool> g_speed_up_minigames{false};
std::atomic<bool> g_easy_canary{false};
std::atomic<bool> g_backdoors{false};
std::atomic<bool> g_gi_frontdoor{false};
std::atomic<bool> g_skip_klungo{false};
std::atomic<bool> g_auto_cheats{false};
// Jamjars' silo costs by location (set_silo_costs); read on the game thread.
std::mutex g_silo_costs_mutex;
std::unordered_map<int64_t, int32_t> g_silo_costs;
constexpr int64_t kFirstJamjarsSilo = 1230753, kLastJamjarsSilo = 1230776;
constexpr uint32_t kHealthByte = 0x98U;
constexpr uint32_t kHealthShift = 2;
std::array<std::atomic<bool>, kHoneyBCount> g_honeyb_checked{};
std::atomic<bool> g_ice_key_checked{false};
std::atomic<bool> g_honeyb_managed{false};
// Isle o' Hags' silos and the warp pads, when the seed randomizes them: their
// tags are split locations, and their bits are managed (kept as received).
std::atomic<bool> g_silos_split{false};
std::atomic<bool> g_warps_split{false};
std::atomic<bool> g_stations_split{false};
std::atomic<bool> g_chuffy_split{false};
// Nestsanity and signposts: the first collection of each nest, and the first
// reading of each signpost, is a check (found by map and marker id, the
// marker's word 0x6C >> 21).
struct MarkerCheck {
    uint16_t map;
    uint16_t id;
    int64_t location;
    const char* name;
};
constexpr MarkerCheck kNests[] = {
#include "ap_nests.inc"
};
constexpr MarkerCheck kSignposts[] = {
#include "ap_signposts.inc"
};
constexpr size_t kNestCount = std::size(kNests);
constexpr size_t kSignpostCount = std::size(kSignposts);
std::array<std::atomic<bool>, kNestCount> g_nest_checked{};
std::array<std::atomic<bool>, kSignpostCount> g_signpost_checked{};
std::atomic<bool> g_nestsanity{false};
std::atomic<bool> g_signposts{false};
constexpr uint32_t kCurrentMap = 0x80132DC2U;  // u16
constexpr int64_t kFirstStation = 1230790, kLastStation = 1230795;  // the same ids for locations and items
constexpr int64_t kFirstWorldItem = 1230944, kLastWorldItem = 1230952;  // a world's entrance open (0x6D..0x6E)
// Mumbo's spells and Humba's transformations, one per world and Isle o' Hags.
constexpr int64_t kFirstMumboItem = 1230855, kLastMumboItem = 1230863;
constexpr int64_t kFirstHumbaItem = 1230174, kLastHumbaItem = 1230182;
// func_800D035C's kind 3: Glowbos (17 = 16 and the Mega Glowbo).
constexpr uint32_t kKindGlowbos = 3;
std::atomic<bool> g_magic_randomized{false};
constexpr int64_t kFirstIohSiloLocation = 1231550, kLastIohSiloLocation = 1231556;
constexpr int64_t kFirstWarpLocation = 1231557, kLastWarpLocation = 1231595;
constexpr int64_t kFirstIohSiloItem = 1230870, kLastIohSiloItem = 1230876;
constexpr int64_t kFirstWarpItem = 1230877, kLastWarpItem = 1230915;
std::atomic<uint32_t> g_health_ups{0};

// HAG-1's fight open: block byte 0x6E bit 3 (the AP patch's item 110).
constexpr uint32_t kHag1OpenByte = 0x6EU;
constexpr uint8_t kHag1OpenMask = 1U << 3;
std::atomic<bool> g_hag1_open{false};

uint32_t honeyb_level() {
    uint32_t level = 0;
    while (level < kHoneyBCount && g_honeyb_checked[level].load(std::memory_order_relaxed)) ++level;
    return level;
}
int g_scope = kScopeNone;  // game thread only

// The spendable collectibles: received, and their slot in the inventory.
struct Spendable {
    uint32_t index;  // inventory slot; the game's item id is 0x40 + index
    std::atomic<uint32_t> received{0};
};
constexpr uint32_t kInventoryPointer = 0x8012B250U;
// Each slot is stored XORed with a halfword of the game's code here.
constexpr uint32_t kInventoryKeys = 0x800D1A04U;
Spendable g_honeycombs_held{9};
Spendable g_pages_held{10};
Spendable g_tickets_held{13};
Spendable g_doubloons_held{14};
Spendable g_beans_held{16};
Spendable g_ice_keys_held{19};  // item 0x53
constexpr int64_t kTicket = 1230922;
constexpr int64_t kBean = 1230924;

// One-time items: each one received takes effect once on each game file. What
// was applied is kept next to the seed's save file (<save>.ap-applied: lines
// of "file item count"), as the AP patch keeps it in its own save data.
enum OneShot { kEggNest, kFeatherNest, kGoldenEggNest, kOneShotCount };
constexpr int64_t kOneShotIds[kOneShotCount] = {1230806, 1230807, 1230805};
constexpr const char* kOneShotNames[kOneShotCount] = {"Egg Nest", "Feather Nest", "Golden Egg Nest"};
std::array<std::atomic<uint32_t>, kOneShotCount> g_oneshot_received{};
std::array<std::array<uint32_t, kOneShotCount>, 3> g_applied{};
std::filesystem::path g_applied_path;  // empty until read for this connection
bool g_applied_dirty = false;          // applied since last written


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

uint32_t rd16(uint8_t* rdram, uint32_t a) {
    return static_cast<uint16_t>(MEM_HU(0, static_cast<gpr>(static_cast<int32_t>(a))));
}
void wr16(uint8_t* rdram, uint32_t a, uint16_t v) {
    MEM_H(0, static_cast<gpr>(static_cast<int32_t>(a))) = static_cast<int16_t>(v);
}

// What the flags say was spent of each kind (the AP patch's rules).
uint32_t spent(uint8_t* rdram, uint32_t block, uint32_t index) {
    auto flag = [&](uint32_t byte, uint32_t bit) { return (rd8(rdram, block + byte) >> bit) & 1U; };
    switch (index) {
    case 9: {  // honeycombs: Honey B's upgrades cost 1, 3, 5, 7, 9
        const uint32_t level = g_honeyb_managed.load(std::memory_order_relaxed)
                                   ? honeyb_level()
                                   : (rd8(rdram, block + kHealthByte) >> kHealthShift) & 7U;
        return level * level;
    }
    case 10: {  // Cheato pages: 5 per reward
        uint32_t rewards = 0;
        for (size_t i = 0; i < kSplitCount; ++i) {
            if (kSplits[i].scope == kScopeCheato && g_split_checked[i].load(std::memory_order_relaxed)) ++rewards;
        }
        return rewards * 5;
    }
    case 13:  // tickets: all, once handed in
        return flag(0x04, 2) ? ~0U : 0;
    case 14:  // doubloons: Pawno's Jiggy and Cheato page, and two more
        return flag(0x11, 4) * 20 + flag(0x11, 5) * 5 + flag(0x13, 2) * 2 + flag(0x17, 0);
    case 16:  // beans: one per bean planted
        return flag(0x65, 7) + flag(0x65, 6);
    case 19:  // the Ice Key, once its vault is opened (flag 0x3E2)
        return flag(0x77, 2);
    default:
        return 0;
    }
}

void sync_inventory(uint8_t* rdram, uint32_t block) {
    const uint32_t inventory = rd32(rdram, kInventoryPointer);
    if ((inventory >> 24) != 0x80U || inventory + 0x40 > kRdramLimit) {
        return;
    }
    static const bool flag_log = [] { const char* e = std::getenv("BT_AP_FLAGLOG"); return e != nullptr && *e == '1'; }();
    if (flag_log) {  // the other slots too, for finding what an event gives
        static uint16_t last[24];
        static bool primed = false;
        for (uint32_t i = 0; i < 24; ++i) {
            const uint16_t v = static_cast<uint16_t>(rd16(rdram, inventory + i * 2U) ^ rd16(rdram, kInventoryKeys + i * 8U));
            if (primed && v != last[i]) tooie::ap::log_line("inventory slot %u changed: %u -> %u", i, last[i], v);
            last[i] = v;
        }
        primed = true;
    }
    for (Spendable* s : {&g_honeycombs_held, &g_pages_held, &g_tickets_held, &g_doubloons_held, &g_beans_held,
                         &g_ice_keys_held}) {
        const uint32_t received = s->received.load(std::memory_order_relaxed);
        const uint32_t used = spent(rdram, block, s->index);
        const uint32_t target = used >= received ? 0 : received - used;
        const uint32_t key = rd16(rdram, kInventoryKeys + s->index * 8U);
        const uint32_t slot = inventory + s->index * 2U;
        const uint32_t current = rd16(rdram, slot) ^ key;
        if (current != target) {
            wr16(rdram, slot, static_cast<uint16_t>(target ^ key));
            tooie::ap::log_line("inventory slot %u: %u -> %u (received %u, spent %u)", s->index, current, target,
                                received, used == ~0U ? received : used);
        }
    }
}

bool answering(uint8_t* rdram) {
    return g_active.load(std::memory_order_acquire) && rd8(rdram, kSaveSlot) < 3;
}

bool split_enabled(const Split& s);

// The flags the original ROM patch sets on each file load for these options
// (the same bits; it sets them once a load, these are kept set).
struct OptionBit {
    uint8_t byte;
    uint8_t mask;
};
constexpr OptionBit kBackdoorBits[] = {{0x2B, 0x04}, {0x11, 0x08}, {0x2B, 0x10}, {0x28, 0x04}, {0x5E, 0x08}, {0x6D, 0x02}};
constexpr OptionBit kSkipKlungoBits[] = {{0x5E, 0x03}};
constexpr OptionBit kSpeedUpMinigameBits[] = {{0x06, 0xC0}, {0x10, 0x36}, {0x68, 0x03}};
constexpr OptionBit kGiFrontdoorBits[] = {{0x30, 0x08}};
constexpr uint32_t kTowerByte = 0x83;  // bit 0: done; bits 2-4: the round
constexpr OptionBit kTowerSkipBits[] = {{0xAB, 0x7C}};

void set_option_bits(uint8_t* rdram, uint32_t block, const char* option, const OptionBit* bits, size_t count) {
    for (size_t i = 0; i < count; ++i) {
        const uint8_t v = static_cast<uint8_t>(rd8(rdram, block + bits[i].byte));
        if ((v & bits[i].mask) != bits[i].mask) {
            wr8(rdram, block + bits[i].byte, static_cast<uint8_t>(v | bits[i].mask));
            tooie::ap::log_line("%s: flag byte 0x%02X |= 0x%02X", option, bits[i].byte, bits[i].mask);
        }
    }
}

void apply_option_flags(uint8_t* rdram, uint32_t block) {
    if (g_backdoors.load(std::memory_order_relaxed)) set_option_bits(rdram, block, "backdoors", kBackdoorBits, std::size(kBackdoorBits));
    if (g_skip_klungo.load(std::memory_order_relaxed)) set_option_bits(rdram, block, "skip_klungo", kSkipKlungoBits, std::size(kSkipKlungoBits));
    if (g_speed_up_minigames.load(std::memory_order_relaxed)) {
        set_option_bits(rdram, block, "speed_up_minigames", kSpeedUpMinigameBits, std::size(kSpeedUpMinigameBits));
    }
    if (g_gi_frontdoor.load(std::memory_order_relaxed)) set_option_bits(rdram, block, "open_gi_frontdoor", kGiFrontdoorBits, std::size(kGiFrontdoorBits));
    // Tower of Tragedy: skipped (done, round 4) or started at round 3, until
    // the player gets further.
    if (const int32_t tot = g_tower_of_tragedy.load(std::memory_order_relaxed); tot != 0) {
        const uint8_t v = static_cast<uint8_t>(rd8(rdram, block + kTowerByte));
        if ((v & 1U) == 0) {
            if (tot == 2) {
                if (((v >> 2) & 7U) < 3) {
                    wr8(rdram, block + kTowerByte, static_cast<uint8_t>((v & 0xE3U) | 0x0CU));
                    tooie::ap::log_line("tower_of_tragedy: starts at round 3");
                }
            } else {
                set_option_bits(rdram, block, "tower_of_tragedy", kTowerSkipBits, std::size(kTowerSkipBits));
                wr8(rdram, block + kTowerByte, static_cast<uint8_t>((v & 0xE3U) | 0x10U | 1U));
                tooie::ap::log_line("tower_of_tragedy: skipped");
            }
        }
    }
}

} // namespace

namespace tooie::ap {

bool is_applied_item(int64_t id) {
    return id == kHealthUp || id == kTicket || id == kBean || id == kJiggy || id == kHoneycomb || id == kCheatoPage || id == kDoubloon ||
           id == kTrebleClef || id == kNotes || id == kBassClef || id == kRelic ||
           std::find(std::begin(kOneShotIds), std::end(kOneShotIds), id) != std::end(kOneShotIds) ||
           (id >= kFirstJinjo && id < kFirstJinjo + 9) || bit_items_by_id().count(id) != 0 ||
           std::any_of(std::begin(kProgressive), std::end(kProgressive),
                       [id](const Progressive& p) { return p.id == id; });
}

void set_received_items(const std::vector<int64_t>& items, const SlotOptions& options) {
    const bool jinjos_randomized = options.randomize_jinjos;
    uint32_t jiggies = 0, honeycombs = 0, pages = 0, doubloons = 0, notes = 0, tickets = 0, beans = 0, health_ups = 0,
             ice_keys = 0, relics = 0;
    std::array<uint32_t, 9> jinjos{};
    std::vector<uint16_t> bits;
    const auto& by_id = bit_items_by_id();
    auto bit_of = [&](int64_t id) -> int {
        auto it = by_id.find(id);
        return it == by_id.end() ? -1 : it->second->byte * 8 + it->second->bit;
    };

    // Progressive items become the items of their sequence.
    std::vector<int64_t> expanded;
    std::unordered_map<int64_t, size_t> progressive_seen;
    for (int64_t id : items) {
        const Progressive* prog = nullptr;
        for (const Progressive& p : kProgressive) {
            if (p.id == id) prog = &p;
        }
        if (prog == nullptr) {
            expanded.push_back(id);
            continue;
        }
        const size_t n = progressive_seen[id]++;
        if (n < prog->sequence.size() && prog->sequence[n] != 0) {
            expanded.push_back(prog->sequence[n]);
        }
    }

    std::array<uint32_t, kOneShotCount> one_shots{};
    for (int64_t id : expanded) {
        for (unsigned i = 0; i < kOneShotCount; ++i) {
            if (id == kOneShotIds[i]) ++one_shots[i];
        }
        if (id == kHealthUp) ++health_ups;
        else if (id == kTicket) ++tickets;
        else if (id == kBean) ++beans;
        else if (id == kJiggy) ++jiggies;
        else if (id == kHoneycomb) ++honeycombs;
        else if (id == kCheatoPage) ++pages;
        else if (id == kDoubloon) ++doubloons;
        else if (id == kNotes) notes += 5;
        else if (id == kIceKey) ++ice_keys;
        else if (id == kRelic) ++relics;
        else if (id == kChuffy) {
            if (options.randomize_chuffy) {
                bits.push_back(kChuffyFreedBit);
                bits.push_back(kTrainRaisedBit);
            }
        }
        else if (id == kBassClef) notes += 10;
        else if (id == kTrebleClef) notes += 20;
        else if (id >= kFirstJinjo && id < kFirstJinjo + 9) ++jinjos[static_cast<size_t>(id - kFirstJinjo)];
        else if (auto it = by_id.find(id); it != by_id.end()) {
            bits.push_back(static_cast<uint16_t>(it->second->byte * 8U + it->second->bit));
        }
    }
    for (unsigned i = 0; i < kOneShotCount; ++i) g_oneshot_received[i].store(one_shots[i], std::memory_order_relaxed);
    g_jiggies.store(jiggies, std::memory_order_relaxed);
    g_honeycombs.store(honeycombs, std::memory_order_relaxed);
    g_pages.store(pages, std::memory_order_relaxed);
    g_doubloons.store(doubloons, std::memory_order_relaxed);
    g_notes.store(notes, std::memory_order_relaxed);
    g_honeycombs_held.received.store(honeycombs, std::memory_order_relaxed);
    g_pages_held.received.store(pages, std::memory_order_relaxed);
    g_tickets_held.received.store(tickets, std::memory_order_relaxed);
    g_doubloons_held.received.store(doubloons, std::memory_order_relaxed);
    g_beans_held.received.store(beans, std::memory_order_relaxed);
    g_ice_keys_held.received.store(ice_keys, std::memory_order_relaxed);
    g_health_ups.store(health_ups, std::memory_order_relaxed);
    g_honeyb_managed.store(options.honeyb_rewards, std::memory_order_relaxed);
    g_silos_split.store(options.randomize_silos, std::memory_order_relaxed);
    g_warps_split.store(options.randomize_warp_pads, std::memory_order_relaxed);
    g_stations_split.store(options.randomize_stations, std::memory_order_relaxed);
    g_chuffy_split.store(options.randomize_chuffy, std::memory_order_relaxed);
    g_nestsanity.store(options.nestsanity, std::memory_order_relaxed);
    g_relics.store(relics, std::memory_order_relaxed);
    g_relics_randomized.store(options.randomize_green_relics, std::memory_order_relaxed);
    g_relics_chamber.store(static_cast<int32_t>(options.relics_chamber), std::memory_order_relaxed);
    g_relics_boss.store(static_cast<int32_t>(options.relics_boss), std::memory_order_relaxed);
    g_tower_of_tragedy.store(static_cast<int32_t>(options.tower_of_tragedy), std::memory_order_relaxed);
    g_speed_up_minigames.store(options.speed_up_minigames, std::memory_order_relaxed);
    g_easy_canary.store(options.easy_canary, std::memory_order_relaxed);
    g_backdoors.store(options.backdoors, std::memory_order_relaxed);
    g_gi_frontdoor.store(options.open_gi_frontdoor, std::memory_order_relaxed);
    g_skip_klungo.store(options.skip_klungo, std::memory_order_relaxed);
    g_auto_cheats.store(options.auto_enable_cheats, std::memory_order_relaxed);
    g_signposts.store(options.randomize_signposts, std::memory_order_relaxed);
    for (size_t i = 0; i < jinjos.size(); ++i) g_jinjos[i].store(jinjos[i], std::memory_order_relaxed);
    // Managed moves not received are kept clear.
    std::array<bool, kFlagCount> managed{};
    auto manage = [&](int64_t id) {
        if (int b = bit_of(id); b >= 0) managed[static_cast<size_t>(b)] = true;
    };
    for (int64_t id : kManagedBtMoves) manage(id);
    for (int64_t id : kStopNSwapBits) manage(id);
    if (options.randomize_silos) {
        for (int64_t id = kFirstIohSiloItem; id <= kLastIohSiloItem; ++id) manage(id);
    }
    if (options.randomize_warp_pads) {
        for (int64_t id = kFirstWarpItem; id <= kLastWarpItem; ++id) manage(id);
    }
    if (options.randomize_stations) {
        for (int64_t id = kFirstStation; id <= kLastStation; ++id) manage(id);
    }
    // With puzzles skipped, a world opens only by its item: Jiggywiggy's own
    // puzzle sets the same flag, and its write would open a world early.
    if (options.world_unlocks) {
        for (int64_t id = kFirstWorldItem; id <= kLastWorldItem; ++id) manage(id);
    }
    // With the magic randomized, a spell or transformation comes only as its
    // item: handing Mumbo or Humba a Glowbo would set the same flag. The
    // Glowbo count also reads 0 (tooie_ap_item_count), so they never take one.
    if (options.randomize_glowbos) {
        for (int64_t id = kFirstMumboItem; id <= kLastMumboItem; ++id) manage(id);
        for (int64_t id = kFirstHumbaItem; id <= kLastHumbaItem; ++id) manage(id);
    }
    g_magic_randomized.store(options.randomize_glowbos, std::memory_order_relaxed);
    if (options.randomize_chuffy) {
        managed[kChuffyFreedBit] = true;
        managed[kTrainRaisedBit] = true;
    }
    if (options.randomize_bt_moves || options.randomize_bk_moves != kBkNone) manage(kBlueEggs);
    if (options.randomize_bk_moves != kBkNone) {
        for (int64_t id : kBkMoves) {
            if (options.randomize_bk_moves == kBkMcJiggySpecial && (id == kTalonTrot || id == kTallJump)) continue;
            manage(id);
        }
    }
    std::array<bool, kFlagCount> have{};
    for (uint16_t b : bits) have[b] = true;
    std::vector<uint16_t> clear;
    for (uint32_t b = 0; b < kFlagCount; ++b) {
        if (managed[b] && !have[b]) clear.push_back(static_cast<uint16_t>(b));
    }
    {
        std::lock_guard<std::mutex> lock(g_bits_mutex);
        g_set_bits = std::move(bits);
        g_clear_bits = std::move(clear);
        g_managed = managed;
    }
    g_jinjos_randomized.store(jinjos_randomized, std::memory_order_relaxed);
    g_active.store(true, std::memory_order_release);

    uint32_t jinjo_total = 0;
    for (uint32_t n : jinjos) jinjo_total += n;
    log_line("items now: %u Jiggies, %u notes, %u honeycombs, %u Cheato pages, %u doubloons, %u tickets, "
             "%u beans, %u Health Upgrades, %u Jinjos%s",
             jiggies, notes, honeycombs, pages, doubloons, tickets, beans, health_ups, jinjo_total,
             jinjos_randomized ? "" : " (Jinjos not randomized: the game counts its own)");
}

void clear_received_items() {
    g_active.store(false, std::memory_order_release);
    std::lock_guard<std::mutex> lock(g_bits_mutex);
    g_set_bits.clear();
    g_clear_bits.clear();
    g_managed = {};
    for (auto& c : g_split_checked) c.store(false, std::memory_order_relaxed);
    for (auto& c : g_honeyb_checked) c.store(false, std::memory_order_relaxed);
    g_honeyb_managed.store(false, std::memory_order_relaxed);
    g_silos_split.store(false, std::memory_order_relaxed);
    g_warps_split.store(false, std::memory_order_relaxed);
    g_stations_split.store(false, std::memory_order_relaxed);
    g_chuffy_split.store(false, std::memory_order_relaxed);
    g_nestsanity.store(false, std::memory_order_relaxed);
    g_signposts.store(false, std::memory_order_relaxed);
    g_relics_randomized.store(false, std::memory_order_relaxed);
    g_magic_randomized.store(false, std::memory_order_relaxed);
    g_tower_of_tragedy.store(0, std::memory_order_relaxed);
    g_speed_up_minigames.store(false, std::memory_order_relaxed);
    g_easy_canary.store(false, std::memory_order_relaxed);
    g_backdoors.store(false, std::memory_order_relaxed);
    g_gi_frontdoor.store(false, std::memory_order_relaxed);
    g_skip_klungo.store(false, std::memory_order_relaxed);
    g_auto_cheats.store(false, std::memory_order_relaxed);
    for (auto& c : g_nest_checked) c.store(false, std::memory_order_relaxed);
    for (auto& c : g_signpost_checked) c.store(false, std::memory_order_relaxed);
    g_health_ups.store(0, std::memory_order_relaxed);
    g_hag1_open.store(false, std::memory_order_relaxed);
    for (auto& c : g_oneshot_received) c.store(0, std::memory_order_relaxed);
    g_applied_path.clear();
}

void set_hag1_open(bool open) {
    if (open && !g_hag1_open.exchange(true, std::memory_order_relaxed)) {
        tooie::ap::log_line("HAG-1's fight is open");
    }
}

const std::vector<int64_t>& split_locations() {
    static const std::vector<int64_t> ids = [] {
        std::vector<int64_t> v;
        for (const Split& s : kSplits) v.push_back(s.location);
        for (int64_t id : kHoneyBRewards) v.push_back(id);
        v.push_back(kCartLocations[0]);  // the Ice Key: no flag of its own
        for (const MarkerCheck& n : kNests) v.push_back(n.location);
        for (const MarkerCheck& s : kSignposts) v.push_back(s.location);
        return v;
    }();
    return ids;
}

bool location_is_split(int64_t id) {
    for (const Split& s : kSplits) {
        if (s.location == id) return split_enabled(s);
    }
    return false;
}

void set_split_checked(size_t index, bool checked) {
    if (index < kSplitCount) g_split_checked[index].store(checked, std::memory_order_relaxed);
    else if (index - kSplitCount < kHoneyBCount) g_honeyb_checked[index - kSplitCount].store(checked, std::memory_order_relaxed);
    else if (index - kSplitCount == kHoneyBCount) g_ice_key_checked.store(checked, std::memory_order_relaxed);
    else if (const size_t n = index - kSplitCount - kHoneyBCount - 1; n < kNestCount) g_nest_checked[n].store(checked, std::memory_order_relaxed);
    else if (n - kNestCount < kSignpostCount) g_signpost_checked[n - kNestCount].store(checked, std::memory_order_relaxed);
}

// Shuffled loading zones, as the AP patch's exit table (the client's
// apply_zone_warps): on map on_map, a warp to og_map at exit og_exit goes to
// to_map at exit to_exit instead, if the player has the moves it needs.
struct ZoneEntrance {
    const char* name;
    uint16_t map;
    uint8_t entrance;
    uint8_t exit;
    uint16_t exit_map;
    int64_t access[2];         // silo locations of the moves needed to enter
    int64_t reverse_access[2];
};
constexpr ZoneEntrance kZoneEntrances[] = {
    {"Mayahem Temple", 0xB8, 10, 2, 0x14F, {}, {}},
    {"Glitter Gulch Mine", 0xC7, 17, 2, 0x152, {}, {}},
    {"Witchyworld", 0xD6, 18, 2, 0x154, {}, {}},
    {"Jolly Roger's Lagoon - Town Center", 0x1A7, 3, 5, 0x155, {}, {}},
    {"Terrydactyland", 0x112, 23, 2, 0x15A, {}, {}},
    {"Outside Grunty Industries", 0x100, 9, 2, 0x15C, {}, {}},
    {"Hailfire Peaks", 0x127, 21, 6, 0x155, {}, {}},
    {"Cloud Cuckooland", 0x136, 20, 5, 0x15A, {}, {}},
    {"Cauldron Keep", 0x15D, 1, 3, 0x15C, {}, {}},
    {"Targitzan's Really Sacred Chamber", 0x17A, 1, 2, 0x178, {1230754}, {1230754}},  // Breegull Blaster
    {"Inside Chuffy's Boiler", 0x0D1, 1, 2, 0x0D0, {}, {}},
    {"Big Top Interior", 0x0F9, 1, 3, 0x0D6, {}, {}},
    {"Davy Jones' Locker", 0x0FC, 1, 0x28, 0x1A9, {1230759, 1230766}, {}},  // Grenade Eggs, Sub-Aqua Aiming
    {"Terry's Nest", 0x113, 5, 0x14, 0x112, {}, {}},
    {"Repair Depot", 0x110, 1, 3, 0x10F, {1230759}, {}},  // Grenade Eggs
    {"Chilli Billi Crater", 0x12B, 1, 0x16, 0x127, {1230763}, {}},  // Ice Eggs
    {"Chilly Willy Crater", 0x12C, 1, 0x0C, 0x128, {}, {}},
    {"Mingy Jongo Skull", 0x13F, 1, 0x09, 0x136, {}, {}},
};
struct ZoneWarp {
    uint16_t on_map, og_map, to_map;
    uint8_t og_exit, to_exit;
    const int64_t* access;  // 2 silo locations, 0 = none
};
std::mutex g_zones_mutex;
std::vector<ZoneWarp> g_zone_warps;

// The moves a shuffled entrance can need, by their Jamjars silo.
const char* move_name(int64_t silo) {
    switch (silo) {
    case 1230754: return "Breegull Blaster";
    case 1230759: return "Grenade Eggs";
    case 1230763: return "Ice Eggs";
    case 1230766: return "Sub-Aqua Egg Aiming";
    default: return "a move";
    }
}

const ZoneEntrance* zone_entrance(const std::string& name) {
    for (const ZoneEntrance& z : kZoneEntrances) {
        if (name == z.name) return &z;
    }
    return nullptr;
}

void set_loading_zones(const std::vector<std::pair<std::string, std::string>>& zones) {
    std::vector<ZoneWarp> warps;
    for (const auto& [from, to] : zones) {
        const ZoneEntrance* o = zone_entrance(from);
        const ZoneEntrance* n = zone_entrance(to);
        if (o == nullptr || n == nullptr) continue;
        warps.push_back({o->exit_map, o->map, n->map, o->entrance, n->entrance, n->access});
        warps.push_back({n->map, n->exit_map, o->exit_map, n->exit, o->exit, o->reverse_access});
        if (o->map == 0xC7) {  // GGM's second entrance from Pine Grove
            warps.push_back({o->exit_map, o->map, n->map, 16, n->entrance, n->access});
        }
    }
    std::lock_guard<std::mutex> lock(g_zones_mutex);
    g_zone_warps = std::move(warps);
}

void set_silo_costs(const std::unordered_map<int64_t, int32_t>& costs) {
    std::lock_guard<std::mutex> lock(g_silo_costs_mutex);
    g_silo_costs = costs;
}

std::filesystem::path applied_file() {
    std::filesystem::path p = ultramodern::get_save_file_path();
    if (p.empty()) return {};
    p.replace_extension(".ap-applied");
    return p;
}

void load_applied() {
    g_applied = {};
    g_applied_path = applied_file();
    std::ifstream in(g_applied_path);
    unsigned file = 0, item = 0, count = 0;
    while (in >> file >> item >> count) {
        if (file < 3 && item < kOneShotCount) g_applied[file][item] = count;
    }
}

void save_applied() {
    if (g_applied_path.empty()) return;
    std::ofstream out(g_applied_path, std::ios::trunc);
    for (unsigned f = 0; f < 3; ++f) {
        for (unsigned i = 0; i < kOneShotCount; ++i) {
            if (g_applied[f][i] != 0) out << f << ' ' << i << ' ' << g_applied[f][i] << '\n';
        }
    }
}

// A nest, as the AP patch gives one: ammo to the owned kind that is least full
// (count / maximum), by func_800D175C(0x40 + kind, amount).
void give_nest(uint8_t* rdram, recomp_context* ctx, uint32_t block, bool feathers) {
    const uint32_t b19 = rd8(rdram, block + 0x19U), b1a = rd8(rdram, block + 0x1AU);
    const uint32_t b1c = rd8(rdram, block + 0x1CU), b1e = rd8(rdram, block + 0x1EU);
    struct Kind { uint32_t kind; bool owned; uint32_t amount; };
    const Kind eggs[] = {{0, true, 20}, {1, ((b1e >> 6) & 1U) != 0, 10}, {3, ((b1e >> 1) & 1U) != 0, 10},
                         {2, ((b1e >> 2) & 1U) != 0, 10}, {4, ((b1e >> 4) & 1U) != 0, 1}};
    const Kind plumes[] = {{6, (((b19 >> 6) | (b1c >> 3)) & 1U) != 0, 20}, {7, ((b1a >> 7) & 1U) != 0, 2}};
    const Kind* kinds = feathers ? plumes : eggs;
    const size_t n = feathers ? std::size(plumes) : std::size(eggs);
    const uint32_t counts = rd32(rdram, 0x8012B250U);
    float best = 2.0f;
    const Kind* pick = nullptr;
    for (size_t i = 0; i < n; ++i) {
        if (!kinds[i].owned) continue;
        const uint32_t k = kinds[i].kind;
        const uint32_t have = (rd16(rdram, counts + 2U * k) ^ rd16(rdram, 0x800D1A04U + 8U * k)) & 0xFFFFU;
        const uint32_t most = rd16(rdram, 0x8011AF52U + 4U * k);
        const float ratio = static_cast<float>(have) / static_cast<float>(most == 0 ? 1U : most);
        if (ratio < best) {
            best = ratio;
            pick = &kinds[i];
        }
    }
    if (pick == nullptr) return;
    const recomp_context saved = *ctx;
    ctx->r4 = 0x40U + pick->kind;
    ctx->r5 = pick->amount;
    func_800D175C(rdram, ctx);
    *ctx = saved;
    tooie::ap::log_line("%s: %u of ammo kind %u", feathers ? "Feather Nest" : "Egg Nest", pick->amount, pick->kind);
}

// One received one-time item a frame takes effect on the loaded file.
void apply_one_shots(uint8_t* rdram, recomp_context* ctx, uint32_t block) {
    const uint32_t file = rd8(rdram, kSaveSlot);
    if (file >= 3) return;
    if (g_applied_path.empty()) load_applied();
    for (unsigned i = 0; i < kOneShotCount; ++i) {
        const uint32_t received = g_oneshot_received[i].load(std::memory_order_relaxed);
        uint32_t& applied = g_applied[file][i];
        if (applied >= received) continue;
        if (i == kGoldenEggNest) {
            // As the patch: once for any number of new ones (func_800F7C0C(0,
            // 0x5F, 60.0)).
            const recomp_context saved = *ctx;
            ctx->r4 = 0;
            ctx->r5 = 0x5F;
            ctx->r6 = 0x42700000U;
            func_800F7C0C(rdram, ctx);
            *ctx = saved;
            tooie::ap::log_line("Golden Egg Nest");
            applied = received;
        } else {
            give_nest(rdram, ctx, block, i == kFeatherNest);
            ++applied;
        }
        g_applied_dirty = true;
        return;
    }
    // Written once everything pending is applied, not once per item: a burst
    // of received items doesn't touch the disk every frame.
    if (g_applied_dirty) {
        g_applied_dirty = false;
        save_applied();
    }
}

// DeathLink. The active player is player object *(0x80135490 + 4 * index),
// index at 0x801354DC; its character (transformation) is the u16 at
// 0x801354E2. Deaths are the bs_setState states the game uses for dying.
namespace {
std::atomic<bool> g_death_link{false};
std::atomic<bool> g_kill_pending{false};   // another player died
std::atomic<int> g_deaths_to_send{0};
bool g_dying = false;                      // game thread: the player is in a death state
// game thread: when a DeathLink kill was done; a death soon after is its own
std::chrono::steady_clock::time_point g_link_kill{};
std::chrono::steady_clock::time_point g_last_death{};

constexpr uint32_t kPlayerIndex = 0x801354DCU;
constexpr uint32_t kPlayers = 0x80135490U;
constexpr uint32_t kCharacter = 0x801354E2U;
constexpr uint32_t kDrowning = 0x54;

bool is_death_state(uint32_t state) {
    switch (state) {
    case 0x41: case 0x43: case kDrowning: case 0x8A: case 0xAB: case 0xDB: case 0xDC: case 0xEB:
    case 0x101: case 0x102: case 0x103: case 0x104: case 0x120: case 0x12E: case 0x13C: case 0x182:
        return true;
    default:
        return false;
    }
}

// Maps where the original ROM patch holds a DeathLink kill back (it waits).
bool kill_held_on_map(uint32_t map) {
    switch (map) {
    case 0xC6: case 0xC8: case 0xC9: case 0xDE: case 0xDF: case 0xE0: case 0x10A: case 0x124: case 0x12E:
    case 0x12F: case 0x130: case 0x139: case 0x13B: case 0x13C: case 0x161: case 0x16F: case 0x170:
    case 0x17F: case 0x180: case 0x181: case 0x186:
        return true;
    default:
        return false;
    }
}

uint32_t active_player(uint8_t* rdram) {
    const uint32_t index = rd32(rdram, kPlayerIndex);
    if (index > 3) return 0;
    const uint32_t player = rd32(rdram, kPlayers + 4 * index);
    return (player >> 24) == 0x80U ? player : 0;
}

// A pending kill, done the way the original ROM patch does it: Mumbo is hit
// (func_800F79DC), anyone else starts drowning; held back on some maps and
// while a character 0x0B is in state 3.
// BT_WORLDOPEN_SELFTEST=<seconds>: test runs try to set two flags the server
// alone should give, that long after a file is loaded: Mayahem Temple's
// entrance (block byte 0x6D bit 2, as Jiggywiggy's puzzle does) and Mumbo's
// Mayahem Temple spell (byte 0x6A bit 7, as a Glowbo handed over does). Each is
// set first by the game's flag write (func_800DA3B8) and a second later
// straight in memory (as a save that already has it), and logged a frame
// later. When their items weren't received, neither should hold. The Glowbo
// count is logged too.
void world_open_selftest(uint8_t* rdram, recomp_context* ctx, uint32_t block) {
    static const double delay = [] {
        const char* v = std::getenv("BT_WORLDOPEN_SELFTEST");
        return v != nullptr ? std::atof(v) : -1.0;
    }();
    if (delay < 0) return;
    struct Target { const char* name; uint32_t byte; uint32_t bit; };
    static constexpr Target kTargets[] = {{"Mayahem Temple entrance", 0x6D, 2}, {"Mumbo's MT spell", 0x6A, 7}};
    static int step = 0;
    static auto start = std::chrono::steady_clock::now();
    static auto last = start;
    const auto now = std::chrono::steady_clock::now();
    const double since = std::chrono::duration<double>(now - start).count();
    const auto held = [&](const Target& t) { return (rd8(rdram, block + t.byte) & (1U << t.bit)) != 0 ? 1 : 0; };
    if (step == 0 && since >= delay) {
        for (const Target& t : kTargets) {
            const recomp_context saved = *ctx;
            ctx->r4 = static_cast<int32_t>(kFirstBlockFlag + t.byte * 8 + t.bit);
            ctx->r5 = 1;
            func_800DA3B8(rdram, ctx);
            *ctx = saved;
        }
        const recomp_context saved = *ctx;
        ctx->r4 = static_cast<int32_t>(kKindGlowbos);
        func_800D035C(rdram, ctx);
        const uint32_t glowbos = static_cast<uint32_t>(ctx->r2);
        *ctx = saved;
        tooie::ap::log_line("world selftest: game writes done; Glowbo count %u", glowbos);
        step = 1;
        last = now;
    } else if (step == 1) {
        for (const Target& t : kTargets) tooie::ap::log_line("world selftest: %s a frame after the game write: %d", t.name, held(t));
        step = 2;
    } else if (step == 2 && std::chrono::duration<double>(now - last).count() >= 1.0) {
        for (const Target& t : kTargets) wr8(rdram, block + t.byte, static_cast<uint8_t>(rd8(rdram, block + t.byte) | (1U << t.bit)));
        step = 3;
    } else if (step == 3) {
        for (const Target& t : kTargets) tooie::ap::log_line("world selftest: %s a frame after the memory write: %d", t.name, held(t));
        step = 4;
    }
}

void apply_death_link(uint8_t* rdram, recomp_context* ctx) {
    // BT_DEATH_SELFTEST=<seconds>: test runs die once that long after the
    // link is on, as if by themselves (the death is sent).
    static const double selftest = [] {
        const char* v = std::getenv("BT_DEATH_SELFTEST");
        return v != nullptr ? std::atof(v) : -1.0;
    }();
    static auto selftest_start = std::chrono::steady_clock::now();
    bool own = false;
    if (selftest >= 0 && g_death_link.load(std::memory_order_relaxed) &&
        std::chrono::duration<double>(std::chrono::steady_clock::now() - selftest_start).count() >= selftest) {
        own = true;
    }
    if (!own && (!g_kill_pending.load(std::memory_order_acquire) || g_dying)) return;
    if (kill_held_on_map(rd16(rdram, 0x8012B402U))) return;
    const uint32_t player = active_player(rdram);
    if (player == 0) return;
    // Held while the player has no state (cutscenes, such as a new file's
    // opening) or is already dying.
    const uint32_t movement = rd32(rdram, player + 0x120U);
    if ((movement >> 24) != 0x80U) return;
    const uint32_t state = rd32(rdram, movement + 4U);  // current state (+8: the one requested)
    if (state == 0 || is_death_state(state)) return;
    const uint32_t character = rd16(rdram, kCharacter);
    if (character == 0x0B && rd8(rdram, 0x801354F8U) == 3) return;
    if (own) {
        selftest_start = std::chrono::steady_clock::now() + std::chrono::hours(24 * 365);
    } else {
        g_kill_pending.store(false, std::memory_order_release);
        g_link_kill = std::chrono::steady_clock::now();
    }
    const recomp_context saved = *ctx;
    if (character == 0x11) {
        ctx->r4 = rd32(rdram, kPlayerIndex);
        ctx->r5 = 4;
        ctx->r6 = static_cast<int32_t>(0x80132ED0U);
        func_800F79DC(rdram, ctx);
    } else {
        ctx->r4 = static_cast<int32_t>(player);
        ctx->r5 = kDrowning;
        func_8009E5C8(rdram, ctx);
    }
    *ctx = saved;
    tooie::ap::log_line("DeathLink: killed (character 0x%X)", character);
}
} // namespace

void request_death_kill() {
    if (g_death_link.load(std::memory_order_relaxed)) g_kill_pending.store(true, std::memory_order_release);
}

int take_deaths_to_send() {
    return g_deaths_to_send.exchange(0, std::memory_order_acq_rel);
}

void set_death_link(bool on) {
    g_death_link.store(on, std::memory_order_relaxed);
    if (!on) g_kill_pending.store(false, std::memory_order_relaxed);
}

void apply_item_flags(uint8_t* rdram, recomp_context* ctx) {
    if (!g_active.load(std::memory_order_acquire)) {
        return;
    }
    const uint32_t block = rd32(rdram, kFlagBlockPointer);
    if ((block >> 24) != 0x80U || block + kFlagBlockSize > kRdramLimit) {
        return;
    }
    if (rd8(rdram, kSaveSlot) >= 3) {
        return;  // no file loaded
    }
    std::unique_lock<std::mutex> lock(g_bits_mutex);
    for (uint16_t flag : g_set_bits) {
        const uint32_t a = block + flag / 8U;
        const uint8_t mask = static_cast<uint8_t>(1U << (flag % 8U));
        const uint8_t v = static_cast<uint8_t>(rd8(rdram, a));
        if ((v & mask) == 0) {
            wr8(rdram, a, static_cast<uint8_t>(v | mask));
            // auto_enable_cheats: the Feather and Egg cheats are switched on
            // when they're first received (byte 0x08 bits 4/5 -> 0xA1).
            if (g_auto_cheats.load(std::memory_order_relaxed) && (flag == 0x08 * 8 + 4 || flag == 0x08 * 8 + 5)) {
                const uint8_t on = static_cast<uint8_t>(rd8(rdram, block + 0xA1U));
                wr8(rdram, block + 0xA1U, static_cast<uint8_t>(on | mask));
                tooie::ap::log_line("auto_enable_cheats: cheat bit %u switched on", flag % 8U);
            }
        }
    }
    apply_option_flags(rdram, block);
    for (uint16_t flag : g_clear_bits) {
        const uint32_t a = block + flag / 8U;
        const uint8_t mask = static_cast<uint8_t>(1U << (flag % 8U));
        const uint8_t v = static_cast<uint8_t>(rd8(rdram, a));
        if ((v & mask) != 0) {
            wr8(rdram, a, static_cast<uint8_t>(v & ~mask));
        }
    }
    sync_inventory(rdram, block);
    apply_one_shots(rdram, ctx, block);
    apply_death_link(rdram, ctx);
    // Its game flag write comes back to tooie_ap_flag_write, which takes the lock.
    lock.unlock();
    world_open_selftest(rdram, ctx, block);
    lock.lock();
    if (g_hag1_open.load(std::memory_order_relaxed)) {
        const uint8_t v = static_cast<uint8_t>(rd8(rdram, block + kHag1OpenByte));
        if ((v & kHag1OpenMask) == 0) wr8(rdram, block + kHag1OpenByte, static_cast<uint8_t>(v | kHag1OpenMask));
    }
    if (g_honeyb_managed.load(std::memory_order_relaxed)) {
        const uint32_t received = g_health_ups.load(std::memory_order_relaxed);
        const uint32_t target = received > kHoneyBCount ? static_cast<uint32_t>(kHoneyBCount) : received;
        const uint32_t v = rd8(rdram, block + kHealthByte);
        const uint32_t current = (v >> kHealthShift) & 7U;
        if (current != target) {
            wr8(rdram, block + kHealthByte,
                static_cast<uint8_t>((v & ~(7U << kHealthShift)) | (target << kHealthShift)));
            // The game's health refresh: every character's maximum from the new
            // value, and health refilled (as Honey B's upgrade does).
            const recomp_context saved = *ctx;
            func_800D517C(rdram, ctx);
            *ctx = saved;
            // Each character's health is 3 bytes from 0x8011B640 (-, health,
            // maximum); Banjo and Kazooie are character 1.
            tooie::ap::log_line("extra health: %u -> %u (%u Health Upgrades received), Banjo's maximum now %u",
                                current, target, received, rd8(rdram, 0x8011B645U));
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
    case kKindGlowbos:
        if (!g_magic_randomized.load(std::memory_order_relaxed)) return 0;
        value = 0;  // Glowbos are checks only; the magic is an item
        break;
    case kKindRelics:
        // Randomized relics: the temple doors count those received. A relic
        // statue disappears once its own location is collected, and the lobby
        // door no longer reacts to the count (as the original ROM patch does).
        if (!g_relics_randomized.load(std::memory_order_relaxed)) return 0;
        value = (g_scope == kScopeRelicStatue || g_scope == kScopeRelicLobby) ? 0 : g_relics.load(std::memory_order_relaxed);
        break;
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

// The giver's functions the game calls from outside, on entry: nonzero when
// this call opened the scope (the hook then runs the function and closes it).
extern "C" int tooie_ap_scope_begin(int scope) {
    if (g_scope != kScopeNone) return 0;
    g_scope = scope;
    return 1;
}

extern "C" void tooie_ap_scope_end(void) {
    g_scope = kScopeNone;
}

// gcextra's entries 0 (read the extra health) and 2 (raise it by a0), on entry:
// nonzero when answered here (Honey B running, her rewards randomized).
extern "C" int tooie_ap_extra_health(uint8_t* rdram, recomp_context* ctx, int entry) {
    (void)rdram;
    if (g_scope != kScopeHoneyB || !g_honeyb_managed.load(std::memory_order_relaxed) ||
        !g_active.load(std::memory_order_acquire)) {
        return 0;
    }
    const uint32_t level = honeyb_level();
    if (entry == 0) {
        ctx->r2 = level;
        return 1;
    }
    const int32_t by = static_cast<int32_t>(ctx->r4);
    std::vector<int64_t> ids;
    for (uint32_t i = level; by > 0 && i < level + static_cast<uint32_t>(by) && i < kHoneyBCount; ++i) {
        if (!g_honeyb_checked[i].exchange(true)) {
            tooie::ap::log_line("check: IoH: Honey B's Reward %u (location %lld, given)", i + 1,
                                static_cast<long long>(kHoneyBRewards[i]));
        }
        ids.push_back(kHoneyBRewards[i]);
    }
    tooie::ap::queue_checks(ids);
    return 1;
}

namespace {
bool split_enabled(const Split& s) {
    if (s.location >= kFirstIohSiloLocation && s.location <= kLastIohSiloLocation) {
        return g_silos_split.load(std::memory_order_relaxed);
    }
    if (s.location >= kFirstWarpLocation && s.location <= kLastWarpLocation) {
        return g_warps_split.load(std::memory_order_relaxed);
    }
    if (s.location >= kFirstStation && s.location <= kLastStation) {
        return g_stations_split.load(std::memory_order_relaxed);
    }
    if (s.location == kChuffy) return g_chuffy_split.load(std::memory_order_relaxed);
    return true;
}
// The split location whose item is this block bit, or -1 (also when the seed
// doesn't split it: then the bit is the vanilla game's).
int split_of_bit(int32_t bit) {
    for (size_t i = 0; i < kSplitCount; ++i) {
        if (kSplits[i].byte * 8 + kSplits[i].bit == bit) return split_enabled(kSplits[i]) ? static_cast<int>(i) : -1;
    }
    return -1;
}
int32_t block_bit_of_flag(int32_t flag) {
    const int32_t b = flag - kFirstBlockFlag;
    return b >= 0 && b < static_cast<int32_t>(kFlagCount) ? b : -1;
}
} // namespace

// func_800DA298 (read a game flag), on entry: a0 = flag.
extern "C" int tooie_ap_flag_read(uint8_t* rdram, recomp_context* ctx) {
    if (g_scope == kScopeNone || !answering(rdram)) return 0;
    // A BK cartridge also hides once its item was used: the Ice Key's vault
    // opened (0x3E2), the egg hatched (0x3E4, 0x3E6). With the items shuffled
    // that can happen before the cartridge was ever hit, so only its own
    // location decides.
    if (g_scope == kScopeCart) {
        const uint32_t flag = static_cast<uint32_t>(ctx->r4);
        if (flag == 0x3E2 || flag == 0x3E4 || flag == 0x3E6) {
            ctx->r2 = 0;
            return 1;
        }
    }
    const int32_t bit = block_bit_of_flag(static_cast<int32_t>(ctx->r4));
    const int split = bit < 0 ? -1 : split_of_bit(bit);
    if (split < 0 || kSplits[static_cast<size_t>(split)].scope != g_scope) return 0;
    ctx->r2 = g_split_checked[static_cast<size_t>(split)].load(std::memory_order_relaxed) ? 1 : 0;
    return 1;
}

// func_800DA3B8 (write a game flag), on entry: a0 = flag, a1 = value.
// Only while a save file is played: the title screen's demos set every move to
// play their recordings, and must be left alone. A split bit counts as its
// location's check only when its giver writes it; written from anywhere else
// it's an ordinary managed bit.
extern "C" int tooie_ap_flag_write(uint8_t* rdram, recomp_context* ctx) {
    if (!answering(rdram)) return 0;
    const int32_t bit = block_bit_of_flag(static_cast<int32_t>(ctx->r4));
    if (bit < 0) return 0;
    // BT_AP_FLAGLOG=1: every flag the game writes while a file is played
    // (for finding which flag an event sets).
    static const bool flag_log = [] { const char* e = std::getenv("BT_AP_FLAGLOG"); return e != nullptr && *e == '1'; }();
    if (flag_log) {
        tooie::ap::log_line("flag write 0x%03X = %u (byte 0x%02X bit %d, scope %d)", static_cast<uint32_t>(ctx->r4),
                            static_cast<uint32_t>(ctx->r5), bit >> 3, bit & 7, g_scope);
    }
    if (const int split = split_of_bit(bit);
        split >= 0 && static_cast<uint32_t>(ctx->r5) != 0 &&
        (kSplits[static_cast<size_t>(split)].scope == g_scope || kSplits[static_cast<size_t>(split)].scope == kScopeAny)) {
        const Split& s = kSplits[static_cast<size_t>(split)];
        if (!g_split_checked[static_cast<size_t>(split)].exchange(true)) {
            tooie::ap::log_line("check: %s (location %lld, given)", s.name, static_cast<long long>(s.location));
        }
        tooie::ap::queue_checks({s.location});
        return 1;
    }
    std::lock_guard<std::mutex> lock(g_bits_mutex);
    return g_managed[static_cast<size_t>(bit)] ? 1 : 0;  // the server's to give
}

// Whether a warp pad or an Isle o' Hags silo may take the player to another:
// func_80800064_chwarppad and func_8080015C_chsilo, on entry: a0 = the actor
// the player stands on, a1 = the destination's number. When the seed
// randomizes them, a destination is offered only if both its item and the
// item of the one the player stands on were received (managed bits, so the
// flag block holds exactly the items).
extern "C" int tooie_ap_travel_destination(uint8_t* rdram, recomp_context* ctx, int silo) {
    if (!answering(rdram)) return 0;
    if (!(silo ? g_silos_split : g_warps_split).load(std::memory_order_relaxed)) return 0;
    const uint32_t actor = static_cast<uint32_t>(ctx->r4);
    const int32_t dest = static_cast<int32_t>(ctx->r5);
    int32_t own_flag, dest_flag;
    bool self;
    if (silo) {
        const int32_t own = static_cast<int32_t>(rd32(rdram, actor + 0x6C) & 0x1FFU);
        self = dest == own;
        own_flag = own + 0x32C;
        dest_flag = dest + 0x32C;
    } else {
        // The world's first pad flag is 0x3AC + 5 * world; a pad's own number
        // counts from 0x33, a destination's from 1.
        const int32_t world = static_cast<int32_t>(rd32(rdram, actor + 0x2C));
        const int32_t own = static_cast<int32_t>((rd32(rdram, actor + 0x74) & 0xFFFFU) >> 7);
        self = dest + 0x32 == own;
        own_flag = 5 * world + own + 0x379;
        dest_flag = 5 * world + dest + 0x3AB;
    }
    const uint32_t block = rd32(rdram, kFlagBlockPointer);
    auto have = [&](int32_t flag) {
        const int32_t b = block_bit_of_flag(flag);
        return b >= 0 && ((rd8(rdram, block + static_cast<uint32_t>(b >> 3)) >> (b & 7)) & 1U) != 0;
    };
    ctx->r2 = (!self && have(own_flag) && have(dest_flag)) ? 1 : 0;
    return 1;
}



// A BK cartridge's own code (chbkcart): func_808004DC_chbkcart, on entry:
// a0 = the cartridge, a1 = the event. Event 0x40 is the hit that pops its
// item out; in the vanilla game the item can't be kept (it needs Banjo-
// Kazooie's Stop 'n' Swop), and with Archipelago the hit is the location.
extern "C" void tooie_ap_cart_event(uint8_t* rdram, recomp_context* ctx) {
    static const bool flag_log = [] { const char* e = std::getenv("BT_AP_FLAGLOG"); return e != nullptr && *e == '1'; }();
    if (flag_log && static_cast<uint32_t>(ctx->r5) != 0x9C) {
        tooie::ap::log_line("cartridge 0x%08X event 0x%X", static_cast<uint32_t>(ctx->r4), static_cast<uint32_t>(ctx->r5));
    }
    if (!answering(rdram) || static_cast<uint32_t>(ctx->r5) != 0x40) return;
    const uint32_t actor = static_cast<uint32_t>(ctx->r4);
    const uint32_t kind = ((rd32(rdram, actor + 0x74) & 0xFFFFU) >> 7) - 0x32U;
    if (kind >= std::size(kCartLocations)) return;
    const int64_t location = kCartLocations[kind];
    bool first = false;
    const char* name = "IoH: Ice Key";
    if (kind == 0) {
        first = !g_ice_key_checked.exchange(true);
    } else {
        for (size_t i = 0; i < kSplitCount; ++i) {
            if (kSplits[i].location == location) {
                first = !g_split_checked[i].exchange(true);
                name = kSplits[i].name;
            }
        }
    }
    if (first) tooie::ap::log_line("check: %s (location %lld, cartridge hit)", name, static_cast<long long>(location));
    tooie::ap::queue_checks({location});
}

// func_800D1A04 (how many of a spendable item), on entry: a0 = the item. In a
// cartridge's scope, the Ice Key's count answers whether its location is
// checked (the cartridge hides once it was opened).
extern "C" int tooie_ap_cart_inventory(uint8_t* rdram, recomp_context* ctx) {
    if (g_scope != kScopeCart || !answering(rdram) || static_cast<uint32_t>(ctx->r4) != 0x53) return 0;
    ctx->r2 = g_ice_key_checked.load(std::memory_order_relaxed) ? 1 : 0;
    return 1;
}

namespace {
// The marker's row in a nestsanity or signpost table, or -1.
template <size_t N>
int marker_check(uint8_t* rdram, const MarkerCheck (&table)[N], uint32_t marker) {
    if ((marker >> 24) != 0x80U || marker + 0x70U > kRdramLimit) return -1;
    const uint16_t map = static_cast<uint16_t>(rd16(rdram, kCurrentMap));
    const uint16_t id = static_cast<uint16_t>(rd32(rdram, marker + 0x6CU) >> 21);
    for (size_t i = 0; i < N; ++i) {
        if (table[i].map == map && table[i].id == id) return static_cast<int>(i);
    }
    return -1;
}
} // namespace

// func_80800144_chnests (a nest's ammo for the player), on entry: a0 = the
// nest's marker. With nestsanity, the first time each nest is collected is
// its check and gives no ammo (nonzero: the hook returns); later it gives
// the game's ammo again.
extern "C" int tooie_ap_nest_collect(uint8_t* rdram, recomp_context* ctx) {
    if (!answering(rdram) || !g_nestsanity.load(std::memory_order_relaxed)) return 0;
    const int i = marker_check(rdram, kNests, static_cast<uint32_t>(ctx->r4));
    if (i < 0) {
        tooie::ap::log_line("nest not in the table: map 0x%03X id %u", rd16(rdram, kCurrentMap),
                            rd32(rdram, static_cast<uint32_t>(ctx->r4) + 0x6CU) >> 21);
        return 0;
    }
    const MarkerCheck& n = kNests[static_cast<size_t>(i)];
    if (g_nest_checked[static_cast<size_t>(i)].exchange(true)) return 0;
    tooie::ap::log_line("check: %s (location %lld, given)", n.name, static_cast<long long>(n.location));
    tooie::ap::queue_checks({n.location});
    return 1;
}

// func_80800274_chsignpost (show a signpost's text), on entry: a0 = the
// signpost's marker. When the seed randomizes signposts, reading one is its
// check.
extern "C" void tooie_ap_signpost_read(uint8_t* rdram, recomp_context* ctx) {
    if (!answering(rdram)) return;
    const int i = marker_check(rdram, kSignposts, static_cast<uint32_t>(ctx->r4));
    // Its hint (signpost_hints) shows whether or not signposts are checks.
    if (i >= 0) tooie::ap::signpost_read(kSignposts[static_cast<size_t>(i)].location);
    if (!g_signposts.load(std::memory_order_relaxed)) return;
    if (i < 0) {
        tooie::ap::log_line("signpost not in the table: map 0x%03X id %u", rd16(rdram, kCurrentMap),
                            rd32(rdram, static_cast<uint32_t>(ctx->r4) + 0x6CU) >> 21);
        return;
    }
    const MarkerCheck& p = kSignposts[static_cast<size_t>(i)];
    if (!g_signpost_checked[static_cast<size_t>(i)].exchange(true)) {
        tooie::ap::log_line("check: %s (location %lld, given)", p.name, static_cast<long long>(p.location));
    }
    tooie::ap::queue_checks({p.location});
}

// func_80800F10_chclockworkmouse and func_8080115C_chhandcart (Canary Mary's
// races), at the constant 3.0 just loaded in at: easy_canary makes it 6.0, as
// the original ROM patch does.
extern "C" void tooie_ap_canary_constant(uint8_t* rdram, recomp_context* ctx) {
    if (answering(rdram) && g_easy_canary.load(std::memory_order_relaxed)) ctx->r1 = 0x40C00000;
}

// func_8080000C_chtemplebossdoor, where it sets the relics its chamber needs
// (t7 = 10 for the Slightly Sacred Chamber, t8 = 20 for the Really Sacred
// one): the seed's requirements instead.
extern "C" void tooie_ap_relic_requirement(uint8_t* rdram, recomp_context* ctx, int boss) {
    if (!answering(rdram)) return;
    if (boss) ctx->r24 = g_relics_boss.load(std::memory_order_relaxed);
    else ctx->r15 = g_relics_chamber.load(std::memory_order_relaxed);
}

// func_80800000_sumole (a Jamjars silo's cost in notes), on entry: a0 = the
// silo, a1 = its move table. The entry (16 bytes, chosen by the float at
// silo + 0x54) holds the move at +0xA, whose flag is move + 0xED; the silo
// location is the split row with that bit. Nonzero: answered with the seed's
// cost.
extern "C" int tooie_ap_silo_cost(uint8_t* rdram, recomp_context* ctx) {
    if (!answering(rdram)) return 0;
    const uint32_t silo = static_cast<uint32_t>(ctx->r4);
    const uint32_t table = static_cast<uint32_t>(ctx->r5);
    if ((silo >> 24) != 0x80U || (table >> 24) != 0x80U) return 0;
    const uint32_t raw = rd32(rdram, silo + 0x54U);
    float index_f;
    std::memcpy(&index_f, &raw, sizeof index_f);
    const int32_t index = static_cast<int32_t>(index_f);
    if (index < 0 || index > 64) return 0;
    const int32_t move = static_cast<int8_t>(rd8(rdram, table + static_cast<uint32_t>(index) * 16U + 0xAU));
    const int32_t bit = move + 0xED - kFirstBlockFlag;
    int64_t location = 0;
    for (const Split& sp : kSplits) {
        if (sp.byte * 8 + sp.bit == bit && sp.location >= kFirstJamjarsSilo && sp.location <= kLastJamjarsSilo) location = sp.location;
    }
    if (location == 0) return 0;
    std::lock_guard<std::mutex> lock(g_silo_costs_mutex);
    const auto it = g_silo_costs.find(location);
    if (it == g_silo_costs.end()) return 0;
    static int64_t last_logged = 0;
    if (last_logged != location) {
        last_logged = location;
        tooie::ap::log_line("silo cost: move %d (location %lld) costs %d notes", move, static_cast<long long>(location), it->second);
    }
    ctx->r2 = static_cast<uint32_t>(it->second);
    return 1;
}

// A map change (where = 0: gcsectionskip's warp, map and exit in the words at
// sp + 0x34 and sp + 0x38; where = 1: the bubble elevator's call to gcgoto,
// map a0 and exit a1): sends a shuffled loading zone where the seed says, as
// the AP ROM patch's redirect (0x8040E3B0) does. Its result tells
// gcsectionskip how to go on (the patch returns how far to skip ahead):
//   0  no shuffled zone here: the warp goes on as the game has it;
//   1  blocked (a move the way needs, or Chuffy derailed): the warp is turned
//      away (the patch's 0x528, func_808002A0_gcsectionskip);
//   2  redirected: the generic warp (0x24), not the zone's own warp type,
//      whose code was written for the zone's own destination;
//   3  redirected while the player is character 9: a direct gcgoto (0x80C).
// The bubble elevator ignores it, as the patch's does. After a match the
// patch also fixes two arrivals: Cloud Cuckooland's exits 9 and 0x16 swap in
// one of its states, and returning from Davy Jones' Locker (Jolly Roger's
// Lagoon, exit 0x28) picks the locker the game rolled. Not ported: its
// Isle o' Hags tunnel shortcuts (maps 0x141, 0x15B), which read the patch's
// own per-file data; those warps go on as in the game.
namespace {
enum ZoneResult : int { kZoneNone = 0, kZoneBlocked = 1, kZoneGeneric = 2, kZoneDirect = 3 };
constexpr uint32_t kCharacter = 0x801354E2U;  // u16

// Calls a game function with a0..a2, keeping the caller's registers.
uint32_t call_game(uint8_t* rdram, recomp_context* ctx, void (*fn)(uint8_t*, recomp_context*),
                   int32_t a0, int32_t a1 = 0, int32_t a2 = 0) {
    const recomp_context saved = *ctx;
    ctx->r4 = a0;
    ctx->r5 = a1;
    ctx->r6 = a2;
    fn(rdram, ctx);
    const uint32_t v0 = static_cast<uint32_t>(ctx->r2);
    *ctx = saved;
    return v0;
}

void zone_message(const std::string& text) {
    // Once per try (the warp is asked for every frame the player stands in it).
    static std::chrono::steady_clock::time_point last{};
    const auto now = std::chrono::steady_clock::now();
    if (now - last > std::chrono::seconds(4)) tooie::ap::show_message(text);
    last = now;
}
} // namespace

extern "C" int tooie_ap_zone_warp(uint8_t* rdram, recomp_context* ctx, int where) {
    if (!answering(rdram)) return kZoneNone;
    const uint32_t sp = static_cast<uint32_t>(ctx->r29);
    uint32_t map = where == 0 ? (rd32(rdram, sp + 0x34U) & 0xFFFFU) : (static_cast<uint32_t>(ctx->r4) & 0xFFFFU);
    uint32_t exit = where == 0 ? (rd32(rdram, sp + 0x38U) & 0xFFFFU) : (static_cast<uint32_t>(ctx->r5) & 0xFFFFU);
    const uint32_t og_map = map, og_exit = exit;
    const uint32_t current = rd16(rdram, 0x8012B402U);
    const uint32_t block = rd32(rdram, kFlagBlockPointer);
    if ((block >> 24) != 0x80U || block + kFlagBlockSize > kRdramLimit) return kZoneNone;
    int result = kZoneNone;
    {
        std::lock_guard<std::mutex> lock(tooie::ap::g_zones_mutex);
        for (const tooie::ap::ZoneWarp& w : tooie::ap::g_zone_warps) {
            if (w.on_map != current || w.og_map != map || w.og_exit != exit) continue;
            // As the patch: Terry's Nest's own warps are left alone in mode 10.
            const uint32_t key = (map << 8) | exit;
            if ((key == 0x11305U || key == 0x11214U || key == 0x11302U || key == 0x11604U) && rd16(rdram, kCharacter) == 10) {
                break;
            }
            map = w.to_map;
            exit = w.to_exit;
            int64_t missing = 0;
            for (int i = 0; i < 2 && missing == 0; ++i) {
                const int64_t need = w.access[i];
                if (need == 0) continue;
                for (const Split& sp_row : kSplits) {
                    if (sp_row.location == need && (rd8(rdram, block + sp_row.byte) & (1U << sp_row.bit)) == 0) missing = need;
                }
            }
            if (missing != 0) {
                tooie::ap::log_line("loading zone: map 0x%03X exit %u needs a move (location %lld); blocked", map, exit,
                                    static_cast<long long>(missing));
                zone_message(std::string("This way needs ") + tooie::ap::move_name(missing));
                result = kZoneBlocked;
            } else if (map == 0x0D0U && (rd8(rdram, block + 0x0DU) & 0x20U) == 0) {
                // Chuffy's cab while the train is derailed.
                tooie::ap::log_line("loading zone: map 0x0D0 while Chuffy is derailed; blocked");
                zone_message("You can't enter the Chuffin' train while it's derailed!");
                result = kZoneBlocked;
            } else {
                result = rd16(rdram, kCharacter) == 9 ? kZoneDirect : kZoneGeneric;
                tooie::ap::log_line("loading zone: map 0x%03X exit %u -> map 0x%03X exit %u%s", og_map, og_exit, map, exit,
                                    result == kZoneDirect ? " (direct)" : "");
            }
            break;
        }
    }
    // Cloud Cuckooland in state 2 (byte 0x7C bits 1-2): exits 9 and 0x16 swap.
    if (map == 0x136U && (rd8(rdram, block + 0x7CU) & 6U) == 2U) {
        if (exit == 9U) exit = 0x16U;
        else if (exit == 0x16U) exit = 9U;
    }
    // Back from Davy Jones' Locker: the exit of the locker the game rolled
    // (flag 0x3A4, 4 bits, 1-9), rolled here first if it hasn't been.
    if (map == 0x1A9U && result != kZoneNone && exit == 0x28U) {
        if ((rd8(rdram, block + 0x6FU) & 0x7FU) == 0) {
            uint32_t locker = call_game(rdram, ctx, func_800DC090, 0) & 0xFU;
            while (locker - 1U >= 9U) {
                call_game(rdram, ctx, func_800DA7A8, 0x39F, static_cast<int32_t>(call_game(rdram, ctx, func_800DC090, 0) & 0x1FU), 5);
                locker = call_game(rdram, ctx, func_800DC090, 0) & 0xFU;
            }
            call_game(rdram, ctx, func_800DA7A8, 0x3A4, static_cast<int32_t>(locker), 4);
        }
        static constexpr uint8_t kLockerExits[] = {40, 22, 35, 40, 23, 19, 36, 37, 21, 20};
        const uint32_t locker = call_game(rdram, ctx, func_800DA564, 0x3A4, 4);
        if (locker < sizeof kLockerExits) exit = kLockerExits[locker];
        tooie::ap::log_line("loading zone: Davy Jones' Locker's way back, locker %u, exit %u", locker, exit);
    }
    if (map != og_map || exit != og_exit) {
        if (where == 0) {
            MEM_W(0x34, static_cast<gpr>(static_cast<int32_t>(sp))) = static_cast<int32_t>(map);
            MEM_W(0x38, static_cast<gpr>(static_cast<int32_t>(sp))) = static_cast<int32_t>(exit);
        } else {
            ctx->r4 = map;
            ctx->r5 = exit;
        }
    }
    return result;
}

// func_80800AF8_chfactoryworkerdirty, after the Skivvy's index (v0) is known:
// that Skivvy is done (flag 0x42D + index). The index's location is the one
// the original client reads from that flag bit.
// bs_setState(a0 player, a1 state): a death of the active player is sent once
// (a death runs through several of these states, drowning then dying), unless
// a DeathLink caused it.
extern "C" void tooie_ap_set_state(uint8_t* rdram, recomp_context* ctx) {
    if (!tooie::ap::g_death_link.load(std::memory_order_relaxed) || !answering(rdram)) return;
    if (static_cast<uint32_t>(ctx->r4) != tooie::ap::active_player(rdram)) return;
    const uint32_t state = static_cast<uint32_t>(ctx->r5);
    if (!tooie::ap::is_death_state(state)) {
        tooie::ap::g_dying = false;
        return;
    }
    if (tooie::ap::g_dying) return;
    tooie::ap::g_dying = true;
    const auto now = std::chrono::steady_clock::now();
    if (now - tooie::ap::g_link_kill < std::chrono::seconds(15)) {
        tooie::ap::g_link_kill = {};
        tooie::ap::log_line("DeathLink: died from the link (state 0x%X), not sent", state);
    } else if (now - tooie::ap::g_last_death > std::chrono::seconds(8)) {
        tooie::ap::g_deaths_to_send.fetch_add(1, std::memory_order_acq_rel);
        tooie::ap::log_line("DeathLink: died (state 0x%X)", state);
    }
    tooie::ap::g_last_death = now;
}

extern "C" void tooie_ap_skivvy_done(uint8_t* rdram, recomp_context* ctx) {
    static constexpr int64_t kSkivvies[6] = {1231607, 1231606, 1231604, 1231605, 1231602, 1231603};
    const uint32_t index = static_cast<uint32_t>(ctx->r2);
    if (!answering(rdram) || index >= 6) return;
    tooie::ap::log_line("check: Skivvy %u done (location %lld)", index, static_cast<long long>(kSkivvies[index]));
    tooie::ap::queue_checks({kSkivvies[index]});
}
