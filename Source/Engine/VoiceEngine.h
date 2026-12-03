#pragma once

#include "MpcTypes.h"
#include "ProgramModel.h"
#include "SampleMemory.h"
#include <array>
#include <memory>
#include <mutex>

namespace gs2xll {

enum class AuditionMode : int {
    Normal = 0,
    PlayAll,
    PlayLoop,
    PlayTo,
    PlayFrom
};

struct Voice {
    bool active = false;
    bool releasing = false;
    uint64_t triggerId = 0;

    int programIndex = 0;
    int padIndex = 0;
    int muteGroup = 0;
    PlayMode playMode = PlayMode::OneShot;
    DecayMode decayMode = DecayMode::End;
    FxBusSend fxBus = FxBusSend::Off;
    float fxSendGain = 0.0f;

    std::shared_ptr<const SampleItem> sample;
    double playhead = 0.0;
    double endSample = 0.0;
    double loopStart = 0.0;
    bool loopEnabled = false;
    double basePlaybackRatio = 1.0;

    float baseGainL = 1.0f;
    float baseGainR = 1.0f;

    // Amplitude Envelope
    float envGain = 0.0f;
    float attackRate = 1.0f;   // per sample
    float decaySamples = 4410.0f;
    float decayElapsed = 0.0f;
    bool inAttack = true;
    float releaseRate = 0.002f;

    // 2-Pole State-Variable Resonant Low-Pass Filter (ZDF TPT)
    float baseCutoffNorm = 1.0f; // 0..1
    float resoNorm = 0.0f;       // 0..1
    float ic1eqL = 0.0f, ic2eqL = 0.0f;
    float ic1eqR = 0.0f, ic2eqR = 0.0f;

    // Quick click-free choke fade
    bool choking = false;
    float chokeGain = 1.0f;
};

class VoiceEngine {
public:
    VoiceEngine(SampleMemory& sampleMemory);

    void prepare(double sampleRate);
    void resetAllVoices();
    void chokeAllVoices();

    // Trigger a pad from a program (handles 4-way velocity layers, Full Level, 12 Levels, Mute Groups, Mono/Poly)
    void triggerPad(const DrumProgram& program, int programIdx, int padIndex,
                    int velocity,
                    bool fullLevel,
                    bool twelveLevelActive, TwelveLevelParam twelveParam, int twelveSourcePad,
                    int physicalPadIndexFor12Lvl = -1);

    // Release a pad (only cuts voices whose playMode == NoteOn)
    void releasePad(int programIdx, int padIndex);

    // Audition a single sample directly in TRIM mode (PLAY ALL / LOOP / TO / FROM)
    void auditionSample(int sampleIndex, AuditionMode mode);

    // Update live Q-Link slider modulation on currently ringing voices
    void updateQLinkLive(const DrumProgram& program, int programIdx);

    // Render all 32 voices into main Dry L/R + FX1 Send L/R + FX2 Send L/R
    void renderBlock(float* dryL, float* dryR,
                     float* fx1L, float* fx1R,
                     float* fx2L, float* fx2R,
                     int numSamples,
                     const DrumProgram& activeProgram,
                     int activeProgramIdx);

    int getActiveVoiceCount() const;

private:
    Voice* allocateVoice();
    void chokeVoices(int programIdx, int padIndex, int muteGroup, VoiceOverlap overlap);
    static float cutoffNormToHz(float norm);

    SampleMemory& sampleMemory_;
    double sampleRate_ = 44100.0;
    uint64_t triggerCounter_ = 0;
    std::array<Voice, kMaxPolyphony> voices_{};
    mutable std::mutex voiceMutex_;
};

} // namespace gs2xll
