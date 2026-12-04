#pragma once

#include "../dsp/dsp_core.hpp"
#include <string>

namespace soundunlocker {

struct EqApoStatus {
    bool installed = false;
    bool configWritable = false;
    bool vstPluginInstalled = false;
    bool devicesConfigured = false;
    int configuredDeviceCount = 0;
    std::wstring installPath;
    std::wstring configPath;
    std::wstring configuratorExe;
    std::wstring vstDllPath;
    std::wstring lastError;
};

class EqApoBackend {
public:
    EqApoStatus detect();

    // Apply current DSP params into Equalizer APO config directory
    // Returns true if written successfully. Sets outUsedVst = true if VST limiter mode was written.
    bool apply(const DspParams& params, bool preferVstLimiter, bool* outUsedVst = nullptr);

    // Cleanly bypasses SoundUnlocker (sets soundunlocker.txt to neutral/empty)
    bool deactivate();

    // Launches Equalizer APO Configurator.exe (elevated via ShellExecuteW "runas")
    bool launchConfigurator();

    // Runs bundled setup-engine.ps1 with elevation to fix config permissions + copy VST plugin
    bool runSetupHelper(const std::wstring& actionArg);

    const EqApoStatus& status() const { return status_; }

    // Pure helpers exposed for deterministic unit testing
    static std::string formatSoundUnlockerConfig(const DspParams& params, bool useVst, const std::string& vstRelativeOrAbsPath);
    static std::string ensureIncludeDirective(const std::string& existingConfigTxt, const std::string& includeFilename);

    // Override config directory for testing
    void setOverridePaths(const std::wstring& installPath, const std::wstring& configPath);

private:
    bool writeAtomicTextFile(const std::wstring& path, const std::string& content, std::wstring& errOut);
    bool ensureMainConfigIncludesUs(std::wstring& errOut);

    EqApoStatus status_{};
    bool hasOverride_ = false;
    std::wstring overrideInstall_;
    std::wstring overrideConfig_;
};

} // namespace soundunlocker
