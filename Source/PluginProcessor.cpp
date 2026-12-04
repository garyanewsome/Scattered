#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "Presets.h"

namespace {
// Transparent below 0.9, easing to a hard ceiling at 1.0 so a stack of hits can never clip the host.
inline float softLimit(float x) {
    constexpr float threshold = 0.9f, room = 1.0f - threshold;
    const float a = std::abs(x);
    if (a <= threshold) return x;
    return std::copysign(threshold + room * std::tanh((a - threshold) / room), x);
}
} // namespace

using namespace scattered;

//==============================================================================
ScatteredAudioProcessor::ScatteredAudioProcessor()
    : AudioProcessor(BusesProperties().withOutput("Output", juce::AudioChannelSet::stereo(), true)),
      apvts(*this, nullptr, "Parameters", createParameterLayout())
{
    pDensity = apvts.getRawParameterValue("density");
    pChaos = apvts.getRawParameterValue("chaos");
    pBars = apvts.getRawParameterValue("bars");
    pMutate = apvts.getRawParameterValue("mutate");
    pPatternSeed = apvts.getRawParameterValue("pattern_seed");
    pKitSeed = apvts.getRawParameterValue("kit_seed");
    pSwing = apvts.getRawParameterValue("swing");
    pSync = apvts.getRawParameterValue("sync");
    pPlay = apvts.getRawParameterValue("play");
    pTempo = apvts.getRawParameterValue("tempo");
    pMidiSeed = apvts.getRawParameterValue("midi_seed");
    pMaster = apvts.getRawParameterValue("master");
    pReverb = apvts.getRawParameterValue("reverb");
    pMode = apvts.getRawParameterValue("mode");
    pSpan = apvts.getRawParameterValue("chop_span");
    pGrid = apvts.getRawParameterValue("chop_grid");
    pDrop = apvts.getRawParameterValue("drop");
    pMidiOut = apvts.getRawParameterValue("midi_out");
    for (int i = 0; i < kLanes; ++i) {
        pLaneVol[i] = apvts.getRawParameterValue("lane" + juce::String(i + 1) + "_vol");
        pLaneMute[i] = apvts.getRawParameterValue("lane" + juce::String(i + 1) + "_mute");
        pLaneSound[i] = apvts.getRawParameterValue("lane" + juce::String(i + 1) + "_sound");
    }
    for (auto& h : laneHits) h.store(0);
    resetDestroy();
}

ScatteredAudioProcessor::~ScatteredAudioProcessor() = default;

juce::AudioProcessorValueTreeState::ParameterLayout ScatteredAudioProcessor::createParameterLayout()
{
    std::vector<std::unique_ptr<juce::RangedAudioParameter>> p;
    using F = juce::AudioParameterFloat;
    using C = juce::AudioParameterChoice;
    using I = juce::AudioParameterInt;

    p.push_back(std::make_unique<F>(juce::ParameterID("density", 1), "Density", 0.0f, 1.0f, 0.5f));
    p.push_back(std::make_unique<F>(juce::ParameterID("chaos", 1), "Chaos", 0.0f, 1.0f, 0.35f));
    p.push_back(std::make_unique<C>(juce::ParameterID("bars", 1), "Loop Length", juce::StringArray("1 bar", "2 bars", "4 bars", "8 bars"), 1));
    p.push_back(std::make_unique<F>(juce::ParameterID("mutate", 1), "Mutate", 0.0f, 1.0f, 0.15f));
    p.push_back(std::make_unique<I>(juce::ParameterID("pattern_seed", 1), "Beat Seed", 0, 99999, 2024));
    p.push_back(std::make_unique<I>(juce::ParameterID("kit_seed", 1), "Sound Seed", 0, 99999, 77));
    p.push_back(std::make_unique<F>(juce::ParameterID("swing", 1), "Swing", 0.0f, 1.0f, 0.0f));
    p.push_back(std::make_unique<C>(juce::ParameterID("sync", 1), "Sync", juce::StringArray("Host", "Free Run"), 0));
    p.push_back(std::make_unique<C>(juce::ParameterID("play", 1), "Play", juce::StringArray("Stop", "Play"), 1));
    p.push_back(std::make_unique<F>(juce::ParameterID("tempo", 1), "Tempo", 40.0f, 240.0f, 120.0f));
    p.push_back(std::make_unique<C>(juce::ParameterID("midi_seed", 1), "Seed From MIDI", juce::StringArray("Off", "On"), 0));
    p.push_back(std::make_unique<F>(juce::ParameterID("master", 1), "Master", juce::NormalisableRange<float>(-24.0f, 6.0f, 0.1f), 0.0f));
    p.push_back(std::make_unique<F>(juce::ParameterID("reverb", 1), "Reverb", 0.0f, 1.0f, 0.12f));
    for (int i = 0; i < kLanes; ++i) {
        const juce::String n = juce::String(i + 1);
        p.push_back(std::make_unique<F>(juce::ParameterID("lane" + n + "_vol", 1), "Lane " + n + " Level", 0.0f, 1.0f, 0.8f));
        p.push_back(std::make_unique<C>(juce::ParameterID("lane" + n + "_mute", 1), "Lane " + n + " Mute", juce::StringArray("On", "Muted"), 0));
        // 0 = Auto (follow the sound seed); 1..128 = one specific library sound.
        p.push_back(std::make_unique<I>(juce::ParameterID("lane" + n + "_sound", 1), "Lane " + n + " Sound", 0, DrumLibrary::numSounds, 0));
    }
    p.push_back(std::make_unique<C>(juce::ParameterID("mode", 1), "Mode", juce::StringArray("Loop", "Destroy"), 0));
    p.push_back(std::make_unique<C>(juce::ParameterID("chop_span", 1), "Chop Span", juce::StringArray("1/8", "1/4", "1/2"), 1));
    p.push_back(std::make_unique<C>(juce::ParameterID("chop_grid", 1), "Chop Grid", juce::StringArray("1/8", "1/16", "1/32"), 1));
    p.push_back(std::make_unique<F>(juce::ParameterID("drop", 1), "Drop", 0.0f, 1.0f, 0.3f));
    p.push_back(std::make_unique<C>(juce::ParameterID("midi_out", 1), "MIDI Out", juce::StringArray("Off", "On"), 0));
    return { p.begin(), p.end() };
}

//==============================================================================
int ScatteredAudioProcessor::getNumPrograms() { return (int) Presets::factory().size(); }

void ScatteredAudioProcessor::setCurrentProgram(int index)
{
    if (index < 0 || index >= getNumPrograms()) return;
    currentProgram = index;
    Presets::applyFactory(*this, index);
    apvts.state.setProperty("presetName", Presets::factory()[(size_t) index].name, nullptr);
    apvts.state.setProperty("presetIsUser", false, nullptr);
}

const juce::String ScatteredAudioProcessor::getProgramName(int index)
{
    if (index < 0 || index >= getNumPrograms()) return {};
    return Presets::factory()[(size_t) index].name;
}

void ScatteredAudioProcessor::prepareToPlay(double sampleRate, int)
{
    currentSampleRate = sampleRate;
    library.prepare(sampleRate);
    engine.prepare(&library);
    reverb.reset();
    freeBeat = 0.0;
    wasRunning = false;
    keyKit = 0xFFFFFFFFu;
    patternKey = PatternKey();
    variantLoop = -1;
    midiOut.ensureSize(16384);
    resetDestroy();
}

void ScatteredAudioProcessor::releaseResources() {}

bool ScatteredAudioProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const
{
    return layouts.getMainOutputChannelSet() == juce::AudioChannelSet::stereo();
}

uint32_t ScatteredAudioProcessor::effectivePatternSeed() const
{
    const int k = midiSeedValue.load();
    if (pMidiSeed->load() > 0.5f && k >= 0) return (uint32_t) k * 7919u + 13u;
    return (uint32_t) pPatternSeed->load();
}

int ScatteredAudioProcessor::effectiveSound(int lane) const
{
    lane = std::max(0, std::min(lane, kLanes - 1));
    const int manual = (int) pLaneSound[lane]->load();
    if (manual > 0) return std::min(manual, DrumLibrary::numSounds) - 1;
    Kit k;                                                       // the kit is a pure function of the seed
    generateKit(k, (uint32_t) pKitSeed->load());
    return k.sound[lane];
}

const Pattern& ScatteredAudioProcessor::patternForLoop(long long loop, float mutate, uint32_t seed)
{
    if (mutate <= 0.0f || loop <= 0) return basePattern;          // loop 0 is always the original
    if (variantLoop != loop || variantMutate != mutate || variantSeed != seed) {
        variantPattern = basePattern;
        mutatePattern(variantPattern, mixSeed(seed, (uint32_t) loop), mutate);
        variantLoop = loop; variantMutate = mutate; variantSeed = seed;
    }
    return variantPattern;
}

//==============================================================================
void ScatteredAudioProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    const int n = buffer.getNumSamples();
    const double fs = currentSampleRate > 0.0 ? currentSampleRate : getSampleRate();
    buffer.clear();
    if (buffer.getNumChannels() < 2 || !library.ready()) { midi.clear(); return; }

    const bool destroying = destroyMode();
    if (!destroying)                                              // in Destroy mode notes are material, not seeds
        for (const auto meta : midi) {
            const auto m = meta.getMessage();
            if (m.isNoteOn()) midiSeedValue.store(m.getNoteNumber());
        }

    // ---- host timing
    double hostBpm = 0.0, ppq = 0.0;
    bool hostPlaying = false, haveBeat = false;
    if (auto* ph = getPlayHead()) {
        if (auto pos = ph->getPosition()) {
            if (pos->getBpm().hasValue()) hostBpm = *pos->getBpm();
            hostPlaying = pos->getIsPlaying();
            if (pos->getPpqPosition().hasValue()) { ppq = *pos->getPpqPosition(); haveBeat = true; }
        }
    }
    const bool follow = pSync->load() < 0.5f && haveBeat;
    const bool isRunning = follow ? hostPlaying : pPlay->load() > 0.5f;
    const double bpm = std::max(20.0, hostBpm > 0.0 ? hostBpm : (double) pTempo->load());
    lastBpm.store((float) bpm);
    const double bps = bpm / (60.0 * fs);                         // beats per sample

    // ---- generated material (rebuilt only on change; fixed arrays, no allocation)
    const uint32_t kitSeed = (uint32_t) pKitSeed->load();
    if (kitSeed != keyKit) { generateKit(kit, kitSeed); keyKit = kitSeed; }
    PatternKey key;
    key.seed = effectivePatternSeed();
    key.density = pDensity->load(); key.chaos = pChaos->load();
    key.bars = barsFromChoice((int) pBars->load());
    if (!(key == patternKey)) {
        generatePattern(basePattern, key.seed, key.density, key.chaos, key.bars);
        patternKey = key;
        variantLoop = -1;
    }

    float laneGain[kLanes + 1];
    int laneSound[kLanes];
    for (int i = 0; i < kLanes; ++i) {
        laneGain[i] = pLaneMute[i]->load() > 0.5f ? 0.0f : pLaneVol[i]->load();
        const int manual = (int) pLaneSound[i]->load();
        laneSound[i] = manual > 0 ? std::min(manual, DrumLibrary::numSounds) - 1 : kit.sound[i];
    }
    laneGain[kLanes] = 1.0f;

    engine.clearTriggers();
    const int audition = auditionRequest.exchange(-1);
    if (audition >= 0 && audition < DrumLibrary::numSounds) {
        ScatteredEngine::Trigger t;
        t.offset = 0; t.lane = kLanes; t.sound = audition; t.velocity = 1.0f;
        engine.schedule(t);
    }
    running.store(isRunning);

    midiOut.clear();
    if (destroying) {
        // If the message thread is swapping files right now, this block simply has no file notes.
        const juce::SpinLock::ScopedTryLockType lock(sourceLock);
        const MidiSource* file = lock.isLocked() ? source.get() : nullptr;

        Block block = blockSettings();
        block.numSamples = n;
        block.bps = bps;
        block.clock = destroyClock;
        if (file != nullptr) block.loopBeats = file->loopBeats;
        if (isRunning) {
            if (!follow && !wasRunning) freeBeat = 0.0;
            block.songBeat = follow ? ppq : freeBeat;
            idleBeat = block.songBeat + bps * n;
            if (!follow) freeBeat = idleBeat;
        } else {
            block.songBeat = idleBeat;
            idleBeat += bps * n;
        }
        processDestroy(midi, block, isRunning, file, laneGain, laneSound);
        destroyClock += bps * n;
    } else if (wasDestroying) {
        releaseNotes(0);                                          // leaving the mode: nothing may hang
        pending.clear();
    }
    wasDestroying = destroying;
    midi.clear();
    midi.addEvents(midiOut, 0, -1, 0);

    if (isRunning && !destroying) {
        if (!follow && !wasRunning) freeBeat = 0.0;
        const double b0 = follow ? ppq : freeBeat;
        const double b1 = b0 + bps * n;
        const double L = (double) basePattern.loopBeats;
        const float mutate = pMutate->load();

        if (b0 >= 0.0) {
            playheadBeat.store((float) std::fmod(b0, L));
            currentLoop.store((long long) std::floor(b0 / L));
            const long long k0 = (long long) std::floor(b0 / L), k1 = (long long) std::floor((b1 - 1.0e-9) / L);
            for (long long k = k0; k <= k1; ++k) {
                const Pattern& pat = patternForLoop(k, mutate, key.seed);
                for (int lane = 0; lane < kLanes; ++lane) {
                    if (laneGain[lane] <= 0.0f) continue;
                    for (int i = 0; i < pat.count[lane]; ++i) {
                        const Hit& h = pat.hits[lane][i];
                        double pos = (double) k * L + midiexport::swungBeat((double) h.beat, pSwing->load());
                        // A hit within rounding error of a boundary must always land on the same side of it,
                        // or the same loop would be a sample early one time round and on time the next.
                        pos += 1.0e-4 * bps;
                        if (pos < b0 || pos >= b1) continue;
                        ScatteredEngine::Trigger t;
                        t.offset = juce::jlimit(0, n - 1, (int) std::floor((pos - b0) / bps));
                        t.lane = lane; t.sound = laneSound[lane];
                        t.velocity = h.velocity; t.pitch = h.pitch; t.pan = h.pan; t.reverse = h.reverse;
                        if (engine.schedule(t)) laneHits[lane].fetch_add(1);
                    }
                }
            }
        }
        if (!follow) freeBeat = b1;
    }
    wasRunning = isRunning;

    // ---- render, then master / reverb / limiter
    engine.render(buffer.getWritePointer(0), buffer.getWritePointer(1), n, laneGain);

    buffer.applyGain(juce::Decibels::decibelsToGain(pMaster->load()));

    const float rv = pReverb->load();
    if (rv > 0.0f) {
        juce::Reverb::Parameters rp;
        rp.roomSize = 0.5f; rp.width = 0.8f; rp.damping = 0.5f;
        rp.wetLevel = rv * 0.5f / 3.0f;                           // juce::Reverb scales wet x3, dry x2: undo that
        rp.dryLevel = (1.0f - rv * 0.5f) * 0.5f;
        reverb.setParameters(rp);
        reverb.processStereo(buffer.getWritePointer(0), buffer.getWritePointer(1), n);
    }

    float* l = buffer.getWritePointer(0);
    float* r = buffer.getWritePointer(1);
    for (int i = 0; i < n; ++i) { l[i] = softLimit(l[i]); r[i] = softLimit(r[i]); }
}

//==============================================================================
void ScatteredAudioProcessor::resetDestroy()
{
    pending.clear();
    for (auto& channel : noteOffAt)
        for (auto& at : channel) at = -1.0;
    notesOn = 0;
    destroyClock = idleBeat = 0.0;
    wasDestroying = wasMidiOut = false;
}

void ScatteredAudioProcessor::releaseNotes(int sampleOffset)
{
    if (notesOn == 0) return;
    for (int ch = 0; ch < 16; ++ch)
        for (int note = 0; note < 128; ++note)
            if (noteOffAt[ch][note] >= 0.0) {
                midiOut.addEvent(juce::MidiMessage::noteOff(ch + 1, note), sampleOffset);
                noteOffAt[ch][note] = -1.0;
            }
    notesOn = 0;
}

ScatteredAudioProcessor::Block ScatteredAudioProcessor::blockSettings() const
{
    Block b;
    b.loopBeats = 4.0 * barsFromChoice((int) pBars->load());
    b.grid = gridFromChoice((int) pGrid->load());
    b.span = spanFromChoice((int) pSpan->load());
    b.drop = pDrop->load();
    b.mutate = pMutate->load();
    b.seed = (uint32_t) pPatternSeed->load();
    return b;
}

scattered::destroy::Chop ScatteredAudioProcessor::chopAt(const Block& b, double songBeat, float duration, int note)
{
    // Which cell of the loop the hit belongs to; rounding absorbs the looseness of live playing.
    const long long cellsPerLoop = std::max(1LL, (long long) std::llround(b.loopBeats * b.grid));
    const long long cell = (long long) std::llround(songBeat * b.grid);
    const long long inLoop = ((cell % cellsPerLoop) + cellsPerLoop) % cellsPerLoop;
    const long long loop = (cell - inLoop) / cellsPerLoop;
    return scattered::destroy::chop(std::max(duration, b.span), b.grid, b.drop,
                                  scattered::destroy::hitSeed(b.seed, inLoop, note, loop, b.mutate));
}

void ScatteredAudioProcessor::playFileNotes(const Block& b, const MidiSource& file)
{
    const double b0 = b.songBeat, b1 = b0 + b.bps * b.numSamples, L = file.loopBeats;
    const double nudge = 1.0e-4 * b.bps;      // as in Loop mode: a note on a block edge lands on one side only
    const auto first = (long long) std::floor((b0 - nudge) / L), last = (long long) std::floor((b1 - nudge) / L);
    for (long long k = std::max(0LL, first); k <= last; ++k) {
        const double from = b0 - nudge - (double) k * L;
        auto it = std::lower_bound(file.notes.begin(), file.notes.end(), from,
                                   [](const MidiSource::Note& n, double beat) { return n.beat < beat; });
        for (; it != file.notes.end(); ++it) {
            const double at = (double) k * L + it->beat;
            if (at + nudge >= b1) break;
            if (at + nudge < b0) continue;
            destroyHit(b, at, b.clock + (at - b0), it->duration, it->note, it->channel, it->velocity, true);
        }
    }
}

bool ScatteredAudioProcessor::loadMidiSource(const juce::File& file, juce::String& error)
{
    auto loaded = MidiSource::load(file, error);
    if (loaded == nullptr) return false;
    apvts.state.removeChild(apvts.state.getChildWithName(MidiSource::treeType()), nullptr);
    apvts.state.appendChild(loaded->toTree(), nullptr);
    publishSource(std::move(loaded));
    return true;
}

void ScatteredAudioProcessor::clearMidiSource()
{
    apvts.state.removeChild(apvts.state.getChildWithName(MidiSource::treeType()), nullptr);
    publishSource(nullptr);
}

void ScatteredAudioProcessor::publishSource(std::shared_ptr<const MidiSource> next)
{
    const juce::ScopedLock readers(latestLock);
    latestSource = next;
    {
        const juce::SpinLock::ScopedLockType lock(sourceLock);
        source.swap(next);
        ++sourceVersion;
    }
    // `next` now holds the old file and frees it here, outside the spin lock and off the audio thread.
}

std::shared_ptr<const MidiSource> ScatteredAudioProcessor::midiSource() const
{
    const juce::ScopedLock readers(latestLock);
    return latestSource;
}

void ScatteredAudioProcessor::buildDestroyPreview(scattered::Pattern& out, long long loop) const
{
    out.clear();
    const auto file = midiSource();
    if (file == nullptr) return;
    Block b = blockSettings();
    b.loopBeats = file->loopBeats;
    out.loopBeats = (float) b.loopBeats;
    // The loop before is included because its last hits can re-trigger over this one's start.
    for (long long k = std::max(0LL, loop - 1); k <= loop; ++k)
        for (const auto& n : file->notes) {
            const double at = (double) k * b.loopBeats + n.beat;
            const auto chopped = chopAt(b, at, n.duration, n.note);
            for (int i = 0; i < chopped.count; ++i) {
                const double beat = at + chopped.segments[i].start - (double) loop * b.loopBeats;
                if (beat < 0.0 || beat >= b.loopBeats) continue;
                const int lane = scattered::destroy::laneForNote(n.note);
                scattered::Hit h;
                h.beat = (float) beat; h.velocity = n.velocity;
                if (out.add(lane, h)) out.active[lane] = true;
            }
        }
}

bool ScatteredAudioProcessor::exportMidi(const juce::File& target, long long firstLoop, int loops) const
{
    loops = juce::jlimit(1, 64, loops);
    firstLoop = std::max(0LL, firstLoop);
    std::vector<midiexport::Note> notes;
    double length = 0.0;

    if (destroyMode()) {
        const auto file = midiSource();
        if (file == nullptr) return false;
        Block b = blockSettings();
        b.loopBeats = file->loopBeats;
        length = b.loopBeats * loops;
        const double from = (double) firstLoop * b.loopBeats;
        // The loop before the first is included because its last hits can re-trigger over the start.
        for (long long k = std::max(0LL, firstLoop - 1); k < firstLoop + loops; ++k)
            for (const auto& n : file->notes) {
                if (!laneAudible(destroy::laneForNote(n.note))) continue;
                const double at = (double) k * b.loopBeats + n.beat;
                const auto chopped = chopAt(b, at, n.duration, n.note);
                for (int i = 0; i < chopped.count; ++i)
                    notes.push_back({ at + chopped.segments[i].start - from, chopped.segments[i].length,
                                      n.note, n.channel, n.velocity });
            }
    } else {
        const uint32_t seed = effectivePatternSeed();
        const float mutate = pMutate->load(), swing = pSwing->load();
        auto base = std::make_unique<Pattern>();
        generatePattern(*base, seed, pDensity->load(), pChaos->load(), barsFromChoice((int) pBars->load()));
        const double L = base->loopBeats;
        length = L * loops;
        int sounds[kLanes], laneNote[kLanes];
        for (int lane = 0; lane < kLanes; ++lane) sounds[lane] = effectiveSound(lane);
        midiexport::notesForSounds(sounds, laneNote);
        auto pattern = std::make_unique<Pattern>();
        for (int i = 0; i < loops; ++i) {
            const long long k = firstLoop + i;
            *pattern = *base;
            if (mutate > 0.f && k > 0) mutatePattern(*pattern, mixSeed(seed, (uint32_t) k), mutate);
            for (int lane = 0; lane < kLanes; ++lane) {
                if (!laneAudible(lane)) continue;
                for (int h = 0; h < pattern->count[lane]; ++h) {
                    const auto& hit = pattern->hits[lane][h];
                    notes.push_back({ (double) i * L + midiexport::swungBeat((double) hit.beat, swing), midiexport::kHitBeats,
                                      laneNote[lane], 10, hit.velocity });
                }
            }
        }
    }
    if (notes.empty()) return false;
    const auto midi = midiexport::makeFile(std::move(notes), length, (double) lastBpm.load());

    juce::TemporaryFile temp(target);               // an existing file is only replaced by a complete one
    {
        juce::FileOutputStream out(temp.getFile());
        if (!out.openedOk() || !midi.writeTo(out)) return false;
    }
    return temp.overwriteTargetFileWithTemporary();
}

void ScatteredAudioProcessor::destroyHit(const Block& b, double songBeat, double clockAt, float duration,
                                       int note, int channel, float velocity, bool fromFile)
{
    const auto chopped = chopAt(b, songBeat, duration, note);
    for (int i = 0; i < chopped.count; ++i) {
        scattered::destroy::Pending p;
        p.due = clockAt + (double) chopped.segments[i].start;
        p.length = chopped.segments[i].length;
        p.note = note; p.channel = channel; p.velocity = velocity; p.fromFile = fromFile;
        pending.push(p);
    }
}

void ScatteredAudioProcessor::processDestroy(juce::MidiBuffer& midi, const Block& b, bool isRunning, const MidiSource* file,
                                           const float* laneGain, const int* laneSound)
{
    // A stopped transport or a different file cancels the file's waiting re-triggers; live ones play out.
    const int version = sourceVersion.load();
    if (!isRunning || version != seenSourceVersion) pending.removeFileItems();
    seenSourceVersion = version;
    const bool sendMidi = pMidiOut->load() > 0.5f;
    if (!sendMidi && wasMidiOut) releaseNotes(0);
    wasMidiOut = sendMidi;
    destroyLoopBeats.store((float) b.loopBeats);
    const double inLoop = std::fmod(b.songBeat, b.loopBeats);
    destroyBeat.store((float) (inLoop < 0.0 ? inLoop + b.loopBeats : inLoop));
    playheadBeat.store(destroyBeat.load());
    currentLoop.store((long long) std::floor(b.songBeat / b.loopBeats));

    // ---- live hits
    for (const auto meta : midi) {
        const auto m = meta.getMessage();
        if (!m.isNoteOn()) continue;                              // a drum hit's length comes from Chop Span
        const int offset = juce::jlimit(0, b.numSamples - 1, meta.samplePosition);
        destroyHit(b, b.songBeat + b.bps * offset, b.clock + b.bps * offset, 0.0f,
                   m.getNoteNumber(), m.getChannel(), m.getFloatVelocity(), false);
    }

    if (isRunning && file != nullptr) playFileNotes(b, *file);

    // ---- everything that falls due in this block
    const double end = b.clock + b.bps * b.numSamples;
    scattered::destroy::Pending p;
    while (pending.popDue(end - 1.0e-4 * b.bps, p)) {
        const int offset = juce::jlimit(0, b.numSamples - 1, (int) std::floor((p.due - b.clock) / b.bps + 1.0e-4));
        const int lane = scattered::destroy::laneForNote(p.note);
        if (laneGain[lane] <= 0.0f) continue;                     // a muted lane is silent here and on MIDI out

        scattered::ScatteredEngine::Trigger t;
        t.offset = offset; t.lane = lane; t.sound = laneSound[lane]; t.velocity = p.velocity;
        if (engine.schedule(t)) laneHits[lane].fetch_add(1);

        {
            const auto scope = playedFifo.write(1);               // dropped if the editor is not reading
            if (scope.blockSize1 > 0) {
                const double at = std::fmod(b.songBeat + (p.due - b.clock), b.loopBeats);
                playedHits[scope.startIndex1] = { (float) (at < 0.0 ? at + b.loopBeats : at), p.velocity, lane, p.fromFile };
            }
        }

        if (sendMidi) {
            double& offAt = noteOffAt[p.channel - 1][p.note];
            if (offAt >= 0.0) {                                   // still sounding: end it first
                const int offOffset = juce::jlimit(0, offset, (int) std::floor((offAt - b.clock) / b.bps));
                midiOut.addEvent(juce::MidiMessage::noteOff(p.channel, p.note), offOffset);
                --notesOn;
            }
            midiOut.addEvent(juce::MidiMessage::noteOn(p.channel, p.note,
                             (juce::uint8) juce::jlimit(1, 127, juce::roundToInt(p.velocity * 127.0f))), offset);
            offAt = p.due + (double) p.length;
            ++notesOn;
        }
    }

    // ---- note-offs that fall due in this block
    if (notesOn > 0)
        for (int ch = 0; ch < 16; ++ch)
            for (int note = 0; note < 128; ++note) {
                const double offAt = noteOffAt[ch][note];
                if (offAt < 0.0 || offAt >= end) continue;
                midiOut.addEvent(juce::MidiMessage::noteOff(ch + 1, note),
                                 juce::jlimit(0, b.numSamples - 1, (int) std::floor((offAt - b.clock) / b.bps)));
                noteOffAt[ch][note] = -1.0;
                --notesOn;
            }
}

int ScatteredAudioProcessor::readPlayedHits(PlayedHit* dest, int maxHits)
{
    const auto scope = playedFifo.read(juce::jmin(maxHits, playedFifo.getNumReady()));
    int n = 0;
    for (int i = 0; i < scope.blockSize1; ++i) dest[n++] = playedHits[scope.startIndex1 + i];
    for (int i = 0; i < scope.blockSize2; ++i) dest[n++] = playedHits[scope.startIndex2 + i];
    return n;
}

//==============================================================================
juce::AudioProcessorEditor* ScatteredAudioProcessor::createEditor() { return new ScatteredAudioProcessorEditor(*this); }

void ScatteredAudioProcessor::getStateInformation(juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml(state.createXml());
    copyXmlToBinary(*xml, destData);
}

void ScatteredAudioProcessor::setStateInformation(const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml(getXmlFromBinary(data, sizeInBytes));
    if (xml != nullptr && xml->hasTagName(apvts.state.getType()))
    {
        apvts.replaceState(juce::ValueTree::fromXml(*xml));
        publishSource(MidiSource::fromTree(apvts.state.getChildWithName(MidiSource::treeType())));
    }
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new ScatteredAudioProcessor(); }
