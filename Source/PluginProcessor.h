#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_dsp/juce_dsp.h>
#include <atomic>
#include "DrumLibrary.h"
#include "PatternGenerator.h"
#include "ScatterEngine.h"

class ScatterAudioProcessor : public juce::AudioProcessor {
public:
    ScatterAudioProcessor();
    ~ScatterAudioProcessor() override;

    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using juce::AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "Scatter Loop"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 2.0; }

    int getNumPrograms() override;
    int getCurrentProgram() override { return currentProgram; }
    void setCurrentProgram(int index) override;
    const juce::String getProgramName(int index) override;
    void changeProgramName(int, const juce::String&) override {}

    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

    // The seed currently in force (MIDI keys can override the parameter).
    uint32_t effectivePatternSeed() const;

    // The library sound a lane really plays: the lane's own pick if it has one, otherwise the kit's.
    int effectiveSound(int lane) const;
    bool laneIsManual(int lane) const { return pLaneSound[lane]->load() > 0.5f; }
    // Set from the editor to hear a sound once (works while stopped and through mutes).
    std::atomic<int> auditionRequest { -1 };

    // Read by the editor for display. Each is a plain atomic, written by the audio thread.
    std::atomic<float> playheadBeat { 0.0f };
    std::atomic<bool> running { false };
    std::atomic<long long> currentLoop { 0 };
    std::atomic<uint32_t> laneHits[scatter::kLanes] {};

    juce::AudioProcessorValueTreeState apvts;

    static int barsFromChoice(int index) { static const int b[4] = { 1, 2, 4, 8 }; return b[index & 3]; }

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();
    const scatter::Pattern& patternForLoop(long long loop, float mutate, uint32_t seed);
    float param(const char* id) const { return apvts.getRawParameterValue(id)->load(); }

    // Cached parameter handles.
    std::atomic<float>* pDensity = nullptr; std::atomic<float>* pChaos = nullptr; std::atomic<float>* pBars = nullptr;
    std::atomic<float>* pMutate = nullptr;  std::atomic<float>* pPatternSeed = nullptr; std::atomic<float>* pKitSeed = nullptr;
    std::atomic<float>* pSwing = nullptr;   std::atomic<float>* pSync = nullptr;  std::atomic<float>* pPlay = nullptr;
    std::atomic<float>* pTempo = nullptr;   std::atomic<float>* pMidiSeed = nullptr;
    std::atomic<float>* pMaster = nullptr;  std::atomic<float>* pReverb = nullptr;
    std::atomic<float>* pLaneVol[scatter::kLanes] {};
    std::atomic<float>* pLaneMute[scatter::kLanes] {};
    std::atomic<float>* pLaneSound[scatter::kLanes] {};

    DrumLibrary library;
    scatter::ScatterEngine engine;
    juce::Reverb reverb;
    double currentSampleRate = 44100.0;

    // Generated material, rebuilt only when the controlling parameters change.
    scatter::Kit kit;                       // audio thread only
    scatter::Pattern basePattern, variantPattern;
    uint32_t keyKit = 0xFFFFFFFFu;
    struct PatternKey { uint32_t seed = 0xFFFFFFFFu; float density = -1.f, chaos = -1.f; int bars = 0;
        bool operator==(const PatternKey& o) const { return seed == o.seed && density == o.density && chaos == o.chaos && bars == o.bars; } } patternKey;
    long long variantLoop = -1;
    float variantMutate = -1.f;
    uint32_t variantSeed = 0;

    double freeBeat = 0.0;
    bool wasRunning = false;
    std::atomic<int> midiSeedValue { -1 };
    int currentProgram = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(ScatterAudioProcessor)
};
