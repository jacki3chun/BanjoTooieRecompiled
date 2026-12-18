#pragma once

// Archipelago support, shared between its parts:
//   ap_checks.cpp  watches the game's progress flags (game thread)
//   ap_client.cpp  the server connection and its screen (UI thread)
//   ap_items.cpp   applies the items the server sent (game thread)
//   ap_log.cpp     the log, <data folder>/ap_checks.log and stderr

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "recomp.h"

namespace tooie::ap {

// Called once per game frame, on the game thread (tooie_rt64_begin_frame).
void on_frame(uint8_t* rdram, recomp_context* ctx);

// Called once per rendered frame, on the UI thread (update_gfx in main.cpp).
void ui_update();

// The game's state the goal depends on, as of the last game frame (ap_checks.cpp).
// Thread-safe.
uint32_t current_map();
bool hag1_defeated();

// Called once before the game can start (main.cpp): sets up the choice of save
// file, which waits for the player to connect or play offline.
void install();

// Locations the game just checked, for the client to send. Thread-safe.
void queue_checks(const std::vector<int64_t>& location_ids);

// Asks the flag watcher to queue every location already set in the current
// save, on its next frame (after connecting, so nothing is left unsent).
void request_resend_all();

// Printf-style line to the log, timestamped. Thread-safe.
void log_line(const char* fmt, ...);
// A line on screen for a few seconds (items received and sent, hints, doors
// that need a move). Any thread.
void show_message(const std::string& text);
// A signpost was read (its location id): shows its hint, if the seed gave it
// one. Any thread.
void signpost_read(int64_t location);
// DeathLink (death_link). Any thread.
void request_death_kill();       // another player died: kill Banjo when it's safe
int take_deaths_to_send();       // deaths of ours since the last call
void set_death_link(bool on);
// Opens assets/tooie_tracker.html (next to the exe) in the default browser,
// connected to this server and slot.
void open_tracker_page(const std::string& server, const std::string& slot, const std::string& password);

// The slot's options that change how items apply (from the slot data).
struct SlotOptions {
    bool randomize_jinjos = true;
    bool randomize_bt_moves = true;
    int64_t randomize_bk_moves = 0;  // 0 none, 1 McJiggy special, 2 all
    bool honeyb_rewards = true;      // Honey B gives checks, health comes as items
    bool randomize_silos = false;     // Isle o' Hags' silos: tagging is a check, use is an item
    bool randomize_warp_pads = false; // the same for the warp pads
    bool randomize_stations = false;  // train switches: pressing is a check, the station an item
    bool randomize_chuffy = false;    // beating Old King Coal is a check, Chuffy an item
    bool nestsanity = false;          // a nest's first collection is a check
    bool randomize_signposts = false; // reading a signpost is a check
    bool randomize_glowbos = true;    // Mumbo's and Humba's magic are items, not Glowbo trades
    bool world_unlocks = false;       // puzzles skipped: worlds open by item, not by Jiggywiggy
    // Options the original ROM patch applies to the game itself.
    int64_t tower_of_tragedy = 1;     // 0 full, 1 skip, 2 from round 3
    bool speed_up_minigames = true;
    bool easy_canary = true;
    bool backdoors = false;
    bool open_gi_frontdoor = false;
    bool skip_klungo = false;
    bool auto_enable_cheats = false;
    bool randomize_green_relics = true;   // relics are items: the doors count those received
    int64_t relics_chamber = 10;          // relics for Targitzan's Slightly Sacred Chamber
    int64_t relics_boss = 20;             // and for his Really Sacred Chamber
};

// Items (ap_items.cpp). The client passes every item received so far, in
// order; from then on the game's collectible totals and the flag-bit items
// come from them. clear_received_items goes back to the game's own counts.
void set_received_items(const std::vector<int64_t>& items, const SlotOptions& options);
void clear_received_items();
// Jamjars' silo costs in notes, by silo location (from the slot data's
// jamjars_silo_costs; an empty map keeps the game's own costs).
void set_silo_costs(const std::unordered_map<int64_t, int32_t>& costs);
// Shuffled loading zones: custom_bt_data's loading_zones, as pairs of
// (entrance, where it now leads), by the apworld's region names.
void set_loading_zones(const std::vector<std::pair<std::string, std::string>>& zones);
// Whether HAG-1's fight is open (the client decides from the goal).
void set_hag1_open(bool open);
// The locations given by an actor whose state is also an item (Jamjars' silos
// and Cheato's rewards, whose check is the item's own bit, ap_splits.inc; then
// Honey B's rewards, whose count is the extra health), and whether each is checked (the client keeps these
// up to date from the server; ap_items.cpp marks one when it's given).
const std::vector<int64_t>& split_locations();
void set_split_checked(size_t index, bool checked);
// Whether this flag location is split in this seed (its bit holds an item, and
// the check is detected where the game gives it): the flag scan skips it.
bool location_is_split(int64_t id);
// Whether the port applies this item yet.
bool is_applied_item(int64_t id);
// Sets the flag-bit items in the flag block; once per game frame.
void apply_item_flags(uint8_t* rdram, recomp_context* ctx);

} // namespace tooie::ap
