#include "MpcFileFormat.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace gs2xll {

namespace {

constexpr size_t kPgmHeaderSize = 0x18;   // 24 bytes
constexpr size_t kPgmPadStride  = 0xA4;   // 164 bytes per pad
constexpr size_t kPgmLayerSize  = 0x18;   // 24 bytes per sample layer
constexpr int    kPgmNumPads    = 64;     // Standard MPC1000/500 PGM table size
constexpr size_t kPgmMidiBase   = 0x2918; // 64 pad->note + 128 note->pad + 1 progChg
constexpr size_t kPgmSliderBase = 0x29D9; // 2 sliders x 13 bytes

inline void writeU16LE(uint8_t* dst, uint16_t v) {
    dst[0] = static_cast<uint8_t>(v & 0xFFu);
    dst[1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
}

inline void writeI16LE(uint8_t* dst, int16_t v) {
    writeU16LE(dst, static_cast<uint16_t>(v));
}

inline int16_t readI16LE(const uint8_t* src) {
    return static_cast<int16_t>(static_cast<uint16_t>(src[0]) | (static_cast<uint16_t>(src[1]) << 8));
}

std::string readAscii16(const uint8_t* src) {
    char buf[17] = {};
    std::memcpy(buf, src, 16);
    buf[16] = '\0';
    std::string s(buf);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\0')) s.pop_back();
    return s;
}

void writeAscii16(uint8_t* dst, const std::string& name) {
    std::memset(dst, 0, 16);
    size_t n = std::min<size_t>(16, name.size());
    for (size_t i = 0; i < n; ++i) {
        unsigned char c = static_cast<unsigned char>(name[i]);
        dst[i] = (c >= 32 && c < 127) ? c : static_cast<uint8_t>('_');
    }
}

// Find companion WAV file case-insensitively in the same directory as the .PGM
juce::File findCompanionWav(const juce::File& dir, const std::string& sampleBaseName) {
    if (sampleBaseName.empty()) return {};
    static const char* kExts[4] = { ".wav", ".WAV", ".aif", ".AIF" };
    for (const char* ext : kExts) {
        juce::File candidate = dir.getChildFile(juce::String(sampleBaseName) + ext);
        if (candidate.existsAsFile()) return candidate;
    }
    // Fallback case-insensitive scan of directory
    juce::String target = juce::String(sampleBaseName).toLowerCase();
    for (const auto& entry : juce::RangedDirectoryIterator(dir, false, "*", juce::File::findFiles)) {
        auto f = entry.getFile();
        if (f.getFileNameWithoutExtension().toLowerCase() == target) {
            auto ext = f.getFileExtension().toLowerCase();
            if (ext == ".wav" || ext == ".aif" || ext == ".aiff" || ext == ".flac") return f;
        }
    }
    return {};
}

} // namespace

// ============================================================================
// Akai MPC500 / MPC1000 / MPC2500 .PGM Binary Loader
// ============================================================================
bool MpcFileFormat::loadPgmFile(const juce::File& pgmFile,
                                DrumProgram& targetProgram,
                                SampleMemory& sampleMemory,
                                std::string& outStatusMsg) {
    if (!pgmFile.existsAsFile()) {
        outStatusMsg = "PGM NOT FOUND";
        return false;
    }

    juce::MemoryBlock data;
    if (!pgmFile.loadFileAsData(data) || data.getSize() < kPgmFileSize) {
        outStatusMsg = "INVALID PGM SIZE";
        return false;
    }

    const auto* bytes = static_cast<const uint8_t*>(data.getData());
    if (std::memcmp(bytes + 0x04, "MPC1000 PGM", 11) != 0) {
        outStatusMsg = "BAD PGM HEADER";
        return false;
    }

    DrumProgram loaded;
    loaded.name = pgmFile.getFileNameWithoutExtension().substring(0, 16).toStdString();
    const juce::File dir = pgmFile.getParentDirectory();
    int loadedSampleCount = 0;

    // Read up to 48 MPC500 pads (Banks A..D, pads 0..47)
    for (int p = 0; p < kPadsPerProgram; ++p) {
        const size_t base = kPgmHeaderSize + static_cast<size_t>(p) * kPgmPadStride;
        auto& pad = loaded.pads[static_cast<size_t>(p)];

        // 4 Velocity Layers
        for (int s = 0; s < kLayersPerPad; ++s) {
            const size_t sBase = base + static_cast<size_t>(s) * kPgmLayerSize;
            auto& layer = pad.layers[static_cast<size_t>(s)];

            std::string smpName = readAscii16(bytes + sBase + 0x00);
            layer.level      = std::clamp<int>(bytes[sBase + 0x11], 0, 100);
            layer.velLow     = std::clamp<int>(bytes[sBase + 0x12], 0, 127);
            layer.velHigh    = std::clamp<int>(bytes[sBase + 0x13], layer.velLow, 127);
            int16_t tuneCent = readI16LE(bytes + sBase + 0x14);
            layer.tuneTenths = std::clamp<int>(tuneCent / 10, -120, 120);
            if (s == 0) {
                pad.playMode = (bytes[sBase + 0x16] == 1) ? PlayMode::NoteOn : PlayMode::OneShot;
            }

            if (!smpName.empty()) {
                int existingIdx = sampleMemory.findSampleByName(smpName);
                if (existingIdx < 0) {
                    // Try uppercase match as well
                    existingIdx = sampleMemory.findSampleByName(juce::String(smpName).toUpperCase().toStdString());
                }
                if (existingIdx < 0) {
                    juce::File wav = findCompanionWav(dir, smpName);
                    if (wav.existsAsFile()) {
                        existingIdx = sampleMemory.loadAudioFile(wav);
                        if (existingIdx >= 0) ++loadedSampleCount;
                    }
                }
                layer.sampleIndex = existingIdx;
            } else {
                layer.sampleIndex = -1;
            }
        }

        // Pad Parameters (offset +0x60..+0x94)
        pad.voiceOverlap = (bytes[base + 0x62] == 1) ? VoiceOverlap::Mono : VoiceOverlap::Poly;
        pad.muteGroup    = std::clamp<int>(bytes[base + 0x63], 0, 32);
        pad.attack       = std::clamp<int>(bytes[base + 0x66], 0, 100);
        pad.decay        = std::clamp<int>(bytes[base + 0x67], 0, 100);
        pad.decayMode    = (bytes[base + 0x68] == 1) ? DecayMode::Start : DecayMode::End;
        pad.velToLevel   = std::clamp<int>(bytes[base + 0x6B], 0, 100);

        uint8_t fltType  = bytes[base + 0x71];
        pad.filterCutoff = (fltType == 0) ? 100 : std::clamp<int>(bytes[base + 0x72], 0, 100);
        pad.filterReso   = (fltType == 0) ? 0   : std::clamp<int>(bytes[base + 0x73], 0, 100);
        pad.velToFilter  = std::clamp<int>(bytes[base + 0x78], 0, 100);

        pad.level        = std::clamp<int>(bytes[base + 0x8F], 0, 100);
        pad.pan          = std::clamp<int>(static_cast<int>(bytes[base + 0x90]) - 50, -50, 50);
        uint8_t fxSend   = bytes[base + 0x92];
        pad.fxBus        = (fxSend == 1) ? FxBusSend::Fx1 : ((fxSend == 2) ? FxBusSend::Fx2 : FxBusSend::Off);
        pad.fxSendLevel  = std::clamp<int>(bytes[base + 0x93], 0, 100);

        // Pad -> MIDI Note table (0x2918 + p)
        uint8_t note = bytes[kPgmMidiBase + static_cast<size_t>(p)];
        pad.midiNote = (note <= 127) ? static_cast<int>(note) : (kBaseMidiNote + p);
    }

    // Program Change & Q-Link Slider 0 (0x29D8..0x29E5)
    loaded.programChangeNumber = std::clamp<int>(bytes[0x29D8], 0, 127);
    loaded.qLink.assignedPadIndex = std::clamp<int>(bytes[kPgmSliderBase + 0x00], 0, kPadsPerProgram - 1);
    uint8_t sParam = bytes[kPgmSliderBase + 0x02];
    if (sParam == 0) {
        loaded.qLink.target = QLinkTarget::Tune;
        int lo = static_cast<int8_t>(bytes[kPgmSliderBase + 0x03]);
        int hi = static_cast<int8_t>(bytes[kPgmSliderBase + 0x04]);
        loaded.qLink.lowValue  = std::clamp((lo + 120) * 100 / 240, 0, 100);
        loaded.qLink.highValue = std::clamp((hi + 120) * 100 / 240, 0, 100);
    } else if (sParam == 1) {
        loaded.qLink.target = QLinkTarget::Filter;
        int lo = static_cast<int8_t>(bytes[kPgmSliderBase + 0x05]);
        int hi = static_cast<int8_t>(bytes[kPgmSliderBase + 0x06]);
        loaded.qLink.lowValue  = std::clamp(lo + 50, 0, 100);
        loaded.qLink.highValue = std::clamp(hi + 50, 0, 100);
    } else {
        loaded.qLink.target = QLinkTarget::Level;
        loaded.qLink.lowValue  = 0;
        loaded.qLink.highValue = 100;
    }

    targetProgram = std::move(loaded);
    outStatusMsg = "PGM OK (" + std::to_string(loadedSampleCount) + " WAV)";
    return true;
}

// ============================================================================
// Akai MPC500 / MPC1000 / MPC2500 .PGM Binary Writer (Exact 10,756 bytes)
// ============================================================================
bool MpcFileFormat::savePgmFile(const juce::File& pgmFile,
                                const DrumProgram& program,
                                const SampleMemory& sampleMemory,
                                bool exportCompanionWavs,
                                std::string& outStatusMsg) {
    std::vector<uint8_t> buf(kPgmFileSize, 0x00);

    // 1. Header (0x0000..0x0017)
    writeU16LE(buf.data() + 0x00, static_cast<uint16_t>(kPgmFileSize));
    std::memcpy(buf.data() + 0x04, "MPC1000 PGM 1.00", 16);

    const juce::File dir = pgmFile.getParentDirectory();
    std::vector<bool> exportedSample(static_cast<size_t>(std::max(1, sampleMemory.getNumSamples())), false);
    int exportedWavs = 0;

    // 2. Pad & Sample Layer Sections (64 pads; pads 0..47 populated from MPC500 Banks A..D)
    for (int p = 0; p < kPgmNumPads; ++p) {
        const size_t base = kPgmHeaderSize + static_cast<size_t>(p) * kPgmPadStride;
        buf[base + 0x65] = 0x01; // Required Akai constant

        if (p < kPadsPerProgram) {
            const auto& pad = program.pads[static_cast<size_t>(p)];

            for (int s = 0; s < kLayersPerPad; ++s) {
                const size_t sBase = base + static_cast<size_t>(s) * kPgmLayerSize;
                const auto& layer = pad.layers[static_cast<size_t>(s)];

                if (layer.sampleIndex >= 0) {
                    if (auto smp = sampleMemory.getSample(layer.sampleIndex)) {
                        writeAscii16(buf.data() + sBase + 0x00, smp->name);
                        if (exportCompanionWavs &&
                            layer.sampleIndex < static_cast<int>(exportedSample.size()) &&
                            !exportedSample[static_cast<size_t>(layer.sampleIndex)]) {
                            juce::File wavOut = dir.getChildFile(juce::String(smp->name) + ".wav");
                            if (sampleMemory.saveSampleToWav(layer.sampleIndex, wavOut)) {
                                exportedSample[static_cast<size_t>(layer.sampleIndex)] = true;
                                ++exportedWavs;
                            }
                        }
                    }
                }
                buf[sBase + 0x11] = static_cast<uint8_t>(std::clamp(layer.level, 0, 100));
                buf[sBase + 0x12] = static_cast<uint8_t>(std::clamp(layer.velLow, 0, 127));
                buf[sBase + 0x13] = static_cast<uint8_t>(std::clamp(layer.velHigh, layer.velLow, 127));
                int16_t cents = static_cast<int16_t>(std::clamp((pad.tuneTenths + layer.tuneTenths) * 10, -3600, 3600));
                writeI16LE(buf.data() + sBase + 0x14, cents);
                buf[sBase + 0x16] = (pad.playMode == PlayMode::NoteOn) ? 1 : 0;
            }

            buf[base + 0x62] = (pad.voiceOverlap == VoiceOverlap::Mono) ? 1 : 0;
            buf[base + 0x63] = static_cast<uint8_t>(std::clamp(pad.muteGroup, 0, 32));
            buf[base + 0x66] = static_cast<uint8_t>(std::clamp(pad.attack, 0, 100));
            buf[base + 0x67] = static_cast<uint8_t>(std::clamp(pad.decay, 0, 100));
            buf[base + 0x68] = (pad.decayMode == DecayMode::Start) ? 1 : 0;
            buf[base + 0x6B] = static_cast<uint8_t>(std::clamp(pad.velToLevel, 0, 100));

            bool fltActive = (pad.filterCutoff < 100 || pad.filterReso > 0 || pad.velToFilter > 0);
            buf[base + 0x71] = fltActive ? 1 : 0; // 1 = Lowpass
            buf[base + 0x72] = static_cast<uint8_t>(std::clamp(pad.filterCutoff, 0, 100));
            buf[base + 0x73] = static_cast<uint8_t>(std::clamp(pad.filterReso, 0, 100));
            buf[base + 0x78] = static_cast<uint8_t>(std::clamp(pad.velToFilter, 0, 100));

            buf[base + 0x8F] = static_cast<uint8_t>(std::clamp(pad.level, 0, 100));
            buf[base + 0x90] = static_cast<uint8_t>(std::clamp(pad.pan + 50, 0, 100));
            buf[base + 0x91] = 0; // Stereo Out
            buf[base + 0x92] = static_cast<uint8_t>(pad.fxBus);
            buf[base + 0x93] = static_cast<uint8_t>(std::clamp(pad.fxSendLevel, 0, 100));
        } else {
            // Default neutral values for unused MPC1000 pads 48..63
            buf[base + 0x67] = 100;
            buf[base + 0x6B] = 100;
            buf[base + 0x72] = 100;
            buf[base + 0x8F] = 100;
            buf[base + 0x90] = 50;
        }
    }

    // 3. MIDI Mapping Tables (0x2918..0x29D8)
    std::memset(buf.data() + 0x2958, 64, 128); // 64 = unassigned MIDI note
    for (int p = 0; p < kPgmNumPads; ++p) {
        int note = (p < kPadsPerProgram) ? std::clamp(program.pads[static_cast<size_t>(p)].midiNote, 0, 127)
                                         : std::min(127, kBaseMidiNote + p);
        buf[kPgmMidiBase + static_cast<size_t>(p)] = static_cast<uint8_t>(note);
        if (note >= 0 && note < 128) {
            buf[0x2958 + static_cast<size_t>(note)] = static_cast<uint8_t>(p);
        }
    }
    buf[0x29D8] = static_cast<uint8_t>(std::clamp(program.programChangeNumber, 0, 127));

    // 4. Q-Link Slider 0 & 1 (0x29D9..0x29F2)
    buf[kPgmSliderBase + 0x00] = static_cast<uint8_t>(std::clamp(program.qLink.assignedPadIndex, 0, 63));
    buf[kPgmSliderBase + 0x01] = 0x01;
    buf[kPgmSliderBase + 0x02] = (program.qLink.target == QLinkTarget::Tune) ? 0
                               : (program.qLink.target == QLinkTarget::Filter ? 1 : 2);
    buf[kPgmSliderBase + 0x03] = static_cast<uint8_t>(static_cast<int8_t>(std::clamp((program.qLink.lowValue * 240 / 100) - 120, -120, 120)));
    buf[kPgmSliderBase + 0x04] = static_cast<uint8_t>(static_cast<int8_t>(std::clamp((program.qLink.highValue * 240 / 100) - 120, -120, 120)));
    buf[kPgmSliderBase + 0x05] = static_cast<uint8_t>(static_cast<int8_t>(std::clamp(program.qLink.lowValue - 50, -50, 50)));
    buf[kPgmSliderBase + 0x06] = static_cast<uint8_t>(static_cast<int8_t>(std::clamp(program.qLink.highValue - 50, -50, 50)));
    buf[kPgmSliderBase + 0x0D + 0x01] = 0x01; // Slider 1 constant

    if (!pgmFile.replaceWithData(buf.data(), buf.size())) {
        outStatusMsg = "PGM WRITE ERR";
        return false;
    }

    outStatusMsg = "PGM SAVED(" + std::to_string(exportedWavs) + "W)";
    return true;
}

// ============================================================================
// 96 PPQ Multi-Track Sequence Exporter (.MID / .SEQ)
// ============================================================================
bool MpcFileFormat::saveSequenceFile(const juce::File& seqFile,
                                     const Sequence& seq,
                                     std::string& outStatusMsg) {
    juce::MidiFile midiFile;
    midiFile.setTicksPerQuarterNote(kPpq);

    // Track 0: Conductor track (Sequence Name, Tempo, Time Signature, End-of-Sequence marker)
    juce::MidiMessageSequence conductor;
    conductor.addEvent(juce::MidiMessage::textMetaEvent(0x03, seq.name), 0.0);
    int usecPerQuarter = static_cast<int>(std::llround(60000000.0 / std::clamp(seq.tempo, 30.0, 300.0)));
    conductor.addEvent(juce::MidiMessage::tempoMetaEvent(usecPerQuarter), 0.0);
    conductor.addEvent(juce::MidiMessage::timeSignatureMetaEvent(seq.tsNum, seq.tsDen), 0.0);
    conductor.addEvent(juce::MidiMessage::endOfTrack(), static_cast<double>(seq.totalTicks()));
    conductor.sort();
    midiFile.addTrack(conductor);

    // Tracks 1..48 (export all non-empty tracks preserving channel, name, ticks, velocity, duration)
    int exportedTracks = 0;
    for (int t = 0; t < kTracksPerSequence; ++t) {
        const auto& tr = seq.tracks[static_cast<size_t>(t)];
        if (tr.events.empty()) continue;

        juce::MidiMessageSequence mseq;
        mseq.addEvent(juce::MidiMessage::textMetaEvent(0x03, tr.name), 0.0);
        int ch = std::clamp(tr.midiChannel, 1, 16);
        for (const auto& ev : tr.events) {
            int note = std::clamp(ev.note, 0, 127);
            int vel  = std::clamp(ev.velocity, 1, 127);
            mseq.addEvent(juce::MidiMessage::noteOn(ch, note, static_cast<juce::uint8>(vel)),
                          static_cast<double>(ev.tick));
            mseq.addEvent(juce::MidiMessage::noteOff(ch, note),
                          static_cast<double>(ev.tick + std::max(4, ev.duration)));
        }
        mseq.addEvent(juce::MidiMessage::endOfTrack(), static_cast<double>(seq.totalTicks()));
        mseq.sort();
        mseq.updateMatchedPairs();
        midiFile.addTrack(mseq);
        ++exportedTracks;
    }

    auto stream = seqFile.createOutputStream();
    if (!stream || !midiFile.writeTo(*stream, 1)) {
        outStatusMsg = "SEQ WRITE ERR";
        return false;
    }
    outStatusMsg = "SEQ SAVED(" + std::to_string(exportedTracks) + "T)";
    return true;
}

// ============================================================================
// 96 PPQ Multi-Track Sequence Importer (.MID / .SEQ)
// ============================================================================
bool MpcFileFormat::loadSequenceFile(const juce::File& seqFile,
                                     Sequence& targetSeq,
                                     std::string& outStatusMsg) {
    if (!seqFile.existsAsFile()) {
        outStatusMsg = "SEQ NOT FOUND";
        return false;
    }

    auto stream = seqFile.createInputStream();
    if (!stream) {
        outStatusMsg = "SEQ OPEN ERR";
        return false;
    }

    juce::MidiFile midiFile;
    if (!midiFile.readFrom(*stream)) {
        outStatusMsg = "BAD MIDI/SEQ";
        return false;
    }

    const int srcPpq = std::max(1, static_cast<int>(midiFile.getTimeFormat()));
    const double tickScale = static_cast<double>(kPpq) / static_cast<double>(srcPpq);

    Sequence loaded;
    loaded.name = seqFile.getFileNameWithoutExtension().substring(0, 14).toStdString();
    loaded.tempo = 120.0;
    loaded.tsNum = 4;
    loaded.tsDen = 4;

    int maxTickSeen = 0;
    int dstTrackIdx = 0;
    int totalNotes = 0;

    for (int ti = 0; ti < midiFile.getNumTracks(); ++ti) {
        const auto* mtrack = midiFile.getTrack(ti);
        if (!mtrack) continue;

        juce::MidiMessageSequence copy(*mtrack);
        copy.updateMatchedPairs();

        std::string trackName;
        bool hasNotes = false;
        int firstChannel = 1;

        for (int ei = 0; ei < copy.getNumEvents(); ++ei) {
            const auto& msg = copy.getEventPointer(ei)->message;
            if (msg.isTempoMetaEvent()) {
                double secPerQuarter = msg.getTempoSecondsPerQuarterNote();
                if (secPerQuarter > 0.05) {
                    loaded.tempo = std::clamp(60.0 / secPerQuarter, 30.0, 300.0);
                }
            } else if (msg.isTimeSignatureMetaEvent()) {
                int num = 4, den = 4;
                msg.getTimeSignatureInfo(num, den);
                loaded.tsNum = std::clamp(num, 2, 16);
                loaded.tsDen = (den == 8) ? 8 : 4;
            } else if (msg.isTrackNameEvent()) {
                trackName = msg.getTextFromTextMetaEvent().substring(0, 14).toStdString();
            } else if (msg.isNoteOn() && msg.getVelocity() > 0) {
                hasNotes = true;
                firstChannel = msg.getChannel();
            }
            int scaledT = static_cast<int>(std::llround(msg.getTimeStamp() * tickScale));
            if (scaledT > maxTickSeen) maxTickSeen = scaledT;
        }

        if (!hasNotes) {
            if (ti == 0 && !trackName.empty()) loaded.name = trackName;
            continue;
        }
        if (dstTrackIdx >= kTracksPerSequence) break;

        auto& dstTr = loaded.tracks[static_cast<size_t>(dstTrackIdx++)];
        if (!trackName.empty()) dstTr.name = trackName;
        dstTr.midiChannel = std::clamp(firstChannel, 1, 16);
        dstTr.type = TrackType::Drum;
        dstTr.events.clear();

        for (int ei = 0; ei < copy.getNumEvents(); ++ei) {
            auto* holder = copy.getEventPointer(ei);
            const auto& msg = holder->message;
            if (!msg.isNoteOn() || msg.getVelocity() == 0) continue;

            int tick = std::max(0, static_cast<int>(std::llround(msg.getTimeStamp() * tickScale)));
            int dur = 24;
            if (holder->noteOffObject != nullptr) {
                int offT = static_cast<int>(std::llround(holder->noteOffObject->message.getTimeStamp() * tickScale));
                dur = std::max(4, offT - tick);
            }
            int note = std::clamp(msg.getNoteNumber(), 0, 127);
            int padIdx = std::clamp(note - kBaseMidiNote, 0, kPadsPerProgram - 1);
            dstTr.events.push_back({ tick, note, std::clamp<int>(msg.getVelocity(), 1, 127), dur, padIdx });
            if (tick + dur > maxTickSeen) maxTickSeen = tick + dur;
            ++totalNotes;
        }
        dstTr.sortEvents();
    }

    int tBar = std::max(1, loaded.ticksPerBar());
    loaded.numBars = std::clamp((maxTickSeen + tBar - 1) / tBar, 1, 999);
    targetSeq = std::move(loaded);
    outStatusMsg = "SEQ OK (" + std::to_string(totalNotes) + "N)";
    return true;
}

// ============================================================================
// Offline Full-Sequence Stereo Bounce to 16-Bit / 44.1 kHz WAV
// ============================================================================
bool MpcFileFormat::bounceSequenceToWav(const juce::File& destWav,
                                        const Sequence& seq,
                                        const std::array<DrumProgram, kMaxPrograms>& programs,
                                        SampleMemory& sampleMemory,
                                        const EffectsEngine& fxTemplate,
                                        float mainVolumeLinear,
                                        std::string& outStatusMsg) {
    constexpr double kSr = kNativeSampleRate;
    const double bpm = std::clamp(seq.tempo, 30.0, 300.0);
    const int totalTicks = std::max(1, seq.totalTicks());
    const double ticksPerSec = (bpm / 60.0) * kPpq;
    const double seqDurationSec = static_cast<double>(totalTicks) / ticksPerSec;
    const int seqSamples = static_cast<int>(std::llround(seqDurationSec * kSr));
    const int tailSamples = static_cast<int>(std::llround(1.5 * kSr)); // 1.5s FX tail
    const int totalSamples = std::min(seqSamples + tailSamples, static_cast<int>(kSr * 300.0)); // Cap 5 min

    juce::WavAudioFormat wavFormat;
    auto stream = destWav.createOutputStream();
    if (!stream) {
        outStatusMsg = "WAV OPEN ERR";
        return false;
    }
    std::unique_ptr<juce::AudioFormatWriter> writer(
        wavFormat.createWriterFor(stream.get(), kSr, 2u, 16, {}, 0));
    if (!writer) {
        outStatusMsg = "WAV WRITER ERR";
        return false;
    }
    stream.release(); // writer owns stream

    VoiceEngine offlineVoice(sampleMemory);
    offlineVoice.prepare(kSr);

    EffectsEngine offlineFx;
    offlineFx.prepare(kSr);
    offlineFx.fx1 = fxTemplate.fx1;
    offlineFx.fx2 = fxTemplate.fx2;
    offlineFx.fx1ToFx2Send = fxTemplate.fx1ToFx2Send;
    offlineFx.master = fxTemplate.master;

    struct ScheduledOff { int samplePos; int progIdx; int padIdx; };
    std::vector<ScheduledOff> offs;

    // Pre-flatten all unmuted drum track events into sample-accurate timeline
    struct FlatEvent { int samplePos; int progIdx; int padIdx; int vel; int durSamples; };
    std::vector<FlatEvent> timeline;
    for (int t = 0; t < kTracksPerSequence; ++t) {
        const auto& tr = seq.tracks[static_cast<size_t>(t)];
        if (tr.muted || tr.type != TrackType::Drum || tr.events.empty()) continue;
        int pIdx = std::clamp(tr.programIndex, 0, kMaxPrograms - 1);
        for (const auto& ev : tr.events) {
            int sPos = static_cast<int>(std::llround((ev.tick / ticksPerSec) * kSr));
            int durS = std::max(64, static_cast<int>(std::llround((ev.duration / ticksPerSec) * kSr)));
            if (sPos >= 0 && sPos < seqSamples) {
                timeline.push_back({ sPos, pIdx, ev.padIndex, ev.velocity, durS });
            }
        }
    }
    std::sort(timeline.begin(), timeline.end(), [](const FlatEvent& a, const FlatEvent& b) {
        return a.samplePos < b.samplePos;
    });

    constexpr int kChunk = 256;
    std::vector<float> dryL(kChunk), dryR(kChunk), fx1L(kChunk), fx1R(kChunk), fx2L(kChunk), fx2R(kChunk);
    juce::AudioBuffer<float> outChunk(2, kChunk);

    size_t evCursor = 0;
    for (int pos = 0; pos < totalSamples; pos += kChunk) {
        const int n = std::min(kChunk, totalSamples - pos);

        // Trigger any events falling inside [pos, pos + n)
        while (evCursor < timeline.size() && timeline[evCursor].samplePos < pos + n) {
            const auto& e = timeline[evCursor++];
            offlineVoice.triggerPad(programs[static_cast<size_t>(e.progIdx)], e.progIdx, e.padIdx,
                                    e.vel, false, false, TwelveLevelParam::Tune, -1);
            offs.push_back({ e.samplePos + e.durSamples, e.progIdx, e.padIdx });
        }

        for (auto it = offs.begin(); it != offs.end(); ) {
            if (it->samplePos < pos + n) {
                offlineVoice.releasePad(it->progIdx, it->padIdx);
                it = offs.erase(it);
            } else {
                ++it;
            }
        }

        std::fill_n(dryL.data(), n, 0.0f);
        std::fill_n(dryR.data(), n, 0.0f);
        std::fill_n(fx1L.data(), n, 0.0f);
        std::fill_n(fx1R.data(), n, 0.0f);
        std::fill_n(fx2L.data(), n, 0.0f);
        std::fill_n(fx2R.data(), n, 0.0f);

        offlineVoice.renderBlock(dryL.data(), dryR.data(), fx1L.data(), fx1R.data(), fx2L.data(), fx2R.data(),
                                 n, programs[0], 0);
        offlineFx.process(dryL.data(), dryR.data(), fx1L.data(), fx1R.data(), fx2L.data(), fx2R.data(),
                          n, bpm, mainVolumeLinear);

        std::copy_n(dryL.data(), n, outChunk.getWritePointer(0));
        std::copy_n(dryR.data(), n, outChunk.getWritePointer(1));
        if (!writer->writeFromAudioSampleBuffer(outChunk, 0, n)) {
            outStatusMsg = "WAV WRITE ERR";
            return false;
        }
    }

    char buf[24];
    std::snprintf(buf, sizeof(buf), "BOUNCED %.1fs", totalSamples / kSr);
    outStatusMsg = buf;
    return true;
}

} // namespace gs2xll
