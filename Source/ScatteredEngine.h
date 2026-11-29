#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include "DrumLibrary.h"
#include "PatternGenerator.h"

namespace scattered {

/**
 * Plays scheduled hits from the drum library. Fixed-size, allocation-free:
 * a pool of voices, a small sorted trigger list, hat choke groups, reverse
 * playback, and per-hit pitch (resampling) and pan.
 */
class ScatteredEngine {
public:
    static constexpr int kVoices = 64;
    static constexpr int kMaxTriggers = 1024;

    struct Trigger {
        int offset = 0;      // sample position within the block
        int lane = 0;
        int sound = 0;
        float velocity = 1.f;
        float pitch = 0.f;   // semitones
        float pan = 0.f;
        bool reverse = false;
    };

    void prepare(const DrumLibrary* lib) {
        library = lib;
        reset();
    }

    void reset() {
        for (auto& v : voices) v.active = false;
        numTriggers = 0;
        startCounter = 0;
    }

    void clearTriggers() { numTriggers = 0; }

    bool schedule(const Trigger& t) {
        if (numTriggers >= kMaxTriggers) return false;
        triggers[numTriggers++] = t;
        return true;
    }

    int activeVoices() const {
        int n = 0;
        for (const auto& v : voices) n += v.active ? 1 : 0;
        return n;
    }

    // Adds into out. laneGain has kLanes + 1 entries: one level per lane, plus a final unity slot
    // (lane == kLanes) used for auditioning a sound regardless of mutes.
    void render(float* left, float* right, int numSamples, const float* laneGain) {
        std::sort(triggers, triggers + numTriggers, [](const Trigger& a, const Trigger& b) { return a.offset < b.offset; });
        int next = 0;
        for (int i = 0; i < numSamples; ++i) {
            while (next < numTriggers && triggers[next].offset <= i) {
                startVoice(triggers[next], laneGain);
                ++next;
            }
            float l = 0.f, r = 0.f;
            for (auto& v : voices) {
                if (!v.active) continue;
                const int ip = (int) v.pos;
                if (ip < 0 || ip >= v.length - 1) { v.active = false; continue; }
                const float frac = (float) (v.pos - (double) ip);
                float s = v.data[ip] + (v.data[ip + 1] - v.data[ip]) * frac;
                if (v.chokeLeft >= 0) {
                    s *= (float) v.chokeLeft / (float) kChokeSamples;
                    if (--v.chokeLeft < 0) { v.active = false; continue; }
                }
                l += s * v.gainL;
                r += s * v.gainR;
                v.pos += v.step;
            }
            left[i] += l;
            right[i] += r;
        }
        numTriggers = 0;
    }

private:
    static constexpr int kChokeSamples = 240;

    struct Voice {
        const float* data = nullptr;
        int length = 0;
        double pos = 0.0, step = 1.0;
        float gainL = 0.f, gainR = 0.f;
        int choke = 0;
        int chokeLeft = -1;
        uint32_t started = 0;
        bool active = false;
    };

    void startVoice(const Trigger& t, const float* laneGain) {
        if (library == nullptr || !library->ready()) return;
        const auto& snd = library->sound(t.sound);
        if (snd.size() < 4) return;

        const int group = DrumLibrary::chokeGroupFor(DrumLibrary::familyOf(t.sound));
        if (group != 0)
            for (auto& v : voices)
                if (v.active && v.choke == group && v.chokeLeft < 0) v.chokeLeft = kChokeSamples;

        Voice* slot = nullptr;
        for (auto& v : voices) if (!v.active) { slot = &v; break; }
        if (slot == nullptr) {                                  // steal the oldest
            slot = &voices[0];
            for (auto& v : voices) if (v.started < slot->started) slot = &v;
        }

        const double rate = std::pow(2.0, (double) t.pitch / 12.0);
        slot->data = snd.data();
        slot->length = (int) snd.size();
        slot->step = t.reverse ? -rate : rate;
        slot->pos = t.reverse ? (double) (slot->length - 2) : 0.0;
        const float ang = (clampf(t.pan, -1.f, 1.f) + 1.0f) * 0.78539816f;     // pi/4
        const float g = 0.4f * clampf(t.velocity, 0.f, 1.f) * laneGain[std::max(0, std::min(t.lane, kLanes))];
        slot->gainL = std::cos(ang) * 1.41421356f * g;
        slot->gainR = std::sin(ang) * 1.41421356f * g;
        slot->choke = group;
        slot->chokeLeft = -1;
        slot->started = ++startCounter;
        slot->active = true;
    }

    const DrumLibrary* library = nullptr;
    Voice voices[kVoices];
    Trigger triggers[kMaxTriggers];
    int numTriggers = 0;
    uint32_t startCounter = 0;
};

} // namespace scattered
