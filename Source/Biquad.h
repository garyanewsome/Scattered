#pragma once

#include <cmath>

// Small RBJ-cookbook biquad used by the sound generators.
struct Biquad {
    float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;

    static Biquad make(int type, double freq, double q, double sr) {
        constexpr double pi = 3.14159265358979323846;
        freq = std::fmin(std::fmax(freq, 20.0), sr * 0.45);
        q = std::fmax(q, 0.1);
        const double w = 2.0 * pi * freq / sr, cw = std::cos(w), sw = std::sin(w), alpha = sw / (2.0 * q);
        double b0_, b1_, b2_;
        const double a0 = 1.0 + alpha, a1_ = -2.0 * cw, a2_ = 1.0 - alpha;
        if (type == 0) {            // low-pass
            b0_ = (1.0 - cw) * 0.5; b1_ = 1.0 - cw; b2_ = b0_;
        } else if (type == 1) {     // high-pass
            b0_ = (1.0 + cw) * 0.5; b1_ = -(1.0 + cw); b2_ = b0_;
        } else {                    // band-pass (constant 0 dB peak)
            b0_ = alpha; b1_ = 0.0; b2_ = -alpha;
        }
        Biquad f;
        f.b0 = (float) (b0_ / a0); f.b1 = (float) (b1_ / a0); f.b2 = (float) (b2_ / a0);
        f.a1 = (float) (a1_ / a0); f.a2 = (float) (a2_ / a0);
        return f;
    }
    static Biquad lowpass(double f, double q, double sr)  { return make(0, f, q, sr); }
    static Biquad highpass(double f, double q, double sr) { return make(1, f, q, sr); }
    static Biquad bandpass(double f, double q, double sr) { return make(2, f, q, sr); }

    float process(float x) {
        const float y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }
};
