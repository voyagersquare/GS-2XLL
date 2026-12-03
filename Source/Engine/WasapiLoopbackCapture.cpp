#include "WasapiLoopbackCapture.h"
#include <algorithm>
#include <cstring>
#include <vector>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <combaseapi.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <mmreg.h>
#include <ks.h>
#include <ksmedia.h>
#endif

namespace gs2xll {

WasapiLoopbackCapture::~WasapiLoopbackCapture() {
    stop();
}

std::string WasapiLoopbackCapture::getLastError() const {
    return lastError_;
}

bool WasapiLoopbackCapture::start(AudioCallback cb) {
    if (running_.load()) {
        return true;
    }
    stop(); // Ensure any prior finished thread is joined
    callback_ = std::move(cb);
    lastError_.clear();

#if defined(_WIN32)
    running_.store(true);
    worker_ = std::thread([this]() { captureThreadFunc(); });
    return true;
#else
    lastError_ = "WINDOWS ONLY";
    return false;
#endif
}

void WasapiLoopbackCapture::stop() {
    running_.store(false);
    if (worker_.joinable()) {
        worker_.join();
    }
}

void WasapiLoopbackCapture::captureThreadFunc() {
#if defined(_WIN32)
    // Standard WAVEFORMATEXTENSIBLE SubFormat GUIDs (avoids external uuid/initguid linkage issues)
    static constexpr GUID kSubFormatFloat = {
        0x00000003, 0x0000, 0x0010, { 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 }
    };
    static constexpr GUID kSubFormatPcm = {
        0x00000001, 0x0000, 0x0010, { 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 }
    };

    HRESULT hrCo = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool comInitialized = SUCCEEDED(hrCo);

    IMMDeviceEnumerator* enumerator = nullptr;
    IMMDevice* device = nullptr;
    IAudioClient* audioClient = nullptr;
    IAudioCaptureClient* captureClient = nullptr;
    WAVEFORMATEX* pwfx = nullptr;

    auto cleanup = [&]() {
        if (audioClient)   { audioClient->Stop(); }
        if (captureClient) { captureClient->Release(); captureClient = nullptr; }
        if (audioClient)   { audioClient->Release(); audioClient = nullptr; }
        if (device)        { device->Release(); device = nullptr; }
        if (enumerator)    { enumerator->Release(); enumerator = nullptr; }
        if (pwfx)          { CoTaskMemFree(pwfx); pwfx = nullptr; }
        if (comInitialized) { CoUninitialize(); }
    };

    HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                  __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&enumerator));
    if (FAILED(hr) || !enumerator) {
        lastError_ = "NO AUDIO ENUM";
        cleanup();
        running_.store(false);
        return;
    }

    // Capture the default Windows playback device (YouTube, Spotify, Chrome, VLC, games, etc.)
    hr = enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device);
    if (FAILED(hr) || !device) {
        lastError_ = "NO PLAYBACK DEV";
        cleanup();
        running_.store(false);
        return;
    }

    hr = device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&audioClient));
    if (FAILED(hr) || !audioClient) {
        lastError_ = "ACTIVATE FAIL";
        cleanup();
        running_.store(false);
        return;
    }

    hr = audioClient->GetMixFormat(&pwfx);
    if (FAILED(hr) || !pwfx) {
        lastError_ = "NO MIX FORMAT";
        cleanup();
        running_.store(false);
        return;
    }

    const double sr = static_cast<double>(pwfx->nSamplesPerSec);
    const int numCh = std::max(1, static_cast<int>(pwfx->nChannels));
    const int bitsPerSample = static_cast<int>(pwfx->wBitsPerSample);
    sampleRate_.store(sr > 0.0 ? sr : 48000.0);

    bool isFloat = (pwfx->wFormatTag == WAVE_FORMAT_IEEE_FLOAT);
    bool isPcm   = (pwfx->wFormatTag == WAVE_FORMAT_PCM);
    if (pwfx->wFormatTag == WAVE_FORMAT_EXTENSIBLE && pwfx->cbSize >= 22) {
        const auto* ext = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(pwfx);
        if (std::memcmp(&ext->SubFormat, &kSubFormatFloat, sizeof(GUID)) == 0) {
            isFloat = true;
        } else if (std::memcmp(&ext->SubFormat, &kSubFormatPcm, sizeof(GUID)) == 0) {
            isPcm = true;
        }
    }

    // 2-second shared-mode loopback ring buffer (20,000,000 * 100ns) prevents any packet drops
    const REFERENCE_TIME hnsRequestedDuration = 20000000;
    hr = audioClient->Initialize(AUDCLNT_SHAREMODE_SHARED,
                                 AUDCLNT_STREAMFLAGS_LOOPBACK,
                                 hnsRequestedDuration,
                                 0,
                                 pwfx,
                                 nullptr);
    if (FAILED(hr)) {
        lastError_ = "LOOPBACK INIT";
        cleanup();
        running_.store(false);
        return;
    }

    hr = audioClient->GetService(__uuidof(IAudioCaptureClient), reinterpret_cast<void**>(&captureClient));
    if (FAILED(hr) || !captureClient) {
        lastError_ = "CAPTURE SVC";
        cleanup();
        running_.store(false);
        return;
    }

    hr = audioClient->Start();
    if (FAILED(hr)) {
        lastError_ = "START FAILED";
        cleanup();
        running_.store(false);
        return;
    }

    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);

    std::vector<float> bufL;
    std::vector<float> bufR;
    bufL.reserve(4096);
    bufR.reserve(4096);

    int emptyPolls = 0;

    while (running_.load()) {
        Sleep(3);

        UINT32 packetLength = 0;
        hr = captureClient->GetNextPacketSize(&packetLength);
        if (FAILED(hr)) {
            break;
        }

        if (packetLength == 0) {
            // NEVER inject fake zero frames into the recording buffer!
            // WASAPI delivers contiguous 10 ms packets; empty poll simply means
            // the next packet has not arrived yet. Only decay the VU meter after ~100 ms idle.
            if (++emptyPolls >= 25) {
                emptyPolls = 0;
                if (callback_) {
                    callback_(nullptr, nullptr, 0, sr);
                }
            }
            continue;
        }
        emptyPolls = 0;

        while (packetLength > 0 && running_.load()) {
            BYTE* pData = nullptr;
            UINT32 numFramesAvailable = 0;
            DWORD flags = 0;

            hr = captureClient->GetBuffer(&pData, &numFramesAvailable, &flags, nullptr, nullptr);
            if (FAILED(hr)) {
                break;
            }

            if (numFramesAvailable > 0) {
                const size_t n = static_cast<size_t>(numFramesAvailable);
                bufL.resize(n);
                bufR.resize(n);

                if ((flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0 || pData == nullptr) {
                    std::fill(bufL.begin(), bufL.end(), 0.0f);
                    std::fill(bufR.begin(), bufR.end(), 0.0f);
                } else if (isFloat && bitsPerSample == 32) {
                    const auto* f = reinterpret_cast<const float*>(pData);
                    for (size_t i = 0; i < n; ++i) {
                        const float l = f[i * static_cast<size_t>(numCh)];
                        const float r = (numCh > 1) ? f[i * static_cast<size_t>(numCh) + 1] : l;
                        bufL[i] = l;
                        bufR[i] = r;
                    }
                } else if (isPcm && bitsPerSample == 16) {
                    const auto* s16 = reinterpret_cast<const int16_t*>(pData);
                    constexpr float kScale16 = 1.0f / 32768.0f;
                    for (size_t i = 0; i < n; ++i) {
                        const float l = static_cast<float>(s16[i * static_cast<size_t>(numCh)]) * kScale16;
                        const float r = (numCh > 1) ? static_cast<float>(s16[i * static_cast<size_t>(numCh) + 1]) * kScale16 : l;
                        bufL[i] = l;
                        bufR[i] = r;
                    }
                } else if (isPcm && bitsPerSample == 32) {
                    const auto* s32 = reinterpret_cast<const int32_t*>(pData);
                    constexpr float kScale32 = 1.0f / 2147483648.0f;
                    for (size_t i = 0; i < n; ++i) {
                        const float l = static_cast<float>(s32[i * static_cast<size_t>(numCh)]) * kScale32;
                        const float r = (numCh > 1) ? static_cast<float>(s32[i * static_cast<size_t>(numCh) + 1]) * kScale32 : l;
                        bufL[i] = l;
                        bufR[i] = r;
                    }
                } else if (isPcm && bitsPerSample == 24) {
                    constexpr float kScale24 = 1.0f / 8388608.0f;
                    const size_t frameBytes = static_cast<size_t>(numCh) * 3u;
                    auto read24 = [](const BYTE* p) -> float {
                        int32_t v = (static_cast<int32_t>(p[0])) |
                                    (static_cast<int32_t>(p[1]) << 8) |
                                    (static_cast<int32_t>(static_cast<int8_t>(p[2])) << 16);
                        return static_cast<float>(v) * kScale24;
                    };
                    for (size_t i = 0; i < n; ++i) {
                        const BYTE* fp = pData + i * frameBytes;
                        const float l = read24(fp);
                        const float r = (numCh > 1) ? read24(fp + 3) : l;
                        bufL[i] = l;
                        bufR[i] = r;
                    }
                } else {
                    std::fill(bufL.begin(), bufL.end(), 0.0f);
                    std::fill(bufR.begin(), bufR.end(), 0.0f);
                }

                if (callback_) {
                    callback_(bufL.data(), bufR.data(), static_cast<int>(numFramesAvailable), sr);
                }
            }

            captureClient->ReleaseBuffer(numFramesAvailable);

            hr = captureClient->GetNextPacketSize(&packetLength);
            if (FAILED(hr)) {
                break;
            }
        }
    }

    cleanup();
#endif
}

} // namespace gs2xll
