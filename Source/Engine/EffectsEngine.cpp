#include "EffectsEngine.h"
#include <algorithm>
#include <cmath>

namespace gs2xll {

static constexpr double kTwoPi = 6.28318530717958647692;

// ============================================================================
// Biquad Filter Implementation
// ============================================================================
void BiquadState::setPeaking(double sr, float freq, float q, float gainDb) {
    float A = std::pow(10.0f, gainDb / 40.0f);
    float w0 = static_cast<float>(kTwoPi * std::clamp<double>(freq, 20.0, sr * 0.45) / sr);
    float alpha = std::sin(w0) / (2.0f * std::max(0.1f, q));
    float cw = std::cos(w0);
    float a0 = 1.0f + alpha / A;
    b0 = (1.0f + alpha * A) / a0;
    b1 = (-2.0f * cw) / a0;
    b2 = (1.0f - alpha * A) / a0;
    a1 = (-2.0f * cw) / a0;
    a2 = (1.0f - alpha / A) / a0;
}

void BiquadState::setLowShelf(double sr, float freq, float gainDb) {
    float A = std::pow(10.0f, gainDb / 40.0f);
    float w0 = static_cast<float>(kTwoPi * std::clamp<double>(freq, 20.0, sr * 0.45) / sr);
    float cw = std::cos(w0);
    float sw = std::sin(w0);
    float alpha = sw * 0.5f * std::sqrt(2.0f);
    float sqA2 = 2.0f * std::sqrt(A) * alpha;
    float a0 = (A + 1.0f) + (A - 1.0f) * cw + sqA2;
    b0 = (A * ((A + 1.0f) - (A - 1.0f) * cw + sqA2)) / a0;
    b1 = (2.0f * A * ((A - 1.0f) - (A + 1.0f) * cw)) / a0;
    b2 = (A * ((A + 1.0f) - (A - 1.0f) * cw - sqA2)) / a0;
    a1 = (-2.0f * ((A - 1.0f) + (A + 1.0f) * cw)) / a0;
    a2 = ((A + 1.0f) + (A - 1.0f) * cw - sqA2) / a0;
}

void BiquadState::setHighShelf(double sr, float freq, float gainDb) {
    float A = std::pow(10.0f, gainDb / 40.0f);
    float w0 = static_cast<float>(kTwoPi * std::clamp<double>(freq, 20.0, sr * 0.45) / sr);
    float cw = std::cos(w0);
    float sw = std::sin(w0);
    float alpha = sw * 0.5f * std::sqrt(2.0f);
    float sqA2 = 2.0f * std::sqrt(A) * alpha;
    float a0 = (A + 1.0f) - (A - 1.0f) * cw + sqA2;
    b0 = (A * ((A + 1.0f) + (A - 1.0f) * cw + sqA2)) / a0;
    b1 = (-2.0f * A * ((A - 1.0f) + (A + 1.0f) * cw)) / a0;
    b2 = (A * ((A + 1.0f) + (A - 1.0f) * cw - sqA2)) / a0;
    a1 = (2.0f * ((A - 1.0f) - (A + 1.0f) * cw)) / a0;
    a2 = ((A + 1.0f) - (A - 1.0f) * cw - sqA2) / a0;
}

void BiquadState::process(float& l, float& r) {
    float outL = b0 * l + z1L;
    z1L = b1 * l - a1 * outL + z2L;
    z2L = b2 * l - a2 * outL;
    l = outL;

    float outR = b0 * r + z1R;
    z1R = b1 * r - a1 * outR + z2R;
    z2R = b2 * r - a2 * outR;
    r = outR;
}

// ============================================================================
// Stereo Multi-FX Processor (All 10 MPC500 FX Algorithms)
// ============================================================================
void StereoMultiFxProcessor::prepare(double sampleRate) {
    sr_ = (sampleRate > 8000.0) ? sampleRate : 44100.0;
    const size_t maxDelay = static_cast<size_t>(sr_ * 2.5);
    delayL_.assign(maxDelay, 0.0f);
    delayR_.assign(maxDelay, 0.0f);
    writePos_ = 0;

    // Classic Schroeder-Moorer prime comb lengths scaled to sample rate
    const int baseCombs[kNumCombs] = { 1557, 1617, 1491, 1422 };
    const int baseAps[2]           = { 225, 556 };
    double scale = sr_ / 44100.0;
    for (int i = 0; i < kNumCombs; ++i) {
        combL_[static_cast<size_t>(i)].assign(static_cast<size_t>(baseCombs[i] * scale), 0.0f);
        combR_[static_cast<size_t>(i)].assign(static_cast<size_t>((baseCombs[i] + 23) * scale), 0.0f);
        combIdx_[static_cast<size_t>(i)] = 0;
        combDampL_[static_cast<size_t>(i)] = combDampR_[static_cast<size_t>(i)] = 0.0f;
    }
    for (int i = 0; i < 2; ++i) {
        revApL_[static_cast<size_t>(i)].assign(static_cast<size_t>(baseAps[i] * scale), 0.0f);
        revApR_[static_cast<size_t>(i)].assign(static_cast<size_t>((baseAps[i] + 19) * scale), 0.0f);
        revApIdx_[static_cast<size_t>(i)] = 0;
    }
    reset();
}

void StereoMultiFxProcessor::reset() {
    std::fill(delayL_.begin(), delayL_.end(), 0.0f);
    std::fill(delayR_.begin(), delayR_.end(), 0.0f);
    for (auto& b : eqBands_) b.reset();
    apL_.fill(0.0f);
    apR_.fill(0.0f);
    phaserFbL_ = phaserFbR_ = 0.0f;
    compEnv_ = 0.0f;
    lfoPhase_ = 0.0;
    holdCounter_ = 0;
    holdL_ = holdR_ = 0.0f;
}

void StereoMultiFxProcessor::processBlock(float* bufL, float* bufR, int numSamples,
                                          const FxSlotParams& p, double bpm) {
    if (p.type == EffectType::Off || delayL_.empty()) return;

    const float wet = std::clamp(p.mix / 100.0f, 0.0f, 1.0f);
    const float dry = 1.0f - wet;
    const int bufSize = static_cast<int>(delayL_.size());

    auto readDelay = [&](const std::vector<float>& buf, float delaySamples) {
        float readPos = static_cast<float>(writePos_) - std::clamp(delaySamples, 1.0f, static_cast<float>(bufSize - 2));
        if (readPos < 0.0f) readPos += static_cast<float>(bufSize);
        int i0 = static_cast<int>(readPos) % bufSize;
        int i1 = (i0 + 1) % bufSize;
        float frac = readPos - std::floor(readPos);
        return buf[static_cast<size_t>(i0)] + (buf[static_cast<size_t>(i1)] - buf[static_cast<size_t>(i0)]) * frac;
    };

    auto syncedHz = [&](int rateParam) -> double {
        if (!p.tempoSync) {
            return 0.1 + (rateParam / 100.0) * 10.0;
        }
        static constexpr double kDivs[6] = { 0.25, 0.5, 1.0, 2.0, 4.0, 8.0 };
        int idx = std::clamp(rateParam * 5 / 100, 0, 5);
        return (bpm / 60.0) * kDivs[idx];
    };

    switch (p.type) {
        case EffectType::Chorus:
        case EffectType::Flanger: {
            const bool isFlanger = (p.type == EffectType::Flanger);
            const double hz = syncedHz(p.param1) * (isFlanger ? 0.45 : 0.6);
            const float depthMs = isFlanger ? (0.4f + p.param2 * 0.045f) : (2.0f + p.param2 * 0.10f);
            const float baseMs  = isFlanger ? (0.8f + p.param3 * 0.04f)  : (10.0f + p.param3 * 0.18f);
            const float fb      = isFlanger ? (p.param4 * 0.0085f)       : (p.param4 * 0.0045f);
            const double inc    = kTwoPi * hz / sr_;

            for (int i = 0; i < numSamples; ++i) {
                float inL = bufL[i], inR = bufR[i];
                float modL = static_cast<float>(0.5 + 0.5 * std::sin(lfoPhase_));
                float modR = static_cast<float>(0.5 + 0.5 * std::cos(lfoPhase_));
                float dL = readDelay(delayL_, static_cast<float>((baseMs + depthMs * modL) * 0.001 * sr_));
                float dR = readDelay(delayR_, static_cast<float>((baseMs + depthMs * modR) * 0.001 * sr_));
                delayL_[static_cast<size_t>(writePos_)] = std::clamp(inL + dL * fb, -2.0f, 2.0f);
                delayR_[static_cast<size_t>(writePos_)] = std::clamp(inR + dR * fb, -2.0f, 2.0f);
                writePos_ = (writePos_ + 1) % bufSize;
                lfoPhase_ = std::fmod(lfoPhase_ + inc, kTwoPi);
                bufL[i] = inL * dry + dL * wet;
                bufR[i] = inR * dry + dR * wet;
            }
            break;
        }

        case EffectType::BitGrunger: {
            // Iconic MPC500 Lo-Fi Bitcrusher & Sample-Rate Decimator!
            const float bits = std::max(1.5f, 16.0f - (p.param1 / 100.0f) * 14.0f);
            const float levels = std::pow(2.0f, bits);
            const int decimate = 1 + (p.param2 * 28 / 100);
            const float drive = 1.0f + (p.param3 / 100.0f) * 5.0f;
            for (int i = 0; i < numSamples; ++i) {
                float inL = bufL[i], inR = bufR[i];
                if (++holdCounter_ >= decimate) {
                    holdCounter_ = 0;
                    holdL_ = std::round(std::tanh(inL * drive) * levels) / levels;
                    holdR_ = std::round(std::tanh(inR * drive) * levels) / levels;
                }
                bufL[i] = inL * dry + holdL_ * wet;
                bufR[i] = inR * dry + holdR_ * wet;
            }
            break;
        }

        case EffectType::FourBandEQ: {
            float g1 = (p.param1 - 50) * 0.24f;
            float g2 = (p.param2 - 50) * 0.24f;
            float g3 = (p.param3 - 50) * 0.24f;
            float g4 = (p.param4 - 50) * 0.24f;
            eqBands_[0].setLowShelf(sr_, 100.0f, g1);
            eqBands_[1].setPeaking(sr_, 420.0f, 1.0f, g2);
            eqBands_[2].setPeaking(sr_, 2200.0f, 1.0f, g3);
            eqBands_[3].setHighShelf(sr_, 8000.0f, g4);
            for (int i = 0; i < numSamples; ++i) {
                float l = bufL[i], r = bufR[i];
                for (auto& b : eqBands_) b.process(l, r);
                bufL[i] = bufL[i] * dry + l * wet;
                bufR[i] = bufR[i] * dry + r * wet;
            }
            break;
        }

        case EffectType::Compressor: {
            float threshDb = -36.0f + (p.param1 / 100.0f) * 36.0f;
            float ratio    = 1.0f + (p.param2 / 100.0f) * 15.0f;
            float atkCoef  = std::exp(-1.0f / static_cast<float>((0.001 + p.param3 * 0.0005) * sr_));
            float relCoef  = std::exp(-1.0f / static_cast<float>((0.030 + p.param4 * 0.004) * sr_));
            float makeup   = std::pow(10.0f, (std::max(0.0f, -threshDb * 0.35f)) / 20.0f);
            for (int i = 0; i < numSamples; ++i) {
                float inL = bufL[i], inR = bufR[i];
                float mag = std::max(std::abs(inL), std::abs(inR));
                float coef = (mag > compEnv_) ? atkCoef : relCoef;
                compEnv_ = mag + coef * (compEnv_ - mag);
                float envDb = 20.0f * std::log10(std::max(1e-5f, compEnv_));
                float gainRedDb = (envDb > threshDb) ? (threshDb - envDb) * (1.0f - 1.0f / ratio) : 0.0f;
                float g = std::pow(10.0f, gainRedDb / 20.0f) * makeup;
                bufL[i] = inL * dry + (inL * g) * wet;
                bufR[i] = inR * dry + (inR * g) * wet;
            }
            break;
        }

        case EffectType::PhaseShifter: {
            const double hz = syncedHz(p.param1) * 0.45;
            const float depth = p.param2 / 100.0f;
            const float fb = (p.param3 / 100.0f) * 0.72f;
            const double inc = kTwoPi * hz / sr_;
            for (int i = 0; i < numSamples; ++i) {
                float mod = static_cast<float>(0.5 + 0.5 * std::sin(lfoPhase_));
                float fc = 220.0f + mod * depth * 3200.0f;
                float a = (1.0f - static_cast<float>(kTwoPi * fc / sr_)) / (1.0f + static_cast<float>(kTwoPi * fc / sr_));
                a = std::clamp(a, -0.95f, 0.95f);

                float xL = bufL[i] + phaserFbL_ * fb;
                float xR = bufR[i] + phaserFbR_ * fb;
                for (int st = 0; st < 4; ++st) {
                    float yL = -a * xL + apL_[static_cast<size_t>(st)];
                    apL_[static_cast<size_t>(st)] = xL + a * yL;
                    xL = yL;
                    float yR = -a * xR + apR_[static_cast<size_t>(st)];
                    apR_[static_cast<size_t>(st)] = xR + a * yR;
                    xR = yR;
                }
                phaserFbL_ = std::clamp(xL, -2.0f, 2.0f);
                phaserFbR_ = std::clamp(xR, -2.0f, 2.0f);
                lfoPhase_ = std::fmod(lfoPhase_ + inc, kTwoPi);
                bufL[i] = bufL[i] * dry + (bufL[i] + xL) * 0.5f * wet;
                bufR[i] = bufR[i] * dry + (bufR[i] + xR) * 0.5f * wet;
            }
            break;
        }

        case EffectType::Tremolo: {
            const double hz = syncedHz(p.param1);
            const float depth = p.param2 / 100.0f;
            const double inc = kTwoPi * hz / sr_;
            for (int i = 0; i < numSamples; ++i) {
                float mod = 1.0f - depth * static_cast<float>(0.5 + 0.5 * std::sin(lfoPhase_));
                lfoPhase_ = std::fmod(lfoPhase_ + inc, kTwoPi);
                bufL[i] = bufL[i] * (dry + wet * mod);
                bufR[i] = bufR[i] * (dry + wet * mod);
            }
            break;
        }

        case EffectType::FlyingPan: {
            const double hz = syncedHz(p.param1) * 0.7;
            const float depth = p.param2 / 100.0f;
            const double inc = kTwoPi * hz / sr_;
            for (int i = 0; i < numSamples; ++i) {
                float s = static_cast<float>(std::sin(lfoPhase_));
                float panL = 1.0f - depth * 0.5f * (1.0f + s);
                float panR = 1.0f - depth * 0.5f * (1.0f - s);
                lfoPhase_ = std::fmod(lfoPhase_ + inc, kTwoPi);
                bufL[i] = bufL[i] * dry + (bufL[i] * panL * 1.3f) * wet;
                bufR[i] = bufR[i] * dry + (bufR[i] * panR * 1.3f) * wet;
            }
            break;
        }

        case EffectType::Reverb: {
            const float decay = 0.62f + (p.param1 / 100.0f) * 0.34f;
            const float damp  = 0.15f + (p.param2 / 100.0f) * 0.65f;
            for (int i = 0; i < numSamples; ++i) {
                float inL = bufL[i], inR = bufR[i];
                float mono = (inL + inR) * 0.35f;
                float sumL = 0.0f, sumR = 0.0f;
                for (int c = 0; c < kNumCombs; ++c) {
                    auto& cL = combL_[static_cast<size_t>(c)];
                    auto& cR = combR_[static_cast<size_t>(c)];
                    int idxL = combIdx_[static_cast<size_t>(c)] % static_cast<int>(cL.size());
                    int idxR = combIdx_[static_cast<size_t>(c)] % static_cast<int>(cR.size());
                    float oL = cL[static_cast<size_t>(idxL)];
                    float oR = cR[static_cast<size_t>(idxR)];
                    combDampL_[static_cast<size_t>(c)] = oL * (1.0f - damp) + combDampL_[static_cast<size_t>(c)] * damp;
                    combDampR_[static_cast<size_t>(c)] = oR * (1.0f - damp) + combDampR_[static_cast<size_t>(c)] * damp;
                    cL[static_cast<size_t>(idxL)] = mono + combDampL_[static_cast<size_t>(c)] * decay;
                    cR[static_cast<size_t>(idxR)] = mono + combDampR_[static_cast<size_t>(c)] * decay;
                    sumL += oL;
                    sumR += oR;
                    combIdx_[static_cast<size_t>(c)] = (combIdx_[static_cast<size_t>(c)] + 1) % static_cast<int>(cL.size() * cR.size());
                }
                sumL *= 0.25f;
                sumR *= 0.25f;
                for (int a = 0; a < 2; ++a) {
                    auto& aL = revApL_[static_cast<size_t>(a)];
                    auto& aR = revApR_[static_cast<size_t>(a)];
                    int iL = revApIdx_[static_cast<size_t>(a)] % static_cast<int>(aL.size());
                    int iR = revApIdx_[static_cast<size_t>(a)] % static_cast<int>(aR.size());
                    float bufValL = aL[static_cast<size_t>(iL)];
                    float bufValR = aR[static_cast<size_t>(iR)];
                    aL[static_cast<size_t>(iL)] = sumL + bufValL * 0.5f;
                    aR[static_cast<size_t>(iR)] = sumR + bufValR * 0.5f;
                    sumL = bufValL - sumL * 0.5f;
                    sumR = bufValR - sumR * 0.5f;
                    revApIdx_[static_cast<size_t>(a)]++;
                }
                bufL[i] = inL * dry + sumL * wet;
                bufR[i] = inR * dry + sumR * wet;
            }
            break;
        }

        case EffectType::Delay: {
            float delaySec = 0.04f + (p.param1 / 100.0f) * 0.96f;
            if (p.tempoSync) {
                static constexpr double kBeatMult[6] = { 0.25, 0.375, 0.5, 0.75, 1.0, 1.5 };
                int idx = std::clamp(p.param1 * 5 / 100, 0, 5);
                delaySec = static_cast<float>((60.0 / std::max(30.0, bpm)) * kBeatMult[idx]);
            }
            const float delaySmpL = static_cast<float>(delaySec * sr_);
            const float pingPongOffset = (p.param3 > 50) ? 0.5f : 1.0f;
            const float delaySmpR = delaySmpL * pingPongOffset;
            const float fb = std::clamp(p.param2 / 100.0f, 0.0f, 0.92f);

            for (int i = 0; i < numSamples; ++i) {
                float inL = bufL[i], inR = bufR[i];
                float dL = readDelay(delayL_, delaySmpL);
                float dR = readDelay(delayR_, delaySmpR);
                if (p.param3 > 50) { // Stereo ping-pong feedback
                    delayL_[static_cast<size_t>(writePos_)] = std::clamp(inL + dR * fb, -2.0f, 2.0f);
                    delayR_[static_cast<size_t>(writePos_)] = std::clamp(inR + dL * fb, -2.0f, 2.0f);
                } else {
                    delayL_[static_cast<size_t>(writePos_)] = std::clamp(inL + dL * fb, -2.0f, 2.0f);
                    delayR_[static_cast<size_t>(writePos_)] = std::clamp(inR + dR * fb, -2.0f, 2.0f);
                }
                writePos_ = (writePos_ + 1) % bufSize;
                bufL[i] = inL * dry + dL * wet;
                bufR[i] = inR * dry + dR * wet;
            }
            break;
        }

        default:
            break;
    }
}

// ============================================================================
// EffectsEngine (FX1 + FX2 + FX1->FX2 Send + Master EQ & Master Compressor)
// ============================================================================
EffectsEngine::EffectsEngine() {
    // Factory musical defaults: FX1 = Tempo-Synced Delay, FX2 = Studio Reverb
    fx1.type = EffectType::Delay;
    fx1.tempoSync = true;
    fx1.param1 = 42; // 1/8 note
    fx1.param2 = 38; // Feedback
    fx1.param3 = 65; // Stereo ping-pong
    fx1.mix = 100;   // Send bus 100% wet

    fx2.type = EffectType::Reverb;
    fx2.param1 = 55; // Decay
    fx2.param2 = 35; // Damp
    fx2.mix = 100;   // Send bus 100% wet
}

void EffectsEngine::prepare(double sampleRate) {
    sr_ = (sampleRate > 8000.0) ? sampleRate : 44100.0;
    procFx1_.prepare(sr_);
    procFx2_.prepare(sr_);
    reset();
}

void EffectsEngine::reset() {
    procFx1_.reset();
    procFx2_.reset();
    for (auto& b : masterEq_) b.reset();
    masterCompEnv_ = 0.0f;
}

void EffectsEngine::process(float* mainL, float* mainR,
                            float* fx1BusL, float* fx1BusR,
                            float* fx2BusL, float* fx2BusR,
                            int numSamples, double bpm, float mainVolumeLinear) {
    // 1. Process FX1 bus
    if (fx1.type != EffectType::Off) {
        procFx1_.processBlock(fx1BusL, fx1BusR, numSamples, fx1, bpm);
        // Optional serial send from FX1 -> FX2 (exact MPC500 routing!)
        const float send12 = std::clamp(fx1ToFx2Send / 100.0f, 0.0f, 1.0f);
        for (int i = 0; i < numSamples; ++i) {
            mainL[i] += fx1BusL[i];
            mainR[i] += fx1BusR[i];
            if (send12 > 0.001f) {
                fx2BusL[i] += fx1BusL[i] * send12;
                fx2BusR[i] += fx1BusR[i] * send12;
            }
        }
    }

    // 2. Process FX2 bus
    if (fx2.type != EffectType::Off) {
        procFx2_.processBlock(fx2BusL, fx2BusR, numSamples, fx2, bpm);
        for (int i = 0; i < numSamples; ++i) {
            mainL[i] += fx2BusL[i];
            mainR[i] += fx2BusR[i];
        }
    }

    // 3. Master 4-Band Parametric EQ
    if (master.eqEnabled) {
        masterEq_[0].setLowShelf(sr_, 90.0f, static_cast<float>(master.eqLowGain));
        masterEq_[1].setPeaking(sr_, 380.0f, 1.0f, static_cast<float>(master.eqLoMidGain));
        masterEq_[2].setPeaking(sr_, 2400.0f, 1.0f, static_cast<float>(master.eqHiMidGain));
        masterEq_[3].setHighShelf(sr_, 8500.0f, static_cast<float>(master.eqHighGain));
        for (int i = 0; i < numSamples; ++i) {
            for (auto& b : masterEq_) b.process(mainL[i], mainR[i]);
        }
    }

    // 4. Master Stereo Compressor
    if (master.compEnabled) {
        float threshDb = static_cast<float>(std::clamp(master.compThresh, -40, 0));
        float ratio    = static_cast<float>(std::clamp(master.compRatio, 1, 20));
        float atkCoef  = std::exp(-1.0f / static_cast<float>((0.002 + master.compAttack * 0.0006) * sr_));
        float relCoef  = std::exp(-1.0f / static_cast<float>((0.040 + master.compRelease * 0.004) * sr_));
        float makeup   = std::pow(10.0f, std::clamp(master.compMakeup, 0, 18) / 20.0f);
        for (int i = 0; i < numSamples; ++i) {
            float mag = std::max(std::abs(mainL[i]), std::abs(mainR[i]));
            float coef = (mag > masterCompEnv_) ? atkCoef : relCoef;
            masterCompEnv_ = mag + coef * (masterCompEnv_ - mag);
            float envDb = 20.0f * std::log10(std::max(1e-5f, masterCompEnv_));
            float gainRedDb = (envDb > threshDb) ? (threshDb - envDb) * (1.0f - 1.0f / ratio) : 0.0f;
            float g = std::pow(10.0f, gainRedDb / 20.0f) * makeup;
            mainL[i] *= g;
            mainR[i] *= g;
        }
    }

    // 5. Main Volume Knob + Soft Analog Output Saturation / Safety Ceiling
    for (int i = 0; i < numSamples; ++i) {
        mainL[i] = std::tanh(mainL[i] * mainVolumeLinear);
        mainR[i] = std::tanh(mainR[i] * mainVolumeLinear);
    }
}

} // namespace gs2xll
