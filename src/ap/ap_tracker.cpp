// Opens the web tracker (assets/tooie_tracker.html, next to the exe) in the
// default browser, with the connection in its query so the page connects to
// the same server and slot.
#include <filesystem>
#include <string>

#include "ap.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <shlwapi.h>
#endif

namespace {

// Percent-encodes everything but letters, digits and -._~
std::string encode(const std::string& text) {
    static const char hex[] = "0123456789ABCDEF";
    std::string out;
    for (unsigned char c : text) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '.' ||
            c == '_' || c == '~') {
            out += static_cast<char>(c);
        } else {
            out += '%';
            out += hex[c >> 4];
            out += hex[c & 0xF];
        }
    }
    return out;
}

#ifdef _WIN32
std::wstring widen(const std::string& text) {
    const int len = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, nullptr, 0);
    std::wstring wide(len > 0 ? len - 1 : 0, L'\0');
    if (len > 1) MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, &wide[0], len);
    return wide;
}

// Opening a file:// URL through the shell drops its query string, so this runs
// the browser's own command line (the https handler) instead.
void open_in_default_browser(const std::wstring& url) {
    wchar_t command[2048];
    DWORD size = 2048;
    if (AssocQueryStringW(ASSOCF_IS_PROTOCOL, ASSOCSTR_COMMAND, L"https", L"open", command, &size) == S_OK) {
        std::wstring cmd(command);
        const size_t at = cmd.find(L"%1");
        if (at != std::wstring::npos) {
            cmd.replace(at, 2, url);
        } else {
            cmd += L" \"" + url + L"\"";
        }
        STARTUPINFOW si = {sizeof(si)};
        PROCESS_INFORMATION pi;
        if (CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
            return;
        }
    }
    ShellExecuteW(nullptr, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}
#endif

}  // namespace

namespace tooie::ap {

void open_tracker_page(const std::string& server, const std::string& slot, const std::string& password) {
    std::string query = "server=" + encode(server) + "&slot=" + encode(slot);
    if (!password.empty()) query += "&password=" + encode(password);
#ifdef _WIN32
    wchar_t exe[MAX_PATH];
    if (!GetModuleFileNameW(nullptr, exe, MAX_PATH)) return;
    const std::filesystem::path page = std::filesystem::path(exe).parent_path() / L"assets" / L"tooie_tracker.html";
    if (!std::filesystem::exists(page)) {
        log_line("tracker page not found: %s", page.string().c_str());
        return;
    }
    std::wstring url = L"file:///";
    for (wchar_t c : page.wstring()) {
        if (c == L'\\') url += L'/';
        else if (c == L' ') url += L"%20";
        else if (c == L'#' || c == L'?' || c == L'%') {
            wchar_t buf[4];
            swprintf(buf, 4, L"%%%02X", static_cast<unsigned>(c));
            url += buf;
        } else url += c;
    }
    url += L"?" + widen(query);
    log_line("opening the tracker");
    open_in_default_browser(url);
#else
    (void)query;
#endif
}

}  // namespace tooie::ap
