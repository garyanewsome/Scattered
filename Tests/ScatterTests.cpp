#include <deque>
// Headless tests for Scatter. Build and run:
//   cmake --build cmake-build --target ScatterTests
//   cmake-build/ScatterTests_artefacts/Release/ScatterTests
//   ... ScatterTests --render outdir     writes each factory preset to a WAV so you can listen
//   ... ScatterTests --snapshot out.png  renders the editor offscreen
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

using namespace scatter;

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

void setParam(ScatterAudioProcessor& p, const char* id, float v) {
    auto* prm = p.apvts.getParameter(id);
    jassert(prm != nullptr);
    prm->setValueNotifyingHost(prm->convertTo0to1(v));
}

using Params = std::vector<std::pair<const char*, float>>;
struct Audio { std::vector<float> l, r; };

// Renders through the real processor. If host != nullptr the transport drives it,
// otherwise it free-runs (sync = Free Run, play = Play).
Audio run(int block, int total, const Params& params, FakeHost* host = nullptr, double sr = 48000.0) {
    ScatterAudioProcessor proc;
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
        ScatterAudioProcessor proc;
        proc.setPlayConfigDetails(0, 2, sr, 512);
        proc.prepareToPlay(sr, 512);
        if (argc >= 4) proc.setCurrentProgram(juce::String(argv[3]).getIntValue());
        std::unique_ptr<juce::AudioProcessorEditor> ed(proc.createEditor());
        ed->setVisible(true);
        auto img = ed->createComponentSnapshot(ed->getLocalBounds(), true, 1.0f);
        juce::File out(argv[2]); out.deleteFile();
        juce::FileOutputStream st(out); juce::PNGImageFormat png;
        const bool ok = st.openedOk() && png.writeImageToStream(img, st);
        std::cout << (ok ? "wrote " : "FAILED ") << out.getFullPathName() << " (" << ed->getWidth() << "x" << ed->getHeight() << ")\n";
        return ok ? 0 : 1;
    }

    std::cout << "Scatter tests\n";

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
        ScatterEngine eng; eng.prepare(&lib);
        const float gains[kLanes] = { 1, 1, 1, 1, 1, 1, 1, 1 };
        std::vector<float> l(2000, 0.f), r(2000, 0.f);
        ScatterEngine::Trigger t; t.offset = 137; t.sound = DrumLibrary::indexOf(DrumLibrary::Snare, 2);
        eng.schedule(t);
        eng.render(l.data(), r.data(), 2000, gains);
        double before = 0, after = 0;
        for (int i = 0; i < 137; ++i) before = std::max(before, (double) std::abs(l[(size_t) i]));
        for (int i = 140; i < 400; ++i) after = std::max(after, (double) std::abs(l[(size_t) i]));
        check(before == 0.0 && after > 0.05, "a hit scheduled at sample 137 is silent before it and sounding after");

        auto tailEnergy = [&](bool chokeWithClosed) {
            ScatterEngine e; e.prepare(&lib);
            std::vector<float> a(20000, 0.f), b(20000, 0.f);
            ScatterEngine::Trigger o; o.offset = 0; o.sound = DrumLibrary::indexOf(DrumLibrary::HatOpen, 3);
            e.schedule(o);
            if (chokeWithClosed) { ScatterEngine::Trigger c; c.offset = 3000; c.velocity = 0.0f; c.sound = DrumLibrary::indexOf(DrumLibrary::HatClosed, 1); e.schedule(c); }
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
            ScatterEngine e; e.prepare(&lib);
            std::vector<float> a(len + 1000, 0.f), b(len + 1000, 0.f);
            ScatterEngine::Trigger x; x.offset = 0; x.reverse = (pass == 1); x.sound = crash;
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
        ScatterAudioProcessor proc;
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

        ScatterAudioProcessor proc;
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
        ScatterAudioProcessor other; other.setPlayConfigDetails(0, 2, sr, 512); other.prepareToPlay(sr, 512);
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

        ScatterAudioProcessor proc; proc.setPlayConfigDetails(0, 2, sr, 512); proc.prepareToPlay(sr, 512);
        setParam(proc, "lane3_sound", 40.0f);
        const int manualBefore = proc.effectiveSound(2), autoBefore = proc.effectiveSound(0);
        setParam(proc, "kit_seed", 31415.0f);
        check(manualBefore == 39 && proc.effectiveSound(2) == 39 && proc.laneIsManual(2), "a lane you picked stays put when the sound seed changes");
        bool someAutoMoved = false;
        for (int s = 0; s < 20; ++s) { setParam(proc, "kit_seed", (float) (s * 37)); someAutoMoved |= proc.effectiveSound(0) != autoBefore; }
        check(someAutoMoved, "lanes left on AUTO still follow the sound seed");

        // Auditioning: works with the transport stopped and even on a muted lane.
        ScatterAudioProcessor ap; FakeHost stopped; stopped.playing = false; ap.setPlayHead(&stopped);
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

    std::cout << (failures == 0 ? "\nALL PASSED\n" : "\nFAILURES: " + std::to_string(failures) + "\n");
    return failures == 0 ? 0 : 1;
}
