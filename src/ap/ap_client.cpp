// Archipelago client: the connection screen shown when the game starts, the
// server session (APCpp), and sending the checks ap_checks.cpp queues.
//
// Everything here runs on the UI thread, from ui_update (update_gfx in
// main.cpp), except queue_checks, which the game thread calls. APCpp runs the
// websocket on its own thread and keeps checks queued until it is connected.
//
// Received items go to ap_items.cpp, which applies them to the game.

#include <json/value.h>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <cstdlib>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#include "Archipelago.h"
#include "ap.h"
#include "recompui/recompui.h"
#include "recompui/config.h"
#include "elements/ui_label.h"
#include "elements/ui_text_input.h"
#include "elements/ui_toggle.h"
#include "ultramodern/ultramodern.hpp"
#include "util/file.h"

// Set by the runtime when the program is closing.
extern std::atomic_bool exited;

namespace {

// The game name the apworld registers. The fork keeps the original's name for
// now, so seeds from the original apworld can be used to test; it changes
// together with the apworld when that gets its own name.
constexpr const char* kGameName = "Banjo-Tooie Recompiled";
constexpr const char* kDefaultServer = "archipelago.gg:38281";

enum class Phase {
    Menu,        // waiting for the player to connect or play offline
    Connecting,
    Connected,
    Offline,
};

Phase g_phase = Phase::Menu;
AP_State* g_ap = nullptr;
bool g_was_authenticated = false;
size_t g_items_seen = 0;
bool g_items_published = false;
tooie::ap::SlotOptions g_options;

// The goal (yaml victory_condition) and its lengths.
enum Goal : int64_t {
    kGoalHag1 = 0,
    kGoalMinigameHunt = 1,
    kGoalBossHunt = 2,
    kGoalJinjoFamilyRescue = 3,
    kGoalWonderwing = 4,
    kGoalTokenHunt = 5,
    kGoalBossHuntAndHag1 = 6,
};
struct GoalOptions {
    int64_t goal = kGoalHag1;
    int64_t minigame_hunt_length = -1;
    int64_t boss_hunt_length = -1;
    int64_t jinjo_family_rescue_length = -1;
    int64_t token_hunt_length = -1;
};
GoalOptions g_goal;
bool g_open_hag1 = true;  // yaml open_hag1
bool g_goal_sent = false;
uint32_t g_mumbo_tokens = 0;
constexpr int64_t kMumboToken = 1230798;
constexpr uint32_t kEndGameMap = 0x191;

// The Mumbo Token locations that come with another location's check, for the
// goals that have them (as the original client's mumbo_tokens_loc).
struct TokenLocation {
    int64_t with;   // the location whose check brings it
    int64_t token;  // the token location
    int kind;       // 0 minigame (goals 1, 4), 1 boss (2, 4, 6), 2 Jinjo family (3, 4)
};
constexpr TokenLocation kTokenLocations[] = {
    {1230598, 1230968, 0}, {1230610, 1230969, 0}, {1230616, 1230970, 0}, {1230617, 1230971, 0},
    {1230619, 1230972, 0}, {1230620, 1230973, 0}, {1230626, 1230974, 0}, {1230641, 1230975, 0},
    {1230648, 1230976, 0}, {1230654, 1230977, 0}, {1230663, 1230978, 0}, {1230668, 1230979, 0},
    {1230670, 1230980, 0}, {1230673, 1230981, 0}, {1230749, 1230982, 0},
    {1230596, 1230960, 1}, {1230606, 1230961, 1}, {1230618, 1230962, 1}, {1230632, 1230963, 1},
    {1230639, 1230964, 1}, {1230745, 1230965, 1}, {1230656, 1230966, 1}, {1230666, 1230967, 1},
    {1230676, 1230983, 2}, {1230677, 1230984, 2}, {1230678, 1230985, 2}, {1230679, 1230986, 2},
    {1230680, 1230987, 2}, {1230681, 1230988, 2}, {1230682, 1230989, 2}, {1230683, 1230990, 2},
    {1230684, 1230991, 2},
};

// Checks from the game thread.
std::mutex g_queue_mutex;
std::set<int64_t> g_queue;

// With puzzles skipped (yaml skip_puzzles), a world opens with an item at its
// "World N Unlocked" location, checked once the Jiggies received reach the
// world's cost: slot data custom_bt_data.world_order (world -> location) and
// .world_requirements (world -> Jiggies), as the original client's
// check_world_entrances_open.
struct WorldUnlock {
    const char* world;
    int64_t location;
    int64_t cost;
};
std::vector<WorldUnlock> g_world_unlocks;
uint32_t g_jiggies_received = 0;
constexpr int64_t kJiggy = 1230515;

void read_world_unlocks() {
    static constexpr std::pair<const char*, int64_t> kWorlds[] = {
        {"Mayahem Temple", 1}, {"Glitter Gulch Mine", 4}, {"Witchyworld", 8},
        {"Jolly Roger's Lagoon", 14}, {"Jolly Roger's Lagoon - Town Center", 14}, {"Terrydactyland", 20},
        {"Grunty Industries", 28}, {"Outside Grunty Industries", 28}, {"Hailfire Peaks", 36},
        {"Cloud Cuckooland", 45}, {"Cauldron Keep", 55},
    };
    g_world_unlocks.clear();
    try {
        const uintptr_t data = AP_GetSlotDataRaw(g_ap, "custom_bt_data");
        if (!AP_AccessSlotDataRawDictHasMember(g_ap, data, "world_order")) {
            return;
        }
        const uintptr_t order = AP_AccessSlotDataRawDict(g_ap, data, "world_order");
        const bool have_costs = AP_AccessSlotDataRawDictHasMember(g_ap, data, "world_requirements");
        const uintptr_t costs = have_costs ? AP_AccessSlotDataRawDict(g_ap, data, "world_requirements") : 0;
        for (const auto& [world, default_cost] : kWorlds) {
            if (!AP_AccessSlotDataRawDictHasMember(g_ap, order, world)) {
                continue;
            }
            WorldUnlock w{world, AP_AccessSlotDataRawInt(g_ap, AP_AccessSlotDataRawDict(g_ap, order, world)),
                          default_cost};
            if (have_costs && AP_AccessSlotDataRawDictHasMember(g_ap, costs, world)) {
                w.cost = AP_AccessSlotDataRawInt(g_ap, AP_AccessSlotDataRawDict(g_ap, costs, world));
            }
            g_world_unlocks.push_back(w);
        }
    } catch (...) {
        g_world_unlocks.clear();
    }
}

constexpr int64_t kFirstJamjarsSilo = 1230753, kLastJamjarsSilo = 1230776;  // their locations

// Jamjars' silo costs: custom_bt_data's jamjars_silo_costs, keyed by the
// silo's location id (as a string).
void read_silo_costs() {
    std::unordered_map<int64_t, int32_t> costs;
    try {
        const uintptr_t data = AP_GetSlotDataRaw(g_ap, "custom_bt_data");
        if (AP_AccessSlotDataRawDictHasMember(g_ap, data, "jamjars_silo_costs")) {
            const uintptr_t table = AP_AccessSlotDataRawDict(g_ap, data, "jamjars_silo_costs");
            for (int64_t id = kFirstJamjarsSilo; id <= kLastJamjarsSilo; ++id) {
                const std::string key = std::to_string(id);
                if (AP_AccessSlotDataRawDictHasMember(g_ap, table, key.c_str())) {
                    costs[id] = static_cast<int32_t>(AP_AccessSlotDataRawInt(g_ap, AP_AccessSlotDataRawDict(g_ap, table, key.c_str())));
                }
            }
        }
    } catch (...) {
        costs.clear();
    }
    std::string text;
    for (int64_t id = kFirstJamjarsSilo; id <= kLastJamjarsSilo; ++id) {
        if (auto it = costs.find(id); it != costs.end()) {
            text += (text.empty() ? "" : ", ") + std::to_string(id) + " " + std::to_string(it->second);
        }
    }
    tooie::ap::log_line("silo costs (notes): %s", text.empty() ? "the game's own" : text.c_str());
    tooie::ap::set_silo_costs(costs);
}

// Shuffled loading zones: custom_bt_data's loading_zones, entrance -> where
// it leads, by region name (the client's WORLD_MAP_ENTRANCES names).
void read_loading_zones() {
    static constexpr const char* kZoneNames[] = {
        "Mayahem Temple", "Glitter Gulch Mine", "Witchyworld", "Jolly Roger's Lagoon - Town Center",
        "Terrydactyland", "Outside Grunty Industries", "Hailfire Peaks", "Cloud Cuckooland", "Cauldron Keep",
        "Targitzan's Really Sacred Chamber", "Inside Chuffy's Boiler", "Big Top Interior", "Davy Jones' Locker",
        "Terry's Nest", "Repair Depot", "Chilli Billi Crater", "Chilly Willy Crater", "Mingy Jongo Skull",
    };
    std::vector<std::pair<std::string, std::string>> zones;
    try {
        const uintptr_t data = AP_GetSlotDataRaw(g_ap, "custom_bt_data");
        if (AP_AccessSlotDataRawDictHasMember(g_ap, data, "loading_zones")) {
            const uintptr_t table = AP_AccessSlotDataRawDict(g_ap, data, "loading_zones");
            for (const char* name : kZoneNames) {
                if (AP_AccessSlotDataRawDictHasMember(g_ap, table, name)) {
                    // A JSON value (not AP_AccessSlotDataRawString, whose text is a temporary's).
                    const auto* value = reinterpret_cast<const Json::Value*>(AP_AccessSlotDataRawDict(g_ap, table, name));
                    zones.emplace_back(name, value->asString());
                }
            }
        }
    } catch (...) {
        zones.clear();
    }
    std::string text;
    for (const auto& [from, to] : zones) {
        if (from != to) text += (text.empty() ? "" : "; ") + from + " -> " + to;
    }
    tooie::ap::log_line("loading zones: %s", text.empty() ? "as in the game" : text.c_str());
    tooie::ap::set_loading_zones(zones);
}

// Signpost hints (signpost_hints): custom_bt_data's hints, by the signpost's
// location id: the text, and the hinted location and its player for a
// CreateHints when should_add_hint (as the original client sends it).
struct SignHint {
    std::string text;
    int64_t location = -1;
    int player = -1;
    bool add = false;
};
std::mutex g_hints_mutex;
std::unordered_map<int64_t, SignHint> g_sign_hints;
std::set<int64_t> g_signs_read;       // read since the last update (game thread -> here)
std::set<int64_t> g_hints_sent;       // signposts whose hint went to the server this session
std::deque<std::chrono::steady_clock::time_point> g_hint_echoes_to_skip;  // AP thread only
std::unordered_map<int64_t, std::chrono::steady_clock::time_point> g_hint_shown;

void read_signpost_hints() {
    std::unordered_map<int64_t, SignHint> hints;
    try {
        const auto* data = reinterpret_cast<const Json::Value*>(AP_GetSlotDataRaw(g_ap, "custom_bt_data"));
        const Json::Value& table = (*data)["hints"];
        if (table.isObject()) {
            for (const std::string& key : table.getMemberNames()) {
                const Json::Value& h = table[key];
                SignHint hint;
                hint.text = h.isObject() ? h["text"].asString() : h.asString();
                if (h.isObject()) {
                    if (h["location_id"].isIntegral()) hint.location = h["location_id"].asInt64();
                    if (h["location_player_id"].isIntegral()) hint.player = h["location_player_id"].asInt();
                    hint.add = h["should_add_hint"].asBool();
                }
                hints[std::stoll(key)] = hint;
            }
        }
    } catch (...) {
        hints.clear();
    }
    tooie::ap::log_line("signpost hints: %zu", hints.size());
    std::lock_guard<std::mutex> lock(g_hints_mutex);
    g_sign_hints = std::move(hints);
    g_signs_read.clear();
    g_hints_sent.clear();
    g_hint_shown.clear();
}

// The signposts read since the last update: their hint on screen (again only
// after a while: the game reports a signpost every frame it's being read), and
// to the server once.
void handle_signposts_read() {
    // Decided under the lock, done after it: the game thread takes the same
    // lock when a signpost is read, and never waits on a send.
    std::vector<std::string> show;
    std::vector<std::pair<int, int64_t>> create;
    {
        std::lock_guard<std::mutex> lock(g_hints_mutex);
        const auto now = std::chrono::steady_clock::now();
        for (int64_t sign : g_signs_read) {
            const auto it = g_sign_hints.find(sign);
            if (it == g_sign_hints.end()) continue;
            const SignHint& hint = it->second;
            auto& shown = g_hint_shown[sign];
            const bool again = now - shown > std::chrono::seconds(20);
            shown = now;
            if (again) show.push_back(hint.text);
            if (hint.add && hint.location >= 0 && hint.player >= 0 && g_hints_sent.insert(sign).second) {
                create.emplace_back(hint.player, hint.location);
            }
        }
        g_signs_read.clear();
    }
    for (const std::string& text : show) {
        tooie::ap::log_line("signpost hint: %s", text.c_str());
        tooie::ap::show_message(text);
    }
    for (const auto& [player, location] : create) {
        // The server sends a new hint back: the signpost's text is already
        // on screen, so that echo isn't shown (read_server_messages).
        g_hint_echoes_to_skip.push_back(std::chrono::steady_clock::now() + std::chrono::seconds(10));
        AP_SendCreateHints(g_ap, player, {location});
        tooie::ap::log_line("signpost hint sent to the server: location %lld of player %d",
                            static_cast<long long>(location), player);
    }
}

// DeathLink both ways: someone else's death kills Banjo (when it's safe, on
// the game thread), and ours go to the server.
void handle_death_link() {
    if (AP_DeathLinkPending(g_ap)) {
        AP_DeathLinkClear(g_ap);
        tooie::ap::log_line("DeathLink received");
        tooie::ap::show_message("DeathLink: someone died, and so do you!");
        tooie::ap::request_death_kill();
    }
    for (int n = tooie::ap::take_deaths_to_send(); n > 0; --n) {
        AP_DeathLinkSend(g_ap);
        tooie::ap::log_line("DeathLink sent");
        tooie::ap::show_message("DeathLink: your death was sent to everyone");
    }
}

void check_world_unlocks() {
    std::vector<int64_t> ids;
    for (const WorldUnlock& w : g_world_unlocks) {
        if (g_jiggies_received >= w.cost && !AP_GetLocationIsChecked(g_ap, w.location)) {
            ids.push_back(w.location);
        }
    }
    if (ids.empty()) {
        return;
    }
    std::lock_guard<std::mutex> lock(g_queue_mutex);
    for (int64_t id : ids) {
        if (g_queue.insert(id).second) {
            for (const WorldUnlock& w : g_world_unlocks) {
                if (w.location == id) {
                    tooie::ap::log_line("check: %s unlocked (location %lld, %u of %lld Jiggies)", w.world,
                                        static_cast<long long>(id), g_jiggies_received,
                                        static_cast<long long>(w.cost));
                }
            }
        }
    }
}

bool goal_has_tokens(int kind) {
    switch (g_goal.goal) {
    case kGoalMinigameHunt: return kind == 0;
    case kGoalBossHunt: return kind == 1;
    case kGoalJinjoFamilyRescue: return kind == 2;
    case kGoalWonderwing: return true;
    case kGoalBossHuntAndHag1: return kind == 1;
    default: return false;
    }
}

// The connection screen.
recompui::ContextId g_menu = recompui::ContextId::null();
recompui::TextInput* g_server_input = nullptr;
recompui::TextInput* g_slot_input = nullptr;
recompui::TextInput* g_password_input = nullptr;
recompui::Toggle* g_tracker_toggle = nullptr;
recompui::Label* g_status_label = nullptr;
bool g_menu_shown = false;

// Button presses only record a request; ui_update acts on it.
enum class Request { None, Connect, Offline };
std::atomic<Request> g_request{Request::None};

struct ConnectInfo {
    std::string server = kDefaultServer;
    std::string slot = "Player1";
    std::string password;
    bool open_tracker = true;  // open the web tracker once connected
};

std::filesystem::path connect_file() {
    return recompui::file::get_app_folder_path() / "apconnect.txt";
}

// The last server, slot and password used, one per line, then tracker=1/0.
ConnectInfo load_connect_info() {
    ConnectInfo info;
    std::ifstream in(connect_file());
    if (in.good()) {
        std::string line;
        if (std::getline(in, line)) info.server = line;
        if (std::getline(in, line)) info.slot = line;
        if (std::getline(in, line)) info.password = line;
        if (std::getline(in, line)) info.open_tracker = line.rfind("tracker=0", 0) != 0;
    }
    for (std::string* s : {&info.server, &info.slot, &info.password}) {
        while (!s->empty() && (s->back() == '\r' || s->back() == '\n')) s->pop_back();
    }
    return info;
}

void save_connect_info(const ConnectInfo& info) {
    std::ofstream out(connect_file(), std::ios::trunc);
    out << info.server << "\n" << info.slot << "\n" << info.password << "\n"
        << "tracker=" << (info.open_tracker ? 1 : 0) << "\n";
}

// Runs fn with the menu's context open, restoring whatever was open before.
template <typename Fn>
void with_menu_open(Fn&& fn) {
    auto previous = recompui::try_close_current_context();
    g_menu.open();
    fn();
    g_menu.close();
    if (previous != recompui::ContextId::null()) {
        previous.open();
    }
}

void create_menu() {
    const ConnectInfo info = load_connect_info();

    auto previous = recompui::try_close_current_context();
    g_menu = recompui::create_context();
    g_menu.set_captures_input(true);
    g_menu.set_captures_mouse(true);
    g_menu.open();

    auto* root = g_menu.get_root_element();
    root->set_position(recompui::Position::Absolute);
    root->set_top(0.0f);
    root->set_right(0.0f);
    root->set_bottom(0.0f);
    root->set_left(0.0f);
    root->set_background_color(recompui::Color{0, 0, 0, 140});
    root->set_display(recompui::Display::Flex);
    root->set_flex_direction(recompui::FlexDirection::Column);
    root->set_justify_content(recompui::JustifyContent::Center);
    root->set_align_items(recompui::AlignItems::Center);

    auto* box = g_menu.create_element<recompui::Element>(root);
    box->set_display(recompui::Display::Flex);
    box->set_flex_direction(recompui::FlexDirection::Column);
    box->set_padding(32.0f);
    box->set_width(860.0f);
    box->set_border_width(4.0f);
    box->set_border_radius(16.0f);
    box->set_border_color(recompui::Color{255, 255, 255, 180});
    box->set_background_color(recompui::Color{8, 7, 13, 230});

    auto* title = g_menu.create_element<recompui::Label>(box, "Archipelago", recompui::LabelStyle::Large);
    title->set_margin_bottom(20.0f);

    auto add_input = [&](const char* label_text, const std::string& value, bool visible) {
        auto* label = g_menu.create_element<recompui::Label>(box, label_text, recompui::LabelStyle::Normal);
        label->set_font_size(28.0f);
        auto* input = g_menu.create_element<recompui::TextInput>(box, visible);
        input->set_font_size(28.0f);
        input->set_text(value);
        input->set_margin_top(8.0f);
        input->set_margin_bottom(20.0f);
        input->set_width(100.0f, recompui::Unit::Percent);
        return input;
    };
    g_server_input = add_input("Server Address:Port", info.server, true);
    g_slot_input = add_input("Slot Name", info.slot, true);
    g_password_input = add_input("Password", info.password, false);

    {
        auto* row = g_menu.create_element<recompui::Element>(box);
        row->set_display(recompui::Display::Flex);
        row->set_flex_direction(recompui::FlexDirection::Row);
        row->set_align_items(recompui::AlignItems::Center);
        row->set_gap(16.0f);
        row->set_margin_bottom(20.0f);
        g_tracker_toggle = g_menu.create_element<recompui::Toggle>(row, recompui::ToggleSize::Medium);
        g_tracker_toggle->set_checked(info.open_tracker);
        auto* label = g_menu.create_element<recompui::Label>(row, "Open the tracker in the browser when connected",
                                                             recompui::LabelStyle::Normal);
        label->set_font_size(24.0f);
    }

    g_status_label = g_menu.create_element<recompui::Label>(box, "Not connected", recompui::LabelStyle::Small);
    g_status_label->set_margin_bottom(16.0f);

    auto* buttons = g_menu.create_element<recompui::Element>(box);
    buttons->set_display(recompui::Display::Flex);
    buttons->set_flex_direction(recompui::FlexDirection::Row);
    buttons->set_justify_content(recompui::JustifyContent::SpaceBetween);
    buttons->set_gap(16.0f);

    auto* connect = g_menu.create_element<recompui::Button>(buttons, "Connect", recompui::ButtonStyle::Primary);
    connect->add_pressed_callback([] { g_request.store(Request::Connect); });
    auto* offline = g_menu.create_element<recompui::Button>(buttons, "Play Offline", recompui::ButtonStyle::Secondary);
    offline->add_pressed_callback([] { g_request.store(Request::Offline); });

    g_menu.close();
    if (previous != recompui::ContextId::null()) {
        previous.open();
    }
}

void set_menu_shown(bool shown) {
    if (g_menu == recompui::ContextId::null() || shown == g_menu_shown) {
        return;
    }
    if (shown) {
        recompui::show_context(g_menu, "");
    } else {
        recompui::hide_context(g_menu);
    }
    g_menu_shown = shown;
}

void set_status(const std::string& text) {
    if (g_status_label == nullptr) {
        return;
    }
    with_menu_open([&] { g_status_label->set_text(text); });
}

void stop_session() {
    if (g_ap != nullptr) {
        AP_Stop(g_ap);
        AP_Free(g_ap);
        g_ap = nullptr;
    }
    g_was_authenticated = false;
    tooie::ap::set_death_link(false);
    g_goal_sent = false;
    g_mumbo_tokens = 0;
    g_jiggies_received = 0;
    g_world_unlocks.clear();
    g_items_seen = 0;
    g_items_published = false;
    tooie::ap::clear_received_items();
}

// Each seed and slot plays on its own save file, saves/archipelago/<seed>_<slot>.bin,
// so a connection never applies its items to another save. The game asks which
// file to use once, as it starts and before it reads any save
// (save_file_chooser): it waits there until the player connects (that seed's
// file) or plays offline (the game's own file).
std::mutex g_save_mutex;
std::condition_variable g_save_cv;
std::string g_seed_save;      // the connected seed's file name, once connected
bool g_offline_save = false;  // the player chose to play offline
bool g_save_chosen = false;   // the game has asked and got its answer
std::string g_save_in_use;    // its answer ("" for the game's own file)

std::string seed_save_name() {
    AP_RoomInfo info;
    if (AP_GetRoomInfo(g_ap, &info) != 0) {
        return {};
    }
    std::string name = info.seed_name + "_" + AP_GetPlayerName(g_ap);
    for (char& c : name) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_';
        if (!ok) c = '_';
    }
    return name;
}

bool save_file_chooser(std::u8string& subfolder, std::u8string& name) {
    std::unique_lock<std::mutex> lock(g_save_mutex);
    while (g_seed_save.empty() && !g_offline_save && !exited.load()) {
        g_save_cv.wait_for(lock, std::chrono::milliseconds(100));
    }
    g_save_chosen = true;
    g_save_in_use = g_offline_save ? std::string() : g_seed_save;
    if (g_save_in_use.empty()) {
        tooie::ap::log_line("using the game's own save file");
        return false;
    }
    subfolder = u8"archipelago";
    name = std::u8string(g_save_in_use.begin(), g_save_in_use.end());
    tooie::ap::log_line("using the save file saves/archipelago/%s.bin", g_save_in_use.c_str());
    return true;
}

// On connecting: false (and the reason in the log and the menu) when the game
// already plays another seed's file, or its own.
bool accept_seed_save() {
    const std::string name = seed_save_name();
    std::lock_guard<std::mutex> lock(g_save_mutex);
    if (g_save_chosen) {
        return !name.empty() && name == g_save_in_use;
    }
    g_seed_save = name;
    g_save_cv.notify_all();
    return true;
}

// A yaml option, or fallback if it's missing: the apworld puts them in the
// slot data's "options" object.
int64_t slot_option(const char* key, int64_t fallback) {
    try {
        const uintptr_t options = AP_GetSlotDataRaw(g_ap, "options");
        if (!AP_AccessSlotDataRawDictHasMember(g_ap, options, key)) {
            return fallback;
        }
        return AP_AccessSlotDataRawInt(g_ap, AP_AccessSlotDataRawDict(g_ap, options, key));
    } catch (...) {
        return fallback;
    }
}

// This session's connection, for the tracker page; opened once a session.
ConnectInfo g_session_info;
bool g_tracker_opened = false;

void start_session(const ConnectInfo* given = nullptr) {
    ConnectInfo info;
    if (given != nullptr) {
        info = *given;
    } else {
        with_menu_open([&] {
            info.server = g_server_input->get_text();
            info.slot = g_slot_input->get_text();
            info.password = g_password_input->get_text();
            info.open_tracker = g_tracker_toggle->is_checked();
        });
        save_connect_info(info);
    }
    stop_session();
    g_session_info = info;
    g_tracker_opened = false;

    tooie::ap::log_line("connecting to %s as %s", info.server.c_str(), info.slot.c_str());
    g_ap = AP_New();
    AP_Init(g_ap, info.server.c_str(), kGameName, info.slot.c_str(), info.password.c_str());
    // APCpp turns DeathLink on itself when the slot's death_link is set.
    AP_SetDeathLinkSupported(g_ap, true);
    AP_Start(g_ap);
    g_phase = Phase::Connecting;
    set_status("Connecting to " + info.server + "...");
}

void send_queued_checks() {
    std::set<int64_t> checks;
    {
        std::lock_guard<std::mutex> lock(g_queue_mutex);
        checks.swap(g_queue);
    }
    if (checks.empty() || g_ap == nullptr) {
        return;
    }
    for (const TokenLocation& t : kTokenLocations) {
        if (checks.count(t.with) != 0 && goal_has_tokens(t.kind)) {
            checks.insert(t.token);
        }
    }
    AP_SendItems(g_ap, checks);
    tooie::ap::log_line("sent %zu check(s) to the server", checks.size());
}

// Logs the items received since last time and hands the whole list to
// ap_items.cpp (the totals are counted from all of them, so a reconnect that
// resends the list changes nothing). The list is APCpp's full one: its
// received_items leaves out the slot's own items found in its own world, and
// those count here like any other (a vanilla pickup only counts through them).
void read_server_messages();
std::chrono::steady_clock::time_point g_announce_after{};

void update_received_items() {
    const size_t count = AP_GetAllReceivedItemsSize(g_ap);
    // Items arriving during play are shown; the list sent on connecting (and
    // the starting items, which come just after it) isn't.
    const bool announce = g_items_published && std::chrono::steady_clock::now() >= g_announce_after;
    if (count == g_items_seen && g_items_published) {
        return;
    }
    if (count < g_items_seen) {
        g_items_seen = 0;  // the server resent the list from the start
    }
    for (; g_items_seen < count; ++g_items_seen) {
        const int64_t item = AP_GetAllReceivedItem(g_ap, g_items_seen);
        const int64_t sender = AP_GetAllReceivedItemPlayer(g_ap, g_items_seen);
        // (AP_GetItemName is declared by APCpp but not defined.)
        const char* name = AP_GetItemNameFromID(g_ap, item);
        const char* from = AP_GetPlayerFromSlot(g_ap, sender);
        tooie::ap::log_line("received: %s (item %lld) from %s%s", name != nullptr ? name : "?",
                            static_cast<long long>(item), from != nullptr ? from : "?",
                            tooie::ap::is_applied_item(item) ? "" : " (not applied yet)");
        if (announce && name != nullptr) {
            const std::string me = AP_GetPlayerName(g_ap);
            tooie::ap::show_message(from != nullptr && me != from ? std::string(name) + " from " + from
                                                                   : "Found your " + std::string(name));
        }
    }
    std::vector<int64_t> items;
    items.reserve(count);
    g_mumbo_tokens = 0;
    g_jiggies_received = 0;
    for (size_t i = 0; i < count; ++i) {
        items.push_back(AP_GetAllReceivedItem(g_ap, i));
        if (items.back() == kMumboToken) ++g_mumbo_tokens;
        if (items.back() == kJiggy) ++g_jiggies_received;
    }
    tooie::ap::set_received_items(items, g_options);
    g_items_published = true;
}

std::string goal_text() {
    auto tokens = [](const char* what, int64_t length) {
        return std::string(what) + " (" + std::to_string(length) + " Mumbo Tokens)";
    };
    switch (g_goal.goal) {
    case kGoalHag1: return "defeat HAG-1";
    case kGoalMinigameHunt: return tokens("minigame hunt", g_goal.minigame_hunt_length);
    case kGoalBossHunt: return tokens("boss hunt", g_goal.boss_hunt_length);
    case kGoalJinjoFamilyRescue:
        return tokens("Jinjo family rescue", g_goal.jinjo_family_rescue_length) + ", then go to the end-game map";
    case kGoalWonderwing: return "Wonderwing challenge: 32 Mumbo Tokens, then defeat HAG-1";
    case kGoalTokenHunt: return tokens("token hunt", g_goal.token_hunt_length) + ", then go to the end-game map";
    case kGoalBossHuntAndHag1: return tokens("boss hunt", g_goal.boss_hunt_length) + ", then defeat HAG-1";
    default: return "unknown goal " + std::to_string(g_goal.goal);
    }
}

// The goal's condition, as the original client's check_victory.
bool goal_reached() {
    auto enough = [](int64_t length) { return length > 0 && g_mumbo_tokens >= static_cast<uint64_t>(length); };
    switch (g_goal.goal) {
    case kGoalHag1:
    case kGoalWonderwing:
    case kGoalBossHuntAndHag1:
        return tooie::ap::hag1_defeated();
    case kGoalMinigameHunt: return enough(g_goal.minigame_hunt_length);
    case kGoalBossHunt: return enough(g_goal.boss_hunt_length);
    case kGoalJinjoFamilyRescue:
        return enough(g_goal.jinjo_family_rescue_length) && tooie::ap::current_map() == kEndGameMap;
    case kGoalTokenHunt: return enough(g_goal.token_hunt_length) && tooie::ap::current_map() == kEndGameMap;
    default: return false;
    }
}

// HAG-1's fight opens as the original client's apply_hag1_open decides.
void check_hag1_open() {
    bool open = false;
    switch (g_goal.goal) {
    case kGoalHag1: open = g_open_hag1 || g_jiggies_received >= 70; break;
    case kGoalWonderwing: open = g_mumbo_tokens >= 32; break;
    case kGoalBossHuntAndHag1:
        open = g_goal.boss_hunt_length > 0 && g_mumbo_tokens >= static_cast<uint64_t>(g_goal.boss_hunt_length);
        break;
    default: break;
    }
    tooie::ap::set_hag1_open(open);
}

void check_goal() {
    if (g_goal_sent || !g_items_published || !goal_reached()) {
        return;
    }
    AP_StoryComplete(g_ap);
    g_goal_sent = true;
    tooie::ap::log_line("goal complete (%s): sent to the server", goal_text().c_str());
}

void update_session() {
    const AP_ConnectionStatus status = AP_GetConnectionStatus(g_ap);
    switch (status) {
    case AP_ConnectionStatus::Authenticated:
        if (!g_was_authenticated) {
            g_was_authenticated = true;
            g_phase = Phase::Connected;
            tooie::ap::log_line("connected as %s", AP_GetPlayerName(g_ap));
            if (!accept_seed_save()) {
                tooie::ap::log_line("the game is already playing another save file; restart it to play this seed");
                set_status("The game is already playing another save. Restart it to play this seed.");
                stop_session();
                g_phase = Phase::Menu;
                return;
            }
            g_options.randomize_jinjos = slot_option("randomize_jinjos", 1) != 0;
            g_options.randomize_bt_moves = slot_option("randomize_bt_moves", 1) != 0;
            g_options.randomize_bk_moves = slot_option("randomize_bk_moves", 0);
            g_options.honeyb_rewards = slot_option("honeyb_rewards", 1) != 0;
            g_options.randomize_silos = slot_option("randomize_silos", 0) != 0;
            g_options.randomize_warp_pads = slot_option("randomize_warp_pads", 0) != 0;
            g_options.randomize_stations = slot_option("randomize_stations", 0) != 0;
            g_options.randomize_chuffy = slot_option("randomize_chuffy", 0) != 0;
            g_options.nestsanity = slot_option("nestsanity", 0) != 0;
            g_options.randomize_signposts = slot_option("randomize_signposts", 0) != 0;
            g_options.randomize_glowbos = slot_option("randomize_glowbos", 1) != 0;
            g_options.tower_of_tragedy = slot_option("tower_of_tragedy", 1);
            g_options.speed_up_minigames = slot_option("speed_up_minigames", 1) != 0;
            g_options.easy_canary = slot_option("easy_canary", 1) != 0;
            g_options.backdoors = slot_option("backdoors", 0) != 0;
            g_options.open_gi_frontdoor = slot_option("open_gi_frontdoor", 0) != 0;
            g_options.skip_klungo = slot_option("skip_klungo", 0) != 0;
            g_options.auto_enable_cheats = slot_option("auto_enable_cheats", 0) != 0;
            g_options.randomize_green_relics = slot_option("randomize_green_relics", 1) != 0;
            g_options.relics_chamber = slot_option("green_relics_chamber_requirement", 10);
            g_options.relics_boss = slot_option("green_relics_boss_requirement", 20);
            g_goal.goal = slot_option("victory_condition", kGoalHag1);
            g_goal.minigame_hunt_length = slot_option("minigame_hunt_length", -1);
            g_goal.boss_hunt_length = slot_option("boss_hunt_length", -1);
            g_goal.jinjo_family_rescue_length = slot_option("jinjo_family_rescue_length", -1);
            g_goal.token_hunt_length = slot_option("token_hunt_length", -1);
            g_open_hag1 = slot_option("open_hag1", 1) != 0;
            {
                // Read from the JSON itself: the option can be a bool or a number.
                bool death_link = false;
                try {
                    const auto* options = reinterpret_cast<const Json::Value*>(AP_GetSlotDataRaw(g_ap, "options"));
                    const Json::Value& v = (*options)["death_link"];
                    death_link = v.isBool() ? v.asBool() : v.isNumeric() ? v.asInt64() != 0 : false;
                } catch (...) {
                }
                tooie::ap::set_death_link(death_link);
                tooie::ap::take_deaths_to_send();  // deaths before connecting aren't sent
                tooie::ap::log_line("death_link: %s", death_link ? "on" : "off");
            }
            tooie::ap::log_line("goal: %s", goal_text().c_str());
            read_world_unlocks();
            g_options.world_unlocks = !g_world_unlocks.empty();
            read_silo_costs();
            read_loading_zones();
            read_signpost_hints();
            {
                std::string costs;
                for (const WorldUnlock& w : g_world_unlocks) {
                    costs += (costs.empty() ? "" : ", ") + std::string(w.world) + " " + std::to_string(w.cost);
                }
                tooie::ap::log_line("world costs (Jiggies): %s", costs.empty() ? "none (puzzles not skipped)" : costs.c_str());
            }
            tooie::ap::log_line("options: randomize_jinjos %d, randomize_bt_moves %d, randomize_bk_moves %lld, "
                                "honeyb_rewards %d, randomize_silos %d, randomize_warp_pads %d, randomize_stations %d, randomize_chuffy %d, "
                                "nestsanity %d, randomize_signposts %d, randomize_glowbos %d",
                                g_options.randomize_jinjos, g_options.randomize_bt_moves,
                                static_cast<long long>(g_options.randomize_bk_moves), g_options.honeyb_rewards,
                                g_options.randomize_silos, g_options.randomize_warp_pads, g_options.randomize_stations, g_options.randomize_chuffy,
                                g_options.nestsanity, g_options.randomize_signposts, g_options.randomize_glowbos);
            tooie::ap::log_line("options: tower_of_tragedy %lld, speed_up_minigames %d, easy_canary %d, backdoors %d, "
                                "open_gi_frontdoor %d, skip_klungo %d, auto_enable_cheats %d, randomize_green_relics %d, "
                                "relics %lld/%lld",
                                static_cast<long long>(g_options.tower_of_tragedy), g_options.speed_up_minigames,
                                g_options.easy_canary, g_options.backdoors, g_options.open_gi_frontdoor, g_options.skip_klungo,
                                g_options.auto_enable_cheats, g_options.randomize_green_relics,
                                static_cast<long long>(g_options.relics_chamber), static_cast<long long>(g_options.relics_boss));
            g_items_published = false;
            g_announce_after = std::chrono::steady_clock::now() + std::chrono::seconds(5);
            set_status("Connected");
            set_menu_shown(false);
            if (g_session_info.open_tracker && !g_tracker_opened) {
                g_tracker_opened = true;
                tooie::ap::open_tracker_page(g_session_info.server, g_session_info.slot, g_session_info.password);
            }
            // Everything already set in the save goes up too.
            tooie::ap::request_resend_all();
        }
        break;
    case AP_ConnectionStatus::ConnectionRefused:
    case AP_ConnectionStatus::NotFound:
        if (g_phase == Phase::Connecting) {
            tooie::ap::log_line("connection failed (%s)",
                                status == AP_ConnectionStatus::NotFound ? "server not found" : "refused");
            set_status(status == AP_ConnectionStatus::NotFound
                           ? "Server not found. Check the address and port."
                           : "Connection refused. Check the slot name and password.");
            stop_session();
            g_phase = Phase::Menu;
        }
        break;
    default:
        if (g_was_authenticated) {
            // APCpp reconnects by itself and keeps checks queued meanwhile.
            g_was_authenticated = false;
            tooie::ap::log_line("connection lost, reconnecting");
        }
        break;
    }
    if (g_ap != nullptr && g_was_authenticated) {
        send_queued_checks();
        update_received_items();
        read_server_messages();
        handle_signposts_read();
        handle_death_link();
        check_goal();
        if (g_items_published) {
            check_world_unlocks();
            check_hag1_open();
        }
        const auto& splits = tooie::ap::split_locations();
        for (size_t i = 0; i < splits.size(); ++i) {
            if (AP_GetLocationIsChecked(g_ap, splits[i])) tooie::ap::set_split_checked(i, true);
        }
    }
}

// The UI is set up on the render thread after the game may already count as
// started (--game skips the launcher); the config modal is the last thing it
// creates, and asking for it throws until then.
// On-screen messages: up to kMessageLines lines in the bottom-left corner,
// each shown for kMessageTime, over the game (an overlay that takes no
// input). Nothing here waits on anything: show_message only appends to a
// short queue (bounded, so a release of hundreds of items can't pile up), and
// the UI thread takes the whole queue once a tick and redraws the overlay at
// most once, only when something changed. A batch bigger than the overlay
// shows its newest lines and how many more there were.
constexpr size_t kMessageLines = 5;
constexpr size_t kMessageQueueLimit = 64;
constexpr auto kMessageTime = std::chrono::seconds(6);
struct ShownMessage {
    std::string text;
    std::chrono::steady_clock::time_point until;
};
std::mutex g_message_mutex;
std::deque<std::string> g_message_queue;  // from any thread
size_t g_messages_dropped = 0;            // past kMessageQueueLimit
std::deque<ShownMessage> g_messages;      // UI thread only
recompui::ContextId g_message_context = recompui::ContextId::null();
recompui::Element* g_message_boxes[kMessageLines] = {};
recompui::Label* g_message_labels[kMessageLines] = {};

void create_message_overlay() {
    auto previous = recompui::try_close_current_context();
    g_message_context = recompui::create_context();
    g_message_context.set_captures_input(false);
    g_message_context.set_captures_mouse(false);
    g_message_context.open();
    auto* root = g_message_context.get_root_element();
    root->set_position(recompui::Position::Absolute);
    root->set_left(0.0f);
    root->set_top(0.0f);
    root->set_right(0.0f);
    root->set_bottom(0.0f);
    root->set_padding(24.0f);
    root->set_display(recompui::Display::Flex);
    root->set_flex_direction(recompui::FlexDirection::Column);
    root->set_justify_content(recompui::JustifyContent::FlexEnd);
    root->set_align_items(recompui::AlignItems::FlexStart);
    root->set_gap(6.0f);
    for (size_t i = 0; i < kMessageLines; ++i) {
        auto* box = g_message_context.create_element<recompui::Element>(root);
        box->set_padding(8.0f);
        box->set_border_radius(8.0f);
        box->set_background_color(recompui::Color{8, 7, 13, 200});
        box->set_max_width(900.0f);
        box->set_display(recompui::Display::None);
        g_message_boxes[i] = box;
        g_message_labels[i] = g_message_context.create_element<recompui::Label>(box, "", recompui::LabelStyle::Small);
    }
    g_message_context.close();
    recompui::show_context(g_message_context, "");
    if (previous != recompui::ContextId::null()) {
        previous.open();
    }
}

void update_messages() {
    if (g_message_context == recompui::ContextId::null()) {
        create_message_overlay();
    }
    const auto now = std::chrono::steady_clock::now();
    bool changed = false;
    std::deque<std::string> batch;
    size_t dropped = 0;
    {
        std::lock_guard<std::mutex> lock(g_message_mutex);
        batch.swap(g_message_queue);
        dropped = g_messages_dropped;
        g_messages_dropped = 0;
    }
    if (!batch.empty()) {
        changed = true;
        if (batch.size() + dropped > kMessageLines) {
            const size_t keep = kMessageLines - 1;
            const size_t more = batch.size() - keep + dropped;
            g_messages.clear();
            g_messages.push_back({"...and " + std::to_string(more) + " more", now + kMessageTime});
            for (size_t i = batch.size() - keep; i < batch.size(); ++i) {
                g_messages.push_back({std::move(batch[i]), now + kMessageTime});
            }
        } else {
            for (std::string& text : batch) {
                g_messages.push_back({std::move(text), now + kMessageTime});
            }
        }
    }
    while (g_messages.size() > kMessageLines) {
        g_messages.pop_front();
        changed = true;
    }
    while (!g_messages.empty() && g_messages.front().until <= now) {
        g_messages.pop_front();
        changed = true;
    }
    if (!changed) {
        return;
    }
    auto previous = recompui::try_close_current_context();
    g_message_context.open();
    for (size_t i = 0; i < kMessageLines; ++i) {
        if (i < g_messages.size()) {
            g_message_labels[i]->set_text(g_messages[i].text);
            g_message_boxes[i]->set_display(recompui::Display::Block);
        } else {
            g_message_boxes[i]->set_display(recompui::Display::None);
        }
    }
    g_message_context.close();
    if (previous != recompui::ContextId::null()) {
        previous.open();
    }
}

// APCpp's messages: items this slot sent to others, and hints about this slot.
void read_server_messages() {
    while (AP_IsMessagePending(g_ap)) {
        AP_Message* msg = AP_GetEarliestMessage(g_ap);
        if (msg != nullptr) {
            if (msg->type == AP_MessageType::ItemSend) {
                const auto* send = static_cast<AP_ItemSendMessage*>(msg);
                tooie::ap::log_line("sent: %s to %s", send->item.c_str(), send->recvPlayer.c_str());
                tooie::ap::show_message("Sent " + send->item + " to " + send->recvPlayer);
            } else if (msg->type == AP_MessageType::Hint) {
                const auto* hint = static_cast<AP_HintMessage*>(msg);
                const std::string me = AP_GetPlayerName(g_ap);
                // Drop expired echo skips, then use one if any is left.
                const auto now = std::chrono::steady_clock::now();
                while (!g_hint_echoes_to_skip.empty() && g_hint_echoes_to_skip.front() < now) g_hint_echoes_to_skip.pop_front();
                const bool echo = !g_hint_echoes_to_skip.empty();
                if (echo) g_hint_echoes_to_skip.pop_front();
                if (!echo && !hint->checked && (hint->sendPlayer == me || hint->recvPlayer == me)) {
                    tooie::ap::log_line("hint: %s", hint->text.c_str());
                    tooie::ap::show_message("Hint: " + hint->recvPlayer + "'s " + hint->item + " is at " +
                                            hint->location + " (" + hint->sendPlayer + "'s world)");
                }
            }
        }
        AP_ClearEarliestMessage(g_ap);
    }
}

bool ui_ready() {
    static bool ready = false;
    if (!ready) {
        try {
            ready = recompui::config::get_config_context_id() != recompui::ContextId::null();
        } catch (...) {
            ready = false;
        }
    }
    return ready;
}

} // namespace

namespace tooie::ap {

void install() {
    ultramodern::set_save_file_chooser(save_file_chooser);
}

void signpost_read(int64_t location) {
    std::lock_guard<std::mutex> lock(g_hints_mutex);
    if (g_sign_hints.count(location) != 0) g_signs_read.insert(location);
}

void show_message(const std::string& text) {
    std::lock_guard<std::mutex> lock(g_message_mutex);
    if (g_message_queue.size() >= kMessageQueueLimit) {
        g_message_queue.pop_front();
        ++g_messages_dropped;
    }
    g_message_queue.push_back(text);
}

void queue_checks(const std::vector<int64_t>& location_ids) {
    if (location_ids.empty()) {
        return;
    }
    std::lock_guard<std::mutex> lock(g_queue_mutex);
    g_queue.insert(location_ids.begin(), location_ids.end());
}

void ui_update() {
    // Contexts shown over the launcher hide it, so wait for the game.
    if (!ultramodern::is_game_started() || !ui_ready()) {
        return;
    }
    if (g_menu == recompui::ContextId::null()) {
        create_menu();
        // BT_AP_CONNECT=server;slot[;password] connects at once, and
        // BT_AP_CONNECT=offline plays offline: for unattended test runs.
        if (const char* env = std::getenv("BT_AP_CONNECT"); env != nullptr && *env != '\0') {
            const std::string value = env;
            if (value == "offline") {
                g_request.store(Request::Offline);
            } else {
                ConnectInfo info;
                const size_t a = value.find(';');
                const size_t b = a == std::string::npos ? a : value.find(';', a + 1);
                info.server = value.substr(0, a);
                info.slot = a == std::string::npos ? "" : value.substr(a + 1, b == std::string::npos ? b : b - a - 1);
                info.password = b == std::string::npos ? "" : value.substr(b + 1);
                // Unattended runs open no browser unless BT_TRACKER=1.
                const char* tracker = std::getenv("BT_TRACKER");
                info.open_tracker = tracker != nullptr && std::string(tracker) == "1";
                start_session(&info);
            }
        }
    }

    switch (g_request.exchange(Request::None)) {
    case Request::Connect:
        start_session();
        break;
    case Request::Offline:
        stop_session();
        g_phase = Phase::Offline;
        log_line("playing offline");
        {
            std::lock_guard<std::mutex> lock(g_save_mutex);
            g_offline_save = true;
        }
        g_save_cv.notify_all();
        break;
    case Request::None:
        break;
    }

    set_menu_shown(g_phase == Phase::Menu || g_phase == Phase::Connecting);
    update_messages();
    if (g_ap != nullptr) {
        try {
            update_session();
        } catch (const std::exception& e) {
            log_line("error in the session update: %s", e.what());
            throw;
        }
    } else if (g_phase == Phase::Offline) {
        // Offline, checks are only logged.
        std::lock_guard<std::mutex> lock(g_queue_mutex);
        g_queue.clear();
    }
}

} // namespace tooie::ap
