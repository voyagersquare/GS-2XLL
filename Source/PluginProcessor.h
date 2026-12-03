#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "Engine/SampleMemory.h"
#include "Engine/VoiceEngine.h"
#include "Engine/EffectsEngine.h"
#include "Engine/SequencerEngine.h"
#include "Engine/MpcOsController.h"
#include <mutex>
#include <vector>

namespace gs2xll {

class GS2XLLAudioProcessor : public juce::AudioProcessor {
public:
    GS2XLLAudioProcessor();
    ~GS2XLLAudioProcessor() override = default;

    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;

    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "GS-2XLL"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return true; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 3.0; }

    int getNumPrograms() override { return kMaxPrograms; }
    int getCurrentProgram() override { return osController_.getCurrentProgramIndex(); }
    void setCurrentProgram(int index) override;
    const juce::String getProgramName(int index) override;
    void changeProgramName(int index, const juce::String& newName) override;

    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

    // Access to hardware engine subsystems for Editor
    SampleMemory&     getSampleMemory() { return sampleMemory_; }
    VoiceEngine&      getVoiceEngine()  { return voiceEngine_; }
    EffectsEngine&    getEffectsEngine(){ return effectsEngine_; }
    SequencerEngine&  getSequencer()    { return sequencer_; }
    MpcOsController&  getOsController() { return osController_; }

    juce::AudioProcessorValueTreeState apvts;

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    SampleMemory     sampleMemory_;
    VoiceEngine      voiceEngine_;
    EffectsEngine    effectsEngine_;
    SequencerEngine  sequencer_;
    MpcOsController  osController_;

    // Pre-allocated audio scratch buffers (zero heap allocation in processBlock!)
    std::vector<float> dryL_, dryR_;
    std::vector<float> fx1L_, fx1R_;
    std::vector<float> fx2L_, fx2R_;

    // Thread-safe outgoing MIDI queue from Sequencer / Pads -> DAW MIDI Out
    struct OutMidiMsg { int ch, note, vel; bool noteOn; };
    std::mutex midiOutMutex_;
    std::vector<OutMidiMsg> pendingMidiOut_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(GS2XLLAudioProcessor)
};

} // namespace gs2xll
