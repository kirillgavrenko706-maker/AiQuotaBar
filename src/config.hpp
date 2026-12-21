#pragma once
#ifndef UNICODE
#define UNICODE
#endif
#include <windows.h>
#include <string>
#include <filesystem>
#include <fstream>
#include <algorithm>
#include "http.hpp"
#include "i18n.hpp"

namespace appcfg {

struct AppConfig {
    int offsetFromTrayPx = 12;   // sits cleanly beside Windows tray chevron out of the box
    int iconStyle = 0;           // 0=Gauge(Usage), 1=GeminiStar, 2=Bars, 3=CustomImage
    int accentIndex = 0;         // 0=Purple, 1=Multicolor, 2=White, 3=Cyan, 4=Green, 5=Terracotta, 6=Pink
    int animStyle = 0;           // 0=Slide, 1=Spring, 2=Fade, 3=None
    bool showUsedPercent = false;
    bool showAntigravity = true;
    bool notifyOnReset = true;
    bool blinkOnReset = true;
    bool russian = i18n::detect_default_russian();
    std::wstring customIconPath;
};

inline std::filesystem::path config_path() {
    wchar_t localApp[MAX_PATH]{};
    GetEnvironmentVariableW(L"LOCALAPPDATA", localApp, MAX_PATH);
    return std::filesystem::path(localApp) / L"AiQuotaBar" / L"config.ini";
}

inline void load(AppConfig& cfg) {
    std::ifstream ifs(config_path());
    std::string line;
    while (std::getline(ifs, line)) {
        auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string k = line.substr(0, eq);
        std::string v = line.substr(eq + 1);
        while (!v.empty() && (v.back() == '\r' || v.back() == '\n')) v.pop_back();
        if (k == "offset") cfg.offsetFromTrayPx = std::clamp(std::atoi(v.c_str()), 4, 1400);
        else if (k == "iconStyle") cfg.iconStyle = std::clamp(std::atoi(v.c_str()), 0, 3);
        else if (k == "accent") cfg.accentIndex = std::clamp(std::atoi(v.c_str()), 0, 6);
        else if (k == "anim") cfg.animStyle = std::clamp(std::atoi(v.c_str()), 0, 3);
        else if (k == "used") cfg.showUsedPercent = (v == "1");
        else if (k == "agy") cfg.showAntigravity = (v != "0");
        else if (k == "notify") cfg.notifyOnReset = (v != "0");
        else if (k == "blink") cfg.blinkOnReset = (v != "0");
        else if (k == "lang") cfg.russian = (v == "ru");
        else if (k == "customIcon") cfg.customIconPath = minihttp::utf8_to_wide(v);
    }
    if (cfg.iconStyle == 3 && (cfg.customIconPath.empty() || !std::filesystem::exists(cfg.customIconPath))) {
        cfg.iconStyle = 0;
    }
}

inline void save(const AppConfig& cfg) {
    auto p = config_path();
    std::error_code ec;
    std::filesystem::create_directories(p.parent_path(), ec);
    std::ofstream ofs(p, std::ios::trunc);
    ofs << "offset=" << cfg.offsetFromTrayPx << "\n";
    ofs << "iconStyle=" << cfg.iconStyle << "\n";
    ofs << "accent=" << cfg.accentIndex << "\n";
    ofs << "anim=" << cfg.animStyle << "\n";
    ofs << "used=" << (cfg.showUsedPercent ? 1 : 0) << "\n";
    ofs << "agy=" << (cfg.showAntigravity ? 1 : 0) << "\n";
    ofs << "notify=" << (cfg.notifyOnReset ? 1 : 0) << "\n";
    ofs << "blink=" << (cfg.blinkOnReset ? 1 : 0) << "\n";
    ofs << "lang=" << (cfg.russian ? "ru" : "en") << "\n";
    ofs << "customIcon=" << minihttp::wide_to_utf8(cfg.customIconPath) << "\n";
}

inline bool is_autostart_enabled() {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0, KEY_READ, &hKey) != ERROR_SUCCESS)
        return false;
    DWORD type = 0, sz = 0;
    bool exists = (RegQueryValueExW(hKey, L"AiQuotaBar", nullptr, &type, nullptr, &sz) == ERROR_SUCCESS && sz > 0);
    RegCloseKey(hKey);
    return exists;
}

inline void set_autostart(bool enable) {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0, KEY_SET_VALUE, &hKey) != ERROR_SUCCESS)
        return;
    if (enable) {
        wchar_t exePath[MAX_PATH]{};
        GetModuleFileNameW(nullptr, exePath, MAX_PATH);
        std::wstring val = L"\"" + std::wstring(exePath) + L"\"";
        RegSetValueExW(hKey, L"AiQuotaBar", 0, REG_SZ, (const BYTE*)val.c_str(), (DWORD)((val.size() + 1) * sizeof(wchar_t)));
    } else {
        RegDeleteValueW(hKey, L"AiQuotaBar");
    }
    RegCloseKey(hKey);
}

} // namespace appcfg
