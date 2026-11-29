#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_dsp/juce_dsp.h>
#include <atomic>
#include "DrumLibrary.h"
#include "PatternGenerator.h"
#include "ScatteredEngine.h"
#include "Destroy.h"
#include "MidiSource.h"
#include "MidiExport.h"

class ScatteredAudioProcessor : public juce::AudioProcessor {
public:
    ScatteredAudioProcessor();
    ~ScatteredAudioProcessor() override;

    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using juce::AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "Scattered"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return true; }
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
    std::atomic<uint32_t> laneHits[scattered::kLanes] {};

    // Destroy mode. The hits actually played are handed to the editor through a small
    // single-producer, single-consumer queue so the grid can draw them.
    struct PlayedHit { float beat; float velocity; int lane; bool fromFile; };
    int readPlayedHits(PlayedHit* dest, int maxHits);
    std::atomic<float> destroyBeat { 0.0f };       // position in the loop, running or not
    std::atomic<float> destroyLoopBeats { 8.0f };
    // A .mid file as the source rhythm (message thread). Live playing still works alongside it.
    bool loadMidiSource(const juce::File& file, juce::String& error);
    void clearMidiSource();
    std::shared_ptr<const MidiSource> midiSource() const;
    // What loop number `loop` of the loaded file will play, for the editor's grid.
    void buildDestroyPreview(scattered::Pattern& out, long long loop) const;
    // MIDI export (message thread): `loops` loops starting at loop `firstLoop`, as heard: Loop mode's pattern with
    // its swing and mutation, or the destroyed version of a loaded file. Muted lanes are left out.
    // Live playing in Destroy mode has no fixed loop, so there is nothing to export without a file.
    bool canExportMidi() const { return !destroyMode() || midiSource() != nullptr; }
    bool exportMidi(const juce::File& target, long long firstLoop, int loops) const;
    bool destroyMode() const { return pMode->load() > 0.5f; }
    static int gridFromChoice(int index) { static const int g[3] = { 2, 4, 8 }; return g[index < 0 ? 0 : (index > 2 ? 2 : index)]; }
    static float spanFromChoice(int index) { static const float s[3] = { 0.5f, 1.0f, 2.0f }; return s[index < 0 ? 0 : (index > 2 ? 2 : index)]; }

    juce::AudioProcessorValueTreeState apvts;

    static int barsFromChoice(int index) { static const int b[4] = { 1, 2, 4, 8 }; return b[index & 3]; }

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();
    const scattered::Pattern& patternForLoop(long long loop, float mutate, uint32_t seed);
    float param(const char* id) const { return apvts.getRawParameterValue(id)->load(); }

    // Cached parameter handles.
    std::atomic<float>* pDensity = nullptr; std::atomic<float>* pChaos = nullptr; std::atomic<float>* pBars = nullptr;
    std::atomic<float>* pMutate = nullptr;  std::atomic<float>* pPatternSeed = nullptr; std::atomic<float>* pKitSeed = nullptr;
    std::atomic<float>* pSwing = nullptr;   std::atomic<float>* pSync = nullptr;  std::atomic<float>* pPlay = nullptr;
    std::atomic<float>* pTempo = nullptr;   std::atomic<float>* pMidiSeed = nullptr;
    std::atomic<float>* pMaster = nullptr;  std::atomic<float>* pReverb = nullptr;
    std::atomic<float>* pLaneVol[scattered::kLanes] {};
    std::atomic<float>* pLaneMute[scattered::kLanes] {};
    std::atomic<float>* pLaneSound[scattered::kLanes] {};

    std::atomic<float>* pMode = nullptr; std::atomic<float>* pSpan = nullptr; std::atomic<float>* pGrid = nullptr;
    std::atomic<float>* pDrop = nullptr; std::atomic<float>* pMidiOut = nullptr;

    std::atomic<float> lastBpm { 120.0f };          // what playback last ran at, for exported files
    bool laneAudible(int lane) const { return pLaneMute[lane]->load() <= 0.5f && pLaneVol[lane]->load() > 0.0f; }

    // What one block needs to know to destroy hits.
    struct Block {
        int numSamples = 0;
        double bps = 0.0;                           // beats per sample
        double clock = 0.0;                         // our beat clock at the first sample
        double songBeat = 0.0;                      // loop position source at the first sample
        double loopBeats = 8.0;
        int grid = 4;
        float span = 1.0f, drop = 0.3f, mutate = 0.0f;
        uint32_t seed = 0;
    };
    Block blockSettings() const;                    // the chop controls; timing is filled in by processBlock
    static scattered::destroy::Chop chopAt(const Block& block, double songBeat, float duration, int note);
    void publishSource(std::shared_ptr<const MidiSource> next);
    void playFileNotes(const Block& block, const MidiSource& source);
    void processDestroy(juce::MidiBuffer& midi, const Block& block, bool running, const MidiSource* source,
                        const float* laneGain, const int* laneSound);
    void destroyHit(const Block& block, double songBeat, double clockAt, float duration, int note, int channel, float velocity, bool fromFile);
    void releaseNotes(int sampleOffset);            // note-offs for everything still sounding on MIDI out
    void resetDestroy();

    scattered::destroy::Queue pending;
    juce::MidiBuffer midiOut;
    double noteOffAt[16][128];                      // clock beat of the note-off owed, negative = silent
    int notesOn = 0;
    double destroyClock = 0.0;                      // advances every block, never jumps
    double idleBeat = 0.0;                          // song position while the transport is stopped
    bool wasDestroying = false, wasMidiOut = false;

    // The audio thread only ever try-locks sourceLock, and nothing but a file swap takes it otherwise,
    // so the editor (which reads latestSource) can never make a block skip its file notes.
    juce::SpinLock sourceLock;
    std::shared_ptr<const MidiSource> source;       // audio thread's, under sourceLock
    mutable juce::CriticalSection latestLock;
    std::shared_ptr<const MidiSource> latestSource; // everyone else's, under latestLock
    std::atomic<int> sourceVersion { 0 };
    int seenSourceVersion = 0;

    juce::AbstractFifo playedFifo { 512 };
    PlayedHit playedHits[512] {};

    DrumLibrary library;
    scattered::ScatteredEngine engine;
    juce::Reverb reverb;
    double currentSampleRate = 44100.0;

    // Generated material, rebuilt only when the controlling parameters change.
    scattered::Kit kit;                       // audio thread only
    scattered::Pattern basePattern, variantPattern;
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

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(ScatteredAudioProcessor)
};
