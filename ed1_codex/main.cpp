#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#ifndef MOD_NOREPEAT
#define MOD_NOREPEAT 0x4000
#endif

namespace {

constexpr int kHotkeyId = 1001;
constexpr int64_t kTicksPerHour = 60LL * 60LL * 1000LL * 1000LL * 10LL;

struct Config {
    UINT modifiers = MOD_CONTROL | MOD_ALT | MOD_NOREPEAT;
    UINT vk = VK_F12;
    int hours = 3;
    bool selfElevate = true;
};

std::string Trim(std::string s) {
    auto notSpace = [](unsigned char ch) { return !std::isspace(ch); };
    s.erase(s.begin(), std::find_if(s.begin(), s.end(), notSpace));
    s.erase(std::find_if(s.rbegin(), s.rend(), notSpace).base(), s.end());
    return s;
}

std::string Upper(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char ch) {
        return static_cast<char>(std::toupper(ch));
    });
    return s;
}

std::vector<std::string> SplitModifiers(const std::string& value) {
    std::vector<std::string> parts;
    std::string token;
    std::stringstream ss(value);
    while (std::getline(ss, token, '+')) {
        std::stringstream inner(token);
        std::string item;
        while (std::getline(inner, item, '|')) {
            item = Trim(Upper(item));
            if (!item.empty()) {
                parts.push_back(item);
            }
        }
    }
    return parts;
}

std::wstring ExePath() {
    std::wstring path(MAX_PATH, L'\0');
    DWORD len = 0;
    for (;;) {
        len = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
        if (len == 0) {
            return L"";
        }
        if (len < path.size() - 1) {
            path.resize(len);
            return path;
        }
        path.resize(path.size() * 2);
    }
}

std::wstring ExeDir() {
    std::wstring path = ExePath();
    size_t pos = path.find_last_of(L"\\/");
    if (pos == std::wstring::npos) {
        return L".";
    }
    return path.substr(0, pos);
}

std::string NarrowPath(const std::wstring& path) {
    if (path.empty()) {
        return {};
    }
    int len = WideCharToMultiByte(CP_UTF8, 0, path.c_str(), -1, nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<size_t>(len), '\0');
    WideCharToMultiByte(CP_UTF8, 0, path.c_str(), -1, out.data(), len, nullptr, nullptr);
    if (!out.empty() && out.back() == '\0') {
        out.pop_back();
    }
    return out;
}

std::wstring ConfigPathW() {
    return ExeDir() + L"\\hotkey.ini";
}

std::string ConfigPath() {
    return NarrowPath(ExeDir() + L"\\hotkey.ini");
}

bool ReadTextFile(const std::wstring& path, std::string& content) {
    HANDLE file = CreateFileW(
        path.c_str(),
        GENERIC_READ,
        FILE_SHARE_READ,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return false;
    }

    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file, &size) || size.QuadPart < 0 || size.QuadPart > 1024 * 1024) {
        CloseHandle(file);
        return false;
    }

    content.assign(static_cast<size_t>(size.QuadPart), '\0');
    DWORD read = 0;
    bool ok = ReadFile(file, content.data(), static_cast<DWORD>(content.size()), &read, nullptr) == TRUE;
    CloseHandle(file);
    if (!ok) {
        return false;
    }
    content.resize(read);
    if (content.size() >= 3 &&
        static_cast<unsigned char>(content[0]) == 0xEF &&
        static_cast<unsigned char>(content[1]) == 0xBB &&
        static_cast<unsigned char>(content[2]) == 0xBF) {
        content.erase(0, 3);
    }
    return true;
}

bool ParseBool(const std::string& value, bool fallback) {
    std::string v = Upper(Trim(value));
    if (v == "1" || v == "TRUE" || v == "YES" || v == "ON") {
        return true;
    }
    if (v == "0" || v == "FALSE" || v == "NO" || v == "OFF") {
        return false;
    }
    return fallback;
}

bool ParseKey(const std::string& value, UINT& vk) {
    static const std::map<std::string, UINT> special = {
        {"BACKSPACE", VK_BACK}, {"TAB", VK_TAB},       {"ENTER", VK_RETURN},
        {"RETURN", VK_RETURN}, {"ESC", VK_ESCAPE},     {"ESCAPE", VK_ESCAPE},
        {"SPACE", VK_SPACE},   {"PAGEUP", VK_PRIOR},   {"PAGEDOWN", VK_NEXT},
        {"END", VK_END},       {"HOME", VK_HOME},      {"LEFT", VK_LEFT},
        {"UP", VK_UP},         {"RIGHT", VK_RIGHT},    {"DOWN", VK_DOWN},
        {"INSERT", VK_INSERT}, {"INS", VK_INSERT},     {"DELETE", VK_DELETE},
        {"DEL", VK_DELETE},    {"PLUS", VK_OEM_PLUS},  {"MINUS", VK_OEM_MINUS},
    };

    std::string key = Upper(Trim(value));
    if (key.size() == 1) {
        unsigned char ch = static_cast<unsigned char>(key[0]);
        if ((ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9')) {
            vk = ch;
            return true;
        }
    }
    if (key.size() >= 2 && key[0] == 'F') {
        int number = std::atoi(key.c_str() + 1);
        if (number >= 1 && number <= 24) {
            vk = VK_F1 + static_cast<UINT>(number - 1);
            return true;
        }
    }
    auto it = special.find(key);
    if (it != special.end()) {
        vk = it->second;
        return true;
    }
    return false;
}

bool ParseModifiers(const std::string& value, UINT& modifiers) {
    UINT parsed = MOD_NOREPEAT;
    for (const std::string& part : SplitModifiers(value)) {
        if (part == "CTRL" || part == "CONTROL") {
            parsed |= MOD_CONTROL;
        } else if (part == "ALT") {
            parsed |= MOD_ALT;
        } else if (part == "SHIFT") {
            parsed |= MOD_SHIFT;
        } else if (part == "WIN" || part == "WINDOWS") {
            parsed |= MOD_WIN;
        } else if (part == "NOREPEAT" || part == "NO_REPEAT") {
            parsed |= MOD_NOREPEAT;
        } else if (part == "NONE") {
            parsed = MOD_NOREPEAT;
        } else {
            return false;
        }
    }
    modifiers = parsed;
    return true;
}

Config LoadConfig() {
    Config cfg;
    std::string content;
    if (!ReadTextFile(ConfigPathW(), content)) {
        return cfg;
    }

    std::stringstream file(content);
    std::string line;
    while (std::getline(file, line)) {
        size_t comment = line.find_first_of("#;");
        if (comment != std::string::npos) {
            line.resize(comment);
        }
        line = Trim(line);
        if (line.empty() || line.front() == '[') {
            continue;
        }

        size_t eq = line.find('=');
        if (eq == std::string::npos) {
            continue;
        }
        std::string key = Upper(Trim(line.substr(0, eq)));
        std::string value = Trim(line.substr(eq + 1));

        if (key == "MODIFIERS") {
            UINT modifiers = cfg.modifiers;
            if (ParseModifiers(value, modifiers)) {
                cfg.modifiers = modifiers;
            }
        } else if (key == "KEY") {
            UINT vk = cfg.vk;
            if (ParseKey(value, vk)) {
                cfg.vk = vk;
            }
        } else if (key == "HOURS") {
            int hours = std::atoi(value.c_str());
            if (hours > 0 && hours < 24) {
                cfg.hours = hours;
            }
        } else if (key == "SELF_ELEVATE") {
            cfg.selfElevate = ParseBool(value, cfg.selfElevate);
        }
    }
    return cfg;
}

bool IsElevated() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
        return false;
    }
    TOKEN_ELEVATION elevation{};
    DWORD size = 0;
    bool elevated = GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation), &size) &&
                    elevation.TokenIsElevated;
    CloseHandle(token);
    return elevated;
}

bool RelaunchElevated() {
    std::wstring exe = ExePath();
    if (exe.empty()) {
        return false;
    }
    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.lpVerb = L"runas";
    sei.lpFile = exe.c_str();
    sei.nShow = SW_SHOWNORMAL;
    return ShellExecuteExW(&sei) == TRUE;
}

bool EnableSystemTimePrivilege() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &token)) {
        return false;
    }

    TOKEN_PRIVILEGES tp{};
    if (!LookupPrivilegeValueW(nullptr, L"SeSystemtimePrivilege", &tp.Privileges[0].Luid)) {
        DWORD err = GetLastError();
        CloseHandle(token);
        SetLastError(err);
        return false;
    }

    tp.PrivilegeCount = 1;
    tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
    AdjustTokenPrivileges(token, FALSE, &tp, sizeof(tp), nullptr, nullptr);
    DWORD err = GetLastError();
    CloseHandle(token);
    SetLastError(err);
    return err == ERROR_SUCCESS;
}

bool SetSystemTimeFromFileTime(ULONGLONG value) {
    if (!EnableSystemTimePrivilege()) {
        return false;
    }

    ULARGE_INTEGER t{};
    t.QuadPart = value;
    FILETIME ft{};
    ft.dwLowDateTime = t.LowPart;
    ft.dwHighDateTime = t.HighPart;

    SYSTEMTIME st{};
    if (!FileTimeToSystemTime(&ft, &st)) {
        return false;
    }
    return SetSystemTime(&st) == TRUE;
}

ULONGLONG CurrentSystemFileTime() {
    FILETIME ft{};
    GetSystemTimeAsFileTime(&ft);
    ULARGE_INTEGER t{};
    t.LowPart = ft.dwLowDateTime;
    t.HighPart = ft.dwHighDateTime;
    return t.QuadPart;
}

bool AddHoursToSystemTime(int hours) {
    ULONGLONG now = CurrentSystemFileTime();
    int64_t delta = static_cast<int64_t>(hours) * kTicksPerHour;
    if (delta < 0 && now < static_cast<ULONGLONG>(-delta)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return false;
    }
    return SetSystemTimeFromFileTime(static_cast<ULONGLONG>(static_cast<int64_t>(now) + delta));
}

std::string LastErrorText(DWORD err) {
    LPSTR buffer = nullptr;
    DWORD len = FormatMessageA(
        FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr,
        err,
        MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
        reinterpret_cast<LPSTR>(&buffer),
        0,
        nullptr);
    std::string msg = len ? std::string(buffer, len) : "Unknown error";
    if (buffer) {
        LocalFree(buffer);
    }
    return Trim(msg);
}

void PrintConfig(const Config& cfg) {
    std::cout << "TimeHotkey running. Config: " << ConfigPath() << "\n";
    std::cout << "Hotkey shifts system time forward by "
              << cfg.hours << " hour(s).\n";
    std::cout << "Default hotkey: Ctrl+Alt+F12.\n";
    std::cout << "Keep this process running.\n";
}

bool RegisterOneHotkey(int id, UINT modifiers, UINT vk, const char* name) {
    if (RegisterHotKey(nullptr, id, modifiers, vk)) {
        return true;
    }
    DWORD err = GetLastError();
    std::cerr << "RegisterHotKey failed for " << name << ": " << LastErrorText(err) << "\n";
    if (err == ERROR_HOTKEY_ALREADY_REGISTERED) {
        std::cerr << "The configured " << name << " hotkey is already used by another program.\n";
    }
    return false;
}

void ApplyForwardAndLog(const Config& cfg, const char* label) {
    if (AddHoursToSystemTime(cfg.hours)) {
        std::cout << label << ": system time shifted forward by " << cfg.hours << " hour(s).\n";
    } else {
        std::cerr << label << " failed: " << LastErrorText(GetLastError()) << "\n";
    }
}

int RunCheck(const Config& cfg) {
    bool ok = true;
    std::cout << "Self-check mode. No system time changes will be made.\n";
    std::cout << "Config path: " << ConfigPath() << "\n";
    std::cout << "Elevated: " << (IsElevated() ? "yes" : "no") << "\n";
    if (IsElevated()) {
        if (EnableSystemTimePrivilege()) {
            std::cout << "System-time privilege: available\n";
        } else {
            ok = false;
            std::cout << "System-time privilege: unavailable, " << LastErrorText(GetLastError()) << "\n";
        }
    } else {
        std::cout << "System-time privilege: not checked because process is not elevated\n";
    }

    bool applyRegistered = RegisterOneHotkey(kHotkeyId, cfg.modifiers, cfg.vk, "apply");
    if (applyRegistered) {
        std::cout << "Apply hotkey registration: ok\n";
    } else {
        ok = false;
    }

    if (applyRegistered) {
        UnregisterHotKey(nullptr, kHotkeyId);
    }
    return ok ? 0 : 1;
}

}  // namespace

int main(int argc, char** argv) {
    Config cfg = LoadConfig();

    bool checkOnly = false;
    bool applyOnce = false;
    for (int i = 1; i < argc; ++i) {
        std::string arg = Upper(argv[i]);
        if (arg == "--CHECK" || arg == "/CHECK") {
            checkOnly = true;
        } else if (arg == "--ONCE" || arg == "/ONCE") {
            applyOnce = true;
        }
    }

    if (checkOnly) {
        return RunCheck(cfg);
    }

    if (cfg.selfElevate && !IsElevated()) {
        if (RelaunchElevated()) {
            return 0;
        }
        std::cerr << "Failed to relaunch as administrator. Error: "
                  << LastErrorText(GetLastError()) << "\n";
    }

    if (applyOnce) {
        ApplyForwardAndLog(cfg, "Apply once");
        return 0;
    }

    PrintConfig(cfg);

    if (!RegisterOneHotkey(kHotkeyId, cfg.modifiers, cfg.vk, "apply")) {
        return 1;
    }

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (msg.message == WM_HOTKEY && msg.wParam == kHotkeyId) {
            ApplyForwardAndLog(cfg, "Apply hotkey");
        }
    }

    UnregisterHotKey(nullptr, kHotkeyId);
    return 0;
}
