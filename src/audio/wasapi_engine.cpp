#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <initguid.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <audiopolicy.h>
#include <endpointvolume.h>
#ifndef __IAudioMeterInformation_INTERFACE_DEFINED__
#define __IAudioMeterInformation_INTERFACE_DEFINED__
DEFINE_GUID(IID_IAudioMeterInformation, 0xC02216F6, 0x8C67, 0x4B5B, 0x9D, 0x00, 0xD0, 0x08, 0xE7, 0x3E, 0x00, 0x64);
MIDL_INTERFACE("C02216F6-8C67-4B5B-9D00-D008E73E0064")
IAudioMeterInformation : public IUnknown {
public:
    virtual HRESULT STDMETHODCALLTYPE GetPeakValue(float* pfPeak) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetMeteringChannelCount(UINT* pnChannelCount) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetChannelsPeakValues(UINT32 u32ChannelCount, float* afPeakValues) = 0;
    virtual HRESULT STDMETHODCALLTYPE QueryHardwareSupport(DWORD* pdwHardwareSupportMask) = 0;
};
#ifdef __CRT_UUID_DECL
__CRT_UUID_DECL(IAudioMeterInformation, 0xC02216F6, 0x8C67, 0x4B5B, 0x9D, 0x00, 0xD0, 0x08, 0xE7, 0x3E, 0x00, 0x64)
#endif
#endif
#include <functiondiscoverykeys_devpkey.h>
#include <avrt.h>
#include <psapi.h>
#include <ksmedia.h>

#include "wasapi_engine.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <cwctype>

namespace soundunlocker {

namespace {

template <typename T>
class ComPtr {
public:
    ComPtr() = default;
    ~ComPtr() { reset(); }
    ComPtr(const ComPtr&) = delete;
    ComPtr& operator=(const ComPtr&) = delete;

    T* get() const { return ptr_; }
    T** put() {
        reset();
        return &ptr_;
    }
    T* operator->() const { return ptr_; }
    explicit operator bool() const { return ptr_ != nullptr; }

    void reset(T* p = nullptr) {
        if (ptr_) ptr_->Release();
        ptr_ = p;
    }

private:
    T* ptr_ = nullptr;
};

struct CoInitGuard {
    bool initialized = false;
    CoInitGuard() {
        HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        initialized = SUCCEEDED(hr);
    }
    ~CoInitGuard() {
        if (initialized) CoUninitialize();
    }
};

std::wstring toLowerW(std::wstring s) {
    for (wchar_t& c : s) c = static_cast<wchar_t>(std::towlower(c));
    return s;
}

bool looksLikeVirtualCable(const std::wstring& name) {
    std::wstring low = toLowerW(name);
    return low.find(L"vb-audio") != std::wstring::npos ||
           low.find(L"cable ") != std::wstring::npos ||
           low.find(L"cable input") != std::wstring::npos ||
           low.find(L"cable output") != std::wstring::npos ||
           low.find(L"voicemeeter") != std::wstring::npos ||
           low.find(L"virtual audio") != std::wstring::npos ||
           low.find(L"virtual cable") != std::wstring::npos ||
           low.find(L"hi-fi cable") != std::wstring::npos;
}

std::wstring getDeviceFriendlyName(IMMDevice* dev) {
    if (!dev) return L"Unknown Audio Device";
    ComPtr<IPropertyStore> store;
    if (FAILED(dev->OpenPropertyStore(STGM_READ, store.put()))) {
        return L"Audio Device";
    }
    PROPVARIANT var;
    PropVariantInit(&var);
    std::wstring result = L"Audio Device";
    if (SUCCEEDED(store->GetValue(PKEY_Device_FriendlyName, &var))) {
        if (var.vt == VT_LPWSTR && var.pwszVal) {
            result = var.pwszVal;
        }
    }
    PropVariantClear(&var);
    return result;
}

std::wstring getDeviceIdW(IMMDevice* dev) {
    if (!dev) return {};
    LPWSTR rawId = nullptr;
    if (FAILED(dev->GetId(&rawId)) || !rawId) return {};
    std::wstring out(rawId);
    CoTaskMemFree(rawId);
    return out;
}

std::wstring getProcessFriendlyName(DWORD pid) {
    if (pid == 0) return L"System Sounds";
    HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!hProc) return L"App #" + std::to_wstring(pid);

    wchar_t buf[MAX_PATH] = {};
    DWORD sz = MAX_PATH;
    std::wstring result;
    if (QueryFullProcessImageNameW(hProc, 0, buf, &sz)) {
        std::wstring path(buf, sz);
        size_t slash = path.find_last_of(L"\\/");
        result = (slash != std::wstring::npos) ? path.substr(slash + 1) : path;
        // Strip .exe extension
        if (result.size() > 4 && toLowerW(result.substr(result.size() - 4)) == L".exe") {
            result.resize(result.size() - 4);
        }
        if (!result.empty()) {
            result[0] = static_cast<wchar_t>(std::towupper(result[0]));
        }
    }
    CloseHandle(hProc);
    return result.empty() ? (L"App #" + std::to_wstring(pid)) : result;
}

constexpr GUID kSubtypePcm = { 0x00000001, 0x0000, 0x0010, { 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 } };
constexpr GUID kSubtypeIeeeFloat = { 0x00000003, 0x0000, 0x0010, { 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 } };

bool isFormatFloat32(const WAVEFORMATEX* wf) {
    if (!wf) return false;
    if (wf->wFormatTag == WAVE_FORMAT_IEEE_FLOAT && wf->wBitsPerSample == 32) return true;
    if (wf->wFormatTag == WAVE_FORMAT_EXTENSIBLE && wf->cbSize >= 22) {
        const auto* ext = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(wf);
        return IsEqualGUID(ext->SubFormat, kSubtypeIeeeFloat) && wf->wBitsPerSample == 32;
    }
    return false;
}

bool isFormatPcm16(const WAVEFORMATEX* wf) {
    if (!wf) return false;
    if (wf->wFormatTag == WAVE_FORMAT_PCM && wf->wBitsPerSample == 16) return true;
    if (wf->wFormatTag == WAVE_FORMAT_EXTENSIBLE && wf->cbSize >= 22) {
        const auto* ext = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(wf);
        return IsEqualGUID(ext->SubFormat, kSubtypePcm) && wf->wBitsPerSample == 16;
    }
    return false;
}

bool isFormatPcm32(const WAVEFORMATEX* wf) {
    if (!wf) return false;
    if (wf->wFormatTag == WAVE_FORMAT_PCM && wf->wBitsPerSample == 32) return true;
    if (wf->wFormatTag == WAVE_FORMAT_EXTENSIBLE && wf->cbSize >= 22) {
        const auto* ext = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(wf);
        return IsEqualGUID(ext->SubFormat, kSubtypePcm) && wf->wBitsPerSample == 32;
    }
    return false;
}

void extractStereoSamples(const BYTE* src, uint32_t frames, const WAVEFORMATEX* wf, std::vector<float>& outInterleaved) {
    outInterleaved.resize(static_cast<size_t>(frames) * 2);
    const int ch = std::max<int>(1, wf->nChannels);

    if (isFormatFloat32(wf)) {
        const float* f = reinterpret_cast<const float*>(src);
        for (uint32_t i = 0; i < frames; ++i) {
            const float l = f[i * ch];
            const float r = (ch >= 2) ? f[i * ch + 1] : l;
            outInterleaved[i * 2] = sanitizeSample(l);
            outInterleaved[i * 2 + 1] = sanitizeSample(r);
        }
    } else if (isFormatPcm16(wf)) {
        const int16_t* s = reinterpret_cast<const int16_t*>(src);
        for (uint32_t i = 0; i < frames; ++i) {
            const float l = s[i * ch] / 32768.0f;
            const float r = (ch >= 2) ? (s[i * ch + 1] / 32768.0f) : l;
            outInterleaved[i * 2] = l;
            outInterleaved[i * 2 + 1] = r;
        }
    } else if (isFormatPcm32(wf)) {
        const int32_t* s = reinterpret_cast<const int32_t*>(src);
        for (uint32_t i = 0; i < frames; ++i) {
            const float l = static_cast<float>(s[i * ch] / 2147483648.0);
            const float r = (ch >= 2) ? static_cast<float>(s[i * ch + 1] / 2147483648.0) : l;
            outInterleaved[i * 2] = l;
            outInterleaved[i * 2 + 1] = r;
        }
    } else {
        std::fill(outInterleaved.begin(), outInterleaved.end(), 0.0f);
    }
}

void writeStereoToOutputFormat(const float* stereoIn, uint32_t frames, const WAVEFORMATEX* wf, BYTE* dst) {
    const int ch = std::max<int>(1, wf->nChannels);
    if (isFormatFloat32(wf)) {
        float* f = reinterpret_cast<float*>(dst);
        for (uint32_t i = 0; i < frames; ++i) {
            const float l = stereoIn[i * 2];
            const float r = stereoIn[i * 2 + 1];
            if (ch == 1) {
                f[i] = 0.5f * (l + r);
            } else {
                f[i * ch] = l;
                f[i * ch + 1] = r;
                for (int c = 2; c < ch; ++c) f[i * ch + c] = 0.0f;
            }
        }
    } else if (isFormatPcm16(wf)) {
        int16_t* s = reinterpret_cast<int16_t*>(dst);
        for (uint32_t i = 0; i < frames; ++i) {
            const int16_t l = static_cast<int16_t>(std::clamp(stereoIn[i * 2], -1.0f, 1.0f) * 32767.0f);
            const int16_t r = static_cast<int16_t>(std::clamp(stereoIn[i * 2 + 1], -1.0f, 1.0f) * 32767.0f);
            if (ch == 1) {
                s[i] = static_cast<int16_t>((static_cast<int>(l) + static_cast<int>(r)) / 2);
            } else {
                s[i * ch] = l;
                s[i * ch + 1] = r;
                for (int c = 2; c < ch; ++c) s[i * ch + c] = 0;
            }
        }
    } else if (isFormatPcm32(wf)) {
        int32_t* s = reinterpret_cast<int32_t*>(dst);
        for (uint32_t i = 0; i < frames; ++i) {
            const int32_t l = static_cast<int32_t>(std::clamp(stereoIn[i * 2], -1.0f, 1.0f) * 2147483647.0);
            const int32_t r = static_cast<int32_t>(std::clamp(stereoIn[i * 2 + 1], -1.0f, 1.0f) * 2147483647.0);
            if (ch == 1) {
                s[i] = static_cast<int32_t>((static_cast<int64_t>(l) + static_cast<int64_t>(r)) / 2);
            } else {
                s[i * ch] = l;
                s[i * ch + 1] = r;
                for (int c = 2; c < ch; ++c) s[i * ch + c] = 0;
            }
        }
    } else {
        std::memset(dst, 0, static_cast<size_t>(frames) * wf->nBlockAlign);
    }
}

// Lock-free SPSC stereo ring buffer (power-of-two frames)
class StereoRingBuffer {
public:
    explicit StereoRingBuffer(size_t capacityFrames = 16384)
        : cap_(capacityFrames), mask_(capacityFrames - 1), buf_(capacityFrames * 2, 0.0f) {}

    void clear() {
        readIdx_.store(0, std::memory_order_relaxed);
        writeIdx_.store(0, std::memory_order_relaxed);
    }

    size_t availableRead() const {
        return writeIdx_.load(std::memory_order_acquire) - readIdx_.load(std::memory_order_relaxed);
    }

    size_t availableWrite() const {
        return cap_ - (writeIdx_.load(std::memory_order_relaxed) - readIdx_.load(std::memory_order_acquire));
    }

    void push(const float* interleavedStereo, size_t frames) {
        size_t w = writeIdx_.load(std::memory_order_relaxed);
        size_t r = readIdx_.load(std::memory_order_acquire);
        size_t freeFrames = cap_ - (w - r);
        if (frames > freeFrames) {
            // Drop oldest data softly if consumer stalled
            size_t drop = frames - freeFrames;
            readIdx_.store(r + drop, std::memory_order_release);
        }
        for (size_t i = 0; i < frames; ++i) {
            size_t idx = ((w + i) & mask_) * 2;
            buf_[idx] = interleavedStereo[i * 2];
            buf_[idx + 1] = interleavedStereo[i * 2 + 1];
        }
        writeIdx_.store(w + frames, std::memory_order_release);
    }

    size_t pop(float* outInterleavedStereo, size_t maxFrames) {
        size_t r = readIdx_.load(std::memory_order_relaxed);
        size_t w = writeIdx_.load(std::memory_order_acquire);
        size_t avail = w - r;
        size_t toRead = std::min(avail, maxFrames);
        for (size_t i = 0; i < toRead; ++i) {
            size_t idx = ((r + i) & mask_) * 2;
            outInterleavedStereo[i * 2] = buf_[idx];
            outInterleavedStereo[i * 2 + 1] = buf_[idx + 1];
        }
        readIdx_.store(r + toRead, std::memory_order_release);
        return toRead;
    }

private:
    size_t cap_;
    size_t mask_;
    std::vector<float> buf_;
    std::atomic<size_t> readIdx_{0};
    std::atomic<size_t> writeIdx_{0};
};

std::vector<AudioDeviceInfo> enumerateDevices(EDataFlow flow) {
    CoInitGuard co;
    std::vector<AudioDeviceInfo> list;

    ComPtr<IMMDeviceEnumerator> enumerator;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(enumerator.put())))) {
        return list;
    }

    std::wstring defaultId;
    ComPtr<IMMDevice> defDev;
    if (SUCCEEDED(enumerator->GetDefaultAudioEndpoint(flow, eConsole, defDev.put()))) {
        defaultId = getDeviceIdW(defDev.get());
    }

    ComPtr<IMMDeviceCollection> col;
    if (FAILED(enumerator->EnumAudioEndpoints(flow, DEVICE_STATE_ACTIVE, col.put()))) {
        return list;
    }

    UINT count = 0;
    col->GetCount(&count);
    for (UINT i = 0; i < count; ++i) {
        ComPtr<IMMDevice> dev;
        if (SUCCEEDED(col->Item(i, dev.put()))) {
            AudioDeviceInfo info;
            info.id = getDeviceIdW(dev.get());
            info.name = getDeviceFriendlyName(dev.get());
            info.isDefault = (!defaultId.empty() && info.id == defaultId);
            info.isVirtualCable = looksLikeVirtualCable(info.name);
            list.push_back(std::move(info));
        }
    }
    return list;
}

} // namespace

WasapiEngine::WasapiEngine() = default;

WasapiEngine::~WasapiEngine() {
    testStop_.store(true, std::memory_order_relaxed);
    stopVirtualCableRouter();
    stopMeter();
    if (testThread_.joinable()) {
        testThread_.join();
    }
}

std::vector<AudioDeviceInfo> WasapiEngine::listRenderDevices() {
    return enumerateDevices(eRender);
}

std::vector<AudioDeviceInfo> WasapiEngine::listCaptureDevices() {
    return enumerateDevices(eCapture);
}

std::wstring WasapiEngine::getDefaultRenderDeviceName() {
    CoInitGuard co;
    ComPtr<IMMDeviceEnumerator> enumerator;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(enumerator.put())))) {
        return L"No Playback Device";
    }
    ComPtr<IMMDevice> dev;
    if (FAILED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, dev.put()))) {
        return L"No Playback Device";
    }
    return getDeviceFriendlyName(dev.get());
}

bool WasapiEngine::getMasterVolume(float& outLevel01, bool& outMuted) {
    CoInitGuard co;
    ComPtr<IMMDeviceEnumerator> enumerator;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(enumerator.put())))) {
        return false;
    }
    ComPtr<IMMDevice> dev;
    if (FAILED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, dev.put()))) {
        return false;
    }
    ComPtr<IAudioEndpointVolume> epVol;
    if (FAILED(dev->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(epVol.put())))) {
        return false;
    }
    float lvl = 1.0f;
    BOOL muted = FALSE;
    if (FAILED(epVol->GetMasterVolumeLevelScalar(&lvl))) return false;
    if (FAILED(epVol->GetMute(&muted))) muted = FALSE;
    outLevel01 = std::clamp(lvl, 0.0f, 1.0f);
    outMuted = (muted != FALSE);
    return true;
}

bool WasapiEngine::setMasterVolume(float level01) {
    CoInitGuard co;
    ComPtr<IMMDeviceEnumerator> enumerator;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(enumerator.put())))) {
        return false;
    }
    ComPtr<IMMDevice> dev;
    if (FAILED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, dev.put()))) {
        return false;
    }
    ComPtr<IAudioEndpointVolume> epVol;
    if (FAILED(dev->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(epVol.put())))) {
        return false;
    }
    return SUCCEEDED(epVol->SetMasterVolumeLevelScalar(std::clamp(level01, 0.0f, 1.0f), nullptr));
}

bool WasapiEngine::setMasterMute(bool muted) {
    CoInitGuard co;
    ComPtr<IMMDeviceEnumerator> enumerator;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(enumerator.put())))) {
        return false;
    }
    ComPtr<IMMDevice> dev;
    if (FAILED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, dev.put()))) {
        return false;
    }
    ComPtr<IAudioEndpointVolume> epVol;
    if (FAILED(dev->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(epVol.put())))) {
        return false;
    }
    return SUCCEEDED(epVol->SetMute(muted ? TRUE : FALSE, nullptr));
}

std::vector<AudioSessionInfo> WasapiEngine::listAudioSessions() {
    CoInitGuard co;
    std::vector<AudioSessionInfo> result;

    ComPtr<IMMDeviceEnumerator> enumerator;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(enumerator.put())))) {
        return result;
    }
    ComPtr<IMMDevice> dev;
    if (FAILED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, dev.put()))) {
        return result;
    }
    ComPtr<IAudioSessionManager2> mgr;
    if (FAILED(dev->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(mgr.put())))) {
        return result;
    }
    ComPtr<IAudioSessionEnumerator> sessionEnum;
    if (FAILED(mgr->GetSessionEnumerator(sessionEnum.put()))) {
        return result;
    }

    int count = 0;
    sessionEnum->GetCount(&count);
    for (int i = 0; i < count; ++i) {
        ComPtr<IAudioSessionControl> ctrl;
        if (FAILED(sessionEnum->GetSession(i, ctrl.put()))) continue;

        AudioSessionState state = AudioSessionStateExpired;
        if (FAILED(ctrl->GetState(&state)) || state == AudioSessionStateExpired) continue;

        ComPtr<IAudioSessionControl2> ctrl2;
        if (FAILED(ctrl->QueryInterface(IID_PPV_ARGS(ctrl2.put())))) continue;

        AudioSessionInfo info;
        info.isSystemSounds = (ctrl2->IsSystemSoundsSession() == S_OK);
        DWORD pid = 0;
        ctrl2->GetProcessId(&pid);
        info.pid = pid;

        LPWSTR rawSid = nullptr;
        if (SUCCEEDED(ctrl2->GetSessionInstanceIdentifier(&rawSid)) && rawSid) {
            info.sessionId = rawSid;
            CoTaskMemFree(rawSid);
        }

        if (info.isSystemSounds) {
            info.displayName = L"System Sounds";
        } else {
            LPWSTR rawDisp = nullptr;
            if (SUCCEEDED(ctrl->GetDisplayName(&rawDisp)) && rawDisp) {
                if (rawDisp[0] != L'\0' && rawDisp[0] != L'@') {
                    info.displayName = rawDisp;
                }
                CoTaskMemFree(rawDisp);
            }
            if (info.displayName.empty()) {
                info.displayName = getProcessFriendlyName(pid);
            }
        }

        ComPtr<ISimpleAudioVolume> vol;
        if (SUCCEEDED(ctrl->QueryInterface(IID_PPV_ARGS(vol.put())))) {
            float v = 1.0f;
            BOOL m = FALSE;
            if (SUCCEEDED(vol->GetMasterVolume(&v))) info.volume01 = std::clamp(v, 0.0f, 1.0f);
            if (SUCCEEDED(vol->GetMute(&m))) info.muted = (m != FALSE);
        }

        ComPtr<IAudioMeterInformation> meter;
        if (SUCCEEDED(ctrl->QueryInterface(IID_PPV_ARGS(meter.put())))) {
            float pk = 0.0f;
            if (SUCCEEDED(meter->GetPeakValue(&pk))) info.peak = std::clamp(pk, 0.0f, 1.0f);
        }

        // Skip our own process
        if (!info.isSystemSounds && pid == GetCurrentProcessId()) continue;

        result.push_back(std::move(info));
    }

    // Sort: active audio first, then alphabetical
    std::sort(result.begin(), result.end(), [](const AudioSessionInfo& a, const AudioSessionInfo& b) {
        const bool aAct = a.peak > 0.005f;
        const bool bAct = b.peak > 0.005f;
        if (aAct != bAct) return aAct > bAct;
        if (a.isSystemSounds != b.isSystemSounds) return a.isSystemSounds < b.isSystemSounds;
        return toLowerW(a.displayName) < toLowerW(b.displayName);
    });
    return result;
}

bool WasapiEngine::setSessionVolume(uint32_t pid, const std::wstring& sessionId, float volume01) {
    CoInitGuard co;
    ComPtr<IMMDeviceEnumerator> enumerator;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(enumerator.put())))) return false;
    ComPtr<IMMDevice> dev;
    if (FAILED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, dev.put()))) return false;
    ComPtr<IAudioSessionManager2> mgr;
    if (FAILED(dev->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(mgr.put())))) return false;
    ComPtr<IAudioSessionEnumerator> sessionEnum;
    if (FAILED(mgr->GetSessionEnumerator(sessionEnum.put()))) return false;

    int count = 0;
    sessionEnum->GetCount(&count);
    bool updated = false;
    for (int i = 0; i < count; ++i) {
        ComPtr<IAudioSessionControl> ctrl;
        if (FAILED(sessionEnum->GetSession(i, ctrl.put()))) continue;
        ComPtr<IAudioSessionControl2> ctrl2;
        if (FAILED(ctrl->QueryInterface(IID_PPV_ARGS(ctrl2.put())))) continue;

        DWORD spid = 0;
        ctrl2->GetProcessId(&spid);
        LPWSTR rawSid = nullptr;
        std::wstring sid;
        if (SUCCEEDED(ctrl2->GetSessionInstanceIdentifier(&rawSid)) && rawSid) {
            sid = rawSid;
            CoTaskMemFree(rawSid);
        }

        if ((!sessionId.empty() && sid == sessionId) || (sessionId.empty() && spid == pid)) {
            ComPtr<ISimpleAudioVolume> vol;
            if (SUCCEEDED(ctrl->QueryInterface(IID_PPV_ARGS(vol.put())))) {
                if (SUCCEEDED(vol->SetMasterVolume(std::clamp(volume01, 0.0f, 1.0f), nullptr))) {
                    updated = true;
                }
            }
        }
    }
    return updated;
}

bool WasapiEngine::setSessionMute(uint32_t pid, const std::wstring& sessionId, bool muted) {
    CoInitGuard co;
    ComPtr<IMMDeviceEnumerator> enumerator;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(enumerator.put())))) return false;
    ComPtr<IMMDevice> dev;
    if (FAILED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, dev.put()))) return false;
    ComPtr<IAudioSessionManager2> mgr;
    if (FAILED(dev->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(mgr.put())))) return false;
    ComPtr<IAudioSessionEnumerator> sessionEnum;
    if (FAILED(mgr->GetSessionEnumerator(sessionEnum.put()))) return false;

    int count = 0;
    sessionEnum->GetCount(&count);
    bool updated = false;
    for (int i = 0; i < count; ++i) {
        ComPtr<IAudioSessionControl> ctrl;
        if (FAILED(sessionEnum->GetSession(i, ctrl.put()))) continue;
        ComPtr<IAudioSessionControl2> ctrl2;
        if (FAILED(ctrl->QueryInterface(IID_PPV_ARGS(ctrl2.put())))) continue;

        DWORD spid = 0;
        ctrl2->GetProcessId(&spid);
        LPWSTR rawSid = nullptr;
        std::wstring sid;
        if (SUCCEEDED(ctrl2->GetSessionInstanceIdentifier(&rawSid)) && rawSid) {
            sid = rawSid;
            CoTaskMemFree(rawSid);
        }

        if ((!sessionId.empty() && sid == sessionId) || (sessionId.empty() && spid == pid)) {
            ComPtr<ISimpleAudioVolume> vol;
            if (SUCCEEDED(ctrl->QueryInterface(IID_PPV_ARGS(vol.put())))) {
                if (SUCCEEDED(vol->SetMute(muted ? TRUE : FALSE, nullptr))) {
                    updated = true;
                }
            }
        }
    }
    return updated;
}

void WasapiEngine::startMeter() {
    if (meterThread_.joinable()) return;
    meterStop_.store(false, std::memory_order_relaxed);
    meterThread_ = std::thread(&WasapiEngine::meterThreadFunc, this);
}

void WasapiEngine::stopMeter() {
    meterStop_.store(true, std::memory_order_relaxed);
    if (meterThread_.joinable()) {
        meterThread_.join();
    }
}

void WasapiEngine::meterThreadFunc() {
    CoInitGuard co;
    std::vector<float> stereoBuf;

    while (!meterStop_.load(std::memory_order_relaxed)) {
        ComPtr<IMMDeviceEnumerator> enumerator;
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(enumerator.put())))) {
            Sleep(500);
            continue;
        }

        ComPtr<IMMDevice> dev;
        if (FAILED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, dev.put()))) {
            {
                std::lock_guard<std::mutex> lk(defaultDevMutex_);
                defaultDevName_ = L"No Playback Device";
            }
            passivePeakL_.store(0.0f, std::memory_order_relaxed);
            passivePeakR_.store(0.0f, std::memory_order_relaxed);
            Sleep(500);
            continue;
        }

        std::wstring currentDevId = getDeviceIdW(dev.get());
        {
            std::lock_guard<std::mutex> lk(defaultDevMutex_);
            defaultDevName_ = getDeviceFriendlyName(dev.get());
        }

        ComPtr<IAudioClient> client;
        if (FAILED(dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(client.put())))) {
            Sleep(500);
            continue;
        }

        WAVEFORMATEX* mixFmt = nullptr;
        if (FAILED(client->GetMixFormat(&mixFmt)) || !mixFmt) {
            Sleep(500);
            continue;
        }

        HRESULT hr = client->Initialize(
            AUDCLNT_SHAREMODE_SHARED,
            AUDCLNT_STREAMFLAGS_LOOPBACK,
            300000,  // 30 ms buffer
            0,
            mixFmt,
            nullptr);

        if (FAILED(hr)) {
            CoTaskMemFree(mixFmt);
            Sleep(500);
            continue;
        }

        ComPtr<IAudioCaptureClient> capture;
        if (FAILED(client->GetService(IID_PPV_ARGS(capture.put()))) || FAILED(client->Start())) {
            CoTaskMemFree(mixFmt);
            Sleep(500);
            continue;
        }

        int deviceCheckCounter = 0;
        while (!meterStop_.load(std::memory_order_relaxed)) {
            Sleep(16);

            // Periodically check if Windows default playback device changed
            if (++deviceCheckCounter >= 45) {
                deviceCheckCounter = 0;
                ComPtr<IMMDevice> checkDev;
                if (SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, checkDev.put()))) {
                    if (getDeviceIdW(checkDev.get()) != currentDevId) {
                        break;
                    }
                }
            }

            UINT32 packetLen = 0;
            HRESULT pktHr = capture->GetNextPacketSize(&packetLen);
            if (FAILED(pktHr)) break;

            float peakL = 0.0f;
            float peakR = 0.0f;
            bool gotAudio = false;

            while (packetLen > 0) {
                BYTE* data = nullptr;
                UINT32 frames = 0;
                DWORD flags = 0;
                HRESULT getHr = capture->GetBuffer(&data, &frames, &flags, nullptr, nullptr);
                if (FAILED(getHr)) break;

                if (!(flags & AUDCLNT_BUFFERFLAGS_SILENT) && data && frames > 0) {
                    extractStereoSamples(data, frames, mixFmt, stereoBuf);
                    for (uint32_t i = 0; i < frames; ++i) {
                        peakL = std::max(peakL, std::fabs(stereoBuf[i * 2]));
                        peakR = std::max(peakR, std::fabs(stereoBuf[i * 2 + 1]));
                    }
                    gotAudio = true;
                }
                capture->ReleaseBuffer(frames);
                if (FAILED(capture->GetNextPacketSize(&packetLen))) break;
            }

            if (gotAudio) {
                passivePeakL_.store(std::min(peakL, 1.5f), std::memory_order_relaxed);
                passivePeakR_.store(std::min(peakR, 1.5f), std::memory_order_relaxed);
            } else {
                // Smooth decay when silent (loopback sends no packets when nothing plays)
                passivePeakL_.store(passivePeakL_.load(std::memory_order_relaxed) * 0.80f, std::memory_order_relaxed);
                passivePeakR_.store(passivePeakR_.load(std::memory_order_relaxed) * 0.80f, std::memory_order_relaxed);
            }
        }

        client->Stop();
        CoTaskMemFree(mixFmt);
    }
}

LiveMeterSnapshot WasapiEngine::getMeterSnapshot() {
    LiveMeterSnapshot snap{};
    snap.routerActive = routerRunning_.load(std::memory_order_relaxed);
    if (snap.routerActive) {
        snap.peakL = routerPeakL_.load(std::memory_order_relaxed);
        snap.peakR = routerPeakR_.load(std::memory_order_relaxed);
        snap.gainReductionDb = routerGainRedDb_.load(std::memory_order_relaxed);
        snap.clipping = routerClipping_.load(std::memory_order_relaxed);
    } else {
        snap.peakL = passivePeakL_.load(std::memory_order_relaxed);
        snap.peakR = passivePeakR_.load(std::memory_order_relaxed);
        snap.gainReductionDb = 0.0f;
        snap.clipping = (snap.peakL >= 0.99f || snap.peakR >= 0.99f);
    }
    {
        std::lock_guard<std::mutex> lk(defaultDevMutex_);
        snap.activeDefaultDevice = defaultDevName_;
    }
    return snap;
}

void WasapiEngine::updateDspParams(const DspParams& params) {
    {
        std::lock_guard<std::mutex> lk(dspParamsMutex_);
        sharedParams_ = params;
    }
    paramsVersion_.fetch_add(1, std::memory_order_release);
}

std::wstring WasapiEngine::getRouterStatusText() const {
    std::lock_guard<std::mutex> lk(routerStatusMutex_);
    return routerStatusText_;
}

bool WasapiEngine::startVirtualCableRouter(const std::wstring& captureDeviceId, const std::wstring& renderDeviceId, std::wstring& outError) {
    stopVirtualCableRouter();

    if (captureDeviceId.empty() || renderDeviceId.empty()) {
        outError = L"Please select both a Virtual Cable Input (Capture) and a Playback Output device.";
        return false;
    }
    if (captureDeviceId == renderDeviceId) {
        outError = L"Input and Output devices cannot be identical (would cause audio feedback).";
        return false;
    }

    routerStop_.store(false, std::memory_order_relaxed);
    {
        std::lock_guard<std::mutex> lk(routerStatusMutex_);
        routerStatusText_ = L"Starting Virtual Cable WASAPI engine...";
    }
    routerThread_ = std::thread(&WasapiEngine::routerThreadFunc, this, captureDeviceId, renderDeviceId);

    // Wait briefly (up to 600ms) for initialization outcome
    for (int i = 0; i < 30; ++i) {
        if (routerRunning_.load(std::memory_order_acquire)) return true;
        if (routerStop_.load(std::memory_order_acquire)) break;
        Sleep(20);
    }

    if (!routerRunning_.load(std::memory_order_acquire)) {
        outError = getRouterStatusText();
        if (outError.empty()) outError = L"Failed to initialize WASAPI audio devices.";
        stopVirtualCableRouter();
        return false;
    }
    return true;
}

void WasapiEngine::stopVirtualCableRouter() {
    routerStop_.store(true, std::memory_order_relaxed);
    if (routerThread_.joinable()) {
        routerThread_.join();
    }
    routerRunning_.store(false, std::memory_order_relaxed);
    routerPeakL_.store(0.0f, std::memory_order_relaxed);
    routerPeakR_.store(0.0f, std::memory_order_relaxed);
    routerGainRedDb_.store(0.0f, std::memory_order_relaxed);
    routerClipping_.store(false, std::memory_order_relaxed);
}

void WasapiEngine::routerThreadFunc(std::wstring captureId, std::wstring renderId) {
    CoInitGuard co;

    // Elevate audio thread priority with MMCSS ("Pro Audio")
    DWORD mmcssTaskIdx = 0;
    HANDLE mmcssHandle = AvSetMmThreadCharacteristicsW(L"Pro Audio", &mmcssTaskIdx);

    auto setStatus = [&](const std::wstring& msg) {
        std::lock_guard<std::mutex> lk(routerStatusMutex_);
        routerStatusText_ = msg;
    };

    ComPtr<IMMDeviceEnumerator> enumerator;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(enumerator.put())))) {
        setStatus(L"Failed to initialize Windows Core Audio enumerator.");
        routerStop_.store(true);
        if (mmcssHandle) AvRevertMmThreadCharacteristics(mmcssHandle);
        return;
    }

    ComPtr<IMMDevice> capDev;
    ComPtr<IMMDevice> renDev;
    if (FAILED(enumerator->GetDevice(captureId.c_str(), capDev.put())) ||
        FAILED(enumerator->GetDevice(renderId.c_str(), renDev.put()))) {
        setStatus(L"Selected capture or playback device is unavailable.");
        routerStop_.store(true);
        if (mmcssHandle) AvRevertMmThreadCharacteristics(mmcssHandle);
        return;
    }

    ComPtr<IAudioClient> capClient;
    ComPtr<IAudioClient> renClient;
    if (FAILED(capDev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(capClient.put()))) ||
        FAILED(renDev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(renClient.put())))) {
        setStatus(L"Failed to activate WASAPI audio clients.");
        routerStop_.store(true);
        if (mmcssHandle) AvRevertMmThreadCharacteristics(mmcssHandle);
        return;
    }

    WAVEFORMATEX* capFmt = nullptr;
    WAVEFORMATEX* renFmt = nullptr;
    if (FAILED(capClient->GetMixFormat(&capFmt)) || FAILED(renClient->GetMixFormat(&renFmt)) || !capFmt || !renFmt) {
        if (capFmt) CoTaskMemFree(capFmt);
        if (renFmt) CoTaskMemFree(renFmt);
        setStatus(L"Failed to query device audio formats.");
        routerStop_.store(true);
        if (mmcssHandle) AvRevertMmThreadCharacteristics(mmcssHandle);
        return;
    }

    const REFERENCE_TIME bufDuration = 200000;  // 20 ms low-latency shared buffer
    HANDLE capEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    HANDLE renEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);

    HRESULT hrCap = capClient->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_EVENTCALLBACK, bufDuration, 0, capFmt, nullptr);
    HRESULT hrRen = renClient->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_EVENTCALLBACK, bufDuration, 0, renFmt, nullptr);

    if (FAILED(hrCap) || FAILED(hrRen)) {
        CloseHandle(capEvent);
        CloseHandle(renEvent);
        CoTaskMemFree(capFmt);
        CoTaskMemFree(renFmt);
        setStatus(L"Could not open WASAPI streams (device may be in exclusive mode).");
        routerStop_.store(true);
        if (mmcssHandle) AvRevertMmThreadCharacteristics(mmcssHandle);
        return;
    }

    capClient->SetEventHandle(capEvent);
    renClient->SetEventHandle(renEvent);

    ComPtr<IAudioCaptureClient> capture;
    ComPtr<IAudioRenderClient> render;
    UINT32 renBufFrames = 0;
    renClient->GetBufferSize(&renBufFrames);

    if (FAILED(capClient->GetService(IID_PPV_ARGS(capture.put()))) ||
        FAILED(renClient->GetService(IID_PPV_ARGS(render.put())))) {
        CloseHandle(capEvent);
        CloseHandle(renEvent);
        CoTaskMemFree(capFmt);
        CoTaskMemFree(renFmt);
        setStatus(L"Could not obtain WASAPI capture/render interfaces.");
        routerStop_.store(true);
        if (mmcssHandle) AvRevertMmThreadCharacteristics(mmcssHandle);
        return;
    }

    DspCore dsp;
    dsp.prepare(static_cast<double>(renFmt->nSamplesPerSec));
    uint64_t lastVer = 0;

    StereoRingBuffer ring(32768);
    const double rateRatio = static_cast<double>(capFmt->nSamplesPerSec) / static_cast<double>(renFmt->nSamplesPerSec);

    std::vector<float> capStereo;
    std::vector<float> resampled;
    std::vector<float> renStereo;
    float prevL = 0.0f, prevR = 0.0f;
    double fracPos = 0.0;

    // Pre-fill render buffer with silence before start
    {
        BYTE* dst = nullptr;
        if (SUCCEEDED(render->GetBuffer(renBufFrames, &dst))) {
            std::memset(dst, 0, static_cast<size_t>(renBufFrames) * renFmt->nBlockAlign);
            render->ReleaseBuffer(renBufFrames, AUDCLNT_BUFFERFLAGS_SILENT);
        }
    }

    capClient->Start();
    renClient->Start();

    routerRunning_.store(true, std::memory_order_release);
    setStatus(L"Running (" + std::to_wstring(renFmt->nSamplesPerSec / 1000) + L" kHz, ~15 ms latency)");

    HANDLE waitHandles[2] = { capEvent, renEvent };

    while (!routerStop_.load(std::memory_order_relaxed)) {
        DWORD waitRes = WaitForMultipleObjects(2, waitHandles, FALSE, 50);
        if (waitRes == WAIT_FAILED) break;

        // Sync DSP params if changed
        uint64_t ver = paramsVersion_.load(std::memory_order_acquire);
        if (ver != lastVer) {
            DspParams p;
            {
                std::lock_guard<std::mutex> lk(dspParamsMutex_);
                p = sharedParams_;
            }
            dsp.setParams(p);
            lastVer = ver;
        }

        // 1. Drain all captured packets into ring buffer (with linear resampling if needed)
        UINT32 pktLen = 0;
        while (SUCCEEDED(capture->GetNextPacketSize(&pktLen)) && pktLen > 0) {
            BYTE* data = nullptr;
            UINT32 frames = 0;
            DWORD flags = 0;
            if (FAILED(capture->GetBuffer(&data, &frames, &flags, nullptr, nullptr))) break;

            if (frames > 0) {
                if ((flags & AUDCLNT_BUFFERFLAGS_SILENT) || !data) {
                    capStereo.assign(static_cast<size_t>(frames) * 2, 0.0f);
                } else {
                    extractStereoSamples(data, frames, capFmt, capStereo);
                }

                if (std::fabs(rateRatio - 1.0) < 1e-4) {
                    ring.push(capStereo.data(), frames);
                } else {
                    // Linear sample-rate conversion to render rate
                    resampled.clear();
                    while (fracPos < static_cast<double>(frames)) {
                        const int idx = static_cast<int>(std::floor(fracPos));
                        const float t = static_cast<float>(fracPos - idx);
                        const float l0 = (idx < 0) ? prevL : capStereo[static_cast<size_t>(idx) * 2];
                        const float r0 = (idx < 0) ? prevR : capStereo[static_cast<size_t>(idx) * 2 + 1];
                        const int idx1 = std::min(idx + 1, static_cast<int>(frames) - 1);
                        const float l1 = capStereo[static_cast<size_t>(idx1) * 2];
                        const float r1 = capStereo[static_cast<size_t>(idx1) * 2 + 1];
                        resampled.push_back(l0 + (l1 - l0) * t);
                        resampled.push_back(r0 + (r1 - r0) * t);
                        fracPos += rateRatio;
                    }
                    fracPos -= static_cast<double>(frames);
                    prevL = capStereo[(frames - 1) * 2];
                    prevR = capStereo[(frames - 1) * 2 + 1];
                    if (!resampled.empty()) {
                        ring.push(resampled.data(), resampled.size() / 2);
                    }
                }
            }
            capture->ReleaseBuffer(frames);
        }

        // 2. Keep ring buffer latency bounded (< 50 ms)
        const size_t maxQueued = static_cast<size_t>(renFmt->nSamplesPerSec) / 20;
        if (ring.availableRead() > maxQueued) {
            std::vector<float> discard((ring.availableRead() - maxQueued / 2) * 2);
            ring.pop(discard.data(), discard.size() / 2);
        }

        // 3. Fill available render buffer frames through DspCore
        UINT32 padding = 0;
        if (FAILED(renClient->GetCurrentPadding(&padding))) break;
        UINT32 availRender = (renBufFrames > padding) ? (renBufFrames - padding) : 0;
        if (availRender > 0) {
            BYTE* dst = nullptr;
            if (SUCCEEDED(render->GetBuffer(availRender, &dst)) && dst) {
                renStereo.assign(static_cast<size_t>(availRender) * 2, 0.0f);
                ring.pop(renStereo.data(), availRender);

                DspMeters meters{};
                dsp.processInterleavedStereo(renStereo.data(), availRender, &meters);

                routerPeakL_.store(meters.outputPeakL, std::memory_order_relaxed);
                routerPeakR_.store(meters.outputPeakR, std::memory_order_relaxed);
                routerGainRedDb_.store(meters.gainReductionDb, std::memory_order_relaxed);
                routerClipping_.store(meters.clipping, std::memory_order_relaxed);

                writeStereoToOutputFormat(renStereo.data(), availRender, renFmt, dst);
                render->ReleaseBuffer(availRender, 0);
            }
        }
    }

    capClient->Stop();
    renClient->Stop();
    CloseHandle(capEvent);
    CloseHandle(renEvent);
    CoTaskMemFree(capFmt);
    CoTaskMemFree(renFmt);
    if (mmcssHandle) AvRevertMmThreadCharacteristics(mmcssHandle);

    routerRunning_.store(false, std::memory_order_release);
    setStatus(L"Stopped");
}

void WasapiEngine::playTestSound(const DspParams& params, bool applyLocalDsp) {
    if (testPlaying_.exchange(true)) return;
    testStop_.store(false, std::memory_order_relaxed);
    if (testThread_.joinable()) testThread_.join();

    testThread_ = std::thread([this, params, applyLocalDsp]() {
        CoInitGuard co;
        ComPtr<IMMDeviceEnumerator> enumerator;
        if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(enumerator.put())))) {
            ComPtr<IMMDevice> dev;
            if (SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, dev.put()))) {
                ComPtr<IAudioClient> client;
                if (SUCCEEDED(dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(client.put())))) {
                    WAVEFORMATEX* fmt = nullptr;
                    if (SUCCEEDED(client->GetMixFormat(&fmt)) && fmt) {
                        if (SUCCEEDED(client->Initialize(AUDCLNT_SHAREMODE_SHARED, 0, 500000, 0, fmt, nullptr))) {
                            ComPtr<IAudioRenderClient> render;
                            UINT32 bufFrames = 0;
                            client->GetBufferSize(&bufFrames);
                            if (SUCCEEDED(client->GetService(IID_PPV_ARGS(render.put()))) && SUCCEEDED(client->Start())) {
                                const double sr = static_cast<double>(fmt->nSamplesPerSec);
                                const size_t totalFrames = static_cast<size_t>(sr * 1.8);

                                DspCore localDsp;
                                localDsp.prepare(sr);
                                localDsp.setParams(params);

                                std::vector<float> chunk;
                                size_t pos = 0;
                                while (pos < totalFrames && !testStop_.load(std::memory_order_relaxed)) {
                                    UINT32 pad = 0;
                                    if (FAILED(client->GetCurrentPadding(&pad))) break;
                                    UINT32 avail = (bufFrames > pad) ? (bufFrames - pad) : 0;
                                    if (avail == 0) {
                                        Sleep(8);
                                        continue;
                                    }
                                    UINT32 toGen = static_cast<UINT32>(std::min<size_t>(avail, totalFrames - pos));
                                    chunk.resize(static_cast<size_t>(toGen) * 2);

                                    // Warm electric-piano style chord (C4 + E4 + G4 + B4) at moderate -16 dBFS reference level
                                    // so 100% sounds gentle and 300-600% demonstrates real dynamic boost cleanly!
                                    for (UINT32 i = 0; i < toGen; ++i) {
                                        const double t = static_cast<double>(pos + i) / sr;
                                        const double attack = std::min(1.0, t / 0.025);
                                        const double decay = std::exp(-t * 1.9);
                                        const double env = attack * decay * 0.16;

                                        const double pi2 = 6.283185307179586;
                                        const double base =
                                            0.42 * std::sin(pi2 * 261.63 * t) +
                                            0.28 * std::sin(pi2 * 329.63 * t) +
                                            0.20 * std::sin(pi2 * 392.00 * t) +
                                            0.12 * std::sin(pi2 * 493.88 * t) +
                                            0.08 * std::sin(pi2 * 130.81 * t);  // subtle warm bass

                                        // Gentle stereo chorus spread
                                        const double panL = 1.0 + 0.08 * std::sin(pi2 * 2.5 * t);
                                        const double panR = 1.0 - 0.08 * std::sin(pi2 * 2.5 * t);
                                        chunk[i * 2] = static_cast<float>(base * env * panL);
                                        chunk[i * 2 + 1] = static_cast<float>(base * env * panR);
                                    }

                                    if (applyLocalDsp) {
                                        localDsp.processInterleavedStereo(chunk.data(), toGen);
                                    }

                                    BYTE* dst = nullptr;
                                    if (SUCCEEDED(render->GetBuffer(toGen, &dst)) && dst) {
                                        writeStereoToOutputFormat(chunk.data(), toGen, fmt, dst);
                                        render->ReleaseBuffer(toGen, 0);
                                    }
                                    pos += toGen;
                                }
                                Sleep(120);
                                client->Stop();
                            }
                        }
                        CoTaskMemFree(fmt);
                    }
                }
            }
        }
        testPlaying_.store(false, std::memory_order_release);
    });
}

} // namespace soundunlocker
