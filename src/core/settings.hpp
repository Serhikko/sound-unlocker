#pragma once

#include "../dsp/dsp_core.hpp"
#include <string>

namespace soundunlocker {

enum class EngineMode : int {
    EqualizerApo = 0,
    VirtualCable = 1,
};

enum class EqPreset : int {
    Custom = -1,
    Flat = 0,
    Music = 1,
    BassBoost = 2,
    Movies = 3,
    Voice = 4,
    Night = 5,
};

struct AppSettings {
    DspParams dsp;
    EqPreset eqPreset = EqPreset::Flat;
    EngineMode engineMode = EngineMode::EqualizerApo;
    bool useVstLimiterInEqApo = true;
    bool minimizeToTray = true;
    bool resetOnExit = true;
    bool globalHotkeys = true;
    bool safeMaxCap300 = false;
    std::wstring vcInputDeviceId;
    std::wstring vcOutputDeviceId;
};

struct EqPresetValues {
    const wchar_t* name;
    float bassDb;
    float midDb;
    float trebleDb;
};

inline const EqPresetValues& getEqPresetValues(EqPreset preset) {
    static const EqPresetValues kPresets[] = {
        { L"Flat",   0.0f,  0.0f,  0.0f },
        { L"Music",  3.5f,  0.5f,  2.5f },
        { L"Bass",   7.0f, -0.5f,  1.5f },
        { L"Movies", 4.0f,  2.5f,  2.0f },
        { L"Voice", -2.0f,  5.0f,  2.5f },
        { L"Night",  2.0f,  3.0f, -1.0f },
    };
    const int idx = static_cast<int>(preset);
    if (idx >= 0 && idx < 6) return kPresets[idx];
    return kPresets[0];
}

std::wstring getAppExecutableDir();
std::wstring getSettingsFilePath();
bool loadSettings(AppSettings& out);
bool saveSettings(const AppSettings& s);

bool isStartWithWindowsEnabled();
bool setStartWithWindowsEnabled(bool enabled);

} // namespace soundunlocker
