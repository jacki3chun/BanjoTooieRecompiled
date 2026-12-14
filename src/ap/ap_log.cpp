// The Archipelago log: <data folder>/ap_checks.log, and stderr.

#include <cstdarg>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <mutex>

#include "ap.h"
#include "util/file.h"

namespace {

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

std::mutex g_log_mutex;

} // namespace

namespace tooie::ap {

void log_line(const char* fmt, ...) {
    char text[1024];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(text, sizeof(text), fmt, args);
    va_end(args);

    const std::time_t now = std::time(nullptr);
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &now);
#else
    localtime_r(&now, &local);
#endif
    char stamp[32];
    std::strftime(stamp, sizeof(stamp), "%Y-%m-%d %H:%M:%S", &local);

    std::lock_guard<std::mutex> lock(g_log_mutex);
    std::fprintf(stderr, "[ap] %s\n", text);
    if (FILE* f = log_file()) {
        std::fprintf(f, "%s %s\n", stamp, text);
        std::fflush(f);
    }
}

} // namespace tooie::ap
