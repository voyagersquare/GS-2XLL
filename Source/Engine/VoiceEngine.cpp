#include "VoiceEngine.h"
#include <algorithm>
#include <cmath>

namespace gs2xll {

static constexpr float kPiF = 3.14159265358979323846f;

VoiceEngine::VoiceEngine(SampleMemory& sampleMemory)
    : sampleMemory_(sampleMemory) {}

void VoiceEngine::prepare(double sampleRate) {
    std::lock_guard<std::mutex> lock(voiceMutex_);
    sampleRate_ = (sampleRate > 8000.0) ? sampleRate : 44100.0;
    for (auto& v : voices_) v.active = false;
}

void VoiceEngine::resetAllVoices() {
    std::lock_guard<std::mutex> lock(voiceMutex_);
    for (auto& v : voices_) {
        v.active = false;
        v.sample.reset();
    }
}

float VoiceEngine::cutoffNormToHz(float norm) {
    norm = std::clamp(norm, 0.0f, 1.0f);
    // Exponential 40 Hz .. 19500 Hz musical curve
    return 40.0f * std::pow(487.5f, norm);
}

Voice* VoiceEngine::allocateVoice() {
    // 1. Prefer inactive slot
    for (auto& v : voices_) {
        if (!v.active) return &v;
    }
    // 2. Steal oldest choking/releasing voice first
    Voice* victim = &voices_[0];
    for (auto& v : voices_) {
        if ((v.choking || v.releasing) && !(victim->choking || victim->releasing)) {
            victim = &v;
        } else if ((v.choking == victim->choking) && (v.triggerId < victim->triggerId)) {
            victim = &v;
        }
    }
    return victim;
}

void VoiceEngine::chokeVoices(int programIdx, int padIndex, int muteGroup, VoiceOverlap overlap) {
    for (auto& v : voices_) {
        if (!v.active) continue;
        bool samePadMono = (overlap == VoiceOverlap::Mono && v.programIndex == programIdx && v.padIndex == padIndex);
        bool sameMuteGrp = (muteGroup > 0 && v.programIndex == programIdx && v.muteGroup == muteGroup);
        if (samePadMono || sameMuteGrp) {
            v.choking = true;
        }
    }
}

void VoiceEngine::triggerPad(const DrumProgram& program, int programIdx, int padIndex,
                             int velocity,
                             bool fullLevel,
                             bool twelveLevelActive, TwelveLevelParam twelveParam, int twelveSourcePad,
                             int physicalPadIndexFor12Lvl) {
    std::lock_guard<std::mutex> lock(voiceMutex_);

    int actualPad = padIndex;
    float twelveLevelGain = 1.0f;
    float twelveTuneSemis = 0.0f;

    if (twelveLevelActive && twelveSourcePad >= 0 && twelveSourcePad < kPadsPerProgram) {
        actualPad = twelveSourcePad;
        int step = (physicalPadIndexFor12Lvl >= 0 && physicalPadIndexFor12Lvl < 12)
                       ? physicalPadIndexFor12Lvl
                       : (padIndex % 12);
        if (twelveParam == TwelveLevelParam::Level) {
            // Pads 1..12 scale level smoothly from 1/12 to 12/12
            twelveLevelGain = static_cast<float>(step + 1) / 12.0f;
            velocity = 127;
        } else {
            // Pads 1..12 pitch in semitones centered on Pad 6 (-5 .. +6 semitones)
            twelveTuneSemis = static_cast<float>(step - 5);
        }
    }

    if (actualPad < 0 || actualPad >= kPadsPerProgram) return;
    const auto& pad = program.pads[static_cast<size_t>(actualPad)];

    const int effVel = fullLevel ? 127 : std::clamp(velocity, 1, 127);
    const float velNorm = effVel / 127.0f;

    // Choke MONO / Mute Group voices before spawning new layers
    chokeVoices(programIdx, actualPad, pad.muteGroup, pad.voiceOverlap);

    // Evaluate Q-Link modulation if active on this pad
    float qLevelScale = 1.0f;
    float qTuneSemis  = 0.0f;
    float qFilterMod  = 0.0f;
    bool qApplies = (program.qLink.assignedPadIndex == actualPad);
    if (qApplies) {
        float s = std::clamp(program.qLink.currentSlider, 0.0f, 1.0f);
        float lo = static_cast<float>(program.qLink.lowValue);
        float hi = static_cast<float>(program.qLink.highValue);
        float val = lo + (hi - lo) * s;
        if (program.qLink.target == QLinkTarget::Level) {
            qLevelScale = std::clamp(val / 100.0f, 0.0f, 1.5f);
        } else if (program.qLink.target == QLinkTarget::Tune) {
            qTuneSemis = (val - 50.0f) * 0.24f; // -12..+12 semitones mapped from 0..100
        } else if (program.qLink.target == QLinkTarget::Filter) {
            qFilterMod = (val / 100.0f) - (pad.filterCutoff / 100.0f);
        }
    }

    // Spawn up to 4 velocity-switched / layered samples for this pad
    for (int li = 0; li < kLayersPerPad; ++li) {
        const auto& layer = pad.layers[static_cast<size_t>(li)];
        if (layer.sampleIndex < 0) continue;
        if (effVel < layer.velLow || effVel > layer.velHigh) continue;

        auto smp = sampleMemory_.getSample(layer.sampleIndex);
        if (!smp || smp->lengthSamples() <= 1) continue;

        Voice* v = allocateVoice();
        if (!v) continue;

        v->active = true;
        v->releasing = false;
        v->choking = false;
        v->chokeGain = 1.0f;
        v->triggerId = ++triggerCounter_;
        v->programIndex = programIdx;
        v->padIndex = actualPad;
        v->muteGroup = pad.muteGroup;
        v->playMode = pad.playMode;
        v->decayMode = pad.decayMode;
        v->fxBus = pad.fxBus;
        v->fxSendGain = std::clamp(pad.fxSendLevel / 100.0f, 0.0f, 1.0f);
        v->sample = smp;

        // Start / End / Loop with Velocity-to-Start offset
        int s0 = std::clamp(smp->startSample, 0, smp->lengthSamples() - 1);
        int s1 = std::clamp(smp->endSample, s0 + 1, smp->lengthSamples());
        if (pad.velToStart > 0) {
            double maxOffset = (s1 - s0) * 0.35 * (pad.velToStart / 100.0);
            s0 = std::min(s1 - 1, s0 + static_cast<int>(maxOffset * (1.0f - velNorm)));
        }
        v->playhead = static_cast<double>(s0);
        v->endSample = static_cast<double>(s1);
        v->loopStart = static_cast<double>(std::clamp(smp->loopStart, s0, s1 - 1));
        v->loopEnabled = smp->loopEnabled;

        // Pitch calculation (pad tune + layer tune + root tune + velToPitch + 12 Levels + Q-Link)
        double semis = (pad.tuneTenths + layer.tuneTenths) * 0.1
                     + (smp->rootTuneCents * 0.01)
                     + (pad.velToPitch * 0.1 * (velNorm - 0.5))
                     + twelveTuneSemis
                     + qTuneSemis;
        v->basePlaybackRatio = (smp->sampleRate / sampleRate_) * std::pow(2.0, semis / 12.0);

        // Gain & Constant-Power Pan
        float velAmp = 1.0f - (pad.velToLevel / 100.0f) * (1.0f - velNorm);
        float totalGain = (pad.level / 100.0f) * (layer.level / 100.0f) * velAmp * twelveLevelGain * qLevelScale;
        float panAngle = (std::clamp(pad.pan, -50, 50) + 50.0f) / 100.0f * (kPiF * 0.5f);
        v->baseGainL = totalGain * std::cos(panAngle) * 1.41421356f;
        v->baseGainR = totalGain * std::sin(panAngle) * 1.41421356f;

        // Envelope Attack & Decay
        float effAttack = std::clamp(pad.attack + pad.velToAttack * (1.0f - velNorm), 0.0f, 100.0f);
        if (effAttack <= 0.5f) {
            v->envGain = 1.0f;
            v->inAttack = false;
            v->attackRate = 1.0f;
        } else {
            double atkSec = 0.002 * std::pow(1500.0, effAttack / 100.0); // 2ms .. 3.0s
            v->envGain = 0.0f;
            v->inAttack = true;
            v->attackRate = static_cast<float>(1.0 / std::max(1.0, atkSec * sampleRate_));
        }

        double decSec = 0.015 * std::pow(333.0, std::clamp(pad.decay, 0, 100) / 100.0); // 15ms .. 5.0s
        v->decaySamples = static_cast<float>(std::max(64.0, decSec * sampleRate_));
        v->decayElapsed = 0.0f;
        v->releaseRate = static_cast<float>(1.0 / std::max(32.0, 0.018 * sampleRate_));

        // 2-Pole Resonant Low-Pass Filter
        float cutNorm = std::clamp((pad.filterCutoff / 100.0f)
                                   + (pad.velToFilter / 100.0f) * (velNorm - 0.5f) * 0.8f
                                   + qFilterMod, 0.0f, 1.0f);
        v->baseCutoffNorm = cutNorm;
        v->resoNorm = std::clamp(pad.filterReso / 100.0f, 0.0f, 1.0f);
        v->ic1eqL = v->ic2eqL = v->ic1eqR = v->ic2eqR = 0.0f;
    }
}

void VoiceEngine::releasePad(int programIdx, int padIndex) {
    std::lock_guard<std::mutex> lock(voiceMutex_);
    for (auto& v : voices_) {
        if (v.active && v.programIndex == programIdx && v.padIndex == padIndex && v.playMode == PlayMode::NoteOn) {
            v.releasing = true;
        }
    }
}

void VoiceEngine::chokeAllVoices() {
    std::lock_guard<std::mutex> lock(voiceMutex_);
    for (auto& v : voices_) {
        if (v.active) v.choking = true;
    }
}

void VoiceEngine::auditionSample(int sampleIndex, AuditionMode mode) {
    std::lock_guard<std::mutex> lock(voiceMutex_);
    auto smp = sampleMemory_.getSample(sampleIndex);
    if (!smp || smp->lengthSamples() <= 1) return;

    // Choke ALL currently playing voices (both prior audition AND pad hits) so TRIM stays 100% clean!
    for (auto& v : voices_) {
        if (v.active) v.choking = true;
    }

    Voice* v = allocateVoice();
    if (!v) return;

    v->active = true;
    v->releasing = false;
    v->choking = false;
    v->chokeGain = 1.0f;
    v->triggerId = ++triggerCounter_;
    v->programIndex = -1;
    v->padIndex = -1;
    v->muteGroup = 0;
    v->playMode = PlayMode::OneShot;
    v->decayMode = DecayMode::End;
    v->fxBus = FxBusSend::Off;
    v->fxSendGain = 0.0f;
    v->sample = smp;
    v->basePlaybackRatio = smp->sampleRate / sampleRate_;
    v->baseGainL = v->baseGainR = 0.92f;
    v->envGain = 1.0f;
    v->inAttack = false;
    v->decaySamples = 44100.0f * 10.0f;
    v->decayElapsed = 0.0f;
    v->baseCutoffNorm = 1.0f;
    v->resoNorm = 0.0f;
    v->ic1eqL = v->ic2eqL = v->ic1eqR = v->ic2eqR = 0.0f;

    int len = smp->lengthSamples();
    int s0 = std::clamp(smp->startSample, 0, len - 1);
    int s1 = std::clamp(smp->endSample, s0 + 1, len);
    int ls = std::clamp(smp->loopStart, s0, s1 - 1);

    switch (mode) {
        case AuditionMode::PlayAll:
            v->playhead = 0.0;
            v->endSample = static_cast<double>(len);
            v->loopEnabled = false;
            break;
        case AuditionMode::PlayLoop:
            v->playhead = static_cast<double>(s0);
            v->endSample = static_cast<double>(s1);
            v->loopStart = static_cast<double>(ls);
            v->loopEnabled = true;
            break;
        case AuditionMode::PlayTo: {
            int pre = std::max(0, s1 - static_cast<int>(kNativeSampleRate * 0.75));
            v->playhead = static_cast<double>(pre);
            v->endSample = static_cast<double>(s1);
            v->loopEnabled = false;
            break;
        }
        case AuditionMode::PlayFrom:
        case AuditionMode::Normal:
        default:
            v->playhead = static_cast<double>(s0);
            v->endSample = static_cast<double>(s1);
            v->loopStart = static_cast<double>(ls);
            v->loopEnabled = smp->loopEnabled;
            break;
    }
}

void VoiceEngine::updateQLinkLive(const DrumProgram& program, int programIdx) {
    if (!program.qLink.afterActive) return;
    std::lock_guard<std::mutex> lock(voiceMutex_);
    const int targetPad = program.qLink.assignedPadIndex;
    if (targetPad < 0 || targetPad >= kPadsPerProgram) return;
    const auto& pad = program.pads[static_cast<size_t>(targetPad)];
    float s = std::clamp(program.qLink.currentSlider, 0.0f, 1.0f);
    float val = program.qLink.lowValue + (program.qLink.highValue - program.qLink.lowValue) * s;

    for (auto& v : voices_) {
        if (!v.active || v.programIndex != programIdx || v.padIndex != targetPad) continue;
        if (program.qLink.target == QLinkTarget::Filter) {
            v.baseCutoffNorm = std::clamp(val / 100.0f, 0.0f, 1.0f);
        } else if (program.qLink.target == QLinkTarget::Tune && v.sample) {
            double semis = (pad.tuneTenths * 0.1) + (val - 50.0) * 0.24;
            v.basePlaybackRatio = (v.sample->sampleRate / sampleRate_) * std::pow(2.0, semis / 12.0);
        } else if (program.qLink.target == QLinkTarget::Level) {
            float g = std::clamp(val / 100.0f, 0.0f, 1.5f);
            float panAngle = (std::clamp(pad.pan, -50, 50) + 50.0f) / 100.0f * (kPiF * 0.5f);
            v.baseGainL = g * std::cos(panAngle) * 1.41421356f;
            v.baseGainR = g * std::sin(panAngle) * 1.41421356f;
        }
    }
}

void VoiceEngine::renderBlock(float* dryL, float* dryR,
                              float* fx1L, float* fx1R,
                              float* fx2L, float* fx2R,
                              int numSamples,
                              const DrumProgram& activeProgram,
                              int activeProgramIdx) {
    if (activeProgram.qLink.afterActive) {
        updateQLinkLive(activeProgram, activeProgramIdx);
    }

    std::lock_guard<std::mutex> lock(voiceMutex_);

    for (auto& v : voices_) {
        if (!v.active || !v.sample) continue;
        const auto& smp = *v.sample;
        const int maxIdx = smp.lengthSamples() - 1;
        if (maxIdx <= 0) { v.active = false; continue; }

        // Precompute TPT 2-pole SVF coefficients for this block
        const bool useFilter = (v.baseCutoffNorm < 0.992f || v.resoNorm > 0.01f);
        float g = 0.0f, k = 1.414f, a1 = 0.0f, a2 = 0.0f, a3 = 0.0f;
        if (useFilter) {
            float fc = std::min(cutoffNormToHz(v.baseCutoffNorm), static_cast<float>(sampleRate_ * 0.45));
            g = std::tan(kPiF * fc / static_cast<float>(sampleRate_));
            float q = 0.707f + v.resoNorm * 8.5f;
            k = 1.0f / q;
            a1 = 1.0f / (1.0f + g * (g + k));
            a2 = g * a1;
            a3 = g * a2;
        }

        const float* srcL = smp.left.data();
        const float* srcR = smp.isStereo ? smp.right.data() : srcL;

        for (int i = 0; i < numSamples; ++i) {
            if (v.playhead >= v.endSample) {
                if (v.loopEnabled && !v.releasing) {
                    double loopLen = std::max(1.0, v.endSample - v.loopStart);
                    while (v.playhead >= v.endSample) v.playhead -= loopLen;
                } else {
                    v.active = false;
                    break;
                }
            }

            // Linear interpolation sample read
            int idx0 = std::clamp(static_cast<int>(v.playhead), 0, maxIdx);
            int idx1 = std::min(idx0 + 1, maxIdx);
            float frac = static_cast<float>(v.playhead - idx0);
            float sL = srcL[idx0] + (srcL[idx1] - srcL[idx0]) * frac;
            float sR = srcR[idx0] + (srcR[idx1] - srcR[idx0]) * frac;

            // Resonant 2-pole Low-Pass Filter (Cytomic SVF)
            if (useFilter) {
                float v3L = sL - v.ic2eqL;
                float v1L = a1 * v.ic1eqL + a2 * v3L;
                float v2L = v.ic2eqL + a2 * v.ic1eqL + a3 * v3L;
                v.ic1eqL = 2.0f * v1L - v.ic1eqL;
                v.ic2eqL = 2.0f * v2L - v.ic2eqL;
                sL = v2L;

                float v3R = sR - v.ic2eqR;
                float v1R = a1 * v.ic1eqR + a2 * v3R;
                float v2R = v.ic2eqR + a2 * v.ic1eqR + a3 * v3R;
                v.ic1eqR = 2.0f * v1R - v.ic1eqR;
                v.ic2eqR = 2.0f * v2R - v.ic2eqR;
                sR = v2R;
            }

            // Amplitude Envelope
            if (v.inAttack) {
                v.envGain += v.attackRate;
                if (v.envGain >= 1.0f) {
                    v.envGain = 1.0f;
                    v.inAttack = false;
                }
            } else if (v.releasing) {
                v.envGain -= v.releaseRate;
                if (v.envGain <= 0.0001f) {
                    v.active = false;
                    break;
                }
            } else if (v.decayMode == DecayMode::Start && v.decaySamples < 44100.0f * 4.8f) {
                v.decayElapsed += 1.0f;
                float prog = v.decayElapsed / v.decaySamples;
                v.envGain = std::max(0.0f, 1.0f - prog);
                if (v.envGain <= 0.0001f) {
                    v.active = false;
                    break;
                }
            } else if (v.decayMode == DecayMode::End && !v.loopEnabled && v.decaySamples < 44100.0f * 4.8f) {
                double remOutputSamples = (v.endSample - v.playhead) / std::max(0.05, v.basePlaybackRatio);
                if (remOutputSamples < v.decaySamples) {
                    v.envGain = std::clamp(static_cast<float>(remOutputSamples / v.decaySamples), 0.0f, 1.0f);
                }
            }

            // Choke quick fade (~3ms click-free mute group cut)
            float choke = 1.0f;
            if (v.choking) {
                v.chokeGain -= 0.0075f;
                if (v.chokeGain <= 0.0f) {
                    v.active = false;
                    break;
                }
                choke = v.chokeGain;
            }

            const float env = v.envGain * choke;
            const float outL = sL * v.baseGainL * env;
            const float outR = sR * v.baseGainR * env;

            dryL[i] += outL;
            dryR[i] += outR;

            if (v.fxBus == FxBusSend::Fx1 && v.fxSendGain > 0.001f) {
                fx1L[i] += outL * v.fxSendGain;
                fx1R[i] += outR * v.fxSendGain;
            } else if (v.fxBus == FxBusSend::Fx2 && v.fxSendGain > 0.001f) {
                fx2L[i] += outL * v.fxSendGain;
                fx2R[i] += outR * v.fxSendGain;
            }

            v.playhead += v.basePlaybackRatio;
        }
    }
}

int VoiceEngine::getActiveVoiceCount() const {
    std::lock_guard<std::mutex> lock(voiceMutex_);
    int count = 0;
    for (const auto& v : voices_) if (v.active) ++count;
    return count;
}

} // namespace gs2xll
