#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_data_structures/juce_data_structures.h>
#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

/**
 * A .mid file used as Destroy mode's source rhythm: note onsets in quarter-note beats inside a loop
 * of whole bars. The file's tempo is ignored (the loop follows the host or the plugin's tempo).
 * Immutable once built; loaded and saved on the message thread only.
 */
struct MidiSource {
    struct Note {
        double beat = 0.0;
        float duration = 0.f;       // beats
        int note = 36;
        int channel = 10;
        float velocity = 1.f;
    };

    static constexpr int kMaxNotes = 20000;
    static constexpr double kMaxLoopBeats = 2048.0;

    juce::String name;
    double loopBeats = 4.0;
    std::vector<Note> notes;        // sorted by beat

    static std::shared_ptr<const MidiSource> load(const juce::File& file, juce::String& error) {
        juce::FileInputStream in(file);
        if (!in.openedOk()) { error = "Could not open " + file.getFileName(); return nullptr; }
        if (in.getTotalLength() > 4 * 1024 * 1024) { error = "That MIDI file is too large"; return nullptr; }
        juce::MidiFile midi;
        if (!midi.readFrom(in)) { error = "Not a readable MIDI file"; return nullptr; }
        const double ticks = (double) midi.getTimeFormat();
        if (ticks <= 0.0) { error = "SMPTE-timecode MIDI files are not supported"; return nullptr; }

        double barBeats = 4.0;
        juce::MidiMessageSequence signatures;
        midi.findAllTimeSigEvents(signatures);
        if (signatures.getNumEvents() > 0) {
            int num = 4, den = 4;
            signatures.getEventPointer(0)->message.getTimeSignatureInfo(num, den);
            if (num > 0 && den > 0) barBeats = juce::jlimit(0.5, 64.0, num * 4.0 / den);
        }

        auto out = std::make_shared<MidiSource>();
        out->name = file.getFileName();
        double endBeat = 0.0;
        for (int t = 0; t < midi.getNumTracks(); ++t) {
            juce::MidiMessageSequence track(*midi.getTrack(t));
            track.updateMatchedPairs();
            endBeat = std::max(endBeat, track.getEndTime() / ticks);
            for (const auto* event : track) {
                const auto& m = event->message;
                if (!m.isNoteOn()) continue;
                if ((int) out->notes.size() >= kMaxNotes) { error = "That MIDI file has too many notes"; return nullptr; }
                Note n;
                n.beat = m.getTimeStamp() / ticks;
                if (event->noteOffObject != nullptr)
                    n.duration = (float) std::max(0.0, (event->noteOffObject->message.getTimeStamp() - m.getTimeStamp()) / ticks);
                n.note = m.getNoteNumber();
                n.channel = m.getChannel();
                n.velocity = m.getFloatVelocity();
                out->notes.push_back(n);
            }
        }
        if (out->notes.empty()) { error = "No notes in " + file.getFileName(); return nullptr; }
        std::stable_sort(out->notes.begin(), out->notes.end(), [](const Note& a, const Note& b) { return a.beat < b.beat; });

        // Drop whole empty bars at the front (never part of a bar, so the downbeat stays put),
        // then round the length to whole bars that hold every note.
        const double start = std::floor(out->notes.front().beat / barBeats + 1.0e-6) * barBeats;
        for (auto& n : out->notes) n.beat -= start;
        const double lastBar = std::floor(out->notes.back().beat / barBeats + 1.0e-6) + 1.0;
        const double endBar = std::round((endBeat - start) / barBeats);
        out->loopBeats = std::max(lastBar, endBar) * barBeats;
        if (!(out->loopBeats <= kMaxLoopBeats)) { error = "That MIDI file is too long to loop"; return nullptr; }
        return out;
    }

    juce::ValueTree toTree() const {
        juce::StringArray parts;
        for (const auto& n : notes)
            parts.add(juce::String(n.beat, 6) + "," + juce::String(n.duration, 6) + "," + juce::String(n.note) + ","
                      + juce::String(n.channel) + "," + juce::String(n.velocity, 4));
        juce::ValueTree tree(treeType());
        tree.setProperty("name", name, nullptr);
        tree.setProperty("loopBeats", loopBeats, nullptr);
        tree.setProperty("notes", parts.joinIntoString(";"), nullptr);
        return tree;
    }

    // Saved state comes from outside: everything is range-checked.
    static std::shared_ptr<const MidiSource> fromTree(const juce::ValueTree& tree) {
        if (!tree.hasType(treeType())) return nullptr;
        auto out = std::make_shared<MidiSource>();
        out->name = tree.getProperty("name").toString();
        out->loopBeats = (double) tree.getProperty("loopBeats");
        if (!(out->loopBeats >= 0.5 && out->loopBeats <= kMaxLoopBeats)) return nullptr;
        for (const auto& part : juce::StringArray::fromTokens(tree.getProperty("notes").toString(), ";", "")) {
            const auto f = juce::StringArray::fromTokens(part, ",", "");
            if (f.size() != 5 || (int) out->notes.size() >= kMaxNotes) continue;
            Note n;
            n.beat = f[0].getDoubleValue();
            n.duration = juce::jlimit(0.0f, (float) kMaxLoopBeats, f[1].getFloatValue());
            n.note = juce::jlimit(0, 127, f[2].getIntValue());
            n.channel = juce::jlimit(1, 16, f[3].getIntValue());
            n.velocity = juce::jlimit(0.0f, 1.0f, f[4].getFloatValue());
            if (n.beat >= 0.0 && n.beat < out->loopBeats) out->notes.push_back(n);
        }
        if (out->notes.empty()) return nullptr;
        std::stable_sort(out->notes.begin(), out->notes.end(), [](const Note& a, const Note& b) { return a.beat < b.beat; });
        return out;
    }

    static const juce::Identifier& treeType() { static const juce::Identifier id("MidiSource"); return id; }
};
