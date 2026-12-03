#pragma once

#include <atomic>
#include <functional>
#include <string>
#include <thread>

namespace gs2xll {

// ============================================================================
// Native Windows 11 WASAPI System Audio Loopback Capture ("PC AUDIO")
// Captures whatever audio is playing through the Windows default playback device
// (YouTube, Spotify, Chrome, VLC, DAWs, games) using AUDCLNT_STREAMFLAGS_LOOPBACK.
// Works even when GS-2XLL uses ASIO and even when "Mute audio input" is enabled!
// ============================================================================
class WasapiLoopbackCapture {
public:
    using AudioCallback = std::function<void(const float* left, const float* right,
                                             int numFrames, double sampleRate)>;

    WasapiLoopbackCapture() = default;
    ~WasapiLoopbackCapture();

    WasapiLoopbackCapture(const WasapiLoopbackCapture&) = delete;
    WasapiLoopbackCapture& operator=(const WasapiLoopbackCapture&) = delete;

    // Starts background loopback capture if not already running. Returns true if active.
    bool start(AudioCallback cb);

    // Stops background loopback capture and joins worker thread safely.
    void stop();

    bool isRunning() const { return running_.load(); }
    double getSampleRate() const { return sampleRate_.load(); }
    std::string getLastError() const;

private:
    void captureThreadFunc();

    std::atomic<bool> running_{ false };
    std::atomic<double> sampleRate_{ 48000.0 };
    AudioCallback callback_;
    std::thread worker_;
    std::string lastError_;
};

} // namespace gs2xll
