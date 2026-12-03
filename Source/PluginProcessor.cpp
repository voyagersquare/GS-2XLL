#include "PluginProcessor.h"
#include "PluginEditor.h"
#include <algorithm>

namespace gs2xll {

GS2XLLAudioProcessor::GS2XLLAudioProcessor()
    : AudioProcessor(BusesProperties()
                         .withInput("Input", juce::AudioChannelSet::stereo(), true)
                         .withOutput("Output", juce::AudioChannelSet::stereo(), true)),
      apvts(*this, nullptr, "GS2XLL_PARAMS", createParameterLayout()),
      voiceEngine_(sampleMemory_),
      osController_(sampleMemory_, voiceEngine_, effectsEngine_, sequencer_) {

    osController_.setMidiOutCallback([this](int ch, int note, int vel, bool isNoteOn) {
        std::lock_guard<std::mutex> lock(midiOutMutex_);
        if (pendingMidiOut_.size() < 256) {
            pendingMidiOut_.push_back({ ch, note, vel, isNoteOn });
        }
    });
}

juce::AudioProcessorValueTreeState::ParameterLayout GS2XLLAudioProcessor::createParameterLayout() {
    std::vector<std::unique_ptr<juce::RangedAudioParameter>> params;
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID("mainVolume", 1), "Main Volume", 0.0f, 1.0f, 0.80f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID("recGain", 1), "Rec Gain", 0.0f, 1.0f, 0.50f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID("qLinkSlider", 1), "Q-Link Slider", 0.0f, 1.0f, 0.85f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID("tempo", 1), "Tempo", 30.0f, 300.0f, 120.0f));
    params.push_back(std::make_unique<juce::AudioParameterInt>(
        juce::ParameterID("swing", 1), "Swing %", 50, 75, 50));
    return { params.begin(), params.end() };
}

void GS2XLLAudioProcessor::prepareToPlay(double sampleRate, int samplesPerBlock) {
    const size_t n = static_cast<size_t>(std::max(64, samplesPerBlock));
    dryL_.assign(n, 0.0f);
    dryR_.assign(n, 0.0f);
    fx1L_.assign(n, 0.0f);
    fx1R_.assign(n, 0.0f);
    fx2L_.assign(n, 0.0f);
    fx2R_.assign(n, 0.0f);

    voiceEngine_.prepare(sampleRate);
    effectsEngine_.prepare(sampleRate);
    sequencer_.prepare(sampleRate);
}

void GS2XLLAudioProcessor::releaseResources() {
    voiceEngine_.resetAllVoices();
    effectsEngine_.reset();
}

bool GS2XLLAudioProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const {
    if (layouts.getMainOutputChannelSet() != juce::AudioChannelSet::stereo())
        return false;
    auto inSet = layouts.getMainInputChannelSet();
    if (!inSet.isDisabled() && inSet != juce::AudioChannelSet::stereo() && inSet != juce::AudioChannelSet::mono())
        return false;
    return true;
}

void GS2XLLAudioProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages) {
    juce::ScopedNoDenormals noDenormals;

    const int numSamples = buffer.getNumSamples();
    if (numSamples <= 0) return;

    if (static_cast<int>(dryL_.size()) < numSamples) {
        dryL_.resize(static_cast<size_t>(numSamples));
        dryR_.resize(static_cast<size_t>(numSamples));
        fx1L_.resize(static_cast<size_t>(numSamples));
        fx1R_.resize(static_cast<size_t>(numSamples));
        fx2L_.resize(static_cast<size_t>(numSamples));
        fx2R_.resize(static_cast<size_t>(numSamples));
    }

    // 1. Capture external stereo/mono Audio Input before overwriting output buffer
    const float* inL = (getTotalNumInputChannels() > 0) ? buffer.getReadPointer(0) : nullptr;
    const float* inR = (getTotalNumInputChannels() > 1) ? buffer.getReadPointer(1) : inL;

    // 2. Process incoming MIDI notes from DAW / external keyboard
    for (const auto meta : midiMessages) {
        const auto msg = meta.getMessage();
        if (msg.isNoteOn()) {
            osController_.onIncomingMidiNote(msg.getChannel(), msg.getNoteNumber(), msg.getVelocity(), true);
        } else if (msg.isNoteOff()) {
            osController_.onIncomingMidiNote(msg.getChannel(), msg.getNoteNumber(), 0, false);
        }
    }
    midiMessages.clear();

    // 3. Query DAW Host PlayHead for optional Host Sync
    double hostBpm = sequencer_.getTempo();
    bool hostPlaying = false;
    if (auto* ph = getPlayHead()) {
        if (auto pos = ph->getPosition()) {
            if (auto bpmOpt = pos->getBpm()) hostBpm = *bpmOpt;
            hostPlaying = pos->getIsPlaying();
        }
    }

    std::fill_n(dryL_.data(), numSamples, 0.0f);
    std::fill_n(dryR_.data(), numSamples, 0.0f);
    std::fill_n(fx1L_.data(), numSamples, 0.0f);
    std::fill_n(fx1R_.data(), numSamples, 0.0f);
    std::fill_n(fx2L_.data(), numSamples, 0.0f);
    std::fill_n(fx2R_.data(), numSamples, 0.0f);

    // 4. Advance 96 PPQ Sequencer & Render Metronome Click
    const bool useHostSync = (sequencer_.syncMode == SyncMode::HostSync);
    sequencer_.processBlock(dryL_.data(), dryR_.data(), numSamples, hostBpm, hostPlaying, useHostSync);

    // 5. Render 32-Voice Polyphonic Sampler Engine
    voiceEngine_.renderBlock(dryL_.data(), dryR_.data(),
                             fx1L_.data(), fx1R_.data(),
                             fx2L_.data(), fx2R_.data(),
                             numSamples,
                             osController_.currentProgram(),
                             osController_.getCurrentProgramIndex());

    // 6. Process FX1, FX2, Master 4-Band EQ & Master Compressor + Main Volume
    effectsEngine_.process(dryL_.data(), dryR_.data(),
                           fx1L_.data(), fx1R_.data(),
                           fx2L_.data(), fx2R_.data(),
                           numSamples, sequencer_.getTempo(),
                           osController_.getMainVolumeLinear());

    // 7. Feed Live Sampling / Main Out Resampling Buffer
    sampleMemory_.processRecordAudio(inL, inR, dryL_.data(), dryR_.data(),
                                     numSamples, osController_.getRecGainLinear(),
                                     getSampleRate());

    // 8. Write final stereo audio to output buffer
    float* outL = buffer.getWritePointer(0);
    float* outR = (buffer.getNumChannels() > 1) ? buffer.getWritePointer(1) : nullptr;
    std::copy_n(dryL_.data(), numSamples, outL);
    if (outR) std::copy_n(dryR_.data(), numSamples, outR);
    for (int ch = 2; ch < buffer.getNumChannels(); ++ch) {
        buffer.clear(ch, 0, numSamples);
    }

    // 9. Emit outgoing MIDI messages to DAW MIDI Out
    {
        std::unique_lock<std::mutex> lock(midiOutMutex_, std::try_to_lock);
        if (lock.owns_lock() && !pendingMidiOut_.empty()) {
            for (const auto& m : pendingMidiOut_) {
                int ch = std::clamp(m.ch, 1, 16);
                if (m.noteOn)
                    midiMessages.addEvent(juce::MidiMessage::noteOn(ch, m.note, static_cast<juce::uint8>(m.vel)), 0);
                else
                    midiMessages.addEvent(juce::MidiMessage::noteOff(ch, m.note), 0);
            }
            pendingMidiOut_.clear();
        }
    }
}

void GS2XLLAudioProcessor::setCurrentProgram(int index) {
    auto& tr = sequencer_.currentSequence().tracks[static_cast<size_t>(sequencer_.getCurrentTrackIndex())];
    tr.programIndex = std::clamp(index, 0, kMaxPrograms - 1);
}

const juce::String GS2XLLAudioProcessor::getProgramName(int index) {
    return osController_.getProgram(index).name;
}

void GS2XLLAudioProcessor::changeProgramName(int index, const juce::String& newName) {
    osController_.getProgram(index).name = newName.toStdString();
}

void GS2XLLAudioProcessor::getStateInformation(juce::MemoryBlock& destData) {
    juce::ValueTree state("GS2XLLState");
    state.setProperty("mainVolume", osController_.getMainVolumeNorm(), nullptr);
    state.setProperty("recGain", osController_.getRecGainNorm(), nullptr);
    state.setProperty("qLink", osController_.getQLinkNorm(), nullptr);
    state.setProperty("tempo", sequencer_.getTempo(), nullptr);
    state.setProperty("swing", sequencer_.timingCorrect.swingPercent, nullptr);
    state.setProperty("tc", static_cast<int>(sequencer_.timingCorrect.noteValue), nullptr);
    state.setProperty("fx1Type", static_cast<int>(effectsEngine_.fx1.type), nullptr);
    state.setProperty("fx2Type", static_cast<int>(effectsEngine_.fx2.type), nullptr);
    state.setProperty("masterEqOn", effectsEngine_.master.eqEnabled, nullptr);
    state.setProperty("masterCompOn", effectsEngine_.master.compEnabled, nullptr);
    if (auto xml = state.createXml()) {
        copyXmlToBinary(*xml, destData);
    }
}

void GS2XLLAudioProcessor::setStateInformation(const void* data, int sizeInBytes) {
    if (auto xml = getXmlFromBinary(data, sizeInBytes)) {
        auto state = juce::ValueTree::fromXml(*xml);
        if (state.isValid()) {
            osController_.onMainVolumeChanged(static_cast<float>(state.getProperty("mainVolume", 0.80f)));
            osController_.onRecGainChanged(static_cast<float>(state.getProperty("recGain", 0.50f)));
            osController_.onQLinkSliderMoved(static_cast<float>(state.getProperty("qLink", 0.85f)));
            sequencer_.setTempo(static_cast<double>(state.getProperty("tempo", 120.0)));
            sequencer_.timingCorrect.swingPercent = static_cast<int>(state.getProperty("swing", 50));
            sequencer_.timingCorrect.noteValue = static_cast<TimingCorrectValue>(static_cast<int>(state.getProperty("tc", 3)));
            effectsEngine_.fx1.type = static_cast<EffectType>(static_cast<int>(state.getProperty("fx1Type", 0)));
            effectsEngine_.fx2.type = static_cast<EffectType>(static_cast<int>(state.getProperty("fx2Type", 0)));
            effectsEngine_.master.eqEnabled = static_cast<bool>(state.getProperty("masterEqOn", false));
            effectsEngine_.master.compEnabled = static_cast<bool>(state.getProperty("masterCompOn", false));
        }
    }
}

juce::AudioProcessorEditor* GS2XLLAudioProcessor::createEditor() {
    return new GS2XLLAudioProcessorEditor(*this);
}

} // namespace gs2xll

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() {
    return new gs2xll::GS2XLLAudioProcessor();
}
