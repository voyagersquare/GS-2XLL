#pragma once

#include "MpcTypes.h"
#include "ProgramModel.h"
#include "SampleMemory.h"
#include "SequencerEngine.h"
#include <juce_core/juce_core.h>
#include <juce_audio_basics/juce_audio_basics.h>
#include <string>

namespace gs2xll {

// ============================================================================
// Native Akai MPC500 / MPC1000 / MPC2500 Binary File Formats
//   - .PGM (10,756-byte "MPC1000 PGM 1.00" Drum Program format + companion WAVs)
//   - .MID / .SEQ (96 PPQ Multi-Track Sequence import & export)
// ============================================================================
class MpcFileFormat {
public:
    static constexpr size_t kPgmFileSize = 0x2A04; // 10,756 bytes exact!

    // Load an Akai MPC500 / MPC1000 / MPC2500 .PGM file into targetProgram
    // and automatically load any referenced .WAV samples from the same folder.
    static bool loadPgmFile(const juce::File& pgmFile,
                            DrumProgram& targetProgram,
                            SampleMemory& sampleMemory,
                            std::string& outStatusMsg);

    // Save a DrumProgram to an authentic 10,756-byte Akai .PGM file.
    // If exportCompanionWavs is true, writes referenced samples as 16-bit/44.1kHz WAVs
    // into the same directory so the kit loads directly on real MPC500/1000/2500 hardware!
    static bool savePgmFile(const juce::File& pgmFile,
                            const DrumProgram& program,
                            const SampleMemory& sampleMemory,
                            bool exportCompanionWavs,
                            std::string& outStatusMsg);

    // Export a 96 PPQ Sequence (all active tracks, tempo, time signature, names)
    // to a Standard MIDI / MPC .MID or .SEQ file.
    static bool saveSequenceFile(const juce::File& seqFile,
                                 const Sequence& seq,
                                 std::string& outStatusMsg);

    // Import a .MID or Akai .SEQ (SMF-compatible) sequence into targetSeq at 96 PPQ.
    static bool loadSequenceFile(const juce::File& seqFile,
                                 Sequence& targetSeq,
                                 std::string& outStatusMsg);
};

} // namespace gs2xll
