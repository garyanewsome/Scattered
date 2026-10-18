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

using namespace scatter;

//==============================================================================
ScatterAudioProcessor::ScatterAudioProcessor()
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
    for (int i = 0; i < kLanes; ++i) {
        pLaneVol[i] = apvts.getRawParameterValue("lane" + juce::String(i + 1) + "_vol");
        pLaneMute[i] = apvts.getRawParameterValue("lane" + juce::String(i + 1) + "_mute");
        pLaneSound[i] = apvts.getRawParameterValue("lane" + juce::String(i + 1) + "_sound");
    }
    for (auto& h : laneHits) h.store(0);
}

ScatterAudioProcessor::~ScatterAudioProcessor() = default;

juce::AudioProcessorValueTreeState::ParameterLayout ScatterAudioProcessor::createParameterLayout()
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
    return { p.begin(), p.end() };
}

//==============================================================================
int ScatterAudioProcessor::getNumPrograms() { return (int) Presets::factory().size(); }

void ScatterAudioProcessor::setCurrentProgram(int index)
{
    if (index < 0 || index >= getNumPrograms()) return;
    currentProgram = index;
    Presets::applyFactory(*this, index);
    apvts.state.setProperty("presetName", Presets::factory()[(size_t) index].name, nullptr);
}

const juce::String ScatterAudioProcessor::getProgramName(int index)
{
    if (index < 0 || index >= getNumPrograms()) return {};
    return Presets::factory()[(size_t) index].name;
}

void ScatterAudioProcessor::prepareToPlay(double sampleRate, int)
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
}

void ScatterAudioProcessor::releaseResources() {}

bool ScatterAudioProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const
{
    return layouts.getMainOutputChannelSet() == juce::AudioChannelSet::stereo();
}

uint32_t ScatterAudioProcessor::effectivePatternSeed() const
{
    const int k = midiSeedValue.load();
    if (pMidiSeed->load() > 0.5f && k >= 0) return (uint32_t) k * 7919u + 13u;
    return (uint32_t) pPatternSeed->load();
}

int ScatterAudioProcessor::effectiveSound(int lane) const
{
    lane = std::max(0, std::min(lane, kLanes - 1));
    const int manual = (int) pLaneSound[lane]->load();
    if (manual > 0) return std::min(manual, DrumLibrary::numSounds) - 1;
    Kit k;                                                       // the kit is a pure function of the seed
    generateKit(k, (uint32_t) pKitSeed->load());
    return k.sound[lane];
}

const Pattern& ScatterAudioProcessor::patternForLoop(long long loop, float mutate, uint32_t seed)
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
void ScatterAudioProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    const int n = buffer.getNumSamples();
    const double fs = currentSampleRate > 0.0 ? currentSampleRate : getSampleRate();
    buffer.clear();
    if (buffer.getNumChannels() < 2 || !library.ready()) return;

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
        ScatterEngine::Trigger t;
        t.offset = 0; t.lane = kLanes; t.sound = audition; t.velocity = 1.0f;
        engine.schedule(t);
    }
    running.store(isRunning);

    if (isRunning) {
        if (!follow && !wasRunning) freeBeat = 0.0;
        const double b0 = follow ? ppq : freeBeat;
        const double b1 = b0 + bps * n;
        const double L = (double) basePattern.loopBeats;
        const float mutate = pMutate->load();
        const float swing = pSwing->load() * 0.5f;                // fraction of a 16th, max half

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
                        double pos = (double) k * L + (double) h.beat;
                        if (swing > 0.0f) {                       // push every off-16th later
                            const double s = h.beat * 4.0;
                            if (std::abs(s - std::round(s)) < 1.0e-3 && ((long long) std::round(s)) % 2 == 1)
                                pos += (double) swing * 0.25;
                        }
                        // A hit within rounding error of a boundary must always land on the same side of it,
                        // or the same loop would be a sample early one time round and on time the next.
                        pos += 1.0e-4 * bps;
                        if (pos < b0 || pos >= b1) continue;
                        ScatterEngine::Trigger t;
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
juce::AudioProcessorEditor* ScatterAudioProcessor::createEditor() { return new ScatterAudioProcessorEditor(*this); }

void ScatterAudioProcessor::getStateInformation(juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml(state.createXml());
    copyXmlToBinary(*xml, destData);
}

void ScatterAudioProcessor::setStateInformation(const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml(getXmlFromBinary(data, sizeInBytes));
    if (xml != nullptr && xml->hasTagName(apvts.state.getType()))
        apvts.replaceState(juce::ValueTree::fromXml(*xml));
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new ScatterAudioProcessor(); }
