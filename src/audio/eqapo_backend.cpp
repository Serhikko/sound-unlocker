#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <sddl.h>
#include <shellapi.h>

#include "eqapo_backend.hpp"
#include "../core/settings.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>

namespace soundunlocker {

namespace {

bool fileExists(const std::wstring& path) {
    DWORD attrs = GetFileAttributesW(path.c_str());
    return (attrs != INVALID_FILE_ATTRIBUTES) && !(attrs & FILE_ATTRIBUTE_DIRECTORY);
}

bool dirExists(const std::wstring& path) {
    DWORD attrs = GetFileAttributesW(path.c_str());
    return (attrs != INVALID_FILE_ATTRIBUTES) && (attrs & FILE_ATTRIBUTE_DIRECTORY);
}

std::wstring readRegString(HKEY root, const wchar_t* subkey, const wchar_t* valueName) {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(root, subkey, 0, KEY_READ | KEY_WOW64_64KEY, &hKey) != ERROR_SUCCESS) {
        return {};
    }
    DWORD type = 0;
    DWORD bytes = 0;
    std::wstring result;
    if (RegQueryValueExW(hKey, valueName, nullptr, &type, nullptr, &bytes) == ERROR_SUCCESS &&
        (type == REG_SZ || type == REG_EXPAND_SZ) && bytes >= sizeof(wchar_t)) {
        result.resize(bytes / sizeof(wchar_t));
        if (RegQueryValueExW(hKey, valueName, nullptr, &type, reinterpret_cast<BYTE*>(result.data()), &bytes) == ERROR_SUCCESS) {
            while (!result.empty() && result.back() == L'\0') result.pop_back();
        } else {
            result.clear();
        }
    }
    RegCloseKey(hKey);
    return result;
}

int countEqApoConfiguredDevices() {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\EqualizerAPO\\Child APOs", 0, KEY_READ | KEY_WOW64_64KEY, &hKey) != ERROR_SUCCESS) {
        return 0;
    }
    DWORD subKeyCount = 0;
    RegQueryInfoKeyW(hKey, nullptr, nullptr, nullptr, &subKeyCount, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
    RegCloseKey(hKey);
    return static_cast<int>(subKeyCount);
}

bool probeDirectoryWritable(const std::wstring& dir) {
    if (!dirExists(dir)) return false;
    std::wstring probe = dir + L"\\.soundunlocker_write_probe";
    HANDLE h = CreateFileW(probe.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_TEMPORARY, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    CloseHandle(h);
    DeleteFileW(probe.c_str());
    return true;
}

std::string readTextFileLimited(const std::wstring& path) {
    std::string out;
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return out;
    LARGE_INTEGER sz{};
    if (GetFileSizeEx(h, &sz) && sz.QuadPart > 0 && sz.QuadPart < 4 * 1024 * 1024) {
        out.resize(static_cast<size_t>(sz.QuadPart));
        DWORD readBytes = 0;
        if (ReadFile(h, out.data(), static_cast<DWORD>(out.size()), &readBytes, nullptr)) {
            out.resize(readBytes);
        } else {
            out.clear();
        }
    }
    CloseHandle(h);
    return out;
}

bool probeConfigTargetWritable(const std::wstring& dir) {
    if (!dirExists(dir)) return false;

    // Least-privilege mode: config\ and config.txt are admin-only, config.txt already
    // includes soundunlocker.txt, and ONLY soundunlocker.txt is writable by this user.
    const std::wstring mainCfg = dir + L"\\config.txt";
    const std::wstring suCfg = dir + L"\\soundunlocker.txt";
    if (fileExists(mainCfg) && fileExists(suCfg)) {
        const std::string existing = readTextFileLimited(mainCfg);
        if (EqApoBackend::ensureIncludeDirective(existing, "soundunlocker.txt") == existing) {
            HANDLE h = CreateFileW(suCfg.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (h != INVALID_HANDLE_VALUE) {
                CloseHandle(h);
                return true;
            }
        }
    }

    // Legacy / temp-test fallback: directory itself is writable
    return probeDirectoryWritable(dir);
}

bool isAllowedSetupAction(const std::wstring& action) {
    return action == L"InstallAll" ||
           action == L"FixPermissions" ||
           action == L"InstallVst" ||
           action == L"OpenConfigurator";
}

bool isValidUserSid(const std::wstring& sid) {
    // Match S-1-5-21-<sub1>-<sub2>-<sub3>-<rid> (standard local/domain user SIDs only)
    const std::wstring prefix = L"S-1-5-21-";
    if (sid.size() <= prefix.size() || sid.compare(0, prefix.size(), prefix) != 0) return false;
    int dashes = 0;
    bool prevDash = true;
    for (size_t i = prefix.size(); i < sid.size(); ++i) {
        wchar_t c = sid[i];
        if (c == L'-') {
            if (prevDash) return false;
            prevDash = true;
            ++dashes;
        } else if (c >= L'0' && c <= L'9') {
            prevDash = false;
        } else {
            return false;
        }
    }
    return !prevDash && dashes >= 3;
}

std::wstring getCurrentUserSidString() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return {};
    DWORD needed = 0;
    GetTokenInformation(token, TokenUser, nullptr, 0, &needed);
    std::wstring result;
    if (needed > 0) {
        std::string buf(needed, '\0');
        if (GetTokenInformation(token, TokenUser, buf.data(), needed, &needed)) {
            const auto* tu = reinterpret_cast<const TOKEN_USER*>(buf.data());
            LPWSTR sidStr = nullptr;
            if (tu && tu->User.Sid && ConvertSidToStringSidW(tu->User.Sid, &sidStr) && sidStr) {
                result = sidStr;
                LocalFree(sidStr);
            }
        }
    }
    CloseHandle(token);
    return isValidUserSid(result) ? result : std::wstring{};
}

std::wstring getSystemPowerShellPath() {
    wchar_t sysDir[MAX_PATH] = {};
    UINT len = GetSystemDirectoryW(sysDir, MAX_PATH);
    if (len > 0 && len < MAX_PATH) {
        std::wstring ps = std::wstring(sysDir, len) + L"\\WindowsPowerShell\\v1.0\\powershell.exe";
        if (fileExists(ps)) return ps;
    }
    return L"powershell.exe";
}

std::string toLowerAscii(std::string s) {
    for (char& c : s) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return s;
}

std::string wideToUtf8Local(const std::wstring& w) {
    if (w.empty()) return {};
    int len = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (len <= 0) return {};
    std::string out(static_cast<size_t>(len), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), out.data(), len, nullptr, nullptr);
    return out;
}

} // namespace

void EqApoBackend::setOverridePaths(const std::wstring& installPath, const std::wstring& configPath) {
    hasOverride_ = true;
    overrideInstall_ = installPath;
    overrideConfig_ = configPath;
}

EqApoStatus EqApoBackend::detect() {
    EqApoStatus st{};

    if (hasOverride_) {
        st.installPath = overrideInstall_;
        st.configPath = overrideConfig_;
        st.installed = dirExists(st.configPath);
        st.configWritable = probeConfigTargetWritable(st.configPath);
        st.configuratorExe = st.installPath + L"\\Configurator.exe";
        st.vstDllPath = st.installPath + L"\\VSTPlugins\\SoundUnlockerDSP.dll";
        st.vstPluginInstalled = fileExists(st.vstDllPath);
        st.configuredDeviceCount = 1;
        st.devicesConfigured = true;
        status_ = st;
        return status_;
    }

    st.installPath = readRegString(HKEY_LOCAL_MACHINE, L"SOFTWARE\\EqualizerAPO", L"InstallPath");
    st.configPath = readRegString(HKEY_LOCAL_MACHINE, L"SOFTWARE\\EqualizerAPO", L"ConfigPath");

    if (st.installPath.empty() && dirExists(L"C:\\Program Files\\EqualizerAPO")) {
        st.installPath = L"C:\\Program Files\\EqualizerAPO";
    }
    if (st.configPath.empty() && !st.installPath.empty() && dirExists(st.installPath + L"\\config")) {
        st.configPath = st.installPath + L"\\config";
    }

    st.installed = !st.configPath.empty() && dirExists(st.configPath);
    if (st.installed) {
        st.configWritable = probeConfigTargetWritable(st.configPath);
        st.configuratorExe = st.installPath + L"\\Configurator.exe";
        st.vstDllPath = st.installPath + L"\\VSTPlugins\\SoundUnlockerDSP.dll";
        st.vstPluginInstalled = fileExists(st.vstDllPath);
        st.configuredDeviceCount = countEqApoConfiguredDevices();
        st.devicesConfigured = st.configuredDeviceCount > 0;
    }

    status_ = st;
    return status_;
}

std::string EqApoBackend::formatSoundUnlockerConfig(const DspParams& params, bool useVst, const std::string& vstRelativeOrAbsPath) {
    std::ostringstream ss;
    ss << "# Managed automatically by SoundUnlocker\n";

    if (!params.enabled) {
        ss << "# Bypassed (100% normal volume)\n";
        return ss.str();
    }

    const bool isNeutral =
        std::fabs(params.boostPercent - 100.0f) < 0.5f &&
        std::fabs(params.bassDb) < 0.05f &&
        std::fabs(params.midDb) < 0.05f &&
        std::fabs(params.trebleDb) < 0.05f;

    if (isNeutral) {
        ss << "# Neutral (100% / 0.0 dB)\n";
        return ss.str();
    }

    if (useVst && params.limiterMode != LimiterMode::Raw && !vstRelativeOrAbsPath.empty()) {
        const float boostNorm = std::clamp(params.boostPercent / 600.0f, 0.0f, 1.0f);
        const float limNorm = (params.limiterMode == LimiterMode::SafeLimiter) ? 1.0f : 0.5f;
        const float ceilNorm = std::clamp((params.ceilingDb + 6.0f) / 5.9f, 0.0f, 1.0f);
        const float bassNorm = std::clamp((params.bassDb / 24.0f) + 0.5f, 0.0f, 1.0f);
        const float midNorm = std::clamp((params.midDb / 24.0f) + 0.5f, 0.0f, 1.0f);
        const float trebleNorm = std::clamp((params.trebleDb / 24.0f) + 0.5f, 0.0f, 1.0f);

        char buf[512];
        std::snprintf(
            buf,
            sizeof(buf),
            "VSTPlugin: Library \"%s\" \"Enabled\" 1.0000 \"Boost\" %.4f \"Limiter\" %.4f \"Ceiling\" %.4f \"Bass\" %.4f \"Mid\" %.4f \"Treble\" %.4f\n",
            vstRelativeOrAbsPath.c_str(),
            boostNorm,
            limNorm,
            ceilNorm,
            bassNorm,
            midNorm,
            trebleNorm);
        ss << buf;
        return ss.str();
    }

    // Native Equalizer APO mode (zero-latency Preamp + Biquad Filters)
    const float db = boostPercentToDb(params.boostPercent);
    char line[160];
    std::snprintf(line, sizeof(line), "Preamp: %+.2f dB\n", db);
    ss << line;

    if (std::fabs(params.bassDb) >= 0.05f) {
        std::snprintf(line, sizeof(line), "Filter: ON LSC Fc 110 Hz Gain %+.2f dB Q 0.707\n", params.bassDb);
        ss << line;
    }
    if (std::fabs(params.midDb) >= 0.05f) {
        std::snprintf(line, sizeof(line), "Filter: ON PK Fc 1800 Hz Gain %+.2f dB Q 0.900\n", params.midDb);
        ss << line;
    }
    if (std::fabs(params.trebleDb) >= 0.05f) {
        std::snprintf(line, sizeof(line), "Filter: ON HSC Fc 7500 Hz Gain %+.2f dB Q 0.707\n", params.trebleDb);
        ss << line;
    }
    return ss.str();
}

std::string EqApoBackend::ensureIncludeDirective(const std::string& existingConfigTxt, const std::string& includeFilename) {
    std::string targetLower = "include: " + toLowerAscii(includeFilename);
    std::istringstream iss(existingConfigTxt);
    std::string line;
    bool firstLine = true;
    while (std::getline(iss, line)) {
        if (firstLine) {
            firstLine = false;
            if (line.size() >= 3 &&
                static_cast<unsigned char>(line[0]) == 0xEF &&
                static_cast<unsigned char>(line[1]) == 0xBB &&
                static_cast<unsigned char>(line[2]) == 0xBF) {
                line.erase(0, 3);
            }
        }
        std::string trimmed = line;
        size_t first = trimmed.find_first_not_of(" \t\r\n");
        if (first != std::string::npos) {
            trimmed = trimmed.substr(first);
            size_t last = trimmed.find_last_not_of(" \t\r\n");
            trimmed = trimmed.substr(0, last + 1);
        } else {
            trimmed.clear();
        }
        if (toLowerAscii(trimmed) == targetLower) {
            return existingConfigTxt;
        }
    }

    std::string result = existingConfigTxt;
    if (!result.empty() && result.back() != '\n') {
        result += "\n";
    }
    result += "Include: " + includeFilename + "\n";
    return result;
}

bool EqApoBackend::writeAtomicTextFile(const std::wstring& path, const std::string& content, std::wstring& errOut) {
    // Prefer atomic temp-file + replace when the parent directory is writable
    std::wstring tmpPath = path + L".tmp";
    HANDLE h = CreateFileW(tmpPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        BOOL ok = WriteFile(h, content.data(), static_cast<DWORD>(content.size()), &written, nullptr);
        FlushFileBuffers(h);
        CloseHandle(h);
        if (!ok || written != content.size()) {
            DeleteFileW(tmpPath.c_str());
            errOut = L"Failed writing Equalizer APO config file.";
            return false;
        }
        if (MoveFileExW(tmpPath.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            return true;
        }
        DeleteFileW(tmpPath.c_str());
    }

    // Least-privilege mode: config\ directory is admin-only, while soundunlocker.txt itself
    // is writable by the current user. Overwrite + truncate cleanly in place.
    if (fileExists(path)) {
        HANDLE hDirect = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (hDirect != INVALID_HANDLE_VALUE) {
            DWORD written = 0;
            BOOL ok = WriteFile(hDirect, content.data(), static_cast<DWORD>(content.size()), &written, nullptr);
            BOOL truncOk = ok && (written == content.size()) && SetEndOfFile(hDirect);
            FlushFileBuffers(hDirect);
            CloseHandle(hDirect);
            if (truncOk) {
                return true;
            }
            errOut = L"Failed updating Equalizer APO config file.";
            return false;
        }
    }

    errOut = L"Cannot write to Equalizer APO config file (click 'Fix Access' in Engine & Setup).";
    return false;
}

bool EqApoBackend::ensureMainConfigIncludesUs(std::wstring& errOut) {
    std::wstring mainCfg = status_.configPath + L"\\config.txt";
    std::string existing = readTextFileLimited(mainCfg);

    std::string updated = ensureIncludeDirective(existing, "soundunlocker.txt");
    if (updated == existing && fileExists(mainCfg)) {
        return true;
    }
    return writeAtomicTextFile(mainCfg, updated, errOut);
}

bool EqApoBackend::apply(const DspParams& params, bool preferVstLimiter, bool* outUsedVst) {
    if (!status_.installed || !status_.configWritable) {
        detect();
    }
    if (!status_.installed) {
        status_.lastError = L"Equalizer APO is not installed.";
        if (outUsedVst) *outUsedVst = false;
        return false;
    }
    if (!status_.configWritable) {
        status_.lastError = L"Config folder is not writable. Click 'Fix Permissions' in Engine & Setup.";
        if (outUsedVst) *outUsedVst = false;
        return false;
    }

    std::wstring err;
    if (!ensureMainConfigIncludesUs(err)) {
        status_.lastError = err;
        if (outUsedVst) *outUsedVst = false;
        return false;
    }

    const bool useVst = preferVstLimiter && status_.vstPluginInstalled && (params.limiterMode != LimiterMode::Raw);
    std::string vstPathUtf8 = wideToUtf8Local(status_.vstDllPath);
    if (vstPathUtf8.empty()) {
        vstPathUtf8 = "..\\VSTPlugins\\SoundUnlockerDSP.dll";
    }
    const std::string content = formatSoundUnlockerConfig(params, useVst, vstPathUtf8);
    const std::wstring targetPath = status_.configPath + L"\\soundunlocker.txt";

    if (!writeAtomicTextFile(targetPath, content, err)) {
        status_.lastError = err;
        if (outUsedVst) *outUsedVst = false;
        return false;
    }

    status_.lastError.clear();
    if (outUsedVst) *outUsedVst = useVst;
    return true;
}

bool EqApoBackend::deactivate() {
    DspParams off{};
    off.enabled = false;
    off.boostPercent = 100.0f;
    return apply(off, false, nullptr);
}

bool EqApoBackend::launchConfigurator() {
    detect();
    if (!fileExists(status_.configuratorExe)) {
        status_.lastError = L"Equalizer APO Configurator.exe was not found.";
        return false;
    }
    HINSTANCE res = ShellExecuteW(nullptr, L"runas", status_.configuratorExe.c_str(), nullptr, status_.installPath.c_str(), SW_SHOWNORMAL);
    return reinterpret_cast<intptr_t>(res) > 32;
}

bool EqApoBackend::runSetupHelper(const std::wstring& actionArg) {
    if (!isAllowedSetupAction(actionArg)) {
        status_.lastError = L"Invalid setup action.";
        return false;
    }

    std::wstring script = getAppExecutableDir() + L"\\setup-engine.ps1";
    if (!fileExists(script)) {
        // Also check parent directory when running from build/
        std::wstring parentScript = getAppExecutableDir() + L"\\..\\scripts\\setup-engine.ps1";
        if (fileExists(parentScript)) {
            script = parentScript;
        } else {
            status_.lastError = L"setup-engine.ps1 not found next to SoundUnlocker.exe.";
            return false;
        }
    }

    // Refuse unexpected quote or control characters in the executable path before elevating
    for (wchar_t c : script) {
        if (c == L'"' || c < 0x20) {
            status_.lastError = L"Refusing to run setup from a path containing quotes or control characters.";
            return false;
        }
    }

    std::wstring params = L"-NoProfile -ExecutionPolicy Bypass -File \"" + script + L"\" -Action " + actionArg;
    if (actionArg == L"InstallAll" || actionArg == L"FixPermissions") {
        const std::wstring userSid = getCurrentUserSidString();
        if (!userSid.empty()) {
            params += L" -TargetSid " + userSid;
        }
    }

    const std::wstring psExe = getSystemPowerShellPath();
    HINSTANCE res = ShellExecuteW(nullptr, L"runas", psExe.c_str(), params.c_str(), getAppExecutableDir().c_str(), SW_SHOWNORMAL);
    return reinterpret_cast<intptr_t>(res) > 32;
}

} // namespace soundunlocker
