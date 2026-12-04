#include "../dsp/dsp_core.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace {

// Clean, self-contained VST 2.4 C ABI definitions (x64 verified: sizeof(AEffect) == 192)
constexpr int32_t kEffectMagic = 0x56737450;  // 'VstP'
constexpr int32_t kVstFlagsCanReplacing = 1 << 4;

enum VstOpcodes : int32_t {
    effOpen = 0,
    effClose = 1,
    effSetProgram = 2,
    effGetProgram = 3,
    effSetProgramName = 4,
    effGetProgramName = 5,
    effGetParamLabel = 6,
    effGetParamDisplay = 7,
    effGetParamName = 8,
    effSetSampleRate = 10,
    effSetBlockSize = 11,
    effMainsChanged = 12,
    effGetProgramNameIndexed = 29,
    effGetPlugCategory = 35,
    effGetEffectName = 45,
    effGetVendorString = 47,
    effGetProductString = 48,
    effGetVendorVersion = 49,
    effCanDo = 51,
    effGetTailSize = 52,
    effGetVstVersion = 58,
    effSetProcessPrecision = 77,
};

constexpr int32_t kPlugCategEffect = 1;

struct AEffect;

using AudioMasterCallback = intptr_t (*)(AEffect*, int32_t, int32_t, intptr_t, void*, float);
using AEffectDispatcherProc = intptr_t (*)(AEffect*, int32_t, int32_t, intptr_t, void*, float);
using AEffectProcessProc = void (*)(AEffect*, float**, float**, int32_t);
using AEffectProcessDoubleProc = void (*)(AEffect*, double**, double**, int32_t);
using AEffectSetParameterProc = void (*)(AEffect*, int32_t, float);
using AEffectGetParameterProc = float (*)(AEffect*, int32_t);

#pragma pack(push, 8)
struct AEffect {
    int32_t magic;
    AEffectDispatcherProc dispatcher;
    AEffectProcessProc process;
    AEffectSetParameterProc setParameter;
    AEffectGetParameterProc getParameter;
    int32_t numPrograms;
    int32_t numParams;
    int32_t numInputs;
    int32_t numOutputs;
    int32_t flags;
    intptr_t resvd1;
    intptr_t resvd2;
    int32_t initialDelay;
    int32_t realQualities;
    int32_t offQualities;
    float ioRatio;
    void* object;
    void* user;
    int32_t uniqueID;
    int32_t version;
    AEffectProcessProc processReplacing;
    AEffectProcessDoubleProc processDoubleReplacing;
    char future[56];
};
#pragma pack(pop)

#if defined(_WIN64) || defined(__x86_64__)
static_assert(sizeof(AEffect) == 192, "VST2 AEffect struct size must be 192 bytes on x64");
#endif

enum ParamId : int32_t {
    kParamEnabled = 0,
    kParamBoost = 1,
    kParamLimiter = 2,
    kParamCeiling = 3,
    kParamBass = 4,
    kParamMid = 5,
    kParamTreble = 6,
    kNumParams = 7,
};

struct PluginInstance {
    AEffect effect{};
    AudioMasterCallback hostCallback = nullptr;
    soundunlocker::DspCore dsp;
    std::atomic<float> rawParams[kNumParams];
    std::atomic<bool> dirty{true};
    int32_t blockSize = 512;

    PluginInstance(AudioMasterCallback cb) : hostCallback(cb) {
        rawParams[kParamEnabled].store(1.0f);
        rawParams[kParamBoost].store(100.0f / 600.0f);
        rawParams[kParamLimiter].store(1.0f);
        rawParams[kParamCeiling].store((-0.3f + 6.0f) / 5.9f);
        rawParams[kParamBass].store(0.5f);
        rawParams[kParamMid].store(0.5f);
        rawParams[kParamTreble].store(0.5f);
        syncParamsToDsp();
    }

    void syncParamsToDsp() {
        soundunlocker::DspParams p;
        p.enabled = rawParams[kParamEnabled].load(std::memory_order_relaxed) >= 0.5f;
        p.boostPercent = std::clamp(rawParams[kParamBoost].load(std::memory_order_relaxed), 0.0f, 1.0f) * 600.0f;

        const float lim = rawParams[kParamLimiter].load(std::memory_order_relaxed);
        if (lim < 0.25f) {
            p.limiterMode = soundunlocker::LimiterMode::Raw;
        } else if (lim < 0.75f) {
            p.limiterMode = soundunlocker::LimiterMode::SoftClip;
        } else {
            p.limiterMode = soundunlocker::LimiterMode::SafeLimiter;
        }

        const float ceilNorm = std::clamp(rawParams[kParamCeiling].load(std::memory_order_relaxed), 0.0f, 1.0f);
        p.ceilingDb = -6.0f + ceilNorm * 5.9f;

        p.bassDb = (std::clamp(rawParams[kParamBass].load(std::memory_order_relaxed), 0.0f, 1.0f) - 0.5f) * 24.0f;
        p.midDb = (std::clamp(rawParams[kParamMid].load(std::memory_order_relaxed), 0.0f, 1.0f) - 0.5f) * 24.0f;
        p.trebleDb = (std::clamp(rawParams[kParamTreble].load(std::memory_order_relaxed), 0.0f, 1.0f) - 0.5f) * 24.0f;

        dsp.setParams(p);
        effect.initialDelay = static_cast<int32_t>(dsp.latencySamples());
        dirty.store(false, std::memory_order_release);
    }
};

void copyStr(void* dst, const char* src, size_t maxLen) {
    if (!dst || maxLen == 0) return;
    char* out = static_cast<char*>(dst);
    std::strncpy(out, src, maxLen - 1);
    out[maxLen - 1] = '\0';
}

void setParameterCallback(AEffect* e, int32_t index, float value) {
    if (!e || !e->object || index < 0 || index >= kNumParams) return;
    auto* inst = static_cast<PluginInstance*>(e->object);
    inst->rawParams[index].store(std::clamp(value, 0.0f, 1.0f), std::memory_order_relaxed);
    inst->dirty.store(true, std::memory_order_release);
}

float getParameterCallback(AEffect* e, int32_t index) {
    if (!e || !e->object || index < 0 || index >= kNumParams) return 0.0f;
    auto* inst = static_cast<PluginInstance*>(e->object);
    return inst->rawParams[index].load(std::memory_order_relaxed);
}

void processReplacingCallback(AEffect* e, float** inputs, float** outputs, int32_t sampleFrames) {
    if (!e || !e->object || !outputs || sampleFrames <= 0) return;
    auto* inst = static_cast<PluginInstance*>(e->object);
    if (inst->dirty.load(std::memory_order_acquire)) {
        inst->syncParamsToDsp();
    }
    const float* inL = (inputs && inputs[0]) ? inputs[0] : nullptr;
    const float* inR = (inputs && inputs[1]) ? inputs[1] : inL;
    float* outL = outputs[0];
    float* outR = outputs[1];
    inst->dsp.processPlanar(inL, inR, outL, outR, static_cast<size_t>(sampleFrames));
}

void processAccumulatingCallback(AEffect* e, float** inputs, float** outputs, int32_t sampleFrames) {
    if (!e || !e->object || !outputs || sampleFrames <= 0) return;
    auto* inst = static_cast<PluginInstance*>(e->object);
    if (inst->dirty.load(std::memory_order_acquire)) {
        inst->syncParamsToDsp();
    }
    const size_t n = static_cast<size_t>(sampleFrames);
    std::vector<float> tmpL(n, 0.0f);
    std::vector<float> tmpR(n, 0.0f);
    const float* inL = (inputs && inputs[0]) ? inputs[0] : nullptr;
    const float* inR = (inputs && inputs[1]) ? inputs[1] : inL;
    inst->dsp.processPlanar(inL, inR, tmpL.data(), tmpR.data(), n);
    if (outputs[0]) {
        for (size_t i = 0; i < n; ++i) outputs[0][i] += tmpL[i];
    }
    if (outputs[1]) {
        for (size_t i = 0; i < n; ++i) outputs[1][i] += tmpR[i];
    }
}

intptr_t dispatcherCallback(AEffect* e, int32_t opcode, int32_t index, intptr_t value, void* ptr, float opt) {
    if (!e || !e->object) return 0;
    auto* inst = static_cast<PluginInstance*>(e->object);

    switch (opcode) {
        case effOpen:
            inst->syncParamsToDsp();
            return 0;

        case effClose:
            delete inst;
            return 0;

        case effSetProgram:
        case effGetProgram:
        case effSetProgramName:
            return 0;

        case effGetProgramName:
        case effGetProgramNameIndexed:
            copyStr(ptr, "Default", 24);
            return 1;

        case effGetParamName: {
            static const char* kNames[kNumParams] = {
                "Enabled", "Boost", "Limiter", "Ceiling", "Bass", "Mid", "Treble"
            };
            if (index >= 0 && index < kNumParams) {
                copyStr(ptr, kNames[index], 8);
            }
            return 0;
        }

        case effGetParamLabel: {
            static const char* kLabels[kNumParams] = {
                "", "%", "", "dB", "dB", "dB", "dB"
            };
            if (index >= 0 && index < kNumParams) {
                copyStr(ptr, kLabels[index], 8);
            }
            return 0;
        }

        case effGetParamDisplay: {
            char buf[32] = {};
            const float v = (index >= 0 && index < kNumParams)
                ? inst->rawParams[index].load(std::memory_order_relaxed)
                : 0.0f;
            switch (index) {
                case kParamEnabled:
                    std::snprintf(buf, sizeof(buf), "%s", v >= 0.5f ? "On" : "Off");
                    break;
                case kParamBoost:
                    std::snprintf(buf, sizeof(buf), "%.0f", v * 600.0f);
                    break;
                case kParamLimiter:
                    std::snprintf(buf, sizeof(buf), "%s",
                        v < 0.25f ? "Raw" : (v < 0.75f ? "Soft" : "Safe"));
                    break;
                case kParamCeiling:
                    std::snprintf(buf, sizeof(buf), "%.1f", -6.0f + v * 5.9f);
                    break;
                case kParamBass:
                case kParamMid:
                case kParamTreble:
                    std::snprintf(buf, sizeof(buf), "%+.1f", (v - 0.5f) * 24.0f);
                    break;
                default:
                    break;
            }
            copyStr(ptr, buf, 8);
            return 0;
        }

        case effSetSampleRate:
            inst->dsp.prepare(static_cast<double>(opt));
            inst->syncParamsToDsp();
            return 0;

        case effSetBlockSize:
            inst->blockSize = static_cast<int32_t>(value);
            return 0;

        case effMainsChanged:
            if (value != 0) {
                inst->dsp.reset();
                inst->syncParamsToDsp();
            }
            return 0;

        case effGetPlugCategory:
            return kPlugCategEffect;

        case effGetEffectName:
            copyStr(ptr, "SoundUnlocker DSP", 32);
            return 1;

        case effGetVendorString:
            copyStr(ptr, "SoundUnlocker", 64);
            return 1;

        case effGetProductString:
            copyStr(ptr, "SoundUnlocker 600% Booster", 64);
            return 1;

        case effGetVendorVersion:
            return 1000;

        case effCanDo:
            return 0;

        case effGetTailSize:
            return static_cast<intptr_t>(inst->dsp.latencySamples());

        case effGetVstVersion:
            return 2400;

        case effSetProcessPrecision:
            return (value == 0) ? 1 : 0;

        default:
            return 0;
    }
}

} // namespace

extern "C" {

__declspec(dllexport) AEffect* VSTPluginMain(AudioMasterCallback audioMaster) {
    if (audioMaster) {
        // Query VST host version (standard handshake)
        audioMaster(nullptr, 1 /* audioMasterVersion */, 0, 0, nullptr, 0.0f);
    }

    auto* inst = new PluginInstance(audioMaster);
    AEffect& e = inst->effect;
    std::memset(&e, 0, sizeof(AEffect));
    e.magic = kEffectMagic;
    e.dispatcher = &dispatcherCallback;
    e.process = &processAccumulatingCallback;
    e.setParameter = &setParameterCallback;
    e.getParameter = &getParameterCallback;
    e.numPrograms = 1;
    e.numParams = kNumParams;
    e.numInputs = 2;
    e.numOutputs = 2;
    e.flags = kVstFlagsCanReplacing;
    e.initialDelay = static_cast<int32_t>(inst->dsp.latencySamples());
    e.object = inst;
    e.user = nullptr;
    e.uniqueID = 0x53554E4C;  // 'SUNL'
    e.version = 1000;
    e.processReplacing = &processReplacingCallback;
    e.processDoubleReplacing = nullptr;
    return &inst->effect;
}

} // extern "C"
