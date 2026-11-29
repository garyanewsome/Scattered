#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include "DrumLibrary.h"
#include "FastRandom.h"

namespace scattered {

constexpr int kLanes = 8;
constexpr int kMaxHitsPerLane = 256;

struct Hit {
    float beat = 0.f;       // position inside the loop, in quarter-note beats
    float velocity = 1.f;   // 0..1
    float pitch = 0.f;      // semitones
    float pan = 0.f;        // -1..1
    bool reverse = false;
};

struct Kit { int sound[kLanes] {}; };

struct Pattern {
    int count[kLanes] {};
    bool active[kLanes] {};
    float loopBeats = 8.f;
    Hit hits[kLanes][kMaxHitsPerLane];

    void clear() { for (int i = 0; i < kLanes; ++i) { count[i] = 0; active[i] = false; } }
    bool add(int lane, const Hit& h) {
        if (count[lane] >= kMaxHitsPerLane) return false;
        hits[lane][count[lane]++] = h;
        return true;
    }
    int totalHits() const { int n = 0; for (int i = 0; i < kLanes; ++i) n += count[i]; return n; }
};

inline uint32_t mixSeed(uint32_t a, uint32_t b) {
    a ^= b + 0x9e3779b9u + (a << 6) + (a >> 2);
    a *= 2246822519u;
    a ^= a >> 15;
    a *= 3266489917u;
    return a ^ (a >> 13);
}

inline float clampf(float v, float lo, float hi) { return std::max(lo, std::min(hi, v)); }
inline float urand(FastRandom& r, float lo, float hi) { return lo + (hi - lo) * r.nextUnit(); }

//==============================================================================
// Kit: which sound each lane plays. Each lane has a role so the result is
// always a spread of lows, snares, hats and percussion, but the lane at the end
// is a wildcard that can be anything at all.
inline void generateKit(Kit& kit, uint32_t seed) {
    using DL = DrumLibrary;
    FastRandom r(mixSeed(seed, 0xC17u));
    for (int i = 0; i < 4; ++i) r.nextUnit();
    static const int roles[kLanes][4] = {
        { DL::Kick, DL::Tom, DL::Conga, DL::Kick },
        { DL::Kick, DL::Tom, DL::Conga, DL::Tom },
        { DL::Snare, DL::Clap, DL::Rim, DL::Snare },
        { DL::HatClosed, DL::Shaker, DL::HatClosed, DL::Rim },
        { DL::HatOpen, DL::Shaker, DL::HatClosed, DL::Crash },
        { DL::Cowbell, DL::Rim, DL::Tonal, DL::Conga },
        { DL::Metal, DL::Crash, DL::Zap, DL::Noise },
        { -1, -1, -1, -1 } };
    for (int lane = 0; lane < kLanes; ++lane) {
        const int family = lane == 7 ? (int) (r.nextUnit() * (float) DL::NumFamilies) % DL::NumFamilies
                                     : roles[lane][(int) (r.nextUnit() * 4.0f) & 3];
        const int variant = (int) (r.nextUnit() * (float) DL::variantsPerFamily) % DL::variantsPerFamily;
        kit.sound[lane] = DL::indexOf(family, variant);
    }
    // No two lanes may play the same sound: nudge a duplicate to the next variant of its family.
    for (int lane = 1; lane < kLanes; ++lane) {
        for (int guard = 0; guard < DL::variantsPerFamily; ++guard) {
            bool clash = false;
            for (int other = 0; other < lane; ++other) clash = clash || kit.sound[other] == kit.sound[lane];
            if (!clash) break;
            const int fam = DL::familyOf(kit.sound[lane]);
            kit.sound[lane] = DL::indexOf(fam, DL::variantOf(kit.sound[lane]) + 1);
        }
    }
}

//==============================================================================
namespace detail {

inline float pickGrid(FastRandom& r, float chaos) {
    const float perBeat[8] = { 1.f, 2.f, 4.f, 3.f, 6.f, 8.f, 5.f, 7.f };
    const float w[8] = { 0.05f + 0.15f * (1.f - chaos),
                         0.9f * (1.f - 0.5f * chaos),
                         1.0f,
                         0.12f + 0.6f * chaos,
                         0.05f + 0.35f * chaos,
                         0.08f + 0.30f * chaos,
                         chaos * chaos * 0.8f,
                         chaos * chaos * chaos * 0.6f };
    float total = 0.f;
    for (float x : w) total += x;
    float pick = r.nextUnit() * total;
    for (int i = 0; i < 8; ++i) { pick -= w[i]; if (pick <= 0.f) return perBeat[i]; }
    return 4.f;
}

// Bresenham-style euclidean rhythm: k hits spread as evenly as possible over n steps.
inline bool euclid(int k, int n, int step, int rotation) {
    if (n <= 0) return false;
    const int s = ((step + rotation) % n + n) % n;
    return ((s * k) % n) < k;
}

inline const int* templateFor(int lane, int variant) {
    static const int kick[2][16] = { { 1,0,0,0, 0,0,0,0, 1,0,1,0, 0,0,0,0 }, { 1,0,0,0, 0,0,0,1, 0,0,1,0, 0,0,0,0 } };
    static const int low2[16]   = { 0,0,0,0, 0,0,1,0, 0,0,0,0, 0,1,0,0 };
    static const int snare[16]  = { 0,0,0,0, 1,0,0,0, 0,0,0,0, 1,0,0,0 };
    static const int hat[2][16] = { { 1,0,1,0, 1,0,1,0, 1,0,1,0, 1,0,1,0 }, { 1,1,1,1, 1,1,1,1, 1,1,1,1, 1,1,1,1 } };
    static const int open[16]   = { 0,0,1,0, 0,0,1,0, 0,0,1,0, 0,0,1,0 };
    static const int perc[16]   = { 0,0,1,0, 0,1,0,0, 0,0,1,0, 0,0,0,1 };
    static const int metal[16]  = { 1,0,0,0, 0,0,0,0, 0,0,0,0, 0,0,0,0 };
    switch (lane) {
        case 0: return kick[variant & 1];
        case 1: return low2;
        case 2: return snare;
        case 3: return hat[variant & 1];
        case 4: return open;
        case 5: return perc;
        case 6: return metal;
        default: return nullptr;
    }
}

} // namespace detail

//==============================================================================
// The loop itself. chaos 0 = recognisable grooves; chaos 1 = anything goes
// (odd subdivisions, polymeter, rolls, flams, reversed hits, pitched percussion).
inline void generatePattern(Pattern& p, uint32_t seed, float density, float chaos, int bars) {
    p.clear();
    p.loopBeats = 4.0f * (float) std::max(1, bars);
    const float L = p.loopBeats;
    density = clampf(density, 0.f, 1.f);
    chaos = clampf(chaos, 0.f, 1.f);

    static const float baseProb[kLanes] = { 0.95f, 0.55f, 0.9f, 0.85f, 0.6f, 0.55f, 0.4f, 0.5f };
    static const float scaleSet[] = { -12.f, -7.f, -5.f, -3.f, 0.f, 2.f, 3.f, 5.f, 7.f, 12.f };

    for (int lane = 0; lane < kLanes; ++lane) {
        FastRandom r(mixSeed(seed, 0x1000u + (uint32_t) lane * 7919u));
        for (int i = 0; i < 4; ++i) r.nextUnit();

        const float activeProb = clampf(baseProb[lane] + (density - 0.5f), 0.05f, 1.0f);
        if (r.nextUnit() > activeProb) continue;
        p.active[lane] = true;

        // Per-lane personality: where it sits in the stereo field and what pitches it may use.
        const float lanePan = urand(r, -1.f, 1.f) * (0.2f + 0.6f * chaos);
        const float pitchRange = chaos * 12.f;
        float palette[3] = { 0.f, 0.f, 0.f };
        for (int i = 1; i < 3; ++i) {
            const float cand = scaleSet[(int) (r.nextUnit() * 9.99f)];
            palette[i] = (std::abs(cand) <= pitchRange) ? cand : 0.f;
        }
        const bool lowLane = lane <= 1;
        const float rollProb = lowLane ? 0.f : chaos * 0.12f;
        const float revProb = lowLane ? 0.f : chaos * chaos * 0.15f;
        const float flamProb = 0.05f + 0.10f * chaos;

        auto addHit = [&](float beat, float vel, bool allowExtras) {
            if (beat < 0.f || beat >= L) return;
            Hit h;
            h.beat = beat;
            h.velocity = clampf(vel, 0.12f, 1.0f);
            h.pitch = palette[(int) (r.nextUnit() * 2.99f)];
            h.pan = clampf(lanePan + (r.nextUnit() - 0.5f) * 0.3f * chaos, -1.f, 1.f);
            h.reverse = r.nextUnit() < revProb;
            p.add(lane, h);
            if (!allowExtras) return;
            if (r.nextUnit() < flamProb) {                         // grace note just before
                Hit g = h; g.beat = beat - 0.06f; g.velocity = h.velocity * 0.35f; g.reverse = false;
                if (g.beat >= 0.f) p.add(lane, g);
            }
            if (r.nextUnit() < rollProb) {                         // a short roll
                const int n = 3 + (int) (r.nextUnit() * 4.0f);
                const float spacing = r.nextUnit() < 0.5f ? 0.125f : 1.0f / 12.0f;
                const bool up = r.nextUnit() < 0.5f;
                for (int i = 1; i < n; ++i) {
                    Hit x = h;
                    x.beat = beat + spacing * (float) i;
                    const float t = (float) i / (float) n;
                    x.velocity = clampf(h.velocity * (up ? 0.45f + 0.55f * t : 1.0f - 0.55f * t), 0.12f, 1.f);
                    if (x.beat < L) p.add(lane, x);
                }
            }
        };

        const bool conventional = lane != 7 && detail::templateFor(lane, 0) != nullptr
                                  && r.nextUnit() < std::pow(1.0f - chaos, 1.3f);

        if (conventional) {
            // A recognisable one-bar groove, repeated, then thinned or thickened by density.
            const int* mask = detail::templateFor(lane, (int) (r.nextUnit() * 1.99f));
            const float keep = 0.5f + 0.5f * density;
            const float flip = 0.04f + 0.2f * chaos;
            const int bars = (int) std::round(L / 4.0f);
            for (int b = 0; b < bars; ++b) {
                for (int s = 0; s < 16; ++s) {
                    bool on = mask[s] != 0;
                    if (on && s != 0 && r.nextUnit() > keep) on = false;              // thin
                    if (!on && r.nextUnit() < flip * (density - 0.3f > 0.f ? density : 0.2f)) on = true;   // add
                    if (on && r.nextUnit() < flip * 0.5f) on = false;                  // drop
                    if (on) {
                        const float beat = (float) b * 4.0f + (float) s * 0.25f;
                        const float accent = (s % 4 == 0) ? 0.18f : 0.0f;
                        addHit(beat, urand(r, 0.55f, 0.95f) + accent, true);
                    }
                }
            }
        } else {
            const float perBeat = detail::pickGrid(r, chaos);
            const int stepsPerBar = std::max(2, (int) std::round(perBeat * 4.0f));
            int cycle;
            if (chaos < 0.4f || r.nextUnit() < 0.45f) {
                const int opts[3] = { stepsPerBar, std::max(2, stepsPerBar / 2), stepsPerBar * 2 };
                cycle = opts[(int) (r.nextUnit() * 2.99f)];
            } else {
                cycle = 3 + (int) (r.nextUnit() * 20.0f);                // odd, polymetric cycles
            }
            const float cycleBeats = (float) cycle / perBeat;
            const bool useEuclid = r.nextUnit() < 0.65f;
            const int k = std::max(1, std::min(cycle - 1, (int) std::round((float) cycle * (0.12f + 0.5f * density) * urand(r, 0.6f, 1.4f))));
            const int rot = (int) (r.nextUnit() * (float) cycle);
            const float fillP = 0.12f + 0.5f * density;
            for (int c = 0; (float) c * cycleBeats < L; ++c) {
                for (int s = 0; s < cycle; ++s) {
                    const float beat = (float) c * cycleBeats + (float) s / perBeat;
                    if (beat >= L) break;
                    const bool on = useEuclid ? detail::euclid(k, cycle, s, rot) : (r.nextUnit() < fillP);
                    if (!on) continue;
                    const bool onBeat = std::abs(beat - std::round(beat)) < 1.0e-4f;
                    addHit(beat, urand(r, 0.45f, 0.95f) + (onBeat ? 0.12f : 0.f), true);
                }
            }
        }

        // Ghost notes: quiet extra hits that make a groove feel played rather than programmed.
        if (!lowLane && p.count[lane] > 0) {
            const int ghosts = (int) std::round((float) p.count[lane] * (0.08f + 0.25f * chaos) * r.nextUnit());
            for (int g = 0; g < ghosts; ++g) {
                const float beat = std::floor(r.nextUnit() * L * 4.0f) * 0.25f + 0.125f;
                addHit(beat, urand(r, 0.18f, 0.38f), false);
            }
        }
    }

    // Never silent: if every lane rolled "off", fall back to a kick.
    bool any = false;
    for (int i = 0; i < kLanes; ++i) any = any || p.count[i] > 0;
    if (!any) {
        for (float b = 0.f; b < L; b += 2.f) { Hit h; h.beat = b; h.velocity = 0.9f; p.add(0, h); }
        p.active[0] = true;
    }
}

//==============================================================================
// Between loops the pattern drifts: hits drop out, change, or appear. The
// variant for loop k is a pure function of (seed, k), so playback is repeatable.
inline void mutatePattern(Pattern& p, uint32_t variantSeed, float amount) {
    amount = clampf(amount, 0.f, 1.f);
    if (amount <= 0.f) return;
    FastRandom r(mixSeed(variantSeed, 0xA11CEu));
    for (int i = 0; i < 4; ++i) r.nextUnit();
    for (int lane = 0; lane < kLanes; ++lane) {
        if (p.count[lane] == 0) continue;
        if (r.nextUnit() < amount * 0.10f) { p.count[lane] = 0; continue; }       // lane drops out this loop
        int w = 0;
        for (int i = 0; i < p.count[lane]; ++i) {
            Hit h = p.hits[lane][i];
            const float u = r.nextUnit();
            if (u < amount * 0.30f) continue;                                     // dropped
            if (u < amount * 0.65f) {                                             // re-voiced
                h.velocity = clampf(h.velocity * urand(r, 0.6f, 1.3f), 0.12f, 1.f);
                if (r.nextUnit() < 0.3f) h.pitch += (float) ((int) (r.nextUnit() * 5.0f) - 2);
                h.pan = clampf(h.pan + (r.nextUnit() - 0.5f) * 0.6f, -1.f, 1.f);
                if (r.nextUnit() < 0.05f) h.reverse = !h.reverse;
            }
            p.hits[lane][w++] = h;
        }
        p.count[lane] = w;
        const int adds = (int) (amount * 4.0f * r.nextUnit());
        for (int a = 0; a < adds; ++a) {
            Hit h;
            const float grid = r.nextUnit() < 0.7f ? 4.f : 3.f;
            h.beat = std::floor(r.nextUnit() * p.loopBeats * grid) / grid;
            h.velocity = urand(r, 0.4f, 0.9f);
            if (p.count[lane] > 0) {
                const Hit& src = p.hits[lane][(int) (r.nextUnit() * (float) p.count[lane]) % p.count[lane]];
                h.pitch = src.pitch; h.pan = src.pan;
            }
            p.add(lane, h);
        }
    }
}

} // namespace scattered
