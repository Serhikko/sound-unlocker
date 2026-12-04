#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shlobj.h>

#include "settings.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace soundunlocker {

namespace {

std::string wideToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int len = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (len <= 0) return {};
    std::string out(static_cast<size_t>(len), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), out.data(), len, nullptr, nullptr);
    return out;
}

std::wstring utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    int len = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    if (len <= 0) return {};
    std::wstring out(static_cast<size_t>(len), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), out.data(), len);
    return out;
}

std::string trim(const std::string& s) {
    size_t start = s.find_first_not_of(" \t\r\n");
    if (start == std::string::npos) return {};
    size_t end = s.find_last_not_of(" \t\r\n");
    return s.substr(start, end - start + 1);
}

} // namespace

std::wstring getAppExecutableDir() {
    wchar_t path[MAX_PATH] = {};
    DWORD len = GetModuleFileNameW(nullptr, path, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) return L".";
    std::wstring full(path, len);
    size_t pos = full.find_last_of(L"\\/");
    return (pos == std::wstring::npos) ? L"." : full.substr(0, pos);
}

std::wstring getSettingsFilePath() {
    wchar_t appData[MAX_PATH] = {};
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, 0, appData))) {
        std::wstring dir = std::wstring(appData) + L"\\SoundUnlocker";
        CreateDirectoryW(dir.c_str(), nullptr);
        return dir + L"\\settings.cfg";
    }
    return getAppExecutableDir() + L"\\settings.cfg";
}

bool loadSettings(AppSettings& out) {
    std::wstring path = getSettingsFilePath();
    std::ifstream in{std::filesystem::path(path)};
    if (!in.is_open()) return false;

    std::string line;
    while (std::getline(in, line)) {
        line = trim(line);
        if (line.empty() || line[0] == '#') continue;
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string key = trim(line.substr(0, eq));
        std::string val = trim(line.substr(eq + 1));

        try {
            if (key == "enabled") out.dsp.enabled = (val == "1" || val == "true");
            else if (key == "boostPercent") out.dsp.boostPercent = std::clamp(std::stof(val), 0.0f, 600.0f);
            else if (key == "limiterMode") out.dsp.limiterMode = static_cast<LimiterMode>(std::clamp(std::stoi(val), 0, 2));
            else if (key == "ceilingDb") out.dsp.ceilingDb = std::clamp(std::stof(val), -6.0f, -0.05f);
            else if (key == "bassDb") out.dsp.bassDb = std::clamp(std::stof(val), -12.0f, 12.0f);
            else if (key == "midDb") out.dsp.midDb = std::clamp(std::stof(val), -12.0f, 12.0f);
            else if (key == "trebleDb") out.dsp.trebleDb = std::clamp(std::stof(val), -12.0f, 12.0f);
            else if (key == "eqPreset") out.eqPreset = static_cast<EqPreset>(std::clamp(std::stoi(val), -1, 5));
            else if (key == "engineMode") out.engineMode = static_cast<EngineMode>(std::clamp(std::stoi(val), 0, 1));
            else if (key == "useVstLimiterInEqApo") out.useVstLimiterInEqApo = (val == "1" || val == "true");
            else if (key == "minimizeToTray") out.minimizeToTray = (val == "1" || val == "true");
            else if (key == "resetOnExit") out.resetOnExit = (val == "1" || val == "true");
            else if (key == "globalHotkeys") out.globalHotkeys = (val == "1" || val == "true");
            else if (key == "safeMaxCap300") out.safeMaxCap300 = (val == "1" || val == "true");
            else if (key == "vcInputDeviceId") out.vcInputDeviceId = utf8ToWide(val);
            else if (key == "vcOutputDeviceId") out.vcOutputDeviceId = utf8ToWide(val);
        } catch (...) {
            // Ignore malformed individual fields
        }
    }
    return true;
}

bool saveSettings(const AppSettings& s) {
    std::wstring path = getSettingsFilePath();
    std::ofstream out{std::filesystem::path(path), std::ios::trunc};
    if (!out.is_open()) return false;

    out << "# SoundUnlocker Settings\n";
    out << "enabled=" << (s.dsp.enabled ? 1 : 0) << "\n";
    out << "boostPercent=" << s.dsp.boostPercent << "\n";
    out << "limiterMode=" << static_cast<int>(s.dsp.limiterMode) << "\n";
    out << "ceilingDb=" << s.dsp.ceilingDb << "\n";
    out << "bassDb=" << s.dsp.bassDb << "\n";
    out << "midDb=" << s.dsp.midDb << "\n";
    out << "trebleDb=" << s.dsp.trebleDb << "\n";
    out << "eqPreset=" << static_cast<int>(s.eqPreset) << "\n";
    out << "engineMode=" << static_cast<int>(s.engineMode) << "\n";
    out << "useVstLimiterInEqApo=" << (s.useVstLimiterInEqApo ? 1 : 0) << "\n";
    out << "minimizeToTray=" << (s.minimizeToTray ? 1 : 0) << "\n";
    out << "resetOnExit=" << (s.resetOnExit ? 1 : 0) << "\n";
    out << "globalHotkeys=" << (s.globalHotkeys ? 1 : 0) << "\n";
    out << "safeMaxCap300=" << (s.safeMaxCap300 ? 1 : 0) << "\n";
    out << "vcInputDeviceId=" << wideToUtf8(s.vcInputDeviceId) << "\n";
    out << "vcOutputDeviceId=" << wideToUtf8(s.vcOutputDeviceId) << "\n";
    return out.good();
}

bool isStartWithWindowsEnabled() {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0, KEY_READ, &hKey) != ERROR_SUCCESS) {
        return false;
    }
    DWORD type = 0;
    DWORD size = 0;
    LONG res = RegQueryValueExW(hKey, L"SoundUnlocker", nullptr, &type, nullptr, &size);
    RegCloseKey(hKey);
    return (res == ERROR_SUCCESS && type == REG_SZ && size > sizeof(wchar_t));
}

bool setStartWithWindowsEnabled(bool enabled) {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0, KEY_WRITE, &hKey) != ERROR_SUCCESS) {
        return false;
    }
    bool ok = false;
    if (enabled) {
        wchar_t exePath[MAX_PATH] = {};
        DWORD len = GetModuleFileNameW(nullptr, exePath, MAX_PATH);
        if (len > 0 && len < MAX_PATH) {
            std::wstring cmd = L"\"" + std::wstring(exePath) + L"\" --minimized";
            ok = (RegSetValueExW(
                hKey,
                L"SoundUnlocker",
                0,
                REG_SZ,
                reinterpret_cast<const BYTE*>(cmd.c_str()),
                static_cast<DWORD>((cmd.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS);
        }
    } else {
        LONG res = RegDeleteValueW(hKey, L"SoundUnlocker");
        ok = (res == ERROR_SUCCESS || res == ERROR_FILE_NOT_FOUND);
    }
    RegCloseKey(hKey);
    return ok;
}

} // namespace soundunlocker
