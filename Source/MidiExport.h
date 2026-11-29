#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <algorithm>
#include <cmath>
#include <vector>
#include "DrumLibrary.h"
#include "PatternGenerator.h"

/**
 * Turns the rhythm on the grid into a standard MIDI file, so a beat worth keeping can leave the plugin.
 * Message thread only.
 */
namespace scattered {
namespace midiexport {

constexpr int kTicksPerBeat = 960;
constexpr double kHitBeats = 0.125;         // a drum hit's written length (1/32)

struct Note {
    double beat = 0.0;
    double length = kHitBeats;
    int note = 36;
    int channel = 10;
    float velocity = 1.f;
};

// Swing as playback applies it: every off-16th is pushed later. `amount` is the knob, 0..1.
inline double swungBeat(double beat, float amount) {
    if (amount <= 0.f) return beat;
    const double s = beat * 4.0;
    if (std::abs(s - std::round(s)) < 1.0e-3 && ((long long) std::round(s)) % 2 == 1) return beat + (double) (amount * 0.5f) * 0.25;
    return beat;
}

// A General MIDI drum note for each lane, from the family of the sound it plays. Lanes never share a note,
// so every lane stays separate in the DAW.
inline void notesForSounds(const int* sounds, int* notes) {
    static const int choices[DrumLibrary::NumFamilies][3] = {
        { 36, 35, 41 }, { 38, 40, 37 }, { 39, 40, 54 }, { 37, 75, 76 }, { 42, 44, 54 }, { 46, 55, 54 },
        { 70, 69, 82 }, { 45, 47, 50 }, { 63, 64, 62 }, { 56, 67, 68 }, { 53, 51, 59 }, { 49, 57, 52 },
        { 58, 74, 73 }, { 76, 77, 81 }, { 67, 68, 80 }, { 69, 82, 55 } };
    bool used[128] = {};
    for (int lane = 0; lane < kLanes; ++lane) {
        const int family = std::max(0, std::min(DrumLibrary::familyOf(sounds[lane]), (int) DrumLibrary::NumFamilies - 1));
        int pick = -1;
        for (int c = 0; c < 3 && pick < 0; ++c)
            if (!used[choices[family][c]]) pick = choices[family][c];
        for (int n = 35; n < 128 && pick < 0; ++n)
            if (!used[n]) pick = n;
        used[pick] = true;
        notes[lane] = pick;
    }
}

// A one-track file exactly `lengthBeats` long. Notes struck together on one pitch are merged, and a note
// ends no later than the next one on its pitch begins.
inline juce::MidiFile makeFile(std::vector<Note> notes, double lengthBeats, double bpm) {
    const long long end = std::llround(lengthBeats * kTicksPerBeat);
    struct Tick { long long on, off; int note, channel; float velocity; };
    std::vector<Tick> ticks;
    for (const auto& n : notes) {
        const long long on = std::llround(n.beat * kTicksPerBeat);
        if (on < 0 || on >= end) continue;
        ticks.push_back({ on, std::min(end, on + std::max(1LL, (long long) std::llround(n.length * kTicksPerBeat))),
                          n.note, n.channel, n.velocity });
    }
    std::sort(ticks.begin(), ticks.end(), [](const Tick& a, const Tick& b) {
        if (a.channel != b.channel) return a.channel < b.channel;
        if (a.note != b.note) return a.note < b.note;
        return a.on < b.on;
    });
    std::vector<Tick> merged;
    for (const auto& t : ticks) {
        if (!merged.empty() && merged.back().channel == t.channel && merged.back().note == t.note) {
            auto& last = merged.back();
            if (last.on == t.on) { last.velocity = std::max(last.velocity, t.velocity); last.off = std::max(last.off, t.off); continue; }
            last.off = std::min(last.off, t.on);
        }
        merged.push_back(t);
    }

    juce::MidiMessageSequence seq;
    seq.addEvent(juce::MidiMessage::tempoMetaEvent(juce::roundToInt(60000000.0 / std::max(20.0, bpm))), 0.0);
    // Offs go in first: at a shared tick the sequence keeps insertion order, so a note closes before it reopens.
    for (const auto& t : merged) seq.addEvent(juce::MidiMessage::noteOff(t.channel, t.note), (double) t.off);
    for (const auto& t : merged)
        seq.addEvent(juce::MidiMessage::noteOn(t.channel, t.note,
                     (juce::uint8) juce::jlimit(1, 127, juce::roundToInt(t.velocity * 127.0f))), (double) t.on);
    seq.addEvent(juce::MidiMessage::endOfTrack(), (double) end);    // keeps trailing silence: whole bars
    seq.updateMatchedPairs();

    juce::MidiFile file;
    file.setTicksPerQuarterNote(kTicksPerBeat);
    file.addTrack(seq);
    return file;
}

} // namespace midiexport
} // namespace scattered
