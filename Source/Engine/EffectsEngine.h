#pragma once

#include "MpcTypes.h"
#include <array>
#include <vector>

namespace gs2xll {

// ============================================================================
// Stereo Multi-FX Slot Configuration (FX1 / FX2)
// Supports all 10 authentic Akai MPC500 Effect Types + Tempo Sync
// ============================================================================
struct FxSlotParams {
    EffectType type = EffectType::Off;
    bool tempoSync  = false;
    int param1      = 50;  // 0..100 (Rate / Time / BitDepth / LowGain / Thresh / RoomSize)
    int param2      = 45;  // 0..100 (Depth / Feedback / SampleRate / LoMid / Ratio / Damp)
    int param3      = 50;  // 0..100 (Delay / Drive / HiMid / Attack / PreDelay)
    int param4      = 50;  // 0..100 (HighGain / Release / StereoWidth)
    int mix         = 50;  // 0..100 Dry/Wet
};

struct MasterFxParams {
    bool eqEnabled   = false;
    int eqLowGain    = 0;   // -12..+12 dB (100 Hz)
    int eqLoMidGain  = 0;   // -12..+12 dB (400 Hz)
    int eqHiMidGain  = 0;   // -12..+12 dB (2.2 kHz)
    int eqHighGain   = 0;   // -12..+12 dB (8 kHz)

    bool compEnabled = false;
    int compThresh   = -12; // -40..0 dB
    int compRatio    = 4;   // 1..20 (:1)
    int compAttack   = 15;  // 0..100
    int compRelease  = 40;  // 0..100
    int compMakeup   = 2;   // 0..18 dB
};

struct BiquadState {
    float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f, a1 = 0.0f, a2 = 0.0f;
    float z1L = 0.0f, z2L = 0.0f, z1R = 0.0f, z2R = 0.0f;

    void setPeaking(double sr, float freq, float q, float gainDb);
    void setLowShelf(double sr, float freq, float gainDb);
    void setHighShelf(double sr, float freq, float gainDb);
    void reset() { z1L = z2L = z1R = z2R = 0.0f; }
    void process(float& l, float& r);
};

class StereoMultiFxProcessor {
public:
    void prepare(double sampleRate);
    void reset();
    void processBlock(float* bufL, float* bufR, int numSamples,
                      const FxSlotParams& params, double bpm);

private:
    double sr_ = 44100.0;
    double lfoPhase_ = 0.0;
    int writePos_ = 0;
    std::vector<float> delayL_;
    std::vector<float> delayR_;

    // Bit Grunger hold state
    int holdCounter_ = 0;
    float holdL_ = 0.0f, holdR_ = 0.0f;

    // Compressor envelope
    float compEnv_ = 0.0f;

    // 4-Band EQ biquads
    std::array<BiquadState, 4> eqBands_{};

    // Phaser allpass states (4 stages stereo)
    std::array<float, 4> apL_{};
    std::array<float, 4> apR_{};
    float phaserFbL_ = 0.0f, phaserFbR_ = 0.0f;

    // Schroeder Reverb comb + allpass buffers
    static constexpr int kNumCombs = 4;
    std::array<std::vector<float>, kNumCombs> combL_{};
    std::array<std::vector<float>, kNumCombs> combR_{};
    std::array<int, kNumCombs> combIdx_{};
    std::array<float, kNumCombs> combDampL_{};
    std::array<float, kNumCombs> combDampR_{};
    std::array<std::vector<float>, 2> revApL_{};
    std::array<std::vector<float>, 2> revApR_{};
    std::array<int, 2> revApIdx_{};
};

class EffectsEngine {
public:
    EffectsEngine();
    void prepare(double sampleRate);
    void reset();

    FxSlotParams fx1;
    FxSlotParams fx2;
    int fx1ToFx2Send = 0; // 0..100 (MPC500 "Applying Effects of Fx2 to Fx1"!)
    MasterFxParams master;

    void process(float* mainL, float* mainR,
                 float* fx1BusL, float* fx1BusR,
                 float* fx2BusL, float* fx2BusR,
                 int numSamples, double bpm, float mainVolumeLinear);

private:
    double sr_ = 44100.0;
    StereoMultiFxProcessor procFx1_;
    StereoMultiFxProcessor procFx2_;
    std::array<BiquadState, 4> masterEq_{};
    float masterCompEnv_ = 0.0f;
};

} // namespace gs2xll
