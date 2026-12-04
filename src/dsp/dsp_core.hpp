#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <vector>

namespace soundunlocker {

enum class LimiterMode : int {
    Raw = 0,          // Pure digital gain (no limiter)
    SoftClip = 1,     // Smooth zero-latency analog-style soft saturation
    SafeLimiter = 2,  // Lookahead brickwall limiter + soft safety guard
};

struct DspParams {
    bool enabled = true;
    float boostPercent = 100.0f;   // 0.0 .. 600.0 (100 = 0 dB, 600 = +15.56 dB)
    LimiterMode limiterMode = LimiterMode::SafeLimiter;
    float ceilingDb = -0.3f;       // -6.0 .. -0.1 dBFS
    float bassDb = 0.0f;           // -12.0 .. +12.0 dB (Low Shelf @ 110 Hz)
    float midDb = 0.0f;            // -12.0 .. +12.0 dB (Peak @ 1800 Hz)
    float trebleDb = 0.0f;         // -12.0 .. +12.0 dB (High Shelf @ 7500 Hz)
};

struct DspMeters {
    float inputPeakL = 0.0f;
    float inputPeakR = 0.0f;
    float outputPeakL = 0.0f;
    float outputPeakR = 0.0f;
    float gainReductionDb = 0.0f;  // <= 0.0 dB (e.g. -4.5 means 4.5 dB reduction)
    bool clipping = false;
};

inline float dbToLinear(float db) {
    return std::pow(10.0f, db / 20.0f);
}

inline float linearToDb(float lin) {
    if (lin <= 1e-6f) return -120.0f;
    return 20.0f * std::log10(lin);
}

inline float boostPercentToDb(float percent) {
    if (percent <= 0.1f) return -96.0f;
    return 20.0f * std::log10(percent / 100.0f);
}

// Sanitize NaN/Inf and flush denormals to zero
inline float sanitizeSample(float x) {
    if (!std::isfinite(x)) return 0.0f;
    if (std::fabs(x) < 1e-24f) return 0.0f;
    return x;
}

class BiquadFilter {
public:
    void reset() {
        z1_ = 0.0f;
        z2_ = 0.0f;
    }

    void setBypass() {
        b0_ = 1.0f; b1_ = 0.0f; b2_ = 0.0f;
        a1_ = 0.0f; a2_ = 0.0f;
    }

    void setLowShelf(double sampleRate, double freqHz, double gainDb, double q = 0.70710678) {
        if (std::fabs(gainDb) < 0.05 || sampleRate <= 0.0) {
            setBypass();
            return;
        }
        freqHz = std::clamp(freqHz, 20.0, sampleRate * 0.45);
        const double A = std::pow(10.0, gainDb / 40.0);
        const double w0 = 2.0 * 3.14159265358979323846 * freqHz / sampleRate;
        const double cosw0 = std::cos(w0);
        const double sinw0 = std::sin(w0);
        const double alpha = sinw0 / (2.0 * q);
        const double twoSqrtAAlpha = 2.0 * std::sqrt(A) * alpha;

        const double b0 = A * ((A + 1.0) - (A - 1.0) * cosw0 + twoSqrtAAlpha);
        const double b1 = 2.0 * A * ((A - 1.0) - (A + 1.0) * cosw0);
        const double b2 = A * ((A + 1.0) - (A - 1.0) * cosw0 - twoSqrtAAlpha);
        const double a0 = (A + 1.0) + (A - 1.0) * cosw0 + twoSqrtAAlpha;
        const double a1 = -2.0 * ((A - 1.0) + (A + 1.0) * cosw0);
        const double a2 = (A + 1.0) + (A - 1.0) * cosw0 - twoSqrtAAlpha;

        applyCoeffs(b0, b1, b2, a0, a1, a2);
    }

    void setHighShelf(double sampleRate, double freqHz, double gainDb, double q = 0.70710678) {
        if (std::fabs(gainDb) < 0.05 || sampleRate <= 0.0) {
            setBypass();
            return;
        }
        freqHz = std::clamp(freqHz, 20.0, sampleRate * 0.45);
        const double A = std::pow(10.0, gainDb / 40.0);
        const double w0 = 2.0 * 3.14159265358979323846 * freqHz / sampleRate;
        const double cosw0 = std::cos(w0);
        const double sinw0 = std::sin(w0);
        const double alpha = sinw0 / (2.0 * q);
        const double twoSqrtAAlpha = 2.0 * std::sqrt(A) * alpha;

        const double b0 = A * ((A + 1.0) + (A - 1.0) * cosw0 + twoSqrtAAlpha);
        const double b1 = -2.0 * A * ((A - 1.0) + (A + 1.0) * cosw0);
        const double b2 = A * ((A + 1.0) + (A - 1.0) * cosw0 - twoSqrtAAlpha);
        const double a0 = (A + 1.0) - (A - 1.0) * cosw0 + twoSqrtAAlpha;
        const double a1 = 2.0 * ((A - 1.0) - (A + 1.0) * cosw0);
        const double a2 = (A + 1.0) - (A - 1.0) * cosw0 - twoSqrtAAlpha;

        applyCoeffs(b0, b1, b2, a0, a1, a2);
    }

    void setPeaking(double sampleRate, double freqHz, double gainDb, double q = 0.9) {
        if (std::fabs(gainDb) < 0.05 || sampleRate <= 0.0) {
            setBypass();
            return;
        }
        freqHz = std::clamp(freqHz, 20.0, sampleRate * 0.45);
        const double A = std::pow(10.0, gainDb / 40.0);
        const double w0 = 2.0 * 3.14159265358979323846 * freqHz / sampleRate;
        const double cosw0 = std::cos(w0);
        const double sinw0 = std::sin(w0);
        const double alpha = sinw0 / (2.0 * q);

        const double b0 = 1.0 + alpha * A;
        const double b1 = -2.0 * cosw0;
        const double b2 = 1.0 - alpha * A;
        const double a0 = 1.0 + alpha / A;
        const double a1 = -2.0 * cosw0;
        const double a2 = 1.0 - alpha / A;

        applyCoeffs(b0, b1, b2, a0, a1, a2);
    }

    // Transposed Direct Form II (numerically clean for float32)
    inline float process(float x) {
        const float y = b0_ * x + z1_;
        z1_ = b1_ * x - a1_ * y + z2_;
        z2_ = b2_ * x - a2_ * y;
        if (std::fabs(z1_) < 1e-24f) z1_ = 0.0f;
        if (std::fabs(z2_) < 1e-24f) z2_ = 0.0f;
        return y;
    }

private:
    void applyCoeffs(double b0, double b1, double b2, double a0, double a1, double a2) {
        b0_ = static_cast<float>(b0 / a0);
        b1_ = static_cast<float>(b1 / a0);
        b2_ = static_cast<float>(b2 / a0);
        a1_ = static_cast<float>(a1 / a0);
        a2_ = static_cast<float>(a2 / a0);
    }

    float b0_ = 1.0f, b1_ = 0.0f, b2_ = 0.0f;
    float a1_ = 0.0f, a2_ = 0.0f;
    float z1_ = 0.0f, z2_ = 0.0f;
};

// Studio-quality stereo DSP processor:
// 1) 3-band musical Biquad EQ (Bass / Mid / Treble)
// 2) Smoothly slewed 0% - 600% digital gain
// 3) Anti-clip protection:
//    - SafeLimiter: ~3.5 ms lookahead stereo-linked brickwall limiter + soft knee
//    - SoftClip: zero-latency smooth tanh soft saturator with linear knee
//    - Raw: straight digital gain
class DspCore {
public:
    DspCore() {
        prepare(48000.0);
    }

    void prepare(double sampleRate) {
        if (sampleRate < 8000.0 || sampleRate > 384000.0) {
            sampleRate = 48000.0;
        }
        sampleRate_ = sampleRate;

        // 3.5 ms lookahead buffer for transparent peak limiting
        lookaheadSamples_ = std::max<size_t>(16, static_cast<size_t>(sampleRate_ * 0.0035));
        delayL_.assign(lookaheadSamples_, 0.0f);
        delayR_.assign(lookaheadSamples_, 0.0f);
        delayPos_ = 0;

        // Time constants
        gainSlewCoeff_ = static_cast<float>(1.0 - std::exp(-1.0 / (0.015 * sampleRate_)));
        attackCoeff_ = static_cast<float>(1.0 - std::exp(-1.0 / (0.0005 * sampleRate_)));
        releaseCoeff_ = static_cast<float>(1.0 - std::exp(-1.0 / (0.065 * sampleRate_)));
        holdSamplesMax_ = std::max<size_t>(1, static_cast<size_t>(sampleRate_ * 0.004));

        reset();
        updateFilters();
    }

    void reset() {
        std::fill(delayL_.begin(), delayL_.end(), 0.0f);
        std::fill(delayR_.begin(), delayR_.end(), 0.0f);
        delayPos_ = 0;
        limiterGain_ = 1.0f;
        peakEnv_ = 0.0f;
        holdCounter_ = 0;
        currentGain_ = params_.enabled ? (params_.boostPercent / 100.0f) : 1.0f;
        for (int ch = 0; ch < 2; ++ch) {
            lowShelf_[ch].reset();
            midPeak_[ch].reset();
            highShelf_[ch].reset();
        }
    }

    void setParams(const DspParams& p) {
        const bool eqChanged =
            (std::fabs(p.bassDb - params_.bassDb) > 0.01f) ||
            (std::fabs(p.midDb - params_.midDb) > 0.01f) ||
            (std::fabs(p.trebleDb - params_.trebleDb) > 0.01f);

        params_ = p;
        params_.boostPercent = std::clamp(params_.boostPercent, 0.0f, 600.0f);
        params_.ceilingDb = std::clamp(params_.ceilingDb, -6.0f, -0.05f);
        params_.bassDb = std::clamp(params_.bassDb, -12.0f, 12.0f);
        params_.midDb = std::clamp(params_.midDb, -12.0f, 12.0f);
        params_.trebleDb = std::clamp(params_.trebleDb, -12.0f, 12.0f);

        if (eqChanged) {
            updateFilters();
        }
    }

    const DspParams& params() const { return params_; }
    size_t latencySamples() const {
        return (params_.enabled && params_.limiterMode == LimiterMode::SafeLimiter)
            ? lookaheadSamples_
            : 0;
    }

    // Process planar stereo buffers (e.g. VST2 processReplacing)
    void processPlanar(const float* inL, const float* inR, float* outL, float* outR, size_t numFrames, DspMeters* meters = nullptr) {
        float inPkL = 0.0f, inPkR = 0.0f;
        float outPkL = 0.0f, outPkR = 0.0f;
        float minLimGain = 1.0f;
        bool clipped = false;

        const float targetGain = params_.enabled ? (params_.boostPercent / 100.0f) : 1.0f;
        const float ceiling = dbToLinear(params_.ceilingDb);
        const bool useEq = params_.enabled &&
            (std::fabs(params_.bassDb) >= 0.05f ||
             std::fabs(params_.midDb) >= 0.05f ||
             std::fabs(params_.trebleDb) >= 0.05f);

        for (size_t i = 0; i < numFrames; ++i) {
            float l = sanitizeSample(inL ? inL[i] : 0.0f);
            float r = sanitizeSample(inR ? inR[i] : l);

            inPkL = std::max(inPkL, std::fabs(l));
            inPkR = std::max(inPkR, std::fabs(r));

            // Smooth gain interpolation to eliminate zipper noise
            currentGain_ += (targetGain - currentGain_) * gainSlewCoeff_;

            if (!params_.enabled) {
                if (outL) outL[i] = l;
                if (outR) outR[i] = r;
                outPkL = std::max(outPkL, std::fabs(l));
                outPkR = std::max(outPkR, std::fabs(r));
                continue;
            }

            if (useEq) {
                l = lowShelf_[0].process(l);
                l = midPeak_[0].process(l);
                l = highShelf_[0].process(l);

                r = lowShelf_[1].process(r);
                r = midPeak_[1].process(r);
                r = highShelf_[1].process(r);
            }

            l *= currentGain_;
            r *= currentGain_;

            if (params_.limiterMode == LimiterMode::SafeLimiter) {
                // Stereo-linked peak detection BEFORE delay so limiter reacts ahead of peaks
                const float peak = std::max(std::fabs(l), std::fabs(r));
                if (peak > peakEnv_) {
                    peakEnv_ += (peak - peakEnv_) * attackCoeff_;
                    if (peak > ceiling) {
                        peakEnv_ = std::max(peakEnv_, peak);
                    }
                    holdCounter_ = holdSamplesMax_;
                } else {
                    if (holdCounter_ > 0) {
                        --holdCounter_;
                    } else {
                        peakEnv_ += (peak - peakEnv_) * releaseCoeff_;
                    }
                }

                // Soft-knee gentle compression starting at 85% of ceiling, brickwall at ceiling
                float desiredGain = 1.0f;
                const float kneeStart = ceiling * 0.85f;
                if (peakEnv_ > kneeStart) {
                    if (peakEnv_ <= ceiling) {
                        // Gentle progressive compression in knee region
                        const float ratio = (peakEnv_ - kneeStart) / (ceiling - kneeStart);
                        const float shaped = kneeStart + (ceiling - kneeStart) * (ratio - 0.25f * ratio * ratio);
                        desiredGain = shaped / peakEnv_;
                    } else {
                        desiredGain = ceiling / peakEnv_;
                    }
                }

                // Smoothly ramp gain downward ahead of the delayed transient (3.5 ms lookahead >> 0.5 ms tau -> 99.9% settled before peak arrives, zero clicks!)
                if (desiredGain < limiterGain_) {
                    limiterGain_ += (desiredGain - limiterGain_) * attackCoeff_;
                } else {
                    limiterGain_ += (desiredGain - limiterGain_) * releaseCoeff_;
                }

                // Delay audio by lookaheadSamples_
                const float dL = delayL_[delayPos_];
                const float dR = delayR_[delayPos_];
                delayL_[delayPos_] = l;
                delayR_[delayPos_] = r;
                if (++delayPos_ >= lookaheadSamples_) delayPos_ = 0;

                l = dL * limiterGain_;
                r = dR * limiterGain_;
                minLimGain = std::min(minLimGain, limiterGain_);

                // Final safety soft-clip guard if extreme spike slips past
                l = softClipSample(l, ceiling);
                r = softClipSample(r, ceiling);
            } else if (params_.limiterMode == LimiterMode::SoftClip) {
                const float beforePeak = std::max(std::fabs(l), std::fabs(r));
                l = softClipSample(l, ceiling);
                r = softClipSample(r, ceiling);
                const float afterPeak = std::max(std::fabs(l), std::fabs(r));
                if (beforePeak > 1e-5f && afterPeak < beforePeak) {
                    minLimGain = std::min(minLimGain, afterPeak / beforePeak);
                }
            } else {
                // Raw boost mode: preserve full dynamic range up to +/-1.0
                if (std::fabs(l) > 1.0f || std::fabs(r) > 1.0f) {
                    clipped = true;
                }
            }

            l = sanitizeSample(l);
            r = sanitizeSample(r);

            if (std::fabs(l) >= 0.995f || std::fabs(r) >= 0.995f) {
                clipped = true;
            }

            if (outL) outL[i] = l;
            if (outR) outR[i] = r;

            outPkL = std::max(outPkL, std::fabs(l));
            outPkR = std::max(outPkR, std::fabs(r));
        }

        if (meters) {
            meters->inputPeakL = inPkL;
            meters->inputPeakR = inPkR;
            meters->outputPeakL = outPkL;
            meters->outputPeakR = outPkR;
            meters->gainReductionDb = (minLimGain < 0.999f) ? linearToDb(minLimGain) : 0.0f;
            meters->clipping = clipped;
        }
    }

    // Process interleaved stereo float32 buffer in-place (for WASAPI engine)
    void processInterleavedStereo(float* data, size_t numFrames, DspMeters* meters = nullptr) {
        if (!data || numFrames == 0) return;
        scratchL_.resize(numFrames);
        scratchR_.resize(numFrames);
        for (size_t i = 0; i < numFrames; ++i) {
            scratchL_[i] = data[i * 2];
            scratchR_[i] = data[i * 2 + 1];
        }
        processPlanar(scratchL_.data(), scratchR_.data(), scratchL_.data(), scratchR_.data(), numFrames, meters);
        for (size_t i = 0; i < numFrames; ++i) {
            data[i * 2] = scratchL_[i];
            data[i * 2 + 1] = scratchR_[i];
        }
    }

private:
    static inline float softClipSample(float x, float ceiling) {
        const float knee = ceiling * 0.72f;
        const float ax = std::fabs(x);
        if (ax <= knee) return x;
        const float excess = (ax - knee) / std::max(1e-4f, (ceiling - knee));
        const float shaped = knee + (ceiling - knee) * std::tanh(excess);
        return (x >= 0.0f) ? shaped : -shaped;
    }

    void updateFilters() {
        for (int ch = 0; ch < 2; ++ch) {
            lowShelf_[ch].setLowShelf(sampleRate_, 110.0, params_.bassDb, 0.70710678);
            midPeak_[ch].setPeaking(sampleRate_, 1800.0, params_.midDb, 0.9);
            highShelf_[ch].setHighShelf(sampleRate_, 7500.0, params_.trebleDb, 0.70710678);
        }
    }

    double sampleRate_ = 48000.0;
    DspParams params_{};

    float currentGain_ = 1.0f;
    float gainSlewCoeff_ = 0.0014f;

    // Lookahead limiter state
    size_t lookaheadSamples_ = 168;
    std::vector<float> delayL_;
    std::vector<float> delayR_;
    size_t delayPos_ = 0;
    float peakEnv_ = 0.0f;
    float limiterGain_ = 1.0f;
    float attackCoeff_ = 0.04f;
    float releaseCoeff_ = 0.0003f;
    size_t holdCounter_ = 0;
    size_t holdSamplesMax_ = 192;

    BiquadFilter lowShelf_[2];
    BiquadFilter midPeak_[2];
    BiquadFilter highShelf_[2];

    std::vector<float> scratchL_;
    std::vector<float> scratchR_;
};

} // namespace soundunlocker
