#pragma once

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>
#include "Biquad.h"
#include "FastRandom.h"

/**
 * A library of drum and percussion sounds generated entirely in code.
 * 16 families x 8 variants = 128 one-shots, each fully determined by its
 * (family, variant) pair, so the library is identical on every machine.
 * Rendering happens once (prepareToPlay), never on the audio thread.
 */
class DrumLibrary {
public:
    enum Family {
        Kick = 0, Snare, Clap, Rim, HatClosed, HatOpen, Shaker, Tom,
        Conga, Cowbell, Metal, Crash, Zap, Blip, Tonal, Noise, NumFamilies
    };
    static constexpr int variantsPerFamily = 8;
    static constexpr int numSounds = NumFamilies * variantsPerFamily;

    static const char* familyName(int f) {
        static const char* n[] = { "KICK", "SNARE", "CLAP", "RIM", "HAT", "OPEN HAT", "SHAKER", "TOM",
                                   "CONGA", "COWBELL", "METAL", "CRASH", "ZAP", "BLIP", "TONAL", "NOISE" };
        return n[std::max(0, std::min(f, (int) NumFamilies - 1))];
    }
    // Hats choke each other (closed cuts open), like a real kit.
    static int chokeGroupFor(int family) { return (family == HatClosed || family == HatOpen) ? 1 : 0; }

    static int indexOf(int family, int variant) { return family * variantsPerFamily + (variant % variantsPerFamily); }
    static int familyOf(int index) { return index / variantsPerFamily; }
    static int variantOf(int index) { return index % variantsPerFamily; }
    static std::string nameOf(int index) {
        return std::string(familyName(familyOf(index))) + " " + std::to_string(variantOf(index) + 1);
    }

    void prepare(double sampleRate) {
        if (sr == sampleRate && !sounds.empty()) return;
        sr = sampleRate;
        sounds.assign((size_t) numSounds, {});
        for (int f = 0; f < NumFamilies; ++f)
            for (int v = 0; v < variantsPerFamily; ++v)
                sounds[(size_t) indexOf(f, v)] = render(f, v);
    }

    bool ready() const { return !sounds.empty(); }
    const std::vector<float>& sound(int index) const { return sounds[(size_t) std::max(0, std::min(index, numSounds - 1))]; }

    // Renders one sound standalone (used by tests and the offline WAV tool).
    std::vector<float> render(int family, int variant) const {
        FastRandom rng(0x5EED0000u + (uint32_t) (family * 101 + variant * 7919));
        for (int i = 0; i < 4; ++i) rng.nextUnit();            // warm up the stream
        std::vector<float> out;
        switch (family) {
            case Kick:      out = kick(rng); break;
            case Snare:     out = snare(rng); break;
            case Clap:      out = clap(rng); break;
            case Rim:       out = rim(rng); break;
            case HatClosed: out = hat(rng, false); break;
            case HatOpen:   out = hat(rng, true); break;
            case Shaker:    out = shaker(rng); break;
            case Tom:       out = tom(rng); break;
            case Conga:     out = conga(rng); break;
            case Cowbell:   out = cowbell(rng); break;
            case Metal:     out = metal(rng); break;
            case Crash:     out = crash(rng); break;
            case Zap:       out = zap(rng); break;
            case Blip:      out = blip(rng); break;
            case Tonal:     out = tonal(rng); break;
            default:        out = noiseHit(rng); break;
        }
        finish(out);
        return out;
    }

private:
    double sr = 0.0;
    std::vector<std::vector<float>> sounds;

    static float urange(FastRandom& r, float lo, float hi) { return lo + (hi - lo) * r.nextUnit(); }
    int samples(double seconds) const { return std::max(1, (int) (seconds * sr)); }
    static float expDecay(double t, double tau) { return (float) std::exp(-t / tau); }

    // Remove DC, shape the edges, cap the length, then normalise, so every sound lands on the same peak
    // and none starts or ends on a click.
    void finish(std::vector<float>& s) const {
        if (s.empty()) return;
        const size_t maxLen = (size_t) samples(2.5);
        if (s.size() > maxLen) s.resize(maxLen);
        double mean = 0.0;
        for (float v : s) mean += v;
        mean /= (double) s.size();
        for (float& v : s) v -= (float) mean;
        const int fade = std::min((int) s.size(), samples(0.008));
        for (int i = 0; i < fade; ++i) s[s.size() - 1 - (size_t) i] *= (float) i / (float) fade;
        const int atk = std::min((int) s.size(), samples(0.0003));
        for (int i = 0; i < atk; ++i) s[(size_t) i] *= (float) i / (float) atk;
        float peak = 1.0e-6f;
        for (float v : s) peak = std::max(peak, std::abs(v));
        const float g = 0.9f / peak;
        for (float& v : s) v *= g;
    }

    std::vector<float> kick(FastRandom& r) const {
        const float fEnd = urange(r, 38.f, 68.f), fStart = fEnd * urange(r, 2.5f, 6.5f);
        const float pitchTau = urange(r, 0.018f, 0.07f), ampTau = urange(r, 0.07f, 0.22f);
        const float drive = urange(r, 1.f, 4.f), click = urange(r, 0.f, 0.6f);
        std::vector<float> o((size_t) samples(ampTau * 6.0));
        double phase = 0.0;
        auto hp = Biquad::highpass(2500.0, 0.7, sr);
        for (size_t i = 0; i < o.size(); ++i) {
            const double t = (double) i / sr;
            phase += 2.0 * 3.14159265358979 * (fEnd + (fStart - fEnd) * expDecay(t, pitchTau)) / sr;
            float s = std::tanh(drive * (float) std::sin(phase)) * expDecay(t, ampTau);
            s += click * hp.process(r.nextBipolar()) * expDecay(t, 0.003);
            o[i] = s;
        }
        return o;
    }

    std::vector<float> snare(FastRandom& r) const {
        const float f = urange(r, 150.f, 260.f), toneTau = urange(r, 0.04f, 0.11f), noiseTau = urange(r, 0.05f, 0.2f);
        const float mix = urange(r, 0.35f, 0.8f), nf = urange(r, 1500.f, 4000.f);
        std::vector<float> o((size_t) samples(0.5));
        auto bp = Biquad::bandpass(nf, urange(r, 0.6f, 1.6f), sr);
        for (size_t i = 0; i < o.size(); ++i) {
            const double t = (double) i / sr;
            const float tone = (float) (std::sin(2 * 3.14159265 * f * t) + 0.5 * std::sin(2 * 3.14159265 * f * 1.6 * t)) * expDecay(t, toneTau);
            const float nz = bp.process(r.nextBipolar()) * expDecay(t, noiseTau) * 2.0f;
            o[i] = (1.0f - mix) * tone + mix * nz;
        }
        return o;
    }

    std::vector<float> clap(FastRandom& r) const {
        const int bursts = 3 + (int) (r.nextUnit() * 3.0f);
        const float gap = urange(r, 0.007f, 0.015f), tail = urange(r, 0.08f, 0.22f), f = urange(r, 900.f, 2400.f);
        std::vector<float> o((size_t) samples(0.1 + bursts * gap + tail * 4));
        auto bp = Biquad::bandpass(f, urange(r, 1.f, 2.2f), sr);
        for (size_t i = 0; i < o.size(); ++i) {
            const double t = (double) i / sr;
            float env = 0.f;
            for (int b = 0; b < bursts; ++b) {
                const double dt = t - b * gap;
                if (dt >= 0.0) env += (b == bursts - 1) ? expDecay(dt, tail) : expDecay(dt, 0.0035f);
            }
            o[i] = bp.process(r.nextBipolar()) * env * 2.0f;
        }
        return o;
    }

    std::vector<float> rim(FastRandom& r) const {
        const float f = urange(r, 400.f, 1800.f), ratio = urange(r, 1.5f, 2.9f), tau = urange(r, 0.008f, 0.03f);
        std::vector<float> o((size_t) samples(tau * 9));
        auto hp = Biquad::highpass(3000.0, 0.7, sr);
        for (size_t i = 0; i < o.size(); ++i) {
            const double t = (double) i / sr;
            o[i] = (float) (std::sin(2 * 3.14159265 * f * t) + 0.6 * std::sin(2 * 3.14159265 * f * ratio * t)) * expDecay(t, tau)
                   + 0.5f * hp.process(r.nextBipolar()) * expDecay(t, 0.0015);
        }
        return o;
    }

    std::vector<float> hat(FastRandom& r, bool open) const {
        static const double base[6] = { 205.3, 304.4, 369.6, 522.7, 540.0, 800.0 };
        const double scale = urange(r, 0.8f, 1.5f);
        const float tau = open ? urange(r, 0.08f, 0.2f) : urange(r, 0.012f, 0.03f);
        const float hpf = urange(r, 5500.f, 9500.f), nz = urange(r, 0.2f, 0.7f);
        std::vector<float> o((size_t) samples(tau * 7 + 0.02));
        auto hp = Biquad::highpass(hpf, 0.8, sr), hp2 = Biquad::highpass(hpf, 0.8, sr);
        double ph[6] = {};
        for (size_t i = 0; i < o.size(); ++i) {
            const double t = (double) i / sr;
            float s = 0.f;
            for (int k = 0; k < 6; ++k) {
                ph[k] += base[k] * scale / sr;
                ph[k] -= std::floor(ph[k]);
                s += ph[k] < 0.5 ? 1.f : -1.f;
            }
            s = hp.process(s * 0.25f) + nz * hp2.process(r.nextBipolar());
            o[i] = s * expDecay(t, tau);
        }
        return o;
    }

    std::vector<float> shaker(FastRandom& r) const {
        const float f = urange(r, 3500.f, 8000.f), atk = urange(r, 0.004f, 0.02f), tau = urange(r, 0.03f, 0.1f);
        std::vector<float> o((size_t) samples(atk + tau * 6));
        auto bp = Biquad::bandpass(f, urange(r, 0.7f, 1.8f), sr);
        for (size_t i = 0; i < o.size(); ++i) {
            const double t = (double) i / sr;
            const float env = (float) std::min(1.0, t / atk) * expDecay(t, tau);
            o[i] = bp.process(r.nextBipolar()) * env * 2.0f;
        }
        return o;
    }

    std::vector<float> tom(FastRandom& r) const {
        const float fEnd = urange(r, 70.f, 170.f), fStart = fEnd * urange(r, 1.4f, 2.6f);
        const float pitchTau = urange(r, 0.03f, 0.09f), ampTau = urange(r, 0.06f, 0.2f);
        std::vector<float> o((size_t) samples(ampTau * 6));
        auto bp = Biquad::bandpass(urange(r, 800.f, 2500.f), 1.0, sr);
        double phase = 0.0;
        for (size_t i = 0; i < o.size(); ++i) {
            const double t = (double) i / sr;
            phase += 2 * 3.14159265 * (fEnd + (fStart - fEnd) * expDecay(t, pitchTau)) / sr;
            o[i] = (float) std::sin(phase) * expDecay(t, ampTau) + 0.3f * bp.process(r.nextBipolar()) * expDecay(t, 0.006);
        }
        return o;
    }

    std::vector<float> conga(FastRandom& r) const {
        const float f = urange(r, 200.f, 440.f), drop = urange(r, 1.08f, 1.3f), tau = urange(r, 0.05f, 0.15f);
        std::vector<float> o((size_t) samples(tau * 7));
        auto bp = Biquad::bandpass(urange(r, 1500.f, 3200.f), 1.4, sr);
        double phase = 0.0;
        for (size_t i = 0; i < o.size(); ++i) {
            const double t = (double) i / sr;
            phase += 2 * 3.14159265 * f * (1.0 + (drop - 1.0) * expDecay(t, 0.02)) / sr;
            o[i] = ((float) std::sin(phase) + 0.35f * (float) std::sin(phase * 1.5)) * expDecay(t, tau)
                   + 0.6f * bp.process(r.nextBipolar()) * expDecay(t, 0.007);
        }
        return o;
    }

    std::vector<float> cowbell(FastRandom& r) const {
        const double f1 = urange(r, 480.f, 640.f), f2 = f1 * urange(r, 1.42f, 1.55f);
        const float tau = urange(r, 0.05f, 0.18f);
        std::vector<float> o((size_t) samples(tau * 7));
        auto bp = Biquad::bandpass(urange(r, 900.f, 2200.f), 1.2, sr);
        double p1 = 0, p2 = 0;
        for (size_t i = 0; i < o.size(); ++i) {
            const double t = (double) i / sr;
            p1 += f1 / sr; p1 -= std::floor(p1);
            p2 += f2 / sr; p2 -= std::floor(p2);
            const float sq = (p1 < 0.5 ? 1.f : -1.f) + (p2 < 0.5 ? 1.f : -1.f);
            o[i] = bp.process(sq) * (0.4f * expDecay(t, tau) + 0.6f * expDecay(t, tau * 0.2f));
        }
        return o;
    }

    std::vector<float> metal(FastRandom& r) const {
        const double f0 = urange(r, 250.f, 900.f);
        const float tau = urange(r, 0.25f, 0.9f);
        double ratio[8], amp[8], dec[8];
        for (int k = 0; k < 8; ++k) {
            ratio[k] = 1.0 + urange(r, 0.f, 5.6f) * (k == 0 ? 0.0 : 1.0);
            amp[k] = urange(r, 0.2f, 1.0f);
            dec[k] = tau * urange(r, 0.3f, 1.0f);
        }
        std::vector<float> o((size_t) samples(tau * 3.5));
        auto hp = Biquad::highpass(4000.0, 0.7, sr);
        for (size_t i = 0; i < o.size(); ++i) {
            const double t = (double) i / sr;
            float s = 0.f;
            for (int k = 0; k < 8; ++k) s += (float) (amp[k] * std::sin(2 * 3.14159265 * f0 * ratio[k] * t) * std::exp(-t / dec[k]));
            o[i] = s + 0.4f * hp.process(r.nextBipolar()) * expDecay(t, 0.01);
        }
        return o;
    }

    std::vector<float> crash(FastRandom& r) const {
        const float tau = urange(r, 0.4f, 1.0f), hpf = urange(r, 2500.f, 6000.f);
        std::vector<float> o((size_t) samples(tau * 3.2));
        auto hp = Biquad::highpass(hpf, 0.7, sr), hp2 = Biquad::highpass(hpf * 1.3, 0.7, sr);
        static const double base[6] = { 205.3, 304.4, 369.6, 522.7, 540.0, 800.0 };
        double ph[6] = {}, sc = urange(r, 1.f, 2.f);
        for (size_t i = 0; i < o.size(); ++i) {
            const double t = (double) i / sr;
            float m = 0.f;
            for (int k = 0; k < 6; ++k) { ph[k] += base[k] * sc / sr; ph[k] -= std::floor(ph[k]); m += ph[k] < 0.5 ? 1.f : -1.f; }
            o[i] = (hp.process(r.nextBipolar()) + 0.3f * hp2.process(m * 0.2f)) * (0.3f * expDecay(t, 0.02) + 0.7f * expDecay(t, tau));
        }
        return o;
    }

    std::vector<float> zap(FastRandom& r) const {
        const float f0 = urange(r, 1500.f, 8000.f), f1 = urange(r, 80.f, 500.f), dur = urange(r, 0.04f, 0.14f);
        const float fm = urange(r, 0.f, 3.f), crush = urange(r, 0.f, 1.f);
        const int bits = 3 + (int) (r.nextUnit() * 4.0f);
        std::vector<float> o((size_t) samples(dur * 1.4));
        double phase = 0.0;
        for (size_t i = 0; i < o.size(); ++i) {
            const double t = (double) i / sr, u = std::min(1.0, t / dur);
            const double f = f1 * std::pow((double) f0 / f1, 1.0 - u);
            phase += 2 * 3.14159265 * f / sr;
            float s = (float) std::sin(phase + fm * std::sin(phase * 2.01)) * (float) (1.0 - u);
            if (crush > 0.5f) { const float q = (float) (1 << bits); s = std::round(s * q) / q; }
            o[i] = s;
        }
        return o;
    }

    std::vector<float> blip(FastRandom& r) const {
        const double f = urange(r, 350.f, 2000.f);
        const double duties[3] = { 0.125, 0.25, 0.5 };
        const double duty = duties[(int) (r.nextUnit() * 2.99f)];
        const double step2 = std::pow(2.0, ((int) (r.nextUnit() * 12.0f) - 6) / 12.0);   // second note, +/- semitones
        const float noteLen = urange(r, 0.025f, 0.07f);
        std::vector<float> o((size_t) samples(noteLen * 2.6));
        double ph = 0.0;
        for (size_t i = 0; i < o.size(); ++i) {
            const double t = (double) i / sr;
            const bool second = t > noteLen;
            ph += f * (second ? step2 : 1.0) / sr; ph -= std::floor(ph);
            float s = ph < duty ? 1.f : -1.f;
            s = std::round(s * 7.f) / 7.f;
            const double local = second ? t - noteLen : t;
            o[i] = s * (float) std::exp(-local / (noteLen * 0.9)) * (t < noteLen * 2.0 ? 1.f : 0.f);
        }
        return o;
    }

    std::vector<float> tonal(FastRandom& r) const {
        const double f = urange(r, 220.f, 880.f);
        const float tau = urange(r, 0.08f, 0.45f);
        static const double sets[4][3] = { { 1.0, 4.0, 10.0 }, { 1.0, 2.76, 5.4 }, { 1.0, 3.9, 8.1 }, { 1.0, 2.0, 3.0 } };
        const auto* set = sets[(int) (r.nextUnit() * 3.99f)];
        std::vector<float> o((size_t) samples(tau * 6));
        for (size_t i = 0; i < o.size(); ++i) {
            const double t = (double) i / sr;
            o[i] = (float) (std::sin(2 * 3.14159265 * f * set[0] * t) * std::exp(-t / tau)
                            + 0.45 * std::sin(2 * 3.14159265 * f * set[1] * t) * std::exp(-t / (tau * 0.4))
                            + 0.25 * std::sin(2 * 3.14159265 * f * set[2] * t) * std::exp(-t / (tau * 0.2)));
        }
        return o;
    }

    std::vector<float> noiseHit(FastRandom& r) const {
        const float dur = urange(r, 0.02f, 0.16f), f = urange(r, 300.f, 9000.f);
        const bool lowpass = r.nextUnit() > 0.5f, sweep = r.nextUnit() > 0.5f;
        std::vector<float> o((size_t) samples(dur * 3));
        Biquad bq = lowpass ? Biquad::lowpass(f, 1.5, sr) : Biquad::bandpass(f, 2.0, sr);
        for (size_t i = 0; i < o.size(); ++i) {
            const double t = (double) i / sr;
            if (sweep && (i % 16) == 0) {
                Biquad nb = lowpass ? Biquad::lowpass(f * (0.2 + 1.6 * std::exp(-t / dur)), 1.5, sr)
                                    : Biquad::bandpass(f * (0.3 + 1.4 * std::exp(-t / dur)), 2.0, sr);
                nb.z1 = bq.z1; nb.z2 = bq.z2;          // keep filter state so the sweep is smooth
                bq = nb;
            }
            o[i] = bq.process(r.nextBipolar()) * expDecay(t, dur * 0.5f) * 2.0f;
        }
        return o;
    }
};
