#pragma once

// Archipelago support, shared between its parts:
//   ap_checks.cpp  watches the game's progress flags (game thread)
//   ap_client.cpp  the server connection and its screen (UI thread)
//   ap_log.cpp     the log, <data folder>/ap_checks.log and stderr

#include <cstdint>
#include <vector>

#include "recomp.h"

namespace tooie::ap {

// Called once per game frame, on the game thread (tooie_rt64_begin_frame).
void on_frame(uint8_t* rdram, recomp_context* ctx);

// Called once per rendered frame, on the UI thread (update_gfx in main.cpp).
void ui_update();

// Locations the game just checked, for the client to send. Thread-safe.
void queue_checks(const std::vector<int64_t>& location_ids);

// Asks the flag watcher to queue every location already set in the current
// save, on its next frame (after connecting, so nothing is left unsent).
void request_resend_all();

// Printf-style line to the log, timestamped. Thread-safe.
void log_line(const char* fmt, ...);

} // namespace tooie::ap
