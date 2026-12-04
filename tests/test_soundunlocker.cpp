#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "../src/dsp/dsp_core.hpp"
#include "../src/audio/eqapo_backend.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace {

int g_passed = 0;
int g_failed = 0;

#define EXPECT_TRUE(cond, msg) do { \
    if (!(cond)) { \
        std::cerr << "[FAIL] " << msg << " (line " << __LINE__ << ")\n"; \
        ++g_failed; \
    } else { \
        ++g_passed; \
    } \
} while (0)

#define EXPECT_NEAR(a, b, eps, msg) EXPECT_TRUE(std::fabs((a) - (b)) <= (eps), msg)

// Minimal VST2 host ABI matching vst2_plugin.cpp
struct AEffect;
using AudioMasterCallback = intptr_t (*)(AEffect*, int32_t, int32_t, intptr_t, void*, float);
using AEffectDispatcherProc = intptr_t (*)(AEffect*, int32_t, int32_t, intptr_t, void*, float);
using AEffectProcessProc = void (*)(AEffect*, float**, float**, int32_t);
using AEffectProcessDoubleProc = void (*)(AEffect*, double**, double**, int32_t);
using AEffectSetParameterProc = void (*)(AEffect*, int32_t, float);
using AEffectGetParameterProc = float (*)(AEffect*, int32_t);
using VstMainProc = AEffect* (*)(AudioMasterCallback);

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

intptr_t dummyHostCallback(AEffect*, int32_t opcode, int32_t, intptr_t, void*, float) {
    if (opcode == 1 /* audioMasterVersion */) return 2400;
    return 0;
}

float measureRms(const std::vector<float>& buf, size_t skip = 0) {
    double sum = 0.0;
    size_t count = 0;
    for (size_t i = skip; i < buf.size(); ++i) {
        sum += static_cast<double>(buf[i]) * static_cast<double>(buf[i]);
        ++count;
    }
    return count > 0 ? static_cast<float>(std::sqrt(sum / count)) : 0.0f;
}

float measurePeak(const std::vector<float>& buf, size_t skip = 0) {
    float pk = 0.0f;
    for (size_t i = skip; i < buf.size(); ++i) {
        pk = std::max(pk, std::fabs(buf[i]));
    }
    return pk;
}

void testDspGainAndLimiter() {
    std::cout << "Running testDspGainAndLimiter...\n";
    soundunlocker::DspCore dsp;
    dsp.prepare(48000.0);

    const size_t N = 4800;  // 100 ms
    std::vector<float> quietL(N), quietR(N), outL(N), outR(N);
    for (size_t i = 0; i < N; ++i) {
        float s = 0.05f * std::sin(2.0f * 3.14159265f * 440.0f * static_cast<float>(i) / 48000.0f);
        quietL[i] = s;
        quietR[i] = s;
    }

    // 1) 100% unity gain
    soundunlocker::DspParams p;
    p.enabled = true;
    p.boostPercent = 100.0f;
    p.limiterMode = soundunlocker::LimiterMode::Raw;
    dsp.setParams(p);
    dsp.reset();
    dsp.processPlanar(quietL.data(), quietR.data(), outL.data(), outR.data(), N);
    EXPECT_NEAR(measurePeak(outL, 1000), 0.05f, 0.002f, "100% boost preserves 0.05 peak");

    // 2) 600% boost on quiet signal (-26 dBFS -> +15.56 dB = 0.30 amplitude, well under ceiling!)
    p.boostPercent = 600.0f;
    p.limiterMode = soundunlocker::LimiterMode::SafeLimiter;
    dsp.setParams(p);
    dsp.reset();
    soundunlocker::DspMeters m{};
    dsp.processPlanar(quietL.data(), quietR.data(), outL.data(), outR.data(), N, &m);
    const float boostedPeak = measurePeak(outL, 1500);
    EXPECT_NEAR(boostedPeak, 0.30f, 0.015f, "600% boost amplifies quiet 0.05 signal cleanly to ~0.30");

    // 3) 600% boost on loud signal (0.70 * 6 = 4.2 raw -> SafeLimiter MUST clamp safely under ceiling!)
    std::vector<float> loudL(N), loudR(N);
    for (size_t i = 0; i < N; ++i) {
        float s = 0.70f * std::sin(2.0f * 3.14159265f * 440.0f * static_cast<float>(i) / 48000.0f);
        loudL[i] = s;
        loudR[i] = s;
    }
    dsp.reset();
    dsp.processPlanar(loudL.data(), loudR.data(), outL.data(), outR.data(), N, &m);
    const float limitedPeak = measurePeak(outL, 0);
    EXPECT_TRUE(limitedPeak <= 0.985f, "SafeLimiter holds 600%-boosted loud audio under ceiling");
    EXPECT_TRUE(limitedPeak >= 0.75f, "SafeLimiter preserves high loudness near ceiling");
    EXPECT_TRUE(m.gainReductionDb < -5.0f, "SafeLimiter reports active gain reduction in dB");

    // 4) SoftClip mode check
    p.limiterMode = soundunlocker::LimiterMode::SoftClip;
    dsp.setParams(p);
    dsp.reset();
    dsp.processPlanar(loudL.data(), loudR.data(), outL.data(), outR.data(), N, &m);
    EXPECT_TRUE(measurePeak(outL, 0) <= 0.985f, "SoftClip holds extreme signal below ceiling");

    // 5) NaN/Inf resilience check
    std::vector<float> bad(256, 0.0f);
    bad[10] = std::nanf("");
    bad[20] = std::numeric_limits<float>::infinity();
    bad[30] = -std::numeric_limits<float>::infinity();
    std::vector<float> cleanL(256), cleanR(256);
    dsp.processPlanar(bad.data(), bad.data(), cleanL.data(), cleanR.data(), 256);
    bool allFinite = true;
    for (float v : cleanL) if (!std::isfinite(v)) allFinite = false;
    EXPECT_TRUE(allFinite, "DSP sanitizes NaN/Inf without poisoning output");
}

void testEqFrequencyResponse() {
    std::cout << "Running testEqFrequencyResponse...\n";
    soundunlocker::DspCore dsp;
    dsp.prepare(48000.0);

    const size_t N = 9600;
    auto runTone = [&](float freqHz, float bassDb, float trebleDb) {
        soundunlocker::DspParams p;
        p.enabled = true;
        p.boostPercent = 100.0f;
        p.limiterMode = soundunlocker::LimiterMode::Raw;
        p.bassDb = bassDb;
        p.trebleDb = trebleDb;
        dsp.setParams(p);
        dsp.reset();

        std::vector<float> in(N), outL(N), outR(N);
        for (size_t i = 0; i < N; ++i) {
            in[i] = 0.1f * std::sin(2.0f * 3.14159265f * freqHz * static_cast<float>(i) / 48000.0f);
        }
        dsp.processPlanar(in.data(), in.data(), outL.data(), outR.data(), N);
        return measureRms(outL, 2400);
    };

    const float bass80 = runTone(80.0f, 6.0f, 0.0f);
    const float bass4k = runTone(4000.0f, 6.0f, 0.0f);
    EXPECT_TRUE(bass80 > bass4k * 1.45f, "+6 dB Bass shelf boosts 80 Hz significantly more than 4 kHz");

    const float treb10k = runTone(10000.0f, 0.0f, 6.0f);
    const float treb100 = runTone(100.0f, 0.0f, 6.0f);
    EXPECT_TRUE(treb10k > treb100 * 1.45f, "+6 dB Treble shelf boosts 10 kHz significantly more than 100 Hz");
}

void testVst2DllLiveHost(const std::string& dllPath) {
    std::cout << "Running testVst2DllLiveHost on " << dllPath << "...\n";
    HMODULE mod = LoadLibraryA(dllPath.c_str());
    EXPECT_TRUE(mod != nullptr, "LoadLibraryA succeeds on SoundUnlockerDSP.dll");
    if (!mod) return;

    auto mainFn = reinterpret_cast<VstMainProc>(reinterpret_cast<void*>(GetProcAddress(mod, "VSTPluginMain")));
    auto legacyFn = reinterpret_cast<VstMainProc>(reinterpret_cast<void*>(GetProcAddress(mod, "main")));
    EXPECT_TRUE(mainFn != nullptr, "VSTPluginMain symbol exported");
    EXPECT_TRUE(legacyFn != nullptr, "legacy main symbol exported");
    if (!mainFn) {
        FreeLibrary(mod);
        return;
    }

    AEffect* fx = mainFn(&dummyHostCallback);
    EXPECT_TRUE(fx != nullptr, "VSTPluginMain returns valid AEffect*");
    if (!fx) {
        FreeLibrary(mod);
        return;
    }

    EXPECT_TRUE(fx->magic == 0x56737450, "AEffect magic == 'VstP'");
    EXPECT_TRUE(fx->numParams == 7, "AEffect exposes 7 parameters");
    EXPECT_TRUE(fx->numInputs == 2 && fx->numOutputs == 2, "AEffect is stereo (2x2)");
    EXPECT_TRUE((fx->flags & (1 << 4)) != 0, "AEffect advertises effFlagsCanReplacing");
    EXPECT_TRUE(fx->dispatcher(fx, 58 /* effGetVstVersion */, 0, 0, nullptr, 0.0f) == 2400, "VST version is 2400");

    // Open & configure
    fx->dispatcher(fx, 0 /* effOpen */, 0, 0, nullptr, 0.0f);
    fx->dispatcher(fx, 10 /* effSetSampleRate */, 0, 0, nullptr, 48000.0f);
    fx->dispatcher(fx, 11 /* effSetBlockSize */, 0, 512, nullptr, 0.0f);
    fx->dispatcher(fx, 12 /* effMainsChanged */, 0, 1, nullptr, 0.0f);

    const char* expectedNames[7] = { "Enabled", "Boost", "Limiter", "Ceiling", "Bass", "Mid", "Treble" };
    for (int i = 0; i < 7; ++i) {
        char nameBuf[32] = {};
        fx->dispatcher(fx, 8 /* effGetParamName */, i, 0, nameBuf, 0.0f);
        EXPECT_TRUE(std::string(nameBuf) == expectedNames[i], std::string("VST param name matches ") + expectedNames[i]);
    }

    // Set 600% boost + Safe Limiter
    fx->setParameter(fx, 0, 1.0f);  // Enabled
    fx->setParameter(fx, 1, 1.0f);  // Boost = 600%
    fx->setParameter(fx, 2, 1.0f);  // SafeLimiter

    const int N = 4096;
    std::vector<float> inL(N), inR(N), outL(N), outR(N);
    for (int i = 0; i < N; ++i) {
        inL[i] = 0.04f * std::sin(2.0f * 3.14159265f * 440.0f * i / 48000.0f);
        inR[i] = inL[i];
    }
    float* ins[2] = { inL.data(), inR.data() };
    float* outs[2] = { outL.data(), outR.data() };
    fx->processReplacing(fx, ins, outs, N);
    const float qPk = measurePeak(outL, 1500);
    EXPECT_NEAR(qPk, 0.24f, 0.015f, "VST2 processReplacing boosts quiet signal 6x (0.04 -> ~0.24)");

    // Loud signal through VST2
    for (int i = 0; i < N; ++i) {
        inL[i] = 0.80f * std::sin(2.0f * 3.14159265f * 440.0f * i / 48000.0f);
        inR[i] = inL[i];
    }
    fx->processReplacing(fx, ins, outs, N);
    EXPECT_TRUE(measurePeak(outL, 0) <= 0.985f, "VST2 SafeLimiter clamps 600%-boosted loud audio under ceiling");

    fx->dispatcher(fx, 1 /* effClose */, 0, 0, nullptr, 0.0f);
    FreeLibrary(mod);
}

void testEqApoBackendConfig() {
    std::cout << "Running testEqApoBackendConfig...\n";

    // 1) Include preservation
    const std::string existing = "Preamp: -2 dB\nInclude: peace.txt\n";
    const std::string withInc = soundunlocker::EqApoBackend::ensureIncludeDirective(existing, "soundunlocker.txt");
    EXPECT_TRUE(withInc.find("Include: peace.txt") != std::string::npos, "Existing config.txt lines preserved");
    EXPECT_TRUE(withInc.find("Include: soundunlocker.txt") != std::string::npos, "Include: soundunlocker.txt appended");
    const std::string twice = soundunlocker::EqApoBackend::ensureIncludeDirective(withInc, "soundunlocker.txt");
    EXPECT_TRUE(twice == withInc, "Include directive is not duplicated");
    const std::string bomInput = "\xEF\xBB\xBFInclude: soundunlocker.txt\r\nPreamp: 0 dB\r\n";
    EXPECT_TRUE(soundunlocker::EqApoBackend::ensureIncludeDirective(bomInput, "soundunlocker.txt") == bomInput, "UTF-8 BOM include directive recognized without duplication");

    // 2) VST config format
    soundunlocker::DspParams p;
    p.enabled = true;
    p.boostPercent = 300.0f;
    p.limiterMode = soundunlocker::LimiterMode::SafeLimiter;
    p.bassDb = 4.0f;
    const std::string vstCfg = soundunlocker::EqApoBackend::formatSoundUnlockerConfig(p, true, "..\\VSTPlugins\\SoundUnlockerDSP.dll");
    EXPECT_TRUE(vstCfg.find("VSTPlugin: Library \"..\\VSTPlugins\\SoundUnlockerDSP.dll\"") != std::string::npos, "VST config line generated");
    EXPECT_TRUE(vstCfg.find("\"Boost\" 0.5000") != std::string::npos, "VST Boost 300% == 0.5000 normalized");

    // 3) Native preamp + filter config format
    const std::string natCfg = soundunlocker::EqApoBackend::formatSoundUnlockerConfig(p, false, "");
    EXPECT_TRUE(natCfg.find("Preamp: +9.54 dB") != std::string::npos, "Native Preamp 300% == +9.54 dB");
    EXPECT_TRUE(natCfg.find("Filter: ON LSC Fc 110 Hz Gain +4.00 dB") != std::string::npos, "Native Bass filter generated");

    // 4) End-to-end atomic disk write test in temp folder
    wchar_t tmpDir[MAX_PATH] = {};
    GetTempPathW(MAX_PATH, tmpDir);
    std::wstring testRoot = std::wstring(tmpDir) + L"soundunlocker_test_eqapo";
    std::wstring cfgDir = testRoot + L"\\config";
    CreateDirectoryW(testRoot.c_str(), nullptr);
    CreateDirectoryW(cfgDir.c_str(), nullptr);

    soundunlocker::EqApoBackend eq;
    eq.setOverridePaths(testRoot, cfgDir);
    auto st = eq.detect();
    EXPECT_TRUE(st.installed && st.configWritable, "EqApoBackend detects temp override config dir");

    bool usedVst = false;
    EXPECT_TRUE(eq.apply(p, true, &usedVst), "EqApoBackend::apply writes files atomically");
    EXPECT_TRUE(!usedVst, "Falls back gracefully to Native Preamp when VST DLL is absent");
    EXPECT_TRUE(eq.deactivate(), "EqApoBackend::deactivate clears boost cleanly");

    // 5) Verify reject of invalid setup helper actions (command injection guard)
    EXPECT_TRUE(!eq.runSetupHelper(L"FixPermissions; calc.exe"), "EqApoBackend::runSetupHelper rejects non-allowlisted actions");
    EXPECT_TRUE(!eq.runSetupHelper(L""), "EqApoBackend::runSetupHelper rejects empty action");

    // 6) Verify soundunlocker.txt truncation cleanly removes stale bytes when shortening file
    {
        std::ifstream fin(std::filesystem::path(cfgDir + L"\\soundunlocker.txt"), std::ios::binary);
        std::string content((std::istreambuf_iterator<char>(fin)), std::istreambuf_iterator<char>());
        EXPECT_TRUE(content.find("Preamp:") == std::string::npos, "Deactivated soundunlocker.txt has no stale Preamp directive");
    }

    // Cleanup temp files
    DeleteFileW((cfgDir + L"\\config.txt").c_str());
    DeleteFileW((cfgDir + L"\\soundunlocker.txt").c_str());
    RemoveDirectoryW(cfgDir.c_str());
    RemoveDirectoryW(testRoot.c_str());
}

} // namespace

int main(int argc, char** argv) {
    const std::string dllPath = (argc > 1) ? argv[1] : "build\\SoundUnlockerDSP.dll";

    testDspGainAndLimiter();
    testEqFrequencyResponse();
    testVst2DllLiveHost(dllPath);
    testEqApoBackendConfig();

    std::cout << "\n========================================\n";
    std::cout << "Tests passed: " << g_passed << ", failed: " << g_failed << "\n";
    std::cout << "========================================\n";
    return (g_failed == 0) ? 0 : 1;
}
