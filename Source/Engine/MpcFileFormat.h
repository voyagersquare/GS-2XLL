#pragma once

#include "MpcTypes.h"
#include "ProgramModel.h"
#include "SampleMemory.h"
#include "SequencerEngine.h"
#include "VoiceEngine.h"
#include "EffectsEngine.h"
#include <juce_core/juce_core.h>
#include <juce_audio_basics/juce_audio_basics.h>
#include <array>
#include <string>

namespace gs2xll {

// ============================================================================
// Native Akai MPC500 / MPC1000 / MPC2500 Binary File Formats
//   - .PGM (10,756-byte "MPC1000 PGM 1.00" Drum Program format + companion WAVs)
//   - .MID / .SEQ (96 PPQ Multi-Track Sequence import & export)
//   - Offline 16-bit / 44.1 kHz Stereo Sequence Bounce to .WAV
// ============================================================================
class MpcFileFormat {
public:
    static constexpr size_t kPgmFileSize = 0x2A04; // 10,756 bytes exact!

    static bool loadPgmFile(const juce::File& pgmFile,
                            DrumProgram& targetProgram,
                            SampleMemory& sampleMemory,
                            std::string& outStatusMsg);

    static bool savePgmFile(const juce::File& pgmFile,
                            const DrumProgram& program,
                            const SampleMemory& sampleMemory,
                            bool exportCompanionWavs,
                            std::string& outStatusMsg);

    static bool saveSequenceFile(const juce::File& seqFile,
                                 const Sequence& seq,
                                 std::string& outStatusMsg);

    static bool loadSequenceFile(const juce::File& seqFile,
                                 Sequence& targetSeq,
                                 std::string& outStatusMsg);

    // Render an entire Sequence offline at 16-bit / 44.1 kHz stereo WAV through
    // the full 32-voice sampler + 2-pole LPF + FX1/FX2 + Master EQ/Compressor chain!
    static bool bounceSequenceToWav(const juce::File& destWav,
                                    const Sequence& seq,
                                    const std::array<DrumProgram, kMaxPrograms>& programs,
                                    SampleMemory& sampleMemory,
                                    const EffectsEngine& fxTemplate,
                                    float mainVolumeLinear,
                                    std::string& outStatusMsg);
};

} // namespace gs2xll
