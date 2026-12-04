#pragma once

#include "../dsp/dsp_core.hpp"

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace soundunlocker {

struct AudioDeviceInfo {
    std::wstring id;
    std::wstring name;
    bool isDefault = false;
    bool isVirtualCable = false;
};

struct AudioSessionInfo {
    uint32_t pid = 0;
    std::wstring sessionId;
    std::wstring displayName;
    float volume01 = 1.0f;
    bool muted = false;
    float peak = 0.0f;
    bool isSystemSounds = false;
};

struct LiveMeterSnapshot {
    float peakL = 0.0f;
    float peakR = 0.0f;
    float gainReductionDb = 0.0f;
    bool clipping = false;
    bool routerActive = false;
    std::wstring activeDefaultDevice;
};

class WasapiEngine {
public:
    WasapiEngine();
    ~WasapiEngine();

    WasapiEngine(const WasapiEngine&) = delete;
    WasapiEngine& operator=(const WasapiEngine&) = delete;

    // Device listing
    std::vector<AudioDeviceInfo> listRenderDevices();
    std::vector<AudioDeviceInfo> listCaptureDevices();
    std::wstring getDefaultRenderDeviceName();

    // Master Windows endpoint volume (0.0 .. 1.0)
    bool getMasterVolume(float& outLevel01, bool& outMuted);
    bool setMasterVolume(float level01);
    bool setMasterMute(bool muted);

    // Per-app Windows Volume Mixer
    std::vector<AudioSessionInfo> listAudioSessions();
    bool setSessionVolume(uint32_t pid, const std::wstring& sessionId, float volume01);
    bool setSessionMute(uint32_t pid, const std::wstring& sessionId, bool muted);

    // Live passive stereo VU meter on default playback device
    void startMeter();
    void stopMeter();
    LiveMeterSnapshot getMeterSnapshot();

    // Real-time Virtual Cable WASAPI DSP Router (Capture -> DspCore -> Render)
    bool startVirtualCableRouter(const std::wstring& captureDeviceId, const std::wstring& renderDeviceId, std::wstring& outError);
    void stopVirtualCableRouter();
    bool isVirtualCableRouterRunning() const { return routerRunning_.load(std::memory_order_relaxed); }
    std::wstring getRouterStatusText() const;

    // Update live DSP parameters (thread-safe, lock-free snapshot)
    void updateDspParams(const DspParams& params);

    // Built-in stereo musical test sound (applyLocalDsp=true previews boost even without EQ APO)
    void playTestSound(const DspParams& params, bool applyLocalDsp);
    bool isTestSoundPlaying() const { return testPlaying_.load(std::memory_order_relaxed); }

private:
    void meterThreadFunc();
    void routerThreadFunc(std::wstring captureId, std::wstring renderId);

    // Passive loopback meter thread
    std::atomic<bool> meterStop_{false};
    std::thread meterThread_;
    std::atomic<float> passivePeakL_{0.0f};
    std::atomic<float> passivePeakR_{0.0f};
    mutable std::mutex defaultDevMutex_;
    std::wstring defaultDevName_;

    // Virtual Cable real-time router thread
    std::atomic<bool> routerStop_{false};
    std::atomic<bool> routerRunning_{false};
    std::thread routerThread_;
    mutable std::mutex routerStatusMutex_;
    std::wstring routerStatusText_;

    std::atomic<float> routerPeakL_{0.0f};
    std::atomic<float> routerPeakR_{0.0f};
    std::atomic<float> routerGainRedDb_{0.0f};
    std::atomic<bool> routerClipping_{false};

    // Shared DSP parameters
    mutable std::mutex dspParamsMutex_;
    DspParams sharedParams_{};
    std::atomic<uint64_t> paramsVersion_{1};

    // Test sound preview
    std::atomic<bool> testPlaying_{false};
    std::atomic<bool> testStop_{false};
    std::thread testThread_;
};

} // namespace soundunlocker
