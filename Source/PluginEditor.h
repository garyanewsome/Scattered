#pragma once

#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include <memory>
#include "PluginProcessor.h"
#include "ScatteredLookAndFeel.h"

/**
 * Scattered editor: a live grid of the generated loop (one coloured row per
 * lane, with a playhead and hit flashes), Roll buttons, generator knobs and
 * eight lane strips.
 */
class ScatteredAudioProcessorEditor : public juce::AudioProcessorEditor,
                                    public juce::FileDragAndDropTarget,
                                    private juce::Timer
{
public:
    explicit ScatteredAudioProcessorEditor(ScatteredAudioProcessor&);
    ~ScatteredAudioProcessorEditor() override;

    void paint(juce::Graphics&) override;
    void resized() override;

    bool isInterestedInFileDrag(const juce::StringArray& files) override;
    void filesDropped(const juce::StringArray& files, int x, int y) override;
    // Loads a .mid as Destroy mode's source and switches to that mode (button, drop and snapshot tool).
    void loadMidi(const juce::File& file);

private:
    struct Knob {
        juce::Slider slider;
        juce::Label label;
        std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachment;
    };
    struct Choice {
        juce::ComboBox box;
        std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> attachment;
    };
    struct Toggle {
        juce::ToggleButton button;
        std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> attachment;
    };

    void timerCallback() override;
    void drawGrid(juce::Graphics& g, juce::Rectangle<int> area);
    void refreshDisplayPattern();
    void rollParam(const char* id);

    void addKnob(Knob&, const juce::String& id, const juce::String& title, const juce::String& tip, juce::Colour accent);
    void addChoice(Choice&, const juce::String& id, const juce::StringArray& items, const juce::String& tip, juce::Colour accent);
    void addToggle(Toggle&, const juce::String& id, const juce::String& title, const juce::String& tip, juce::Colour accent);

    void refreshPresetList(const juce::String& selectName = {});
    void stepPreset(int delta);
    void selectRememberedPreset();
    void promptSavePreset();
    void showSaveNameDialog(const juce::String& name, const juce::String& message);
    void confirmOverwrite(const juce::String& existingName);
    void savePresetAs(const juce::String& name);
    void showSaveDialog(std::unique_ptr<juce::AlertWindow>,
                        std::function<void(ScatteredAudioProcessorEditor&, juce::AlertWindow&, int)> onClose);
    float param(const char* id) const { return audioProcessor.apvts.getRawParameterValue(id)->load(); }

    ScatteredAudioProcessor& audioProcessor;
    ScatteredLookAndFeel lookAndFeel;
    juce::TooltipWindow tooltipWindow { this, 350 };

    // Header
    Choice syncBox, barsBox;
    Toggle playToggle, midiSeedToggle;
    Knob tempoKnob;
    // Generator
    juce::TextButton rollBeats, rollSounds, rollAll;
    juce::Slider beatSeed, soundSeed;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> beatSeedAtt, soundSeedAtt;
    Knob density, chaos, mutate, swing, reverb, master;
    // Lanes
    Knob laneVol[scattered::kLanes];
    Toggle laneMute[scattered::kLanes];

    // Destroy mode
    Choice modeBox, spanBox, gridBox;
    Toggle midiOutToggle;
    Knob drop;
    juce::Label spanLabel, gridLabel, fileLabel;
    juce::TextButton loadMidiButton, clearMidiButton;
    std::unique_ptr<juce::FileChooser> chooser;
    std::vector<ScatteredAudioProcessor::PlayedHit> liveTrail;     // live hits still on the grid
    std::shared_ptr<const MidiSource> shownFile;
    juce::String midiError;
    float lastTrailBeat = 0.0f;
    bool shownDestroy = false;
    void updateModeControls();
    void refreshDestroyDisplay();
    void chooseMidiFile();

    // MIDI export: click to save a file, or drag the button straight onto a DAW track.
    struct DragButton : juce::TextButton {
        std::function<void()> onPress, onDragOut;
        bool dragged = false;
        void mouseDown(const juce::MouseEvent& e) override { dragged = false; if (onPress) onPress(); juce::TextButton::mouseDown(e); }
        void mouseDrag(const juce::MouseEvent& e) override {
            if (!dragged && isEnabled() && e.getDistanceFromDragStart() > 6) { dragged = true; if (onDragOut) onDragOut(); }
            if (!dragged) juce::TextButton::mouseDrag(e);
        }
        void clicked() override { if (!dragged) juce::TextButton::clicked(); }
    };
    DragButton exportButton;
    juce::ComboBox exportLoops;
    long long exportFrom = 0;                       // the loop on the grid when the button was pressed
    bool draggingOut = false;
    juce::String exportName() const;
    void saveMidi();
    void dragMidiOut();

    juce::ComboBox presetBox;
    juce::TextButton prevPresetButton, nextPresetButton, savePresetButton;
    juce::Array<juce::File> userPresetFiles;
    // Owned here so an open dialog goes away with the editor.
    std::unique_ptr<juce::AlertWindow> saveDialog;

    // What the grid shows: the same kit and loop the audio thread is playing, regenerated here
    // (generation is deterministic) so no data is shared between threads.
    std::unique_ptr<scattered::Pattern> displayPattern = std::make_unique<scattered::Pattern>();
    scattered::Kit displayKit;
    uint32_t shownSeed = 0xFFFFFFFFu, shownKitSeed = 0xFFFFFFFFu;
    float shownDensity = -1, shownChaos = -1, shownMutate = -1;
    int shownBars = 0;
    long long shownLoop = -1;
    uint32_t lastHits[scattered::kLanes] {};
    float flash[scattered::kLanes] {};
    DrumLibrary names;   // only used for sound names

    juce::Rectangle<int> gridArea;
    juce::TextButton laneName[scattered::kLanes];   // shows the sound; click to pick another
    int shownSound[scattered::kLanes] {};
    void showSoundMenu(int lane);
    void updateLaneNames();
    float uiScale = 1.0f;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(ScatteredAudioProcessorEditor)
};
