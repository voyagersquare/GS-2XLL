#include "SampleMemory.h"
#include <algorithm>
#include <cmath>
#include <random>

namespace gs2xll {

static constexpr double kPi = 3.14159265358979323846;

SampleMemory::SampleMemory() {
    formatManager_.registerBasicFormats();
    // Start completely clean with empty RAM (zero factory presets!)
}

float SampleMemory::quantize16Bit(float s) {
    s = std::clamp(s, -1.0f, 1.0f);
    return std::round(s * 32767.0f) / 32767.0f;
}

void SampleMemory::resampleLinear(const std::vector<float>& src, double srcRate,
                                  std::vector<float>& dst, double dstRate) {
    if (src.empty()) { dst.clear(); return; }
    if (std::abs(srcRate - dstRate) < 1.0) {
        dst.resize(src.size());
        for (size_t i = 0; i < src.size(); ++i)
            dst[i] = quantize16Bit(src[i]);
        return;
    }
    const double ratio = srcRate / dstRate;
    const size_t n = src.size();
    const size_t outLen = std::max<size_t>(1, static_cast<size_t>(std::llround(n / ratio)));
    dst.resize(outLen);
    for (size_t i = 0; i < outLen; ++i) {
        const double pos = i * ratio;
        const size_t i1 = std::min(static_cast<size_t>(pos), n - 1);
        const size_t i0 = (i1 > 0) ? (i1 - 1) : 0;
        const size_t i2 = std::min(i1 + 1, n - 1);
        const size_t i3 = std::min(i1 + 2, n - 1);
        const float t = static_cast<float>(pos - static_cast<double>(i1));
        const float y0 = src[i0], y1 = src[i1], y2 = src[i2], y3 = src[i3];
        // 4-point Catmull-Rom cubic interpolation
        const float c0 = y1;
        const float c1 = 0.5f * (y2 - y0);
        const float c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
        const float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
        const float v = ((c3 * t + c2) * t + c1) * t + c0;
        dst[i] = quantize16Bit(v);
    }
}

void SampleMemory::buildFactoryFlashBank() {
    std::lock_guard<std::mutex> lock(mutex_);
    samples_.clear();

    const int sr = static_cast<int>(kNativeSampleRate);
    std::mt19937 rng(20060500);
    std::uniform_real_distribution<float> noise(-1.0f, 1.0f);

    auto makeItem = [&](const std::string& name, int len, bool stereo = true) {
        auto item = std::make_shared<SampleItem>();
        item->name = name;
        item->isStereo = stereo;
        item->isFlashPreset = true;
        item->sampleRate = kNativeSampleRate;
        item->left.assign(static_cast<size_t>(len), 0.0f);
        item->right.assign(static_cast<size_t>(len), 0.0f);
        item->startSample = 0;
        item->endSample = len;
        item->loopStart = 0;
        return item;
    };

    auto finalize = [&](std::shared_ptr<SampleItem> item, float gain = 0.92f) {
        float peak = 1e-6f;
        for (size_t i = 0; i < item->left.size(); ++i) {
            peak = std::max(peak, std::max(std::abs(item->left[i]), std::abs(item->right[i])));
        }
        float scale = gain / peak;
        for (size_t i = 0; i < item->left.size(); ++i) {
            item->left[i]  = quantize16Bit(std::tanh(item->left[i] * scale * 1.15f));
            item->right[i] = quantize16Bit(std::tanh(item->right[i] * scale * 1.15f));
        }
        samples_.push_back(std::move(item));
    };

    // 0: KICK_BOOM (Classic punchy MPC boom-bap kick)
    {
        auto s = makeItem("KICK_BOOM", int(sr * 0.42));
        double phase = 0.0;
        for (int i = 0; i < s->lengthSamples(); ++i) {
            double t = double(i) / sr;
            double freq = 46.0 + 175.0 * std::exp(-t * 36.0);
            phase += 2.0 * kPi * freq / sr;
            double body = std::sin(phase) * std::exp(-t * 7.8);
            double click = (t < 0.008) ? (std::sin(2.0 * kPi * 1600.0 * t) * (1.0 - t / 0.008) * 0.45 + noise(rng) * 0.25 * (1.0 - t / 0.008)) : 0.0;
            float v = float(body + click);
            s->left[i] = s->right[i] = v;
        }
        finalize(s, 0.96f);
    }

    // 1: SNARE_CRISP (Tight hip-hop acoustic/layered snare)
    {
        auto s = makeItem("SNARE_CRISP", int(sr * 0.28));
        double p1 = 0.0, p2 = 0.0;
        float hpPrev = 0.0f, hpOut = 0.0f;
        for (int i = 0; i < s->lengthSamples(); ++i) {
            double t = double(i) / sr;
            p1 += 2.0 * kPi * (192.0 + 95.0 * std::exp(-t * 55.0)) / sr;
            p2 += 2.0 * kPi * 338.0 / sr;
            double tone = (std::sin(p1) * 0.75 + std::sin(p2) * 0.35) * std::exp(-t * 22.0);
            float n = noise(rng);
            hpOut = 0.82f * (hpOut + n - hpPrev);
            hpPrev = n;
            double snap = hpOut * std::exp(-t * 14.5) * 0.95;
            s->left[i]  = float(tone + snap * 0.98);
            s->right[i] = float(tone + snap * 1.02);
        }
        finalize(s, 0.94f);
    }

    // 2: CLAP_MPC (Multi-burst classic studio clap)
    {
        auto s = makeItem("CLAP_MPC", int(sr * 0.32));
        float bpL = 0.0f, bpR = 0.0f, lpL = 0.0f, lpR = 0.0f;
        for (int i = 0; i < s->lengthSamples(); ++i) {
            double t = double(i) / sr;
            double env = 0.0;
            for (double burst : { 0.0, 0.011, 0.022, 0.032 }) {
                if (t >= burst) env += std::exp(-(t - burst) * (burst < 0.03 ? 135.0 : 12.0));
            }
            float nL = noise(rng), nR = noise(rng);
            lpL += 0.25f * (nL - lpL); bpL = nL - lpL * 0.85f;
            lpR += 0.25f * (nR - lpR); bpR = nR - lpR * 0.85f;
            s->left[i]  = float(bpL * env);
            s->right[i] = float(bpR * env);
        }
        finalize(s, 0.90f);
    }

    // 3: HIHAT_CLSD (Tight metallic closed hi-hat)
    {
        auto s = makeItem("HIHAT_CLSD", int(sr * 0.095));
        const double freqs[6] = { 296.0, 371.0, 447.0, 563.0, 681.0, 814.0 };
        float prev = 0.0f, hp = 0.0f;
        for (int i = 0; i < s->lengthSamples(); ++i) {
            double t = double(i) / sr;
            double metal = 0.0;
            for (double f : freqs) metal += (std::sin(2.0 * kPi * f * t) > 0.0 ? 1.0 : -1.0);
            float raw = float(metal * 0.14 + noise(rng) * 0.55);
            hp = 0.92f * (hp + raw - prev);
            prev = raw;
            float env = float(std::exp(-t * 52.0));
            s->left[i] = hp * env;
            s->right[i] = hp * env * 0.97f;
        }
        finalize(s, 0.84f);
    }

    // 4: HIHAT_OPEN (Sizzling open hi-hat)
    {
        auto s = makeItem("HIHAT_OPEN", int(sr * 0.48));
        const double freqs[6] = { 302.0, 389.0, 468.0, 588.0, 712.0, 864.0 };
        float prevL = 0.0f, hpL = 0.0f, prevR = 0.0f, hpR = 0.0f;
        for (int i = 0; i < s->lengthSamples(); ++i) {
            double t = double(i) / sr;
            double metal = 0.0;
            for (double f : freqs) metal += (std::sin(2.0 * kPi * f * t) > 0.0 ? 1.0 : -1.0);
            float rL = float(metal * 0.12 + noise(rng) * 0.60);
            float rR = float(metal * 0.12 + noise(rng) * 0.60);
            hpL = 0.91f * (hpL + rL - prevL); prevL = rL;
            hpR = 0.91f * (hpR + rR - prevR); prevR = rR;
            float env = float(std::exp(-t * 6.8));
            s->left[i] = hpL * env;
            s->right[i] = hpR * env;
        }
        finalize(s, 0.82f);
    }

    // 5: RIMSHOT (Woody click rimshot)
    {
        auto s = makeItem("RIMSHOT", int(sr * 0.09));
        for (int i = 0; i < s->lengthSamples(); ++i) {
            double t = double(i) / sr;
            double v = (std::sin(2.0 * kPi * 440.0 * t) * 0.55 +
                        std::sin(2.0 * kPi * 1680.0 * t) * 0.65 +
                        noise(rng) * 0.25) * std::exp(-t * 65.0);
            s->left[i] = s->right[i] = float(v);
        }
        finalize(s, 0.88f);
    }

    // 6: TOM_LOW
    // 7: TOM_MID
    // 8: TOM_HIGH
    const std::pair<const char*, double> toms[3] = {
        {"TOM_LOW", 82.0}, {"TOM_MID", 122.0}, {"TOM_HIGH", 174.0}
    };
    for (auto [tname, baseF] : toms) {
        auto s = makeItem(tname, int(sr * 0.36));
        double phase = 0.0;
        for (int i = 0; i < s->lengthSamples(); ++i) {
            double t = double(i) / sr;
            double f = baseF * (1.0 + 0.65 * std::exp(-t * 24.0));
            phase += 2.0 * kPi * f / sr;
            double v = std::sin(phase) * std::exp(-t * 8.5) +
                       std::sin(phase * 1.52) * 0.22 * std::exp(-t * 18.0);
            s->left[i] = s->right[i] = float(v);
        }
        finalize(s, 0.90f);
    }

    // 9: KICK_808 (Deep sustained 808 sub kick)
    {
        auto s = makeItem("KICK_808", int(sr * 0.85));
        double phase = 0.0;
        for (int i = 0; i < s->lengthSamples(); ++i) {
            double t = double(i) / sr;
            double f = 41.2 + 120.0 * std::exp(-t * 44.0);
            phase += 2.0 * kPi * f / sr;
            double env = std::min(1.0, t / 0.003) * std::exp(-t * 2.9);
            float v = float(std::sin(phase) * env);
            s->left[i] = s->right[i] = v;
        }
        finalize(s, 0.96f);
    }

    // 10: CRASH_CYM (Wide stereo crash)
    {
        auto s = makeItem("CRASH_CYM", int(sr * 1.15));
        float pL = 0.0f, hL = 0.0f, pR = 0.0f, hR = 0.0f;
        for (int i = 0; i < s->lengthSamples(); ++i) {
            double t = double(i) / sr;
            float nL = noise(rng), nR = noise(rng);
            hL = 0.88f * (hL + nL - pL); pL = nL;
            hR = 0.88f * (hR + nR - pR); pR = nR;
            double ring = std::sin(2.0 * kPi * 1120.0 * t) * 0.12 + std::sin(2.0 * kPi * 2430.0 * t) * 0.08;
            float env = float(std::exp(-t * 2.6));
            s->left[i]  = float((hL * 0.85 + ring) * env);
            s->right[i] = float((hR * 0.85 - ring * 0.7) * env);
        }
        finalize(s, 0.80f);
    }

    // 11: SHAKER (Rhythmic crisp shaker)
    {
        auto s = makeItem("SHAKER", int(sr * 0.13));
        float p = 0.0f, h = 0.0f;
        for (int i = 0; i < s->lengthSamples(); ++i) {
            double t = double(i) / sr;
            float n = noise(rng);
            h = 0.93f * (h + n - p); p = n;
            double env = std::sin(kPi * std::min(1.0, t / 0.035)) * std::exp(-std::max(0.0, t - 0.02) * 32.0);
            s->left[i] = s->right[i] = float(h * env);
        }
        finalize(s, 0.78f);
    }

    // ---- BANK B (Melodic Chops, Bass, Percussion) ----
    // 12: CHORD_CM7 (Warm electric piano Cm7 stab)
    // 13: CHORD_FM7 (Warm electric piano Fm7 stab)
    // 14: CHORD_GM7 (Warm electric piano Gm7 stab)
    auto addRhodesChord = [&](const char* cname, const std::vector<double>& freqs) {
        auto s = makeItem(cname, int(sr * 0.95));
        for (int i = 0; i < s->lengthSamples(); ++i) {
            double t = double(i) / sr;
            double env = std::min(1.0, t / 0.008) * std::exp(-t * 2.4);
            double tineEnv = std::exp(-t * 16.0);
            double sumL = 0.0, sumR = 0.0;
            for (size_t k = 0; k < freqs.size(); ++k) {
                double f = freqs[k];
                double tremL = 1.0 + 0.14 * std::sin(2.0 * kPi * 4.5 * t);
                double tremR = 1.0 - 0.14 * std::sin(2.0 * kPi * 4.5 * t);
                double v = std::sin(2.0 * kPi * f * t) * 0.7 +
                           std::sin(2.0 * kPi * f * 2.0 * t) * 0.20 * tineEnv +
                           std::sin(2.0 * kPi * f * 7.0 * t) * 0.08 * tineEnv;
                sumL += v * tremL;
                sumR += v * tremR;
            }
            s->left[i]  = float(sumL * env);
            s->right[i] = float(sumR * env);
        }
        finalize(s, 0.85f);
    };
    addRhodesChord("CHORD_CM7", { 261.63, 311.13, 392.00, 466.16 });
    addRhodesChord("CHORD_FM7", { 174.61, 207.65, 261.63, 311.13 });
    addRhodesChord("CHORD_GM7", { 196.00, 233.08, 293.66, 349.23 });

    // 15: BASS_SUB_C & 16: BASS_SUB_G & 17: BASS_SUB_F
    const std::pair<const char*, double> basses[3] = {
        {"BASS_C", 65.41}, {"BASS_F", 87.31}, {"BASS_G", 98.00}
    };
    for (auto [bname, bf] : basses) {
        auto s = makeItem(bname, int(sr * 0.65));
        float lp = 0.0f;
        for (int i = 0; i < s->lengthSamples(); ++i) {
            double t = double(i) / sr;
            double saw = 2.0 * std::fmod(t * bf, 1.0) - 1.0;
            double sub = std::sin(2.0 * kPi * bf * t);
            float raw = float(saw * 0.55 + sub * 0.75);
            float cut = float(0.06 + 0.18 * std::exp(-t * 8.0));
            lp += cut * (raw - lp);
            double env = std::min(1.0, t / 0.005) * std::exp(-t * 3.1);
            s->left[i] = s->right[i] = float(lp * env);
        }
        finalize(s, 0.92f);
    }

    // 18: BRASS_HIT (Classic hip-hop orchestra brass stab)
    {
        auto s = makeItem("BRASS_HIT", int(sr * 0.45));
        const double freqs[4] = { 130.81, 196.00, 261.63, 311.13 };
        float lpL = 0.0f, lpR = 0.0f;
        for (int i = 0; i < s->lengthSamples(); ++i) {
            double t = double(i) / sr;
            double rawL = 0.0, rawR = 0.0;
            for (double f : freqs) {
                rawL += (2.0 * std::fmod(t * f * 1.003, 1.0) - 1.0);
                rawR += (2.0 * std::fmod(t * f * 0.997, 1.0) - 1.0);
            }
            float c = float(0.08 + 0.35 * std::exp(-t * 9.0));
            lpL += c * (float(rawL) - lpL);
            lpR += c * (float(rawR) - lpR);
            double env = std::min(1.0, t / 0.014) * std::exp(-t * 5.2);
            s->left[i] = float(lpL * env);
            s->right[i] = float(lpR * env);
        }
        finalize(s, 0.88f);
    }

    // 19: CONGA_HI
    {
        auto s = makeItem("CONGA_HI", int(sr * 0.24));
        double phase = 0.0;
        for (int i = 0; i < s->lengthSamples(); ++i) {
            double t = double(i) / sr;
            double f = 248.0 * (1.0 + 0.35 * std::exp(-t * 38.0));
            phase += 2.0 * kPi * f / sr;
            double v = std::sin(phase) * std::exp(-t * 14.0) + noise(rng) * 0.18 * std::exp(-t * 90.0);
            s->left[i] = s->right[i] = float(v);
        }
        finalize(s, 0.88f);
    }

    // 20: COWBELL
    {
        auto s = makeItem("COWBELL", int(sr * 0.25));
        for (int i = 0; i < s->lengthSamples(); ++i) {
            double t = double(i) / sr;
            double sq1 = std::sin(2.0 * kPi * 545.0 * t) > 0.0 ? 1.0 : -1.0;
            double sq2 = std::sin(2.0 * kPi * 812.0 * t) > 0.0 ? 1.0 : -1.0;
            double v = (sq1 * 0.55 + sq2 * 0.45) * std::exp(-t * 14.5);
            s->left[i] = s->right[i] = float(v);
        }
        finalize(s, 0.84f);
    }

    // 21: RIDE_BELL
    {
        auto s = makeItem("RIDE_BELL", int(sr * 0.72));
        float prev = 0.0f, hp = 0.0f;
        for (int i = 0; i < s->lengthSamples(); ++i) {
            double t = double(i) / sr;
            double bell = std::sin(2.0 * kPi * 1580.0 * t) * 0.4 + std::sin(2.0 * kPi * 2940.0 * t) * 0.3;
            float n = noise(rng);
            hp = 0.90f * (hp + n - prev); prev = n;
            double v = (bell * std::exp(-t * 4.5) + hp * 0.35 * std::exp(-t * 6.5));
            s->left[i] = s->right[i] = float(v);
        }
        finalize(s, 0.80f);
    }

    // 22: FX_SCRATCH
    {
        auto s = makeItem("FX_SCRATCH", int(sr * 0.28));
        double phase = 0.0;
        for (int i = 0; i < s->lengthSamples(); ++i) {
            double t = double(i) / sr;
            double sweep = 320.0 + 1400.0 * std::sin(kPi * t / 0.28);
            phase += 2.0 * kPi * sweep / sr;
            double v = (std::sin(phase) + 0.5 * std::sin(phase * 2.0) + noise(rng) * 0.25) *
                       std::sin(kPi * t / 0.28);
            s->left[i] = s->right[i] = float(v);
        }
        finalize(s, 0.85f);
    }

    // 23: VINYL_NOISE (Loopable vinyl crackle texture)
    {
        auto s = makeItem("VINYL_LOOP", int(sr * 1.5));
        s->loopEnabled = true;
        s->loopStart = 0;
        float lp = 0.0f;
        for (int i = 0; i < s->lengthSamples(); ++i) {
            float n = noise(rng) * 0.10f;
            lp += 0.12f * (n - lp);
            float pop = (std::abs(noise(rng)) > 0.9965f) ? noise(rng) * 0.9f : 0.0f;
            s->left[static_cast<size_t>(i)]  = lp + pop;
            s->right[static_cast<size_t>(i)] = lp * 0.95f + pop * 0.7f;
        }
        finalize(s, 0.45f);
    }

    // ---- BANK C (24..35): 909 House & Electronic Kit ----
    // 24: KICK_909 (Punchy house 909 kick)
    {
        auto s = makeItem("KICK_909", int(sr * 0.34));
        double phase = 0.0;
        for (int i = 0; i < s->lengthSamples(); ++i) {
            double t = double(i) / sr;
            double f = 52.0 + 230.0 * std::exp(-t * 48.0);
            phase += 2.0 * kPi * f / sr;
            double v = std::sin(phase) * std::exp(-t * 9.5) +
                       ((t < 0.004) ? (noise(rng) * 0.55 * (1.0 - t / 0.004)) : 0.0);
            s->left[static_cast<size_t>(i)] = s->right[static_cast<size_t>(i)] = float(v);
        }
        finalize(s, 0.96f);
    }
    // 25: SNARE_909
    {
        auto s = makeItem("SNARE_909", int(sr * 0.24));
        float prev = 0.0f, hp = 0.0f;
        for (int i = 0; i < s->lengthSamples(); ++i) {
            double t = double(i) / sr;
            double body = (std::sin(2.0 * kPi * 185.0 * t) + 0.6 * std::sin(2.0 * kPi * 320.0 * t)) * std::exp(-t * 25.0);
            float n = noise(rng);
            hp = 0.78f * (hp + n - prev); prev = n;
            float v = float(body * 0.65 + hp * std::exp(-t * 16.0));
            s->left[static_cast<size_t>(i)] = s->right[static_cast<size_t>(i)] = v;
        }
        finalize(s, 0.93f);
    }
    // 26: CLAP_909
    {
        auto s = makeItem("CLAP_909", int(sr * 0.29));
        float lp = 0.0f;
        for (int i = 0; i < s->lengthSamples(); ++i) {
            double t = double(i) / sr;
            double env = 0.0;
            for (double b : { 0.0, 0.009, 0.019, 0.028 })
                if (t >= b) env += std::exp(-(t - b) * (b < 0.025 ? 160.0 : 14.0));
            float n = noise(rng);
            lp += 0.30f * (n - lp);
            float v = float((n - lp * 0.7f) * env);
            s->left[static_cast<size_t>(i)] = v;
            s->right[static_cast<size_t>(i)] = v * 0.96f;
        }
        finalize(s, 0.90f);
    }
    // 27: HAT_909_CL & 28: HAT_909_OP
    for (int open = 0; open < 2; ++open) {
        auto s = makeItem(open ? "HAT_909_OP" : "HAT_909_CL", int(sr * (open ? 0.42 : 0.075)));
        float prev = 0.0f, hp = 0.0f;
        for (int i = 0; i < s->lengthSamples(); ++i) {
            double t = double(i) / sr;
            float raw = float(noise(rng) * 0.7 + 0.2 * std::sin(2.0 * kPi * 6120.0 * t) * std::sin(2.0 * kPi * 417.0 * t));
            hp = 0.93f * (hp + raw - prev); prev = raw;
            float env = float(std::exp(-t * (open ? 7.5 : 68.0)));
            s->left[static_cast<size_t>(i)] = hp * env;
            s->right[static_cast<size_t>(i)] = hp * env * (open ? 0.95f : 1.0f);
        }
        finalize(s, 0.84f);
    }
    // 29: TOM_909_LO & 30: TOM_909_HI
    for (int hi = 0; hi < 2; ++hi) {
        auto s = makeItem(hi ? "TOM_909_HI" : "TOM_909_LO", int(sr * 0.30));
        double phase = 0.0, f0 = hi ? 165.0 : 96.0;
        for (int i = 0; i < s->lengthSamples(); ++i) {
            double t = double(i) / sr;
            phase += 2.0 * kPi * (f0 * (1.0 + 0.8 * std::exp(-t * 28.0))) / sr;
            float v = float(std::sin(phase) * std::exp(-t * 10.0));
            s->left[static_cast<size_t>(i)] = s->right[static_cast<size_t>(i)] = v;
        }
        finalize(s, 0.90f);
    }
    // 31: STAB_HOUSE & 32: STAB_MINOR (Classic 90s House organ/synth chord stabs)
    auto addSynthStab = [&](const char* nm, const std::vector<double>& freqs) {
        auto s = makeItem(nm, int(sr * 0.38));
        float lpL = 0.0f, lpR = 0.0f;
        for (int i = 0; i < s->lengthSamples(); ++i) {
            double t = double(i) / sr;
            double vL = 0.0, vR = 0.0;
            for (double f : freqs) {
                vL += (2.0 * std::fmod(t * f * 1.004, 1.0) - 1.0) + 0.5 * std::sin(2.0 * kPi * f * 2.0 * t);
                vR += (2.0 * std::fmod(t * f * 0.996, 1.0) - 1.0) + 0.5 * std::sin(2.0 * kPi * f * 2.0 * t);
            }
            float cut = float(0.08 + 0.42 * std::exp(-t * 12.0));
            lpL += cut * (float(vL) - lpL);
            lpR += cut * (float(vR) - lpR);
            float env = float(std::min(1.0, t / 0.005) * std::exp(-t * 6.5));
            s->left[static_cast<size_t>(i)]  = lpL * env;
            s->right[static_cast<size_t>(i)] = lpR * env;
        }
        finalize(s, 0.86f);
    };
    addSynthStab("STAB_HOUSE", { 220.0, 261.63, 329.63, 392.00 });
    addSynthStab("STAB_MINOR", { 196.0, 233.08, 293.66, 349.23 });
    // 33: ACID_BASS1 & 34: ACID_BASS2 (Resonant 303-style acid bass notes)
    for (int idx = 0; idx < 2; ++idx) {
        auto s = makeItem(idx == 0 ? "ACID_BASS1" : "ACID_BASS2", int(sr * 0.32));
        double bf = (idx == 0) ? 55.0 : 73.42;
        float ic1 = 0.0f, ic2 = 0.0f;
        for (int i = 0; i < s->lengthSamples(); ++i) {
            double t = double(i) / sr;
            float saw = float(2.0 * std::fmod(t * bf, 1.0) - 1.0);
            float fc = float(180.0 + 2800.0 * std::exp(-t * 14.0));
            float g = std::tan(float(kPi) * fc / float(sr));
            float k = 0.35f;
            float a1 = 1.0f / (1.0f + g * (g + k));
            float a2 = g * a1, a3 = g * a2;
            float v3 = saw - ic2;
            float v1 = a1 * ic1 + a2 * v3;
            float v2 = ic2 + a2 * ic1 + a3 * v3;
            ic1 = 2.0f * v1 - ic1; ic2 = 2.0f * v2 - ic2;
            float env = float(std::min(1.0, t / 0.004) * std::exp(-t * 6.0));
            s->left[static_cast<size_t>(i)] = s->right[static_cast<size_t>(i)] = v2 * env;
        }
        finalize(s, 0.90f);
    }
    // 35: RIDE_909
    {
        auto s = makeItem("RIDE_909", int(sr * 0.65));
        float prev = 0.0f, hp = 0.0f;
        for (int i = 0; i < s->lengthSamples(); ++i) {
            double t = double(i) / sr;
            float n = noise(rng);
            hp = 0.92f * (hp + n - prev); prev = n;
            double bell = std::sin(2.0 * kPi * 1940.0 * t) * 0.35 + std::sin(2.0 * kPi * 3620.0 * t) * 0.25;
            float v = float((hp * 0.45 + bell) * std::exp(-t * 4.8));
            s->left[static_cast<size_t>(i)] = s->right[static_cast<size_t>(i)] = v;
        }
        finalize(s, 0.80f);
    }

    // ---- BANK D (36..47): Trap / 808 & Lo-Fi Cinematic Kit ----
    // 36..38: Long tuned 808 Subs (C1, F1, G1)
    const std::pair<const char*, double> subs[3] = {
        {"SUB_808_C", 43.65}, {"SUB_808_F", 58.27}, {"SUB_808_G", 65.41}
    };
    for (auto [sname, sf] : subs) {
        auto s = makeItem(sname, int(sr * 1.10));
        double phase = 0.0;
        for (int i = 0; i < s->lengthSamples(); ++i) {
            double t = double(i) / sr;
            double f = sf + 95.0 * std::exp(-t * 50.0);
            phase += 2.0 * kPi * f / sr;
            double v = std::tanh(std::sin(phase) * 1.65) * std::min(1.0, t / 0.003) * std::exp(-t * 2.1);
            s->left[static_cast<size_t>(i)] = s->right[static_cast<size_t>(i)] = float(v);
        }
        finalize(s, 0.96f);
    }
    // 39: SNARE_TRAP
    {
        auto s = makeItem("SNARE_TRAP", int(sr * 0.19));
        float prev = 0.0f, hp = 0.0f;
        for (int i = 0; i < s->lengthSamples(); ++i) {
            double t = double(i) / sr;
            double tone = std::sin(2.0 * kPi * (235.0 + 130.0 * std::exp(-t * 80.0)) * t) * std::exp(-t * 32.0);
            float n = noise(rng);
            hp = 0.85f * (hp + n - prev); prev = n;
            float v = float(tone * 0.8 + hp * 0.9 * std::exp(-t * 22.0));
            s->left[static_cast<size_t>(i)] = s->right[static_cast<size_t>(i)] = v;
        }
        finalize(s, 0.94f);
    }
    // 40: CLAP_TRAP
    {
        auto s = makeItem("CLAP_TRAP", int(sr * 0.22));
        float prev = 0.0f, hp = 0.0f;
        for (int i = 0; i < s->lengthSamples(); ++i) {
            double t = double(i) / sr;
            double env = 0.0;
            for (double b : { 0.0, 0.008, 0.016 }) if (t >= b) env += std::exp(-(t - b) * (b < 0.015 ? 180.0 : 18.0));
            float n = noise(rng);
            hp = 0.84f * (hp + n - prev); prev = n;
            s->left[static_cast<size_t>(i)] = s->right[static_cast<size_t>(i)] = float(hp * env);
        }
        finalize(s, 0.92f);
    }
    // 41: HAT_TRAP (Razor tight trap hi-hat for Note Repeat rolls!)
    {
        auto s = makeItem("HAT_TRAP", int(sr * 0.055));
        float prev = 0.0f, hp = 0.0f;
        for (int i = 0; i < s->lengthSamples(); ++i) {
            double t = double(i) / sr;
            float n = noise(rng);
            hp = 0.95f * (hp + n - prev); prev = n;
            s->left[static_cast<size_t>(i)] = s->right[static_cast<size_t>(i)] = float(hp * std::exp(-t * 95.0));
        }
        finalize(s, 0.86f);
    }
    // 42: PERC_ZAP
    {
        auto s = makeItem("PERC_ZAP", int(sr * 0.14));
        double phase = 0.0;
        for (int i = 0; i < s->lengthSamples(); ++i) {
            double t = double(i) / sr;
            phase += 2.0 * kPi * (140.0 + 1850.0 * std::exp(-t * 36.0)) / sr;
            s->left[static_cast<size_t>(i)] = s->right[static_cast<size_t>(i)] = float(std::sin(phase) * std::exp(-t * 22.0));
        }
        finalize(s, 0.88f);
    }
    // 43: BELL_DARK (FM minor bell)
    {
        auto s = makeItem("BELL_DARK", int(sr * 0.90));
        for (int i = 0; i < s->lengthSamples(); ++i) {
            double t = double(i) / sr;
            double mod = 2.8 * std::exp(-t * 5.0) * std::sin(2.0 * kPi * 523.25 * 2.756 * t);
            double v = std::sin(2.0 * kPi * 523.25 * t + mod) * std::exp(-t * 3.2);
            s->left[static_cast<size_t>(i)]  = float(v * (0.95 + 0.05 * std::sin(2.0 * kPi * 3.0 * t)));
            s->right[static_cast<size_t>(i)] = float(v * (0.95 - 0.05 * std::sin(2.0 * kPi * 3.0 * t)));
        }
        finalize(s, 0.84f);
    }
    // 44: PAD_LOFI_C & 45: PAD_LOFI_G (Lush warm tape pad chords)
    addRhodesChord("PAD_LOFI_C", { 130.81, 196.00, 246.94, 311.13 });
    addRhodesChord("PAD_LOFI_G", { 146.83, 196.00, 233.08, 293.66 });
    // 46: VOX_CHOP1 (Formant-filtered vocal chop synth)
    {
        auto s = makeItem("VOX_CHOP1", int(sr * 0.36));
        double phase = 0.0;
        for (int i = 0; i < s->lengthSamples(); ++i) {
            double t = double(i) / sr;
            double f0 = 261.63 * (1.0 + 0.03 * std::sin(2.0 * kPi * 5.5 * t));
            phase += 2.0 * kPi * f0 / sr;
            double v = (std::sin(phase) * 0.5 + std::sin(phase * 3.0) * 0.45 + std::sin(phase * 5.0) * 0.25) *
                       std::min(1.0, t / 0.025) * std::exp(-t * 5.5);
            s->left[static_cast<size_t>(i)] = s->right[static_cast<size_t>(i)] = float(v);
        }
        finalize(s, 0.85f);
    }
    // 47: RISER_FX (Filtered stereo noise sweep)
    {
        auto s = makeItem("RISER_FX", int(sr * 1.20));
        float lpL = 0.0f, lpR = 0.0f;
        for (int i = 0; i < s->lengthSamples(); ++i) {
            double t = double(i) / sr;
            double prog = t / 1.20;
            float cut = float(0.02 + 0.55 * prog * prog);
            lpL += cut * (noise(rng) - lpL);
            lpR += cut * (noise(rng) - lpR);
            float env = float(prog * prog * (1.0 - std::max(0.0, (prog - 0.92) / 0.08)));
            s->left[static_cast<size_t>(i)]  = lpL * env;
            s->right[static_cast<size_t>(i)] = lpR * env;
        }
        finalize(s, 0.80f);
    }
}

size_t SampleMemory::usedRamBytes() const {
    std::lock_guard<std::mutex> lock(mutex_);
    size_t sum = 0;
    for (const auto& s : samples_) {
        if (s) sum += s->memoryBytes();
    }
    return sum;
}

size_t SampleMemory::freeRamBytes() const {
    const size_t total = totalRamBytes();
    const size_t used  = usedRamBytes();
    return (used < total) ? (total - used) : 0u;
}

double SampleMemory::freeMonoSeconds() const {
    return static_cast<double>(freeRamBytes()) / (2.0 * kNativeSampleRate);
}

int SampleMemory::getNumSamples() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return static_cast<int>(samples_.size());
}

std::shared_ptr<const SampleItem> SampleMemory::getSample(int index) const {
    std::lock_guard<std::mutex> lock(mutex_);
    if (index < 0 || index >= static_cast<int>(samples_.size())) return nullptr;
    return samples_[static_cast<size_t>(index)];
}

int SampleMemory::findSampleByName(const std::string& name) const {
    std::lock_guard<std::mutex> lock(mutex_);
    for (size_t i = 0; i < samples_.size(); ++i) {
        if (samples_[i] && samples_[i]->name == name) return static_cast<int>(i);
    }
    return -1;
}

int SampleMemory::addSample(std::shared_ptr<SampleItem> item) {
    if (!item || item->left.empty()) return -1;
    std::lock_guard<std::mutex> lock(mutex_);
    size_t currentUsed = 0;
    for (const auto& s : samples_) if (s) currentUsed += s->memoryBytes();
    if (currentUsed + item->memoryBytes() > totalRamBytes()) {
        return -1; // Out of MPC500 RAM!
    }
    if (item->endSample <= 0 || item->endSample > item->lengthSamples())
        item->endSample = item->lengthSamples();
    item->startSample = std::clamp(item->startSample, 0, std::max(0, item->endSample - 1));
    item->loopStart   = std::clamp(item->loopStart, item->startSample, std::max(item->startSample, item->endSample - 1));
    samples_.push_back(std::move(item));
    return static_cast<int>(samples_.size()) - 1;
}

bool SampleMemory::deleteSample(int index) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (index < 0 || index >= static_cast<int>(samples_.size())) return false;
    samples_.erase(samples_.begin() + index);
    return true;
}

int SampleMemory::copySample(int index, const std::string& newName) {
    std::shared_ptr<SampleItem> copy;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (index < 0 || index >= static_cast<int>(samples_.size())) return -1;
        copy = std::make_shared<SampleItem>(*samples_[static_cast<size_t>(index)]);
        copy->name = newName;
        copy->isFlashPreset = false;
    }
    return addSample(std::move(copy));
}

void SampleMemory::purgeUnusedSamples(const std::vector<bool>& usedMask) {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<std::shared_ptr<SampleItem>> kept;
    for (size_t i = 0; i < samples_.size(); ++i) {
        if (i < usedMask.size() && usedMask[i]) {
            kept.push_back(samples_[i]);
        }
    }
    samples_ = std::move(kept);
}

void SampleMemory::clearAll() {
    std::lock_guard<std::mutex> lock(mutex_);
    samples_.clear();
}

void SampleMemory::setTrimPoints(int index, int start, int end, int loopStart, bool loopOn) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (index < 0 || index >= static_cast<int>(samples_.size())) return;
    auto updated = std::make_shared<SampleItem>(*samples_[static_cast<size_t>(index)]);
    int len = updated->lengthSamples();
    updated->startSample = std::clamp(start, 0, std::max(0, len - 1));
    updated->endSample   = std::clamp(end, updated->startSample + 1, std::max(1, len));
    updated->loopStart   = std::clamp(loopStart, updated->startSample, updated->endSample - 1);
    updated->loopEnabled = loopOn;
    samples_[static_cast<size_t>(index)] = std::move(updated);
}

bool SampleMemory::trimDiscard(int index) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (index < 0 || index >= static_cast<int>(samples_.size())) return false;
    const auto& orig = *samples_[static_cast<size_t>(index)];
    int s0 = std::clamp(orig.startSample, 0, std::max(0, orig.lengthSamples() - 1));
    int s1 = std::clamp(orig.endSample, s0 + 1, std::max(1, orig.lengthSamples()));
    auto updated = std::make_shared<SampleItem>(orig);
    updated->left.assign(orig.left.begin() + s0, orig.left.begin() + s1);
    updated->right.assign(orig.right.begin() + s0, orig.right.begin() + s1);
    updated->startSample = 0;
    updated->endSample   = updated->lengthSamples();
    updated->loopStart   = std::clamp(orig.loopStart - s0, 0, std::max(0, updated->endSample - 1));
    samples_[static_cast<size_t>(index)] = std::move(updated);
    return true;
}

int SampleMemory::trimExtract(int index, const std::string& newName) {
    std::shared_ptr<SampleItem> extracted;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (index < 0 || index >= static_cast<int>(samples_.size())) return -1;
        const auto& orig = *samples_[static_cast<size_t>(index)];
        int s0 = std::clamp(orig.startSample, 0, std::max(0, orig.lengthSamples() - 1));
        int s1 = std::clamp(orig.endSample, s0 + 1, std::max(1, orig.lengthSamples()));
        extracted = std::make_shared<SampleItem>();
        extracted->name = newName;
        extracted->isStereo = orig.isStereo;
        extracted->sampleRate = orig.sampleRate;
        extracted->left.assign(orig.left.begin() + s0, orig.left.begin() + s1);
        extracted->right.assign(orig.right.begin() + s0, orig.right.begin() + s1);
        extracted->startSample = 0;
        extracted->endSample   = extracted->lengthSamples();
        extracted->loopStart   = 0;
    }
    return addSample(std::move(extracted));
}

bool SampleMemory::trimNormalize(int index) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (index < 0 || index >= static_cast<int>(samples_.size())) return false;
    auto updated = std::make_shared<SampleItem>(*samples_[static_cast<size_t>(index)]);
    float peak = 0.0f;
    for (int i = updated->startSample; i < updated->endSample && i < updated->lengthSamples(); ++i) {
        peak = std::max(peak, std::max(std::abs(updated->left[i]), std::abs(updated->right[i])));
    }
    if (peak < 1e-6f) return false;
    float gain = 0.985f / peak;
    for (int i = updated->startSample; i < updated->endSample && i < updated->lengthSamples(); ++i) {
        updated->left[i]  = quantize16Bit(updated->left[i] * gain);
        updated->right[i] = quantize16Bit(updated->right[i] * gain);
    }
    samples_[static_cast<size_t>(index)] = std::move(updated);
    return true;
}

bool SampleMemory::trimReverse(int index) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (index < 0 || index >= static_cast<int>(samples_.size())) return false;
    auto updated = std::make_shared<SampleItem>(*samples_[static_cast<size_t>(index)]);
    int s0 = std::clamp(updated->startSample, 0, updated->lengthSamples());
    int s1 = std::clamp(updated->endSample, s0, updated->lengthSamples());
    std::reverse(updated->left.begin() + s0, updated->left.begin() + s1);
    std::reverse(updated->right.begin() + s0, updated->right.begin() + s1);
    samples_[static_cast<size_t>(index)] = std::move(updated);
    return true;
}

bool SampleMemory::trimTimeStretch(int index, double ratio) {
    ratio = std::clamp(ratio, 0.5, 2.0);
    std::lock_guard<std::mutex> lock(mutex_);
    if (index < 0 || index >= static_cast<int>(samples_.size())) return false;
    const auto& orig = *samples_[static_cast<size_t>(index)];
    const int inLen = orig.lengthSamples();
    if (inLen < 512) return false;

    const int outLen = std::max(512, static_cast<int>(std::llround(inLen * ratio)));
    auto updated = std::make_shared<SampleItem>(orig);
    updated->left.assign(static_cast<size_t>(outLen), 0.0f);
    updated->right.assign(static_cast<size_t>(outLen), 0.0f);

    // Classic MPC-style granular OLA time stretch (Hann-windowed grains)
    const int winSize = 1024;
    const int synHop  = winSize / 2;
    const double anaHop = synHop / ratio;

    std::vector<float> win(static_cast<size_t>(winSize));
    for (int i = 0; i < winSize; ++i)
        win[static_cast<size_t>(i)] = static_cast<float>(0.5 * (1.0 - std::cos(2.0 * kPi * i / (winSize - 1))));

    double inPos = 0.0;
    for (int outPos = 0; outPos + winSize <= outLen; outPos += synHop) {
        int iBase = std::clamp(static_cast<int>(std::llround(inPos)), 0, std::max(0, inLen - winSize));
        for (int k = 0; k < winSize; ++k) {
            float w = win[static_cast<size_t>(k)];
            updated->left[static_cast<size_t>(outPos + k)]  += orig.left[static_cast<size_t>(iBase + k)] * w;
            updated->right[static_cast<size_t>(outPos + k)] += orig.right[static_cast<size_t>(iBase + k)] * w;
        }
        inPos += anaHop;
    }
    for (int i = 0; i < outLen; ++i) {
        updated->left[static_cast<size_t>(i)]  = quantize16Bit(updated->left[static_cast<size_t>(i)]);
        updated->right[static_cast<size_t>(i)] = quantize16Bit(updated->right[static_cast<size_t>(i)]);
    }
    updated->startSample = 0;
    updated->endSample   = outLen;
    updated->loopStart   = std::clamp(static_cast<int>(orig.loopStart * ratio), 0, outLen - 1);
    samples_[static_cast<size_t>(index)] = std::move(updated);
    return true;
}

int SampleMemory::loadAudioFile(const juce::File& file) {
    if (!file.existsAsFile()) return -1;
    std::unique_ptr<juce::AudioFormatReader> reader(formatManager_.createReaderFor(file));
    if (!reader || reader->lengthInSamples <= 0) return -1;

    // Limit single file import to 60 seconds for safety
    const int numSrc = static_cast<int>(std::min<juce::int64>(reader->lengthInSamples,
                                                              static_cast<juce::int64>(reader->sampleRate * 60.0)));
    juce::AudioBuffer<float> buf(static_cast<int>(reader->numChannels), numSrc);
    reader->read(&buf, 0, numSrc, 0, true, true);

    std::vector<float> srcL(static_cast<size_t>(numSrc));
    std::vector<float> srcR(static_cast<size_t>(numSrc));
    const float* ch0 = buf.getReadPointer(0);
    const float* ch1 = (buf.getNumChannels() > 1) ? buf.getReadPointer(1) : ch0;
    for (int i = 0; i < numSrc; ++i) {
        srcL[static_cast<size_t>(i)] = ch0[i];
        srcR[static_cast<size_t>(i)] = ch1[i];
    }

    auto item = std::make_shared<SampleItem>();
    std::string baseName = file.getFileNameWithoutExtension().toUpperCase().substring(0, 16).toStdString();
    item->name = baseName.empty() ? "SAMPLE" : baseName;
    item->isStereo = (reader->numChannels > 1);
    item->isFlashPreset = false;
    item->sampleRate = kNativeSampleRate;

    resampleLinear(srcL, reader->sampleRate, item->left, kNativeSampleRate);
    resampleLinear(srcR, reader->sampleRate, item->right, kNativeSampleRate);
    item->startSample = 0;
    item->endSample   = item->lengthSamples();
    item->loopStart   = 0;
    return addSample(std::move(item));
}

bool SampleMemory::saveSampleToWav(int index, const juce::File& destFile) const {
    auto item = getSample(index);
    if (!item || item->left.empty()) return false;

    juce::WavAudioFormat wavFormat;
    if (auto stream = destFile.createOutputStream()) {
        std::unique_ptr<juce::AudioFormatWriter> writer(
            wavFormat.createWriterFor(stream.get(), kNativeSampleRate,
                                      item->isStereo ? 2u : 1u, 16, {}, 0));
        if (!writer) return false;
        stream.release(); // writer takes ownership

        int s0 = std::clamp(item->startSample, 0, item->lengthSamples());
        int s1 = std::clamp(item->endSample, s0, item->lengthSamples());
        int count = s1 - s0;
        if (count <= 0) return false;

        juce::AudioBuffer<float> buf(item->isStereo ? 2 : 1, count);
        for (int i = 0; i < count; ++i) {
            buf.setSample(0, i, item->left[static_cast<size_t>(s0 + i)]);
            if (item->isStereo)
                buf.setSample(1, i, item->right[static_cast<size_t>(s0 + i)]);
        }
        return writer->writeFromAudioSampleBuffer(buf, 0, count);
    }
    return false;
}

void SampleMemory::armRecording(RecordInputMode mode, float thresholdDb, float maxSeconds) {
    std::lock_guard<std::mutex> lock(recMutex_);
    recMode_.store(mode);
    float threshLin = std::pow(10.0f, std::clamp(thresholdDb, -60.0f, 0.0f) / 20.0f);
    recThresholdLinear_.store(threshLin);
    recMaxSeconds_ = std::clamp(maxSeconds, 0.5f, 60.0f);
    recMaxSamples_ = std::max(4410, static_cast<int>(recMaxSeconds_ * 96000.0f));
    recBufL_.clear();
    recBufR_.clear();
    recBufL_.reserve(static_cast<size_t>(recMaxSamples_));
    recBufR_.reserve(static_cast<size_t>(recMaxSamples_));
    recordedSamples_.store(0);
    recActive_.store(false);
    recArmed_.store(true);
}

void SampleMemory::startRecordingNow() {
    if (recArmed_.load()) {
        recActive_.store(true);
    }
}

void SampleMemory::cancelRecording() {
    recArmed_.store(false);
    recActive_.store(false);
    recordedSamples_.store(0);
}

void SampleMemory::processRecordAudio(const float* inL, const float* inR,
                                      const float* mainL, const float* mainR,
                                      int numSamples, float recGainLinear, double hostSampleRate) {
    RecordInputMode mode = recMode_.load();
    if (mode == RecordInputMode::PcLoopback) {
        return; // Fed directly by WasapiLoopbackCapture thread at native Windows mix rate
    }
    float peak = 0.0f;

    const bool armed  = recArmed_.load();
    bool active = recActive_.load();
    const float thresh = recThresholdLinear_.load();

    // Always update live input meter
    for (int i = 0; i < numSamples; ++i) {
        float l = 0.0f, r = 0.0f;
        if (mode == RecordInputMode::MainOutResample) {
            l = mainL ? mainL[i] : 0.0f;
            r = mainR ? mainR[i] : l;
        } else {
            float rawL = (inL ? inL[i] : 0.0f) * recGainLinear;
            float rawR = (inR ? inR[i] : rawL) * recGainLinear;
            if (mode == RecordInputMode::MonoL)      { l = r = rawL; }
            else if (mode == RecordInputMode::MonoR) { l = r = rawR; }
            else                                     { l = rawL; r = rawR; }
        }
        float mag = std::max(std::abs(l), std::abs(r));
        if (mag > peak) peak = mag;
        if (armed && !active && mag >= thresh) {
            active = true;
            recActive_.store(true);
        }
    }
    inputMeterPeak_.store(peak);

    if (!active) return;

    std::unique_lock<std::mutex> lock(recMutex_, std::try_to_lock);
    if (!lock.owns_lock()) return;

    const double sr = (hostSampleRate > 1000.0) ? hostSampleRate : 44100.0;
    recHostRate_ = sr;
    recHostRateAtomic_.store(sr);
    const int maxLimit = std::max(4410, static_cast<int>(recMaxSeconds_ * static_cast<float>(sr)));
    for (int i = 0; i < numSamples; ++i) {
        if (static_cast<int>(recBufL_.size()) >= maxLimit) {
            recActive_.store(false);
            recArmed_.store(false);
            break;
        }
        float l = 0.0f, r = 0.0f;
        if (mode == RecordInputMode::MainOutResample) {
            l = mainL ? mainL[i] : 0.0f;
            r = mainR ? mainR[i] : l;
        } else {
            float rawL = (inL ? inL[i] : 0.0f) * recGainLinear;
            float rawR = (inR ? inR[i] : rawL) * recGainLinear;
            if (mode == RecordInputMode::MonoL)      { l = r = rawL; }
            else if (mode == RecordInputMode::MonoR) { l = r = rawR; }
            else                                     { l = rawL; r = rawR; }
        }
        recBufL_.push_back(quantize16Bit(l));
        recBufR_.push_back(quantize16Bit(r));
    }
    recordedSamples_.store(static_cast<int>(recBufL_.size()));
}

void SampleMemory::processLoopbackAudio(const float* lbL, const float* lbR,
                                        int numSamples, float recGainLinear, double loopbackSampleRate) {
    if (recMode_.load() != RecordInputMode::PcLoopback) return;
    if (numSamples <= 0 || lbL == nullptr) {
        inputMeterPeak_.store(inputMeterPeak_.load() * 0.65f);
        return;
    }

    float peak = 0.0f;
    const bool armed   = recArmed_.load();
    bool active        = recActive_.load();
    const float thresh = recThresholdLinear_.load();

    for (int i = 0; i < numSamples; ++i) {
        float l = (lbL ? lbL[i] : 0.0f) * recGainLinear;
        float r = (lbR ? lbR[i] : l) * recGainLinear;
        float mag = std::max(std::abs(l), std::abs(r));
        if (mag > peak) peak = mag;
        if (armed && !active && mag >= thresh) {
            active = true;
            recActive_.store(true);
        }
    }
    // Smooth meter decay when idle packets arrive
    float prevPeak = inputMeterPeak_.load();
    inputMeterPeak_.store(std::max(peak, prevPeak * 0.72f));

    if (!active) return;

    std::lock_guard<std::mutex> lock(recMutex_);
    const double sr = (loopbackSampleRate > 1000.0) ? loopbackSampleRate : 48000.0;
    recHostRate_ = sr;
    recHostRateAtomic_.store(sr);
    const int maxLimit = std::max(4410, static_cast<int>(recMaxSeconds_ * static_cast<float>(sr)));

    for (int i = 0; i < numSamples; ++i) {
        if (static_cast<int>(recBufL_.size()) >= maxLimit) {
            recActive_.store(false);
            recArmed_.store(false);
            break;
        }
        float l = (lbL ? lbL[i] : 0.0f) * recGainLinear;
        float r = (lbR ? lbR[i] : l) * recGainLinear;
        recBufL_.push_back(quantize16Bit(l));
        recBufR_.push_back(quantize16Bit(r));
    }
    recordedSamples_.store(static_cast<int>(recBufL_.size()));
}

void SampleMemory::stopRecordingAndCommit(const std::string& sampleName, int& outNewSampleIndex) {
    outNewSampleIndex = -1;
    recActive_.store(false);
    recArmed_.store(false);

    std::vector<float> capL, capR;
    double capRate = 44100.0;
    RecordInputMode mode = recMode_.load();
    {
        std::lock_guard<std::mutex> lock(recMutex_);
        if (recBufL_.empty()) return;
        capL = std::move(recBufL_);
        capR = std::move(recBufR_);
        capRate = recHostRate_;
        recordedSamples_.store(0);
    }

    auto item = std::make_shared<SampleItem>();
    item->name = sampleName;
    item->isStereo = (mode == RecordInputMode::StereoLR ||
                      mode == RecordInputMode::MainOutResample ||
                      mode == RecordInputMode::PcLoopback);
    item->isFlashPreset = false;
    item->sampleRate = kNativeSampleRate;

    resampleLinear(capL, capRate, item->left, kNativeSampleRate);
    resampleLinear(capR, capRate, item->right, kNativeSampleRate);
    item->startSample = 0;
    item->endSample   = item->lengthSamples();
    item->loopStart   = 0;
    outNewSampleIndex = addSample(std::move(item));
}

} // namespace gs2xll
