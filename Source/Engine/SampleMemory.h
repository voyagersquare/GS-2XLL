#pragma once

#include "MpcTypes.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_audio_basics/juce_audio_basics.h>
#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace gs2xll {

struct SampleItem {
    std::string name;
    bool isStereo = true;
    bool isFlashPreset = false;
    double sampleRate = kNativeSampleRate;

    // 16-bit quantized float storage (-1.0..+1.0) at 44.1 kHz
    std::vector<float> left;
    std::vector<float> right;

    int startSample = 0;
    int endSample   = 0;
    int loopStart   = 0;
    bool loopEnabled = false;
    int rootTuneCents = 0; // -1200..+1200

    int lengthSamples() const { return static_cast<int>(left.size()); }

    // Authentic 16-bit PCM RAM footprint (2 bytes per sample * channels)
    size_t memoryBytes() const {
        return left.size() * 2u * (isStereo ? 2u : 1u);
    }
};

class SampleMemory {
public:
    SampleMemory();

    // Initialize built-in 5 MB Flash ROM preset drum & instrument kit
    void buildFactoryFlashBank();

    // Memory specs (16 MB standard vs 128 MB EXM128)
    void setExpandedRam128MB(bool expanded) { expandedRam128_.store(expanded); }
    bool isExpandedRam128MB() const { return expandedRam128_.load(); }
    size_t totalRamBytes() const { return expandedRam128_.load() ? kRamExpandedBytes : kRamStandardBytes; }
    size_t usedRamBytes() const;
    size_t freeRamBytes() const;
    double freeMonoSeconds() const;

    // Sample pool access (thread-safe shared_ptr snapshot for lock-free audio reading)
    int getNumSamples() const;
    std::shared_ptr<const SampleItem> getSample(int index) const;
    int findSampleByName(const std::string& name) const;
    int addSample(std::shared_ptr<SampleItem> item);
    bool deleteSample(int index);
    int copySample(int index, const std::string& newName);
    void purgeUnusedSamples(const std::vector<bool>& usedMask);
    void clearAll();

    // TRIM Mode parameters & destructive editing operations (Chapter 11 of MPC500 Manual)
    void setTrimPoints(int index, int start, int end, int loopStart, bool loopOn);
    bool trimDiscard(int index);
    int  trimExtract(int index, const std::string& newName);
    bool trimNormalize(int index);
    bool trimReverse(int index);
    bool trimTimeStretch(int index, double ratio); // 0.5 .. 2.0

    // WAV / AIFF / FLAC File I/O (Virtual CF Card / Local Disk)
    int loadAudioFile(const juce::File& file);
    bool saveSampleToWav(int index, const juce::File& destFile) const;

    // RECORD Mode: Live Audio Input Sampling & Main Out Resampling (Chapter 10)
    void armRecording(RecordInputMode mode, float thresholdDb, float maxSeconds);
    void startRecordingNow();
    void stopRecordingAndCommit(const std::string& sampleName, int& outNewSampleIndex);
    void cancelRecording();
    bool isArmed() const { return recArmed_.load(); }
    bool isRecording() const { return recActive_.load(); }
    float getInputMeterPeak() const { return inputMeterPeak_.load(); }
    float getRecordedSeconds() const {
        double sr = recHostRateAtomic_.load();
        return (sr > 0.0) ? static_cast<float>(recordedSamples_.load() / sr) : 0.0f;
    }
    RecordInputMode getRecordMode() const { return recMode_.load(); }

    // Called from audio thread during processBlock (ignored when in PcLoopback mode)
    void setMonitorInputMode(RecordInputMode mode) { recMode_.store(mode); }
    void processRecordAudio(const float* inL, const float* inR,
                            const float* mainL, const float* mainR,
                            int numSamples, float recGainLinear, double hostSampleRate);

    // Called from Windows WASAPI Loopback capture thread when RecordInputMode::PcLoopback is active
    void processLoopbackAudio(const float* lbL, const float* lbR,
                              int numSamples, float recGainLinear, double loopbackSampleRate);

private:
    static float quantize16Bit(float s);
    static void resampleLinear(const std::vector<float>& src, double srcRate,
                               std::vector<float>& dst, double dstRate);

    mutable std::mutex mutex_;
    std::vector<std::shared_ptr<SampleItem>> samples_;
    std::atomic<bool> expandedRam128_{ true }; // Default 128MB EXM128 installed (toggleable to 16MB in OTHER!)

    // Live Recording / Resampling state
    std::atomic<bool> recArmed_{ false };
    std::atomic<bool> recActive_{ false };
    std::atomic<RecordInputMode> recMode_{ RecordInputMode::PcLoopback };
    std::atomic<float> recThresholdLinear_{ 0.02f };
    std::atomic<float> inputMeterPeak_{ 0.0f };
    std::atomic<int> recordedSamples_{ 0 };
    std::atomic<double> recHostRateAtomic_{ 44100.0 };
    float recMaxSeconds_ = 10.0f;
    int recMaxSamples_ = 44100 * 30;
    std::mutex recMutex_;
    std::vector<float> recBufL_;
    std::vector<float> recBufR_;
    double recHostRate_ = 44100.0;

    juce::AudioFormatManager formatManager_;
};

} // namespace gs2xll
