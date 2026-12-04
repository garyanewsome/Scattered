#include <deque>
// Headless tests for Scattered. Build and run:
//   cmake --build cmake-build --target ScatteredTests
//   cmake-build/ScatteredTests_artefacts/Release/ScatteredTests
//   ... ScatteredTests --render outdir     writes each factory preset to a WAV so you can listen
//   ... ScatteredTests --snapshot out.png [file.mid]  renders the editor offscreen (with a file: Destroy mode)
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include <cmath>
#include <iostream>
#include <memory>
#include <set>
#include <vector>

#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "Presets.h"

using namespace scattered;

namespace {

int failures = 0;
void check(bool ok, const juce::String& what) {
    std::cout << (ok ? "  PASS  " : "  FAIL  ") << what << std::endl;
    if (!ok) ++failures;
}

struct FakeHost : juce::AudioPlayHead {
    double bpm = 120.0, ppq = 0.0;
    bool playing = true;
    juce::Optional<PositionInfo> getPosition() const override {
        PositionInfo p;
        p.setBpm(bpm); p.setPpqPosition(ppq); p.setIsPlaying(playing);
        return p;
    }
};

void setParam(ScatteredAudioProcessor& p, const char* id, float v) {
    auto* prm = p.apvts.getParameter(id);
    jassert(prm != nullptr);
    prm->setValueNotifyingHost(prm->convertTo0to1(v));
}

using Params = std::vector<std::pair<const char*, float>>;
struct Audio { std::vector<float> l, r; };

// Renders through the real processor. If host != nullptr the transport drives it,
// otherwise it free-runs (sync = Free Run, play = Play).
Audio run(int block, int total, const Params& params, FakeHost* host = nullptr, double sr = 48000.0) {
    ScatteredAudioProcessor proc;
    if (host) proc.setPlayHead(host);
    proc.setPlayConfigDetails(0, 2, sr, block);
    proc.prepareToPlay(sr, block);
    for (auto& kv : params) setParam(proc, kv.first, kv.second);
    if (!host) { setParam(proc, "sync", 1.0f); setParam(proc, "play", 1.0f); }
    Audio a;
    juce::AudioBuffer<float> buf(2, block);
    juce::MidiBuffer midi;
    for (int s = 0; s < total; s += block) {
        const int n = std::min(block, total - s);
        buf.setSize(2, n, false, false, true);
        proc.processBlock(buf, midi);
        for (int i = 0; i < n; ++i) { a.l.push_back(buf.getSample(0, i)); a.r.push_back(buf.getSample(1, i)); }
        if (host) host->ppq += (double) n / sr * host->bpm / 60.0;
    }
    return a;
}

float peak(const Audio& a) { float p = 0; for (size_t i = 0; i < a.l.size(); ++i) p = std::max({p, std::abs(a.l[i]), std::abs(a.r[i])}); return p; }
double rms(const std::vector<float>& x, int a, int b) { double e = 0; for (int i = a; i < b; ++i) e += (double) x[(size_t) i] * x[(size_t) i]; return std::sqrt(e / std::max(1, b - a)); }

bool samePattern(const Pattern& a, const Pattern& b) {
    for (int l = 0; l < kLanes; ++l) {
        if (a.count[l] != b.count[l]) return false;
        for (int i = 0; i < a.count[l]; ++i) {
            const auto &x = a.hits[l][i], &y = b.hits[l][i];
            if (x.beat != y.beat || x.velocity != y.velocity || x.pitch != y.pitch || x.pan != y.pan || x.reverse != y.reverse) return false;
        }
    }
    return true;
}

// One processor in Destroy mode, free of any host, fed MIDI at absolute sample positions.
struct DestroyRun {
    Audio audio;
    std::vector<std::pair<int, juce::MidiMessage>> out;
    int ons() const { int n = 0; for (auto& e : out) n += e.second.isNoteOn() ? 1 : 0; return n; }
    // Every note-on is closed, nothing is closed twice, and no pitch is ever opened while already open.
    bool paired() const {
        std::set<int> open;
        for (auto& e : out) {
            const int key = e.second.getChannel() * 128 + e.second.getNoteNumber();
            if (e.second.isNoteOn()) { if (!open.insert(key).second) return false; }
            else if (e.second.isNoteOff()) { if (open.erase(key) == 0) return false; }
        }
        return open.empty();
    }
    std::vector<int> onTimes() const { std::vector<int> t; for (auto& e : out) if (e.second.isNoteOn()) t.push_back(e.first); return t; }
};

using Notes = std::vector<std::pair<int, int>>;      // (sample position, note number)

void feed(ScatteredAudioProcessor& proc, DestroyRun& r, const Notes& notes, int block, int total) {
    juce::AudioBuffer<float> buf(2, block);
    const int base = (int) r.audio.l.size();
    for (int s = 0; s < total; s += block) {
        const int n = std::min(block, total - s);
        buf.setSize(2, n, false, false, true);
        juce::MidiBuffer midi;
        for (auto& note : notes)
            if (note.first >= s && note.first < s + n)
                midi.addEvent(juce::MidiMessage::noteOn(10, note.second, 0.9f), note.first - s);
        proc.processBlock(buf, midi);
        for (auto meta : midi) r.out.push_back({ base + s + meta.samplePosition, meta.getMessage() });
        for (int i = 0; i < n; ++i) { r.audio.l.push_back(buf.getSample(0, i)); r.audio.r.push_back(buf.getSample(1, i)); }
    }
}

std::unique_ptr<ScatteredAudioProcessor> destroyProc(int block, const Params& params) {
    auto proc = std::make_unique<ScatteredAudioProcessor>();
    proc->setPlayConfigDetails(0, 2, 48000.0, block);
    proc->prepareToPlay(48000.0, block);
    setParam(*proc, "mode", 1.0f); setParam(*proc, "sync", 1.0f); setParam(*proc, "play", 1.0f);
    setParam(*proc, "reverb", 0.0f); setParam(*proc, "mutate", 0.0f); setParam(*proc, "midi_out", 1.0f);
    for (auto& kv : params) setParam(*proc, kv.first, kv.second);
    return proc;
}

// 24000 samples per beat; a hit on every eighth for `bars` bars.
Notes eighths(int bars) {
    Notes n;
    static const int pitches[8] = { 36, 42, 38, 42, 36, 46, 38, 42 };
    for (int i = 0; i < bars * 8; ++i) n.push_back({ i * 12000, pitches[i % 8] });
    return n;
}

void testDestroyLive() {
    std::cout << "[10] Destroy mode: the chop\n";
    {
        bool inside = true, ordered = true, same = true;
        int split = 0, dropped = 0;
        for (uint32_t s = 0; s < 2000; ++s) {
            const auto c = destroy::chop(1.0f, 4, 0.3f, s), d = destroy::chop(1.0f, 4, 0.3f, s);
            same &= c.count == d.count;
            for (int i = 0; i < c.count; ++i) {
                inside &= c.segments[i].start >= 0.f && c.segments[i].start + c.segments[i].length <= 1.0001f;
                if (i > 0) ordered &= c.segments[i].start >= c.segments[i - 1].start + c.segments[i - 1].length;
                same &= c.segments[i].start == d.segments[i].start;
            }
            split += c.count > 1; dropped += c.count == 0;
        }
        check(inside && ordered, "re-triggers stay inside the hit's span, in order, without overlapping");
        check(same, "the same seed chops the same way");
        check(split > 500 && dropped > 50, "hits get split (" + juce::String(split) + " of 2000) and dropped (" + juce::String(dropped) + ")");
        check(destroy::chop(1.0f, 4, 1.0f, 5).count == 0, "drop 100% removes the hit");
        int whole = 0;
        for (uint32_t s = 0; s < 200; ++s) { const auto c = destroy::chop(0.5f, 2, 0.0f, s); whole += c.count == 1 && c.segments[0].start == 0.f; }
        check(whole == 200, "a span of one grid cell cannot split, and with drop 0 always plays");
        check(destroy::laneForNote(36) == 0 && destroy::laneForNote(38) == 2 && destroy::laneForNote(42) == 3 && destroy::laneForNote(46) == 4,
              "General MIDI kick, snare and hats land on the matching lanes");
        bool lanesOk = true; for (int i = 0; i < 128; ++i) lanesOk &= destroy::laneForNote(i) >= 0 && destroy::laneForNote(i) < kLanes;
        check(lanesOk, "every MIDI note maps to a lane");
    }

    std::cout << "[11] Destroy mode: live MIDI\n";
    const int total = 192000 + 48000;           // two bars of playing, then time for the tail
    {
        auto p = destroyProc(512, {});
        DestroyRun idle; feed(*p, idle, {}, 512, 96000);
        check(peak(idle.audio) == 0.0f && idle.out.empty(), "no input: silent, no loop of its own");

        auto q = destroyProc(512, {}); DestroyRun a; feed(*q, a, eighths(2), 512, total);
        check(peak(a.audio) > 0.1f && peak(a.audio) <= 1.0f, "played hits sound (peak " + juce::String(peak(a.audio), 2) + ")");
        check(a.ons() > 0 && a.paired(), "MIDI out: " + juce::String(a.ons()) + " notes from 16 hits, every one closed");
        const auto times = a.onTimes();
        bool onGrid = true; for (int t : times) onGrid &= std::abs(t % 6000 - 0) <= 1 || std::abs(t % 6000 - 6000) <= 1;
        check(onGrid, "re-triggers land on the 1/16 grid");

        auto r = destroyProc(512, {}); DestroyRun b; feed(*r, b, eighths(2), 512, total);
        check(a.audio.l == b.audio.l && a.onTimes() == b.onTimes(), "the same playing and seed give the same result");
        auto s = destroyProc(64, {}); DestroyRun c; feed(*s, c, eighths(2), 64, total);
        const auto ct = c.onTimes();
        bool blockSame = ct.size() == times.size();
        for (size_t i = 0; blockSame && i < ct.size(); ++i) blockSame = std::abs(ct[i] - times[i]) <= 1;
        check(blockSame, "64 and 512 samples per block give the same timing");
        auto u = destroyProc(512, { {"pattern_seed", 999} }); DestroyRun d; feed(*u, d, eighths(2), 512, total);
        check(d.onTimes() != times, "a different beat seed destroys it differently");

        auto v = destroyProc(512, { {"drop", 1.0f} }); DestroyRun e; feed(*v, e, eighths(2), 512, total);
        check(peak(e.audio) == 0.0f && e.out.empty(), "drop 100%: nothing gets through");
        auto w = destroyProc(512, { {"drop", 0.0f}, {"chop_span", 0.0f}, {"chop_grid", 0.0f} }); DestroyRun f; feed(*w, f, eighths(2), 512, total);
        check(f.ons() == 16 && f.paired(), "drop 0 with a one-cell span passes all 16 hits through");

        auto x = destroyProc(512, { {"midi_out", 0.0f} }); DestroyRun g; feed(*x, g, eighths(2), 512, total);
        check(g.out.empty() && g.audio.l == a.audio.l, "MIDI out off: nothing is sent (input is not echoed), audio unchanged");
    }
    {
        // Seed repeats each loop with mutate at 0, drifts with it up.
        Notes two = eighths(4);
        auto times = [&](float mutate) {
            auto p = destroyProc(512, { {"mutate", mutate} });
            DestroyRun r; feed(*p, r, two, 512, 384000 + 48000);
            std::vector<int> first, second;
            // Skip the first beat of each window: it also holds re-triggers spilling over from the loop before.
            for (int t : r.onTimes()) {
                if (t >= 24000 && t < 192000 - 100) first.push_back(t);
                else if (t >= 192000 + 24000 && t < 384000 - 100) second.push_back(t - 192000);
            }
            return std::make_pair(first, second);
        };
        const auto still = times(0.0f), moving = times(1.0f);
        check(still.first == still.second, "mutate 0: the second loop is destroyed exactly like the first");
        check(moving.first != moving.second, "mutate up: later loops differ");
    }
    {
        auto p = destroyProc(512, { {"play", 0.0f}, {"drop", 0.0f} });
        DestroyRun r; feed(*p, r, { { 100, 36 } }, 512, 48000);
        check(r.ons() >= 1 && r.paired() && r.onTimes().front() == 100, "plays live with the transport stopped, sample accurate");

        for (const char* id : { "mode", "midi_out" }) {
            auto q = destroyProc(256, { {"drop", 0.0f}, {"chop_span", 2.0f}, {"chop_grid", 0.0f} });
            DestroyRun s; feed(*q, s, { { 0, 36 }, { 10, 38 }, { 20, 42 } }, 256, 512);
            setParam(*q, id, 0.0f);
            feed(*q, s, {}, 256, 96000);
            check(s.ons() > 0 && s.paired(), juce::String("turning ") + id + " off mid-note leaves nothing hanging");
        }

        auto m = destroyProc(512, { {"drop", 0.0f}, {"lane1_mute", 1.0f} });
        DestroyRun t; feed(*m, t, { { 0, 36 } }, 512, 48000);
        check(peak(t.audio) == 0.0f && t.out.empty(), "a muted lane is silent in audio and MIDI");

        auto flood = destroyProc(512, { {"drop", 0.0f}, {"chop_span", 2.0f}, {"chop_grid", 2.0f} });
        Notes many; for (int i = 0; i < 3000; ++i) many.push_back({ i * 4, 35 + i % 40 });
        DestroyRun u; feed(*flood, u, many, 512, 192000);
        check(peak(u.audio) <= 1.0f && u.paired(), "3000 hits at once: bounded, finite, nothing hanging");

        auto loop = destroyProc(512, {});
        setParam(*loop, "mode", 0.0f);
        DestroyRun v; feed(*loop, v, { { 0, 36 } }, 512, 96000);
        check(v.out.empty() && peak(v.audio) > 0.1f, "Loop mode still plays its own loop and sends no MIDI");
    }
    {
        auto p = destroyProc(512, {});
        p->setCurrentProgram(2);
        check(p->destroyMode(), "choosing a preset keeps you in Destroy mode");
    }
}

// A drum file: `bars` bars of eighths starting after `lead` empty beats.
juce::File writeDrumFile(const juce::String& name, int bars, double lead = 0.0, int num = 4) {
    juce::MidiMessageSequence seq;
    seq.addEvent(juce::MidiMessage::timeSignatureMetaEvent(num, 4), 0.0);
    static const int pitches[8] = { 36, 42, 38, 42, 36, 46, 38, 42 };
    for (int i = 0; i < bars * num * 2; ++i) {
        const double tick = (lead + i * 0.5) * 480.0;
        auto on = juce::MidiMessage::noteOn(10, pitches[i % 8], 0.9f); on.setTimeStamp(tick); seq.addEvent(on);
        auto off = juce::MidiMessage::noteOff(10, pitches[i % 8]); off.setTimeStamp(tick + 60.0); seq.addEvent(off);
    }
    seq.updateMatchedPairs();
    juce::MidiFile file; file.setTicksPerQuarterNote(480); file.addTrack(seq);
    auto path = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile(name);
    path.deleteFile();
    juce::FileOutputStream out(path);
    file.writeTo(out);
    return path;
}

void testDestroyFile() {
    std::cout << "[12] Destroy mode: a .mid file as the source\n";
    const auto two = writeDrumFile("scattered-test-2bar.mid", 2);
    juce::String error;
    {
        auto s = MidiSource::load(two, error);
        check(s != nullptr && s->notes.size() == 16 && s->loopBeats == 8.0, "a two-bar file loads as 16 notes in an 8-beat loop");
        auto late = MidiSource::load(writeDrumFile("scattered-test-late.mid", 1, 8.0), error);
        check(late != nullptr && late->loopBeats == 4.0 && late->notes.front().beat == 0.0, "empty bars before the first note are skipped");
        auto pickup = MidiSource::load(writeDrumFile("scattered-test-pickup.mid", 1, 1.5), error);
        check(pickup != nullptr && pickup->notes.front().beat == 1.5 && pickup->loopBeats == 8.0, "a part-bar rest at the start is kept");
        auto waltz = MidiSource::load(writeDrumFile("scattered-test-3-4.mid", 2, 0.0, 3), error);
        check(waltz != nullptr && waltz->loopBeats == 6.0, "bar length follows the time signature");
        auto junk = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("scattered-test-junk.mid");
        junk.replaceWithText("not midi");
        check(MidiSource::load(junk, error) == nullptr && error.isNotEmpty(), "a bad file is refused with a message");
    }
    const int total = 192000 * 3;
    auto load = [&](int block, const Params& params) {
        auto p = destroyProc(block, params);
        juce::String err; p->loadMidiSource(two, err);
        return p;
    };
    auto p = load(512, {}); DestroyRun a; feed(*p, a, {}, 512, total);
    check(peak(a.audio) > 0.1f && a.ons() > 0, "the file plays and is destroyed (" + juce::String(a.ons()) + " notes in three loops)");
    {
        std::vector<int> second, third;
        for (int t : a.onTimes()) {
            if (t >= 192000 - 2 && t < 384000 - 2) second.push_back(t - 192000);
            else if (t >= 384000 - 2 && t < 576000 - 2) third.push_back(t - 384000);
        }
        check(!second.empty() && second == third, "mutate 0: the loops repeat exactly");

        Pattern preview; p->buildDestroyPreview(preview, 1);
        std::vector<int> shown;
        for (int l = 0; l < kLanes; ++l)
            for (int i = 0; i < preview.count[l]; ++i) shown.push_back(juce::roundToInt(preview.hits[l][i].beat * 24000.0f));
        std::sort(shown.begin(), shown.end());
        check(shown == second, "the grid preview matches what is actually played");
    }
    {
        auto q = load(64, {}); DestroyRun b; feed(*q, b, {}, 64, total);
        const auto x = a.onTimes(), y = b.onTimes();
        bool same = x.size() == y.size();
        for (size_t i = 0; same && i < x.size(); ++i) same = std::abs(x[i] - y[i]) <= 1;
        check(same, "64 and 512 samples per block give the same timing");

        auto all = load(512, { {"drop", 0.0f}, {"chop_span", 0.0f}, {"chop_grid", 0.0f} }); DestroyRun c; feed(*all, c, {}, 512, 192000 * 2 - 512);
        check(c.ons() == 32, "drop 0 with a one-cell span plays every file note once per loop (" + juce::String(c.ons()) + " of 32)");

        auto live = load(512, { {"drop", 0.0f}, {"play", 0.0f} }); DestroyRun d; feed(*live, d, {}, 512, 48000);
        check(d.out.empty() && peak(d.audio) == 0.0f, "transport stopped: the file is silent");
        feed(*live, d, { { 0, 38 } }, 512, 48000);
        check(d.ons() > 0, "live playing still works alongside a loaded file");

        auto stop = load(256, { {"drop", 0.0f}, {"chop_span", 2.0f} }); DestroyRun e; feed(*stop, e, {}, 256, 512);
        setParam(*stop, "play", 0.0f);
        const int before = e.ons();
        feed(*stop, e, {}, 256, 96000);
        check(e.ons() == before && e.paired(), "stopping cancels the file's waiting re-triggers and closes its notes");

        auto swap = load(256, { {"drop", 0.0f} }); DestroyRun f; feed(*swap, f, {}, 256, 512);
        swap->clearMidiSource();
        const int had = f.ons();
        feed(*swap, f, {}, 256, 96000);
        check(f.ons() == had && f.paired() && swap->midiSource() == nullptr, "clearing the file stops it cleanly");
    }
    {
        FakeHost host; host.ppq = 8.0 * 5;
        auto h = load(512, { {"drop", 0.0f}, {"chop_span", 0.0f}, {"chop_grid", 0.0f}, {"sync", 0.0f} });
        h->setPlayHead(&host);
        juce::AudioBuffer<float> buf(2, 512); juce::MidiBuffer midi; h->processBlock(buf, midi);
        int first = -1; for (auto meta : midi) if (first < 0 && meta.getMessage().isNoteOn()) first = meta.samplePosition;
        check(first == 0, "host sync: starting on a loop boundary plays the downbeat at once");
    }
    {
        juce::MemoryBlock blob; p->getStateInformation(blob);
        auto other = destroyProc(512, {});
        other->setStateInformation(blob.getData(), (int) blob.getSize());
        const auto s = other->midiSource();
        check(s != nullptr && s->notes.size() == 16 && s->loopBeats == 8.0 && s->name == two.getFileName(),
              "the file is saved with the project and comes back");
        DestroyRun b; setParam(*other, "midi_out", 1.0f); feed(*other, b, {}, 512, total);
        check(b.onTimes() == a.onTimes(), "a restored project plays identically, even with the original file gone");

        ScatteredAudioProcessor empty; juce::MemoryBlock none; empty.getStateInformation(none);
        other->setStateInformation(none.getData(), (int) none.getSize());
        check(other->midiSource() == nullptr, "restoring a project without a file removes the file");
    }
}

struct Exported { std::vector<std::pair<int, int>> ons; double length = 0.0; bool paired = true; double bpm = 0.0; };

// Reads an exported file back: (sample position at 120 BPM / 48 kHz, note) for every note-on.
Exported readExport(const juce::File& f) {
    Exported x;
    juce::FileInputStream in(f);
    juce::MidiFile midi;
    if (!in.openedOk() || !midi.readFrom(in) || midi.getNumTracks() != 1) { x.paired = false; return x; }
    std::set<int> open;
    for (const auto* e : *midi.getTrack(0)) {
        const auto& m = e->message;
        const double beat = m.getTimeStamp() / midi.getTimeFormat();
        if (m.isNoteOn()) { x.paired &= open.insert(m.getNoteNumber()).second; x.ons.push_back({ juce::roundToInt(beat * 24000.0), m.getNoteNumber() }); }
        else if (m.isNoteOff()) x.paired &= open.erase(m.getNoteNumber()) == 1;
        else if (m.isTempoMetaEvent()) x.bpm = 60.0 / m.getTempoSecondsPerQuarterNote();
        x.length = std::max(x.length, beat);
    }
    x.paired &= open.empty();
    return x;
}

void testMidiExport() {
    std::cout << "[13] MIDI export\n";
    const auto dir = juce::File::getSpecialLocation(juce::File::tempDirectory);
    const auto out = dir.getChildFile("scattered-test-export.mid");
    {
        int sounds[kLanes]; for (int i = 0; i < kLanes; ++i) sounds[i] = DrumLibrary::indexOf(DrumLibrary::Kick, i);
        int notes[kLanes]; midiexport::notesForSounds(sounds, notes);
        std::set<int> distinct(notes, notes + kLanes);
        check(notes[0] == 36 && (int) distinct.size() == kLanes, "lanes get General MIDI notes and never share one");
    }
    {
        auto p = std::make_unique<ScatteredAudioProcessor>();
        p->setPlayConfigDetails(0, 2, 48000.0, 512); p->prepareToPlay(48000.0, 512);
        for (auto& kv : Params { {"density", 0.7f}, {"chaos", 0.5f}, {"swing", 0.6f}, {"mutate", 0.5f}, {"pattern_seed", 4321} })
            setParam(*p, kv.first, kv.second);
        const bool ok = p->exportMidi(out, 0, 1);
        const auto one = readExport(out);
        check(ok && one.paired && !one.ons.empty() && std::abs(one.length - 8.0) < 1.0e-6 && std::abs(one.bpm - 120.0) < 0.01,
              "a loop exports as whole bars with tempo and every note closed (" + juce::String((int) one.ons.size()) + " notes)");

        // The same hits the plugin plays: expected from the pattern itself.
        Pattern pat; generatePattern(pat, 4321, 0.7f, 0.5f, 2);
        int sounds[kLanes], notes[kLanes]; for (int i = 0; i < kLanes; ++i) sounds[i] = p->effectiveSound(i);
        midiexport::notesForSounds(sounds, notes);
        std::set<std::pair<int, int>> want, got(one.ons.begin(), one.ons.end());
        for (int l = 0; l < kLanes; ++l)
            for (int i = 0; i < pat.count[l]; ++i)
                want.insert({ juce::roundToInt(std::llround(midiexport::swungBeat(pat.hits[l][i].beat, 0.6f) * 960.0) * 25.0), notes[l] });
        check(want == got, "the exported notes are the loop's hits, with swing");

        p->exportMidi(out, 0, 4); const auto four = readExport(out);
        p->exportMidi(out, 2, 1); const auto third = readExport(out);
        std::vector<std::pair<int, int>> slice;
        for (auto n : four.ons) if (n.first >= 384000 && n.first < 576000) slice.push_back({ n.first - 384000, n.second });
        std::sort(slice.begin(), slice.end()); auto t = third.ons; std::sort(t.begin(), t.end());
        check(std::abs(four.length - 32.0) < 1.0e-6 && slice == t && t != one.ons, "several loops follow Mutate, and any one can be exported alone");

        for (int i = 1; i <= kLanes; ++i) if (i != 1) setParam(*p, ("lane" + std::to_string(i) + "_mute").c_str(), 1.0f);
        p->exportMidi(out, 0, 1); const auto solo = readExport(out);
        bool only = true; for (auto n : solo.ons) only &= n.second == notes[0];
        check(only, "muted lanes are left out");
        setParam(*p, "lane1_mute", 1.0f);
        const auto before = out.loadFileAsString().length();
        check(!p->exportMidi(out, 0, 1) && out.loadFileAsString().length() == before, "everything muted: refused, existing file untouched");
    }
    {
        const auto src = writeDrumFile("scattered-test-export-src.mid", 2);
        auto p = destroyProc(512, { {"mutate", 0.4f} });
        check(!p->canExportMidi() && !p->exportMidi(out, 0, 1), "Destroy mode without a file has nothing to export");
        juce::String err; p->loadMidiSource(src, err);
        DestroyRun run; feed(*p, run, {}, 512, 192000 * 3);
        p->exportMidi(out, 1, 2); const auto x = readExport(out);
        std::vector<std::pair<int, int>> heard;
        for (auto& e : run.out)
            if (e.second.isNoteOn() && e.first >= 192000 - 2 && e.first < 576000 - 2) heard.push_back({ e.first - 192000, e.second.getNoteNumber() });
        auto got = x.ons; std::sort(got.begin(), got.end()); std::sort(heard.begin(), heard.end());
        bool same = got.size() == heard.size();
        for (size_t i = 0; same && i < got.size(); ++i) same = got[i].second == heard[i].second && std::abs(got[i].first - heard[i].first) <= 2;
        check(x.paired && same && !got.empty(), "Destroy export matches what was heard in loops 2 and 3 (" + juce::String((int) got.size()) + " notes)");
        auto back = MidiSource::load(out, err);
        check(back != nullptr && back->loopBeats == 16.0, "an exported file loads back at the same length");
    }
}

// --- save-dialog helpers: drive the real editor without a person at the keyboard
// Modal callbacks are asynchronous and the first window is slow to open, so be generous.
void pump() { juce::MessageManager::getInstance()->runDispatchLoopUntil(300); }

juce::AlertWindow* openDialog() {
    return dynamic_cast<juce::AlertWindow*>(juce::ModalComponentManager::getInstance()->getModalComponent(0));
}

void pressSave(juce::Component& editor) {
    for (auto* child : editor.getChildren())
        if (auto* b = dynamic_cast<juce::TextButton*>(child))
            if (b->getButtonText() == "SAVE") b->onClick();
}

juce::ComboBox* presetBoxOf(juce::Component& editor) {
    for (auto* child : editor.getChildren())
        if (auto* box = dynamic_cast<juce::ComboBox*>(child))
            if (box->getTextWhenNothingSelected() == "- PRESET -") return box;
    return nullptr;
}

juce::String typedName() { auto* d = openDialog(); return d ? d->getTextEditorContents("name") : juce::String("<no dialog>"); }

// 1 = Save / Overwrite, 0 = Cancel; optionally type a name first.
void answer(int result, const char* type = nullptr) {
    if (auto* d = openDialog()) {
        if (type != nullptr) d->getTextEditor("name")->setText(type);
        d->exitModalState(result);
    }
    pump();
}

} // namespace

int main(int argc, char** argv) {
    juce::ScopedJuceInitialiser_GUI juceInit;
    constexpr double sr = 48000.0;

    // --- offline WAV renders of every preset
    if (argc >= 3 && juce::String(argv[1]) == "--render") {
        juce::File dir(argv[2]);
        dir.createDirectory();
        juce::WavAudioFormat wav;
        int idx = 0;
        for (const auto& preset : Presets::factory()) {
            Params ps;
            for (const auto& kv : preset.values) ps.push_back({kv.first, kv.second});
            ps.push_back({"tempo", 108.0f});
            const int bars = 8;                                    // 8 bars at 108 BPM
            const int total = (int) (bars * 4 * 60.0 / 108.0 * 44100.0);
            auto a = run(512, total, ps, nullptr, 44100.0);
            juce::File out = dir.getChildFile(juce::String(idx++).paddedLeft('0', 2) + "-" + juce::File::createLegalFileName(preset.name) + ".wav");
            out.deleteFile();
            std::unique_ptr<juce::FileOutputStream> fs(out.createOutputStream());
            std::unique_ptr<juce::AudioFormatWriter> w(wav.createWriterFor(fs.get(), 44100.0, 2, 16, {}, 0));
            if (w) { fs.release(); const float* ch[2] = { a.l.data(), a.r.data() }; w->writeFromFloatArrays(ch, 2, (int) a.l.size()); }
            std::cout << "wrote " << out.getFileName() << "  peak " << peak(a) << "  rms " << rms(a.l, 0, (int) a.l.size()) << "\n";
        }
        return 0;
    }
    if (argc >= 3 && juce::String(argv[1]) == "--snapshot") {
        ScatteredAudioProcessor proc;
        proc.setPlayConfigDetails(0, 2, sr, 512);
        proc.prepareToPlay(sr, 512);
        const bool withFile = argc >= 4 && juce::String(argv[3]).endsWithIgnoreCase(".mid");
        if (argc >= 4 && !withFile) proc.setCurrentProgram(juce::String(argv[3]).getIntValue());
        std::unique_ptr<juce::AudioProcessorEditor> ed(proc.createEditor());
        if (withFile)
            static_cast<ScatteredAudioProcessorEditor*>(ed.get())->loadMidi(juce::File::getCurrentWorkingDirectory().getChildFile(juce::String(argv[3])));
        ed->setVisible(true);
        auto img = ed->createComponentSnapshot(ed->getLocalBounds(), true, 1.0f);
        juce::File out(argv[2]); out.deleteFile();
        juce::FileOutputStream st(out); juce::PNGImageFormat png;
        const bool ok = st.openedOk() && png.writeImageToStream(img, st);
        std::cout << (ok ? "wrote " : "FAILED ") << out.getFullPathName() << " (" << ed->getWidth() << "x" << ed->getHeight() << ")\n";
        return ok ? 0 : 1;
    }

    std::cout << "Scattered tests\n";

    {
        std::cout << "[1] The drum library: 128 generated sounds, all usable\n";
        DrumLibrary lib;
        lib.prepare(sr);
        bool ok = lib.ready();
        double minMs = 1e9, maxMs = 0, worstDc = 0, worstPeakErr = 0;
        for (int i = 0; i < DrumLibrary::numSounds; ++i) {
            const auto& s = lib.sound(i);
            if (s.size() < 100) { ok = false; continue; }
            double sum = 0, pk = 0;
            for (float v : s) { ok &= std::isfinite(v); sum += v; pk = std::max(pk, (double) std::abs(v)); }
            const double ms = 1000.0 * (double) s.size() / sr;
            minMs = std::min(minMs, ms); maxMs = std::max(maxMs, ms);
            worstDc = std::max(worstDc, std::abs(sum / (double) s.size()));
            worstPeakErr = std::max(worstPeakErr, std::abs(pk - 0.9));
        }
        check(ok, "all " + juce::String(DrumLibrary::numSounds) + " sounds render finite and non-trivial");
        check(minMs > 10.0 && maxMs < 3000.0, "lengths between " + juce::String(minMs, 0) + " and " + juce::String(maxMs, 0) + " ms");
        check(worstDc < 0.02, "negligible DC offset (worst " + juce::String(worstDc, 5) + ")");
        check(worstPeakErr < 0.02, "every sound normalised to the same peak");

        auto brightness = [&](int family) {
            double acc = 0;
            for (int v = 0; v < DrumLibrary::variantsPerFamily; ++v) {
                const auto& s = lib.sound(DrumLibrary::indexOf(family, v));
                double d = 0, e = 1e-12;
                for (size_t i = 1; i < s.size(); ++i) { const double x = s[i] - s[i - 1]; d += x * x; e += (double) s[i] * s[i]; }
                acc += std::sqrt(d / e);
            }
            return acc / DrumLibrary::variantsPerFamily;
        };
        check(brightness(DrumLibrary::Kick) < 0.2 && brightness(DrumLibrary::HatClosed) > 0.8,
              "kicks are dark (" + juce::String(brightness(DrumLibrary::Kick), 2) + ") and hats are bright (" + juce::String(brightness(DrumLibrary::HatClosed), 2) + ")");
        std::set<std::vector<float>> distinct;
        for (int v = 0; v < 8; ++v) distinct.insert(lib.sound(DrumLibrary::indexOf(DrumLibrary::Snare, v)));
        check(distinct.size() == 8, "the 8 variants of a family are all different");
    }

    {
        std::cout << "[2] Kits and loops are repeatable and varied\n";
        Kit k1, k2, k3;
        generateKit(k1, 5); generateKit(k2, 5); generateKit(k3, 6);
        bool same = true, diff = false;
        for (int i = 0; i < kLanes; ++i) { same &= k1.sound[i] == k2.sound[i]; diff |= k1.sound[i] != k3.sound[i]; }
        check(same && diff, "same seed gives the same kit; a different seed gives a different one");

        bool rolesOk = true;
        for (uint32_t seed = 0; seed < 100; ++seed) {
            Kit k; generateKit(k, seed);
            const int f2 = DrumLibrary::familyOf(k.sound[2]);
            rolesOk &= f2 == DrumLibrary::Snare || f2 == DrumLibrary::Clap || f2 == DrumLibrary::Rim;
            rolesOk &= k.sound[0] != k.sound[1];
        }
        check(rolesOk, "lane 3 is always a snare-type sound and the two low lanes never match");

        bool allDistinct = true;
        for (uint32_t seed = 0; seed < 300; ++seed) {
            Kit k; generateKit(k, seed);
            std::set<int> seen(k.sound, k.sound + kLanes);
            allDistinct &= (int) seen.size() == kLanes;
        }
        check(allDistinct, "across 300 kits, no two lanes ever play the same sound");

        auto* a = new Pattern; auto* b = new Pattern; auto* c = new Pattern;
        generatePattern(*a, 1234, 0.6f, 0.5f, 2); generatePattern(*b, 1234, 0.6f, 0.5f, 2); generatePattern(*c, 1235, 0.6f, 0.5f, 2);
        check(samePattern(*a, *b), "same seed and settings give an identical loop");
        check(!samePattern(*a, *c), "a different seed gives a different loop");

        bool inside = true;
        for (uint32_t seed = 0; seed < 60; ++seed) {
            generatePattern(*a, seed, 0.9f, 1.0f, 4);
            for (int l = 0; l < kLanes; ++l)
                for (int i = 0; i < a->count[l]; ++i)
                    inside &= a->hits[l][i].beat >= 0.f && a->hits[l][i].beat < a->loopBeats && a->hits[l][i].velocity > 0.f && a->hits[l][i].velocity <= 1.f;
        }
        check(inside, "every hit of 60 maximum-chaos loops sits inside the loop with a valid velocity");
        delete a; delete b; delete c;
    }

    {
        std::cout << "[3] Density and chaos do what they say\n";
        auto* p = new Pattern;
        auto avgHits = [&](float density, float chaos) {
            double t = 0;
            for (uint32_t s = 0; s < 60; ++s) { generatePattern(*p, s, density, chaos, 2); t += p->totalHits(); }
            return t / 60.0;
        };
        const double sparse = avgHits(0.15f, 0.4f), busy = avgHits(0.9f, 0.4f);
        check(busy > sparse * 1.8, "density 90% averages " + juce::String(busy, 0) + " hits vs " + juce::String(sparse, 0) + " at 15%");

        auto gridFraction = [&](float chaos) {            // share of hits that sit on the plain 16th-note grid
            double on = 0, all = 0;
            for (uint32_t s = 0; s < 80; ++s) {
                generatePattern(*p, s, 0.6f, chaos, 2);
                for (int l = 0; l < kLanes; ++l)
                    for (int i = 0; i < p->count[l]; ++i) {
                        const float q = p->hits[l][i].beat * 4.0f;
                        on += std::abs(q - std::round(q)) < 1e-3f ? 1 : 0; all += 1;
                    }
            }
            return on / all;
        };
        const double calm = gridFraction(0.0f), wild = gridFraction(1.0f);
        check(calm > 0.85 && wild < calm - 0.25, "chaos 0: " + juce::String(calm * 100, 0) + "% of hits on the 16th grid; chaos 100%: " + juce::String(wild * 100, 0) + "%");

        bool quintuplet = false, septuplet = false, triplet = false, reversed = false, pitched = false;
        for (uint32_t s = 0; s < 120; ++s) {
            generatePattern(*p, s, 0.7f, 1.0f, 2);
            for (int l = 0; l < kLanes; ++l)
                for (int i = 0; i < p->count[l]; ++i) {
                    const auto& h = p->hits[l][i];
                    auto onGrid = [&](float n) { const float q = h.beat * n; return std::abs(q - std::round(q)) < 1e-3f; };
                    if (onGrid(5.f) && !onGrid(4.f) && h.beat > 0.01f) quintuplet = true;
                    if (onGrid(7.f) && !onGrid(4.f) && h.beat > 0.01f) septuplet = true;
                    if (onGrid(3.f) && !onGrid(4.f) && !onGrid(2.f) && h.beat > 0.01f) triplet = true;
                    reversed |= h.reverse; pitched |= std::abs(h.pitch) > 0.5f;
                }
        }
        check(triplet && quintuplet && septuplet, "high chaos produces triplets, quintuplets and septuplets");
        check(reversed && pitched, "high chaos produces reversed and pitch-shifted hits");

        bool calmClean = true;
        for (uint32_t s = 0; s < 80; ++s) {
            generatePattern(*p, s, 0.6f, 0.0f, 2);
            for (int l = 0; l < kLanes; ++l)
                for (int i = 0; i < p->count[l]; ++i) calmClean &= !p->hits[l][i].reverse && std::abs(p->hits[l][i].pitch) < 0.01f;
        }
        check(calmClean, "chaos 0 never reverses or pitch-shifts a hit");
        delete p;
    }

    {
        std::cout << "[4] Mutation drifts the loop, repeatably\n";
        auto* base = new Pattern; auto* m1 = new Pattern; auto* m2 = new Pattern; auto* m3 = new Pattern;
        generatePattern(*base, 99, 0.6f, 0.5f, 2);
        *m1 = *base; mutatePattern(*m1, 5, 0.0f);
        check(samePattern(*base, *m1), "mutate 0 leaves the loop untouched");
        *m1 = *base; mutatePattern(*m1, mixSeed(99, 3), 0.5f);
        *m2 = *base; mutatePattern(*m2, mixSeed(99, 3), 0.5f);
        *m3 = *base; mutatePattern(*m3, mixSeed(99, 4), 0.5f);
        check(samePattern(*m1, *m2), "the variant for a given loop number is always the same");
        check(!samePattern(*m1, *base) && !samePattern(*m1, *m3), "different loops drift differently");
        delete base; delete m1; delete m2; delete m3;
    }

    {
        std::cout << "[5] Playback is sample-accurate, chokes hats, and reverses\n";
        DrumLibrary lib; lib.prepare(sr);
        ScatteredEngine eng; eng.prepare(&lib);
        const float gains[kLanes] = { 1, 1, 1, 1, 1, 1, 1, 1 };
        std::vector<float> l(2000, 0.f), r(2000, 0.f);
        ScatteredEngine::Trigger t; t.offset = 137; t.sound = DrumLibrary::indexOf(DrumLibrary::Snare, 2);
        eng.schedule(t);
        eng.render(l.data(), r.data(), 2000, gains);
        double before = 0, after = 0;
        for (int i = 0; i < 137; ++i) before = std::max(before, (double) std::abs(l[(size_t) i]));
        for (int i = 140; i < 400; ++i) after = std::max(after, (double) std::abs(l[(size_t) i]));
        check(before == 0.0 && after > 0.05, "a hit scheduled at sample 137 is silent before it and sounding after");

        auto tailEnergy = [&](bool chokeWithClosed) {
            ScatteredEngine e; e.prepare(&lib);
            std::vector<float> a(20000, 0.f), b(20000, 0.f);
            ScatteredEngine::Trigger o; o.offset = 0; o.sound = DrumLibrary::indexOf(DrumLibrary::HatOpen, 3);
            e.schedule(o);
            if (chokeWithClosed) { ScatteredEngine::Trigger c; c.offset = 3000; c.velocity = 0.0f; c.sound = DrumLibrary::indexOf(DrumLibrary::HatClosed, 1); e.schedule(c); }
            e.render(a.data(), b.data(), 20000, gains);
            double en = 0; for (int i = 4000; i < 20000; ++i) en += (double) a[(size_t) i] * a[(size_t) i];
            return en;
        };
        check(tailEnergy(true) < tailEnergy(false) * 0.1, "a closed hat cuts off a ringing open hat");

        // Measure the start versus the end of the sound itself: forward decays, reversed swells.
        const int crash = DrumLibrary::indexOf(DrumLibrary::Crash, 0);
        const int len = (int) lib.sound(crash).size();
        double ratio[2] = {};
        for (int pass = 0; pass < 2; ++pass) {
            ScatteredEngine e; e.prepare(&lib);
            std::vector<float> a(len + 1000, 0.f), b(len + 1000, 0.f);
            ScatteredEngine::Trigger x; x.offset = 0; x.reverse = (pass == 1); x.sound = crash;
            e.schedule(x);
            e.render(a.data(), b.data(), len + 1000, gains);
            const double start = rms(a, 20, 600), end = rms(a, len - 4000, len - 3400);
            ratio[pass] = start / std::max(end, 1e-9);
        }
        check(ratio[0] > 2.0 && ratio[1] < 0.5, "a forward crash decays (start/end " + juce::String(ratio[0], 1) + "), a reversed one swells (" + juce::String(ratio[1], 2) + ")");
    }

    {
        std::cout << "[6] The plugin follows the transport and its own clock\n";
        FakeHost stopped; stopped.playing = false;
        auto a = run(512, 48000, { {"density", 0.8f} }, &stopped);
        check(peak(a) == 0.0f, "host stopped: silent");

        FakeHost rolling;
        auto b = run(512, 96000, { {"density", 0.8f}, {"reverb", 0.0f} }, &rolling);
        check(peak(b) > 0.1f && peak(b) <= 1.0f, "host playing: sound, within full scale (peak " + juce::String(peak(b), 3) + ")");

        auto c = run(512, 96000, { {"density", 0.8f}, {"reverb", 0.0f} });
        check(peak(c) > 0.1f, "free run: sound with no host at all");

        auto d = run(512, 48000, { {"density", 0.8f}, {"play", 0.0f} });
        // run() forces play=1 when there is no host, so check stop directly:
        ScatteredAudioProcessor proc;
        proc.setPlayConfigDetails(0, 2, sr, 512); proc.prepareToPlay(sr, 512);
        setParam(proc, "sync", 1.0f); setParam(proc, "play", 0.0f);
        juce::AudioBuffer<float> buf(2, 512); juce::MidiBuffer mm; float pk = 0;
        for (int i = 0; i < 40; ++i) { proc.processBlock(buf, mm); for (int s = 0; s < 512; ++s) pk = std::max(pk, std::abs(buf.getSample(0, s))); }
        check(pk == 0.0f, "free run with Play off: silent");
    }

    {
        std::cout << "[7] Loops are repeatable and independent of the buffer size\n";
        // 120 BPM at 48 kHz is exactly 24000 samples per beat, so a 2-bar loop is 192000 samples.
        const Params p = { {"density", 0.7f}, {"chaos", 0.6f}, {"mutate", 0.0f}, {"reverb", 0.0f}, {"pattern_seed", 4321}, {"tempo", 120.0f} };
        auto a = run(512, 192000 * 3, p);
        double worst = 0;
        for (int i = 0; i < 192000; ++i) worst = std::max(worst, (double) std::abs(a.l[(size_t) (192000 + i)] - a.l[(size_t) (192000 * 2 + i)]));
        check(worst < 1.0e-6, "loop 2 and loop 3 are identical (max difference " + juce::String(worst, 8) + ")");

        auto small = run(64, 192000, p), big = run(2048, 192000, p);
        auto envDiff = [&](int from, int to) {
            double d = 0, e = 1e-9;
            for (int i = from; i + 480 <= to; i += 480) { const double x = rms(small.l, i, i + 480), y = rms(big.l, i, i + 480); d += std::abs(x - y); e += x; }
            return d / e;
        };
        check(envDiff(0, 192000) < 0.02, "the same loop at 64 and 2048 samples per block (envelope difference " + juce::String(envDiff(0, 192000) * 100, 2) + "%)");

        auto s1 = run(512, 96000, p), s2 = run(512, 96000, p);
        bool same = true; for (size_t i = 0; i < s1.l.size(); ++i) same &= s1.l[i] == s2.l[i];
        check(same, "the same seed gives bit-identical audio twice");

        Params q = p; q[4] = { "pattern_seed", 4322 };
        auto o = run(512, 96000, q);
        bool diff = false; for (size_t i = 0; i < o.l.size(); ++i) diff |= o.l[i] != s1.l[i];
        check(diff, "a different seed gives different audio");

        Params m = p; m[2] = { "mutate", 0.7f };
        auto mu = run(512, 192000 * 3, m);
        double drift = 0; for (int i = 0; i < 192000; ++i) drift = std::max(drift, (double) std::abs(mu.l[(size_t) (192000 + i)] - mu.l[(size_t) (192000 * 2 + i)]));
        check(drift > 0.01, "with mutate up, successive loops are no longer identical");
    }

    {
        std::cout << "[8] Level safety, MIDI seeding, presets and state\n";
        auto loud = run(512, 96000, { {"density", 1.0f}, {"chaos", 1.0f}, {"master", 6.0f}, {"lane1_vol", 1.0f}, {"lane2_vol", 1.0f}, {"lane3_vol", 1.0f}, {"lane4_vol", 1.0f}, {"lane5_vol", 1.0f}, {"lane6_vol", 1.0f}, {"lane7_vol", 1.0f}, {"lane8_vol", 1.0f} });
        bool finite = true; for (float v : loud.l) finite &= std::isfinite(v);
        check(finite && peak(loud) <= 1.0f, "everything at maximum with +6 dB: finite, peak " + juce::String(peak(loud), 3));

        ScatteredAudioProcessor proc;
        proc.setPlayConfigDetails(0, 2, sr, 512); proc.prepareToPlay(sr, 512);
        setParam(proc, "midi_seed", 1.0f);
        const uint32_t before = proc.effectivePatternSeed();
        juce::AudioBuffer<float> buf(2, 512); juce::MidiBuffer midi;
        midi.addEvent(juce::MidiMessage::noteOn(1, 60, 1.0f), 0);
        proc.processBlock(buf, midi);
        const uint32_t k60 = proc.effectivePatternSeed();
        juce::MidiBuffer midi2; midi2.addEvent(juce::MidiMessage::noteOn(1, 61, 1.0f), 0);
        proc.processBlock(buf, midi2);
        check(k60 != before && proc.effectivePatternSeed() != k60, "with Seed From MIDI on, each key plays a different loop");

        bool presetsOk = true;
        for (int i = 0; i < proc.getNumPrograms(); ++i) {
            Params ps;
            for (const auto& kv : Presets::factory()[(size_t) i].values) ps.push_back({ kv.first, kv.second });
            auto a = run(512, 96000, ps);
            presetsOk &= peak(a) > 0.05f && peak(a) <= 1.0f;
        }
        check(presetsOk, "all " + juce::String(proc.getNumPrograms()) + " presets make sound within full scale");

        proc.setCurrentProgram(3);
        juce::MemoryBlock blob; proc.getStateInformation(blob);
        ScatteredAudioProcessor other; other.setPlayConfigDetails(0, 2, sr, 512); other.prepareToPlay(sr, 512);
        other.setStateInformation(blob.getData(), (int) blob.getSize());
        check(other.apvts.state.getProperty("presetName").toString() == proc.getProgramName(3), "the chosen preset's name survives saving and restoring state");
    }

    {
        std::cout << "[8b] Choosing your own sounds\n";
        auto brightness = [](const Audio& a) {
            double d = 0, e = 1e-12;
            for (size_t i = 1; i < a.l.size(); ++i) { const double x = a.l[i] - a.l[i - 1]; d += x * x; e += (double) a.l[i] * a.l[i]; }
            return std::sqrt(d / e);
        };
        const int kick = DrumLibrary::indexOf(DrumLibrary::Kick, 2) + 1, hat = DrumLibrary::indexOf(DrumLibrary::HatClosed, 5) + 1;
        Params allKick = { {"density", 0.8f}, {"reverb", 0.0f} }, allHat = allKick;
        for (int i = 1; i <= 8; ++i) {
            static std::deque<std::string> names;                       // keep the id strings alive
            names.push_back("lane" + std::to_string(i) + "_sound");
            allKick.push_back({ names.back().c_str(), (float) kick });
            allHat.push_back({ names.back().c_str(), (float) hat });
        }
        const double kb = brightness(run(512, 96000, allKick)), hb = brightness(run(512, 96000, allHat)), ab = brightness(run(512, 96000, { {"density", 0.8f}, {"reverb", 0.0f} }));
        check(kb < 0.3 && hb > 0.8, "forcing every lane to a kick sounds dark (" + juce::String(kb, 2) + "), to a hat sounds bright (" + juce::String(hb, 2) + ")");
        check(ab > kb * 1.5 && ab < hb, "AUTO (a mixed kit, " + juce::String(ab, 2) + ") sits between all-kick and all-hat");

        ScatteredAudioProcessor proc; proc.setPlayConfigDetails(0, 2, sr, 512); proc.prepareToPlay(sr, 512);
        setParam(proc, "lane3_sound", 40.0f);
        const int manualBefore = proc.effectiveSound(2), autoBefore = proc.effectiveSound(0);
        setParam(proc, "kit_seed", 31415.0f);
        check(manualBefore == 39 && proc.effectiveSound(2) == 39 && proc.laneIsManual(2), "a lane you picked stays put when the sound seed changes");
        bool someAutoMoved = false;
        for (int s = 0; s < 20; ++s) { setParam(proc, "kit_seed", (float) (s * 37)); someAutoMoved |= proc.effectiveSound(0) != autoBefore; }
        check(someAutoMoved, "lanes left on AUTO still follow the sound seed");

        // Auditioning: works with the transport stopped and even on a muted lane.
        ScatteredAudioProcessor ap; FakeHost stopped; stopped.playing = false; ap.setPlayHead(&stopped);
        ap.setPlayConfigDetails(0, 2, sr, 512); ap.prepareToPlay(sr, 512);
        for (int i = 1; i <= 8; ++i) setParam(ap, ("lane" + std::to_string(i) + "_mute").c_str(), 1.0f);
        juce::AudioBuffer<float> buf(2, 512); juce::MidiBuffer mm;
        ap.auditionRequest.store(DrumLibrary::indexOf(DrumLibrary::Snare, 1));
        ap.processBlock(buf, mm);
        float pk = 0; for (int i = 0; i < 512; ++i) pk = std::max(pk, std::abs(buf.getSample(0, i)));
        check(pk > 0.05f, "auditioning a sound plays it while stopped and muted (peak " + juce::String(pk, 2) + ")");
        ap.processBlock(buf, mm); ap.processBlock(buf, mm);
        check(ap.auditionRequest.load() == -1, "an audition plays once, not repeatedly");
    }

    {
        std::cout << "[9] CPU cost (informational)\n";
        const int secs = 20;
        const auto t0 = juce::Time::getHighResolutionTicks();
        run(256, (int) sr * secs, { {"density", 1.0f}, {"chaos", 1.0f}, {"tempo", 160.0f}, {"reverb", 0.3f} });
        const double pct = 100.0 * juce::Time::highResolutionTicksToSeconds(juce::Time::getHighResolutionTicks() - t0) / secs;
        std::cout << "        density 100%, chaos 100%, 160 BPM, reverb on: " << juce::String(pct, 2) << " % of real time\n";
        check(pct < 25.0, "stays cheap under the busiest settings");
    }

    testDestroyLive();
    testDestroyFile();
    testMidiExport();

    {
        std::cout << "[14] SAVE prefills the current preset and asks before overwriting\n";
        // A scratch folder: the real user presets are never read or written here.
        const auto dir = juce::File::getSpecialLocation(juce::File::tempDirectory)
                             .getChildFile("scattered-test-" + juce::Uuid().toString());
        Presets::userDirectoryOverride() = dir;

        ScatteredAudioProcessor proc;
        auto editor = std::make_unique<ScatteredAudioProcessorEditor>(proc);
        auto current = [&] { return proc.apvts.state.getProperty("presetName").toString(); };
        auto savedDrive = [&](const char* file) {
            auto xml = juce::XmlDocument::parse(dir.getChildFile(file));
            if (xml != nullptr)
                for (auto* e : xml->getChildWithTagNameIterator("PARAM"))
                    if (e->getStringAttribute("id") == "density") return e->getDoubleAttribute("value");
            return -1.0;
        };
        auto fileCount = [&] { return Presets::userPresetFiles().size(); };

        pressSave(*editor);
        check(typedName() == "My Loop", "no preset: default name (" + typedName() + ")");
        setParam(proc, "density", 0.2f);
        answer(1, "Mine");
        check(openDialog() == nullptr && fileCount() == 1 && current() == "Mine", "a new name saves straight away");

        setParam(proc, "density", 0.3f);        // tweak, then resave
        pressSave(*editor);
        check(typedName() == "Mine", "user preset: name is prefilled (" + typedName() + ")");
        answer(1);
        check(openDialog() != nullptr && openDialog()->getName() == "Overwrite preset?", "saving it asks to overwrite");
        answer(0);
        check(typedName() == "Mine" && std::abs(savedDrive("Mine.scatteredpreset") - 0.2) < 0.05,
              "cancelling the overwrite returns to the name, file untouched");
        answer(0);
        check(openDialog() == nullptr && fileCount() == 1, "cancel closes without saving");

        pressSave(*editor);
        answer(1, "mine");                                // different case, same file on macOS
        answer(1);
        check(fileCount() == 1 && current() == "Mine" && std::abs(savedDrive("Mine.scatteredpreset") - 0.3) < 0.05,
              "confirming overwrites the one file and keeps its name");

        editor.reset();
        editor = std::make_unique<ScatteredAudioProcessorEditor>(proc);
        check(presetBoxOf(*editor)->getText() == "Mine", "reopened window still shows the preset");

        proc.setCurrentProgram(1);
        const juce::String factoryName = proc.getProgramName(1);
        pressSave(*editor);
        check(typedName() == factoryName + " (copy)", "factory preset: offered as a copy (" + typedName() + ")");
        answer(1, factoryName.toRawUTF8());
        check(openDialog() != nullptr && fileCount() == 1 && typedName() == factoryName, "a factory name is refused");
        answer(1, "///");
        check(openDialog() != nullptr && fileCount() == 1, "a name with nothing usable in it is refused");
        answer(0);
        check(current() == factoryName, "cancel leaves the current preset alone");

        pressSave(*editor);
        answer(1, "A/B: test");
        check(current() == juce::File::createLegalFileName("A/B: test") && presetBoxOf(*editor)->getText() == current(),
              "illegal characters: remembered name matches the file (" + current() + ")");

        // A user preset that already shares a factory name (possible before this change).
        Presets::saveUser(proc, factoryName);
        proc.apvts.state.setProperty("presetName", factoryName, nullptr);
        proc.apvts.state.setProperty("presetIsUser", true, nullptr);
        juce::MemoryBlock blob;
        proc.getStateInformation(blob);
        ScatteredAudioProcessor restored;
        restored.setStateInformation(blob.getData(), (int) blob.getSize());
        auto restoredEditor = std::make_unique<ScatteredAudioProcessorEditor>(restored);
        auto* box = presetBoxOf(*restoredEditor);
        check(box->getText() == factoryName && box->getSelectedId() > 1000, "after reload the user one is selected, not the factory one");
        pressSave(*restoredEditor);
        check(typedName() == factoryName, "and its name is prefilled as is");

        restoredEditor.reset();                           // window closed with the dialog open
        pump();
        check(openDialog() == nullptr, "closing the editor takes the dialog with it, no crash");

        editor.reset();
        Presets::userDirectoryOverride() = juce::File();
        dir.deleteRecursively();
    }

    std::cout << (failures == 0 ? "\nALL PASSED\n" : "\nFAILURES: " + std::to_string(failures) + "\n");
    return failures == 0 ? 0 : 1;
}
