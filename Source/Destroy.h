#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include "FastRandom.h"
#include "PatternGenerator.h"

/**
 * Destroy mode: someone else's rhythm (live MIDI or a .mid file) is chopped into
 * re-triggers and rests, and played on Scattered's kit.
 *
 * The chop is MidiDestruct's randomizeRhythm, one note at a time and without
 * allocating. Two differences, both needed for drums: a hit is always treated as
 * at least `span` long (drum notes are very short, and a live note has no known
 * length), and a hit too short to split can still be dropped.
 */
namespace scattered {
namespace destroy {

constexpr int kMaxSegments = 4;
constexpr float kArticulation = 0.85f;      // each re-trigger is shaved short of its slot

struct Segment {
    float start = 0.f;      // beats after the source hit
    float length = 0.f;     // beats
};

struct Chop {
    int count = 0;          // 0 = the whole hit was dropped
    Segment segments[kMaxSegments];
};

// A pure function of its arguments.
inline Chop chop(float durationBeats, int gridPerBeat, float dropChance, uint32_t seed) {
    FastRandom r(mixSeed(seed, 0xDE57u));
    for (int i = 0; i < 4; ++i) r.nextUnit();

    const int grid = std::max(1, gridPerBeat);
    const float step = 1.0f / (float) grid;
    const int cells = std::max(1, (int) std::lround(durationBeats / step));
    const int maxSegments = std::min(cells, kMaxSegments);
    const int numSegments = 1 + std::min(maxSegments - 1, (int) (r.nextUnit() * (float) maxSegments));

    // (numSegments - 1) distinct grid boundaries out of (cells - 1): selection sampling, ascending.
    int boundaries[kMaxSegments + 1] = { 0 };
    int chosen = 0;
    for (int cut = 1; cut < cells && chosen < numSegments - 1; ++cut) {
        const int left = cells - cut, needed = numSegments - 1 - chosen;
        if (r.nextUnit() * (float) left < (float) needed) boundaries[++chosen] = cut;
    }
    boundaries[numSegments] = cells;

    Chop out;
    for (int s = 0; s < numSegments; ++s) {
        if (r.nextUnit() < dropChance) continue;            // this slot is a rest
        Segment seg;
        seg.start = (float) boundaries[s] * step;
        const float slot = numSegments == 1 ? durationBeats : (float) (boundaries[s + 1] - boundaries[s]) * step;
        seg.length = std::max(slot * kArticulation, 1.0e-3f);
        out.segments[out.count++] = seg;
    }
    return out;
}

// The seed for one hit: the same pitch at the same place in the loop is destroyed the same way every
// time round, except that Mutate gives some places a new roll on later loops (loop 0 is the original).
inline uint32_t hitSeed(uint32_t seed, long long cellInLoop, int note, long long loop, float mutate) {
    uint32_t s = mixSeed(mixSeed(seed, (uint32_t) cellInLoop), (uint32_t) note * 131u + 7u);
    if (loop > 0 && mutate > 0.f) {
        FastRandom r(mixSeed(s, (uint32_t) loop * 2654435761u));
        for (int i = 0; i < 4; ++i) r.nextUnit();
        if (r.nextUnit() < mutate) s = mixSeed(s, (uint32_t) loop);
    }
    return s;
}

// Which of Scattered's lanes a MIDI note plays, following the General MIDI drum map. Lane roles are the
// kit's: 0 kick, 1 low drum, 2 snare/clap, 3 closed hat, 4 open hat, 5 percussion, 6 metal, 7 wildcard.
inline int laneForNote(int note) {
    switch (note) {
        case 35: case 36: return 0;
        case 41: case 43: case 45: case 47: case 48: case 50: return 1;
        case 37: case 38: case 39: case 40: return 2;
        case 42: case 44: return 3;
        case 46: return 4;
        case 49: case 51: case 52: case 53: case 55: case 57: case 59: return 6;
        default: break;
    }
    if (note >= 54 && note <= 81) return (note == 69 || note == 70 || note >= 71) ? 7 : 5;
    return ((note % kLanes) + kLanes) % kLanes;     // anything else is spread across the kit
}

//==============================================================================
// Re-triggers waiting for their moment, on the plugin's own beat clock. Fixed size, audio thread only.
struct Pending {
    double due = 0.0;           // clock beats
    float length = 0.f;         // beats
    int note = 36;
    int channel = 1;
    float velocity = 1.f;
    bool fromFile = false;
};

class Queue {
public:
    static constexpr int kCapacity = 1024;

    void clear() { count = 0; }
    int size() const { return count; }

    bool push(const Pending& p) {
        if (count >= kCapacity) return false;
        items[count++] = p;
        return true;
    }

    // The earliest item due before `end`, removed from the queue.
    bool popDue(double end, Pending& out) {
        int best = -1;
        for (int i = 0; i < count; ++i)
            if (items[i].due < end && (best < 0 || items[i].due < items[best].due)) best = i;
        if (best < 0) return false;
        out = items[best];
        items[best] = items[--count];
        return true;
    }

    void removeFileItems() {
        for (int i = 0; i < count;)
            if (items[i].fromFile) items[i] = items[--count];
            else ++i;
    }

private:
    Pending items[kCapacity];
    int count = 0;
};

} // namespace destroy
} // namespace scattered
