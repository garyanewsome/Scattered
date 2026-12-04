#include "PluginEditor.h"
#include "Presets.h"

namespace {
constexpr int kBaseWidth = 1200;
constexpr int kBaseHeight = 740;
constexpr int kHeaderHeight = 70;
constexpr int kGridHeight = 292;
constexpr int kControlsHeight = 150;
using LAF = ScatteredLookAndFeel;

juce::String pct(double v) { return juce::String(juce::roundToInt(v * 100.0)) + " %"; }
double pctFrom(const juce::String& t) { return t.retainCharacters("+-.0123456789").getDoubleValue() / 100.0; }
} // namespace

//==============================================================================
ScatteredAudioProcessorEditor::ScatteredAudioProcessorEditor(ScatteredAudioProcessor& p)
    : AudioProcessorEditor(&p), audioProcessor(p)
{
    setLookAndFeel(&lookAndFeel);
    const auto white = LAF::white;

    // ---- header
    addChoice(syncBox, "sync", juce::StringArray("HOST", "FREE RUN"),
              "HOST locks the loop to your DAW's tempo and transport. FREE RUN plays on its own clock, "
              "which is what the standalone app uses.", white);
    addChoice(barsBox, "bars", juce::StringArray("1 BAR", "2 BARS", "4 BARS", "8 BARS"),
              "How long the loop is before it comes back round.", white);
    addToggle(playToggle, "play", "PLAY", "Starts and stops the loop when SYNC is on FREE RUN.", white);
    addToggle(midiSeedToggle, "midi_seed", "MIDI SEED",
              "When on, each MIDI key you play picks a different loop. The same key always gives the same loop.", white);
    addKnob(tempoKnob, "tempo", "TEMPO", "Speed in beats per minute. Used when there is no host tempo, such as free run.", white);
    tempoKnob.slider.textFromValueFunction = [](double v) { return juce::String(juce::roundToInt(v)) + " bpm"; };

    // ---- generator
    for (auto* b : {&rollBeats, &rollSounds, &rollAll}) addAndMakeVisible(*b);
    rollBeats.setButtonText("ROLL BEATS");
    rollSounds.setButtonText("ROLL SOUNDS");
    rollAll.setButtonText("ROLL ALL");
    rollBeats.setTooltip("Throw the dice for a brand new loop, keeping the same sounds.");
    rollSounds.setTooltip("Throw the dice for a new set of drum sounds, keeping the same loop.");
    rollAll.setTooltip("Throw the dice for everything: a new loop and new sounds.");
    rollBeats.setColour(juce::TextButton::textColourOffId, LAF::laneColour(3));
    rollSounds.setColour(juce::TextButton::textColourOffId, LAF::laneColour(4));
    rollAll.setColour(juce::TextButton::textColourOffId, LAF::laneColour(7));
    rollBeats.onClick = [this] { rollParam("pattern_seed"); };
    rollSounds.onClick = [this] { rollParam("kit_seed"); };
    rollAll.onClick = [this] { rollParam("pattern_seed"); rollParam("kit_seed"); };

    auto setupSeed = [this](juce::Slider& s, const char* id, std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment>& att, const juce::String& tip) {
        s.setSliderStyle(juce::Slider::IncDecButtons);
        s.setIncDecButtonsMode(juce::Slider::incDecButtonsNotDraggable);
        s.setTextBoxStyle(juce::Slider::TextBoxLeft, false, 70, 22);
        s.setTooltip(tip);
        att = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(audioProcessor.apvts, id, s);
        addAndMakeVisible(s);
    };
    beatSeed.textFromValueFunction = [](double v) { return "BEAT " + juce::String(juce::roundToInt(v)); };
    soundSeed.textFromValueFunction = [](double v) { return "SOUND " + juce::String(juce::roundToInt(v)); };
    for (auto* sd : {&beatSeed, &soundSeed})
        sd->valueFromTextFunction = [](const juce::String& t) { return (double) t.retainCharacters("0123456789").getIntValue(); };
    setupSeed(beatSeed, "pattern_seed", beatSeedAtt, "The beat seed. The same number always gives the same loop, so write down ones you love.");
    setupSeed(soundSeed, "kit_seed", soundSeedAtt, "The sound seed. The same number always gives the same set of drum sounds.");

    addKnob(density, "density", "DENSITY", "How busy the loop is. Low is a few hits, high is wall to wall.", LAF::laneColour(0));
    density.slider.textFromValueFunction = pct; density.slider.valueFromTextFunction = pctFrom;
    addKnob(chaos, "chaos", "CHAOS",
            "How strange it gets. Low is a recognisable groove. High brings odd subdivisions, rolls, flams, "
            "reversed and pitched hits, and patterns that cycle against each other.", LAF::laneColour(7));
    chaos.slider.textFromValueFunction = pct; chaos.slider.valueFromTextFunction = pctFrom;
    addKnob(mutate, "mutate", "MUTATE", "How much the loop changes each time round. Zero repeats exactly. High keeps it evolving.", LAF::laneColour(3));
    mutate.slider.textFromValueFunction = pct; mutate.slider.valueFromTextFunction = pctFrom;
    addKnob(swing, "swing", "SWING", "Pushes the off-beat 16th notes later for a looser, shuffled feel.", LAF::laneColour(1));
    swing.slider.textFromValueFunction = pct; swing.slider.valueFromTextFunction = pctFrom;
    addKnob(reverb, "reverb", "SPACE", "A little room around the drums.", LAF::laneColour(5));
    reverb.slider.textFromValueFunction = pct; reverb.slider.valueFromTextFunction = pctFrom;
    addKnob(master, "master", "MASTER", "Overall level in decibels.", white);
    master.slider.textFromValueFunction = [](double v) { return juce::String(v, 1) + " dB"; };

    // ---- destroy mode
    addChoice(modeBox, "mode", juce::StringArray("LOOP", "DESTROY"),
              "LOOP makes its own random loops. DESTROY chops and drops a rhythm you play in, or a .mid file, "
              "and plays it on this kit.", white);
    addChoice(spanBox, "chop_span", juce::StringArray("1/8", "1/4", "1/2"),
              "Chop span: how much time each incoming hit gets to be broken into re-triggers.", LAF::laneColour(7));
    addChoice(gridBox, "chop_grid", juce::StringArray("1/8", "1/16", "1/32"),
              "Chop grid: the note value the re-triggers snap to. A span no longer than the grid cannot split.", LAF::laneColour(7));
    addToggle(midiOutToggle, "midi_out", "MIDI OUT", "Also sends the destroyed rhythm out as MIDI, to drive another drum instrument.", white);
    addKnob(drop, "drop", "DROP", "The chance that each hit, or each piece of a chopped hit, is silenced.", LAF::laneColour(0));
    drop.slider.textFromValueFunction = pct; drop.slider.valueFromTextFunction = pctFrom;
    for (auto* pair : {&spanLabel, &gridLabel, &fileLabel}) addChildComponent(*pair);
    spanLabel.setText("SPAN", juce::dontSendNotification);
    gridLabel.setText("GRID", juce::dontSendNotification);
    for (auto* l : {&spanLabel, &gridLabel}) {
        l->setJustificationType(juce::Justification::centred);
        l->setColour(juce::Label::textColourId, LAF::laneColour(7).interpolatedWith(juce::Colours::white, 0.35f));
    }
    fileLabel.setColour(juce::Label::textColourId, LAF::dimText);
    loadMidiButton.setButtonText("LOAD .MID");
    loadMidiButton.setTooltip("Use a MIDI file as the rhythm to destroy. You can also drop one on the window. "
                              "It loops at the host or plugin tempo and is saved with your project.");
    clearMidiButton.setButtonText("X");
    clearMidiButton.setTooltip("Remove the MIDI file and go back to live playing only.");
    loadMidiButton.onClick = [this] { chooseMidiFile(); };
    clearMidiButton.onClick = [this] { audioProcessor.clearMidiSource(); midiError.clear(); refreshDisplayPattern(); updateModeControls(); };
    addChildComponent(loadMidiButton);
    addChildComponent(clearMidiButton);

    // ---- export
    exportButton.setButtonText("EXPORT MIDI");
    exportButton.onPress = [this] { exportFrom = std::max(0LL, shownLoop); };
    exportButton.onDragOut = [this] { dragMidiOut(); };
    exportButton.onClick = [this] { saveMidi(); };
    addAndMakeVisible(exportButton);
    for (int n : { 1, 2, 4, 8 }) exportLoops.addItem(juce::String(n) + (n == 1 ? " LOOP" : " LOOPS"), n);
    exportLoops.setSelectedId((int) audioProcessor.apvts.state.getProperty("exportLoops", 1), juce::dontSendNotification);
    if (exportLoops.getSelectedId() == 0) exportLoops.setSelectedId(1, juce::dontSendNotification);
    exportLoops.onChange = [this] { audioProcessor.apvts.state.setProperty("exportLoops", exportLoops.getSelectedId(), nullptr); };
    exportLoops.setTooltip("How many loops to export, starting with the one on the grid. More than one includes how Mutate changes it.");
    addAndMakeVisible(exportLoops);

    // ---- lanes
    for (int i = 0; i < scattered::kLanes; ++i) {
        const auto colour = LAF::laneColour(i);
        const juce::String n = juce::String(i + 1);
        addKnob(laneVol[i], "lane" + n + "_vol", "LEVEL", "Level of lane " + n + ".", colour);
        laneVol[i].slider.textFromValueFunction = pct; laneVol[i].slider.valueFromTextFunction = pctFrom;
        addToggle(laneMute[i], "lane" + n + "_mute", "MUTE", "Silences lane " + n + " without losing its place in the loop.", colour);
        laneName[i].setColour(juce::TextButton::textColourOffId, colour);
        laneName[i].setTooltip("The drum sound in lane " + n + ". Click to choose any of the 128 sounds yourself "
                               "(it plays so you can audition). A lane you choose is locked: Roll Sounds leaves it alone. "
                               "Pick AUTO to hand it back to the sound seed.");
        laneName[i].onClick = [this, i] { showSoundMenu(i); };
        addAndMakeVisible(laneName[i]);
    }
    for (auto* k : {&tempoKnob, &density, &chaos, &mutate, &swing, &reverb, &master, &drop}) k->slider.updateText();
    beatSeed.updateText(); soundSeed.updateText();
    for (auto& k : laneVol) k.slider.updateText();

    // ---- presets
    presetBox.setTextWhenNothingSelected("- PRESET -");
    presetBox.setTooltip("Choose a factory or saved preset.");
    presetBox.setColour(juce::ComboBox::outlineColourId, white.withAlpha(0.7f));
    presetBox.onChange = [this] {
        const int id = presetBox.getSelectedId();
        // Remember the choice in the plugin state so it survives the window being closed and reopened.
        audioProcessor.apvts.state.setProperty("presetName", presetBox.getItemText(presetBox.getSelectedItemIndex()), nullptr);
        audioProcessor.apvts.state.setProperty("presetIsUser", id > 1000, nullptr);
        const int nFactory = (int) Presets::factory().size();
        if (id >= 1 && id <= nFactory) Presets::applyFactory(audioProcessor, id - 1);
        else if (id > 1000 && id - 1001 < userPresetFiles.size()) Presets::loadUser(audioProcessor, userPresetFiles[id - 1001]);
    };
    addAndMakeVisible(presetBox);
    prevPresetButton.setButtonText("<"); nextPresetButton.setButtonText(">"); savePresetButton.setButtonText("SAVE");
    prevPresetButton.setTooltip("Previous preset."); nextPresetButton.setTooltip("Next preset.");
    savePresetButton.setTooltip("Save the current settings (including both seeds) as a preset.");
    prevPresetButton.onClick = [this] { stepPreset(-1); };
    nextPresetButton.onClick = [this] { stepPreset(1); };
    savePresetButton.onClick = [this] { promptSavePreset(); };
    for (auto* b : {&prevPresetButton, &nextPresetButton, &savePresetButton}) addAndMakeVisible(*b);
    refreshPresetList();
    selectRememberedPreset();

    names.prepare(44100.0);
    refreshDisplayPattern();

    setResizable(true, true);
    setResizeLimits(kBaseWidth * 3 / 4, kBaseHeight * 3 / 4, kBaseWidth * 2, kBaseHeight * 2);
    getConstrainer()->setFixedAspectRatio((double) kBaseWidth / kBaseHeight);
    setSize(kBaseWidth, kBaseHeight);
    updateModeControls();
    startTimerHz(30);
}

ScatteredAudioProcessorEditor::~ScatteredAudioProcessorEditor() {
    stopTimer();
    saveDialog.reset();
    setLookAndFeel(nullptr);
}

void ScatteredAudioProcessorEditor::rollParam(const char* id) {
    if (auto* prm = audioProcessor.apvts.getParameter(id)) {
        prm->beginChangeGesture();
        prm->setValueNotifyingHost(juce::Random::getSystemRandom().nextFloat());
        prm->endChangeGesture();
    }
}

void ScatteredAudioProcessorEditor::addKnob(Knob& k, const juce::String& id, const juce::String& title, const juce::String& tip, juce::Colour accent) {
    k.slider.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
    k.slider.setRotaryParameters(juce::MathConstants<float>::pi * 1.2f, juce::MathConstants<float>::pi * 2.8f, true);
    k.slider.setTextBoxStyle(juce::Slider::TextBoxBelow, false, 64, 16);
    k.slider.setColour(juce::Slider::rotarySliderFillColourId, accent);
    k.slider.setTooltip(tip);
    k.attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(audioProcessor.apvts, id, k.slider);
    addAndMakeVisible(k.slider);
    k.label.setText(title, juce::dontSendNotification);
    k.label.setJustificationType(juce::Justification::centred);
    k.label.setColour(juce::Label::textColourId, accent.interpolatedWith(juce::Colours::white, 0.35f));
    k.label.setTooltip(tip);
    addAndMakeVisible(k.label);
}

void ScatteredAudioProcessorEditor::addChoice(Choice& c, const juce::String& id, const juce::StringArray& items, const juce::String& tip, juce::Colour accent) {
    c.box.addItemList(items, 1);
    c.box.setTooltip(tip);
    c.box.setColour(juce::ComboBox::outlineColourId, accent);
    c.attachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment>(audioProcessor.apvts, id, c.box);
    addAndMakeVisible(c.box);
}

void ScatteredAudioProcessorEditor::addToggle(Toggle& t, const juce::String& id, const juce::String& title, const juce::String& tip, juce::Colour accent) {
    t.button.setButtonText(title);
    t.button.setTooltip(tip);
    t.button.setColour(juce::ToggleButton::tickColourId, accent);
    t.attachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(audioProcessor.apvts, id, t.button);
    addAndMakeVisible(t.button);
}

//==============================================================================
void ScatteredAudioProcessorEditor::refreshPresetList(const juce::String& selectName) {
    presetBox.clear(juce::dontSendNotification);
    int id = 1;
    for (const auto& p : Presets::factory()) presetBox.addItem(p.name, id++);
    userPresetFiles = Presets::userPresetFiles();
    if (userPresetFiles.size() > 0) {
        presetBox.addSeparator();
        presetBox.addSectionHeading("USER");
        int uid = 1001;
        for (const auto& f : userPresetFiles) {
            presetBox.addItem(f.getFileNameWithoutExtension(), uid);
            if (selectName.isNotEmpty() && f.getFileNameWithoutExtension() == juce::File::createLegalFileName(selectName))
                presetBox.setSelectedId(uid, juce::dontSendNotification);
            ++uid;
        }
    }
}

void ScatteredAudioProcessorEditor::stepPreset(int delta) {
    const int count = presetBox.getNumItems();
    if (count == 0) return;
    int index = presetBox.getSelectedItemIndex();
    for (int n = 0; n < count; ++n) {
        index = (index + delta + count) % count;
        if (presetBox.getItemId(index) != 0) { presetBox.setSelectedItemIndex(index, juce::sendNotificationSync); return; }
    }
}

// Reselect the remembered preset (the editor is rebuilt every time the window opens).
// A user preset may share a factory preset's name, so prefer the matching kind.
void ScatteredAudioProcessorEditor::selectRememberedPreset() {
    const juce::String name = audioProcessor.apvts.state.getProperty("presetName").toString();
    if (name.isEmpty()) return;
    const bool isUser = audioProcessor.apvts.state.getProperty("presetIsUser");
    int found = -1;
    for (int i = 0; i < presetBox.getNumItems(); ++i)
        if (presetBox.getItemText(i) == name) {
            const bool sameKind = (presetBox.getItemId(i) > 1000) == isUser;
            if (found < 0 || sameKind) found = i;
            if (sameKind) break;
        }
    if (found >= 0) presetBox.setSelectedItemIndex(found, juce::dontSendNotification);
}

void ScatteredAudioProcessorEditor::promptSavePreset() {
    // Read the processor state, not the combo box: it is what the project saves.
    const auto& state = audioProcessor.apvts.state;
    showSaveNameDialog(Presets::suggestedSaveName(state.getProperty("presetName").toString(),
                                                  state.getProperty("presetIsUser")),
                       "Name this loop:");
}

void ScatteredAudioProcessorEditor::showSaveDialog(
    std::unique_ptr<juce::AlertWindow> dialog,
    std::function<void(ScatteredAudioProcessorEditor&, juce::AlertWindow&, int)> onClose) {
    saveDialog = std::move(dialog);
    // The callback runs later, possibly after the editor or this dialog is gone.
    juce::Component::SafePointer<ScatteredAudioProcessorEditor> editor(this);
    juce::Component::SafePointer<juce::AlertWindow> window(saveDialog.get());
    saveDialog->enterModalState(true, juce::ModalCallbackFunction::create([editor, window, onClose](int result) {
        if (editor == nullptr || window == nullptr) return;
        window->setVisible(false);
        onClose(*editor, *window, result);
    }), false);
}

void ScatteredAudioProcessorEditor::showSaveNameDialog(const juce::String& name, const juce::String& message) {
    auto w = std::make_unique<juce::AlertWindow>("Save preset", message, juce::MessageBoxIconType::NoIcon, this);
    w->addTextEditor("name", name);
    w->addButton("Save", 1, juce::KeyPress(juce::KeyPress::returnKey));
    w->addButton("Cancel", 0, juce::KeyPress(juce::KeyPress::escapeKey));
    auto* text = w->getTextEditor("name");
    showSaveDialog(std::move(w), [](ScatteredAudioProcessorEditor& ed, juce::AlertWindow& win, int result) {
        if (result != 1) return;
        const auto typed = win.getTextEditorContents("name").trim();
        const auto legal = juce::File::createLegalFileName(typed).trim();
        const auto existing = Presets::findUser(legal);
        if (legal.isEmpty())
            ed.showSaveNameDialog(typed, "Please enter a name:");
        else if (existing != juce::File())
            ed.confirmOverwrite(existing.getFileNameWithoutExtension());
        else if (Presets::isFactoryName(legal))
            ed.showSaveNameDialog(typed, "That is a factory preset. Choose another name:");
        else
            ed.savePresetAs(legal);
    });
    text->selectAll();   // typing replaces the suggestion
}

void ScatteredAudioProcessorEditor::confirmOverwrite(const juce::String& existingName) {
    auto w = std::make_unique<juce::AlertWindow>("Overwrite preset?",
                                                 "\"" + existingName + "\" already exists. Replace it with the current loop?",
                                                 juce::MessageBoxIconType::QuestionIcon, this);
    // No Return shortcut: pressing it twice must not overwrite by accident.
    w->addButton("Overwrite", 1);
    w->addButton("Cancel", 0, juce::KeyPress(juce::KeyPress::escapeKey));
    showSaveDialog(std::move(w), [existingName](ScatteredAudioProcessorEditor& ed, juce::AlertWindow&, int result) {
        if (result == 1) ed.savePresetAs(existingName);
        else ed.showSaveNameDialog(existingName, "Name this loop:");
    });
}

void ScatteredAudioProcessorEditor::savePresetAs(const juce::String& name) {
    if (! Presets::saveUser(audioProcessor, name)) return;
    audioProcessor.apvts.state.setProperty("presetName", name, nullptr);
    audioProcessor.apvts.state.setProperty("presetIsUser", true, nullptr);
    refreshPresetList(name);
}

//==============================================================================
bool ScatteredAudioProcessorEditor::isInterestedInFileDrag(const juce::StringArray& files) {
    return !draggingOut && files.size() == 1 && (files[0].endsWithIgnoreCase(".mid") || files[0].endsWithIgnoreCase(".midi"));
}

void ScatteredAudioProcessorEditor::filesDropped(const juce::StringArray& files, int, int) {
    if (isInterestedInFileDrag(files)) loadMidi(juce::File(files[0]));
}

void ScatteredAudioProcessorEditor::chooseMidiFile() {
    chooser = std::make_unique<juce::FileChooser>("Choose a MIDI file", juce::File(), "*.mid;*.midi");
    chooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                         [this](const juce::FileChooser& fc) {
                             const auto file = fc.getResult();
                             if (file != juce::File()) loadMidi(file);
                         });
}

void ScatteredAudioProcessorEditor::loadMidi(const juce::File& file) {
    juce::String error;
    if (audioProcessor.loadMidiSource(file, error)) {
        midiError.clear();
        if (auto* prm = audioProcessor.apvts.getParameter("mode")) {
            prm->beginChangeGesture();
            prm->setValueNotifyingHost(1.0f);
            prm->endChangeGesture();
        }
    } else {
        midiError = error;
    }
    refreshDisplayPattern();
    updateModeControls();
    repaint();
}

juce::String ScatteredAudioProcessorEditor::exportName() const {
    return "Scattered beat " + juce::String(juce::roundToInt(param("pattern_seed")))
           + (audioProcessor.destroyMode() ? " destroyed" : "") + " loop " + juce::String(exportFrom + 1);
}

void ScatteredAudioProcessorEditor::saveMidi() {
    chooser = std::make_unique<juce::FileChooser>("Export MIDI",
        juce::File::getSpecialLocation(juce::File::userDocumentsDirectory).getChildFile(exportName() + ".mid"), "*.mid");
    const long long from = exportFrom;
    const int loops = exportLoops.getSelectedId();
    chooser->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles
                             | juce::FileBrowserComponent::warnAboutOverwriting,
                         [this, from, loops](const juce::FileChooser& fc) {
                             auto file = fc.getResult();
                             if (file == juce::File()) return;
                             if (!audioProcessor.exportMidi(file.withFileExtension("mid"), from, loops))
                                 juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon, "Export MIDI",
                                     "Nothing was saved. Check that at least one lane is audible and the folder is writable.", {}, this);
                         });
}

void ScatteredAudioProcessorEditor::dragMidiOut() {
    // The DAW reads the file after the drop, so it is left in the temporary folder.
    const auto folder = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("Scattered MIDI");
    if (!folder.createDirectory().wasOk()) return;
    const auto file = folder.getNonexistentChildFile(exportName(), ".mid", true);
    if (!audioProcessor.exportMidi(file, exportFrom, exportLoops.getSelectedId())) return;
    draggingOut = true;                             // dropping it back on this window must not reload it
    juce::Component::SafePointer<ScatteredAudioProcessorEditor> safe(this);
    const bool started = juce::DragAndDropContainer::performExternalDragDropOfFiles(
        { file.getFullPathName() }, false, &exportButton, [safe] { if (safe != nullptr) safe->draggingOut = false; });
    if (!started) draggingOut = false;
}

void ScatteredAudioProcessorEditor::updateModeControls() {
    const bool destroy = audioProcessor.destroyMode();
    shownDestroy = destroy;
    const auto file = audioProcessor.midiSource();
    for (auto* c : std::initializer_list<juce::Component*> { &density.slider, &density.label, &chaos.slider, &chaos.label })
        c->setVisible(!destroy);
    for (auto* c : std::initializer_list<juce::Component*> { &drop.slider, &drop.label, &spanBox.box, &spanLabel, &gridBox.box,
                                                            &gridLabel, &midiOutToggle.button, &loadMidiButton, &fileLabel })
        c->setVisible(destroy);
    clearMidiButton.setVisible(destroy && file != nullptr);
    swing.slider.setEnabled(!destroy);
    swing.label.setEnabled(!destroy);
    swing.slider.setAlpha(destroy ? 0.3f : 1.0f);
    midiSeedToggle.button.setEnabled(!destroy);
    barsBox.box.setEnabled(!(destroy && file != nullptr));      // a loaded file sets the loop length
    const bool exportable = !destroy || file != nullptr;
    exportButton.setEnabled(exportable);
    exportLoops.setEnabled(exportable);
    exportButton.setTooltip(exportable ? "Drag onto a DAW track, or click to save a .mid file of the loop on the grid. "
                                         "Muted lanes are left out."
                                       : "Load a .mid to export its destroyed version. For live playing, turn on MIDI OUT and record it.");
    fileLabel.setText(midiError.isNotEmpty() ? midiError : file != nullptr ? file->name : juce::String("Live MIDI (no file)"),
                      juce::dontSendNotification);
}

void ScatteredAudioProcessorEditor::refreshDestroyDisplay() {
    using namespace scattered;
    const auto file = audioProcessor.midiSource();
    const float L = file != nullptr ? (float) file->loopBeats
                                    : 4.0f * (float) ScatteredAudioProcessor::barsFromChoice((int) param("bars"));
    const long long loop = audioProcessor.running.load() ? std::max(0LL, audioProcessor.currentLoop.load()) : 0;

    // A live hit stays until the playhead comes round to its place again.
    const float now = audioProcessor.destroyBeat.load(), before = lastTrailBeat;
    auto swept = [&](const ScatteredAudioProcessor::PlayedHit& h) {
        if (h.beat >= L) return true;
        if (now == before) return false;
        return now > before ? (h.beat > before && h.beat <= now) : (h.beat > before || h.beat <= now);
    };
    liveTrail.erase(std::remove_if(liveTrail.begin(), liveTrail.end(), swept), liveTrail.end());
    lastTrailBeat = now;
    ScatteredAudioProcessor::PlayedHit fresh[128];
    for (int n; (n = audioProcessor.readPlayedHits(fresh, 128)) > 0;)
        for (int i = 0; i < n; ++i)
            if (!fresh[i].fromFile && liveTrail.size() < 1024) liveTrail.push_back(fresh[i]);

    if (file != nullptr) audioProcessor.buildDestroyPreview(*displayPattern, loop);
    else { displayPattern->clear(); displayPattern->loopBeats = L; }
    for (const auto& p : liveTrail) {
        Hit h; h.beat = p.beat; h.velocity = p.velocity;
        if (displayPattern->add(p.lane, h)) displayPattern->active[p.lane] = true;
    }
    shownLoop = loop;
    shownMutate = param("mutate");
    if (file != shownFile) { shownFile = file; updateModeControls(); }
}

void ScatteredAudioProcessorEditor::refreshDisplayPattern() {
    using namespace scattered;
    if (audioProcessor.destroyMode() != shownDestroy) {
        updateModeControls();
        liveTrail.clear();
        shownSeed = 0xFFFFFFFFu;                                  // rebuild the loop on the way back
    }
    const uint32_t seed = audioProcessor.effectivePatternSeed();
    const uint32_t kitSeed = (uint32_t) param("kit_seed");
    const float d = param("density"), c = param("chaos"), m = param("mutate");
    const int bars = ScatteredAudioProcessor::barsFromChoice((int) param("bars"));
    const long long loop = audioProcessor.running.load() ? audioProcessor.currentLoop.load() : 0;

    if (kitSeed != shownKitSeed) {
        generateKit(displayKit, kitSeed);
        shownKitSeed = kitSeed;
        updateLaneNames();
    } else {
        for (int i = 0; i < kLanes; ++i)
            if (audioProcessor.effectiveSound(i) != shownSound[i] || audioProcessor.laneIsManual(i) != (laneName[i].getButtonText().startsWith("*"))) {
                updateLaneNames();
                break;
            }
    }
    if (audioProcessor.destroyMode()) {
        refreshDestroyDisplay();
        return;
    }
    if (seed != shownSeed || d != shownDensity || c != shownChaos || m != shownMutate || bars != shownBars || loop != shownLoop) {
        generatePattern(*displayPattern, seed, d, c, bars);
        if (m > 0.f && loop > 0) mutatePattern(*displayPattern, mixSeed(seed, (uint32_t) loop), m);
        shownSeed = seed; shownDensity = d; shownChaos = c; shownMutate = m; shownBars = bars; shownLoop = loop;
    }
}

void ScatteredAudioProcessorEditor::updateLaneNames() {
    for (int i = 0; i < scattered::kLanes; ++i) {
        shownSound[i] = audioProcessor.effectiveSound(i);
        laneName[i].setButtonText(juce::String(audioProcessor.laneIsManual(i) ? "* " : "") + DrumLibrary::nameOf(shownSound[i]));
    }
}

void ScatteredAudioProcessorEditor::showSoundMenu(int lane) {
    const int current = audioProcessor.effectiveSound(lane);
    const bool manual = audioProcessor.laneIsManual(lane);
    juce::PopupMenu menu;
    menu.addItem(1, "AUTO  (follow the sound seed)", true, !manual);
    menu.addSeparator();
    for (int fam = 0; fam < DrumLibrary::NumFamilies; ++fam) {
        juce::PopupMenu sub;
        for (int v = 0; v < DrumLibrary::variantsPerFamily; ++v) {
            const int idx = DrumLibrary::indexOf(fam, v);
            sub.addItem(100 + idx, DrumLibrary::nameOf(idx), true, manual && idx == current);
        }
        menu.addSubMenu(DrumLibrary::familyName(fam), sub);
    }
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&laneName[lane]), [this, lane](int result) {
        if (result == 0) return;
        const juce::String id = "lane" + juce::String(lane + 1) + "_sound";
        if (auto* prm = audioProcessor.apvts.getParameter(id)) {
            const int value = result == 1 ? 0 : (result - 100) + 1;
            prm->beginChangeGesture();
            prm->setValueNotifyingHost(prm->convertTo0to1((float) value));
            prm->endChangeGesture();
        }
        audioProcessor.auditionRequest.store(result == 1 ? audioProcessor.effectiveSound(lane) : result - 100);   // hear it
        updateLaneNames();
    });
}

void ScatteredAudioProcessorEditor::timerCallback() {
    refreshDisplayPattern();
    for (int i = 0; i < scattered::kLanes; ++i) {
        const uint32_t h = audioProcessor.laneHits[i].load();
        if (h != lastHits[i]) { lastHits[i] = h; flash[i] = 1.0f; }
        flash[i] *= 0.82f;
    }
    repaint(gridArea);
}

//==============================================================================
void ScatteredAudioProcessorEditor::paint(juce::Graphics& g) {
    uiScale = (float) getWidth() / (float) kBaseWidth;
    const float s = uiScale;
    g.fillAll(LAF::background);

    // Title: a colour per letter, taken from the lane palette.
    {
        const juce::String title = "SCATTERED";
        g.setFont(LAF::monoFont(26.0f * s, true));
        juce::GlyphArrangement ga;
        float x = 22.0f * s;
        const float y = 14.0f * s, h = 36.0f * s;
        int ci = 0;
        for (int i = 0; i < title.length(); ++i) {
            const juce::String ch = title.substring(i, i + 1);
            ga.clear();
            ga.addLineOfText(g.getCurrentFont(), ch, 0.0f, 0.0f);
            const float w = ga.getBoundingBox(0, -1, true).getWidth();
            if (ch != " ") {
                const auto c = LAF::laneColour(ci++);
                g.setColour(c.withAlpha(0.28f));
                g.drawText(ch, juce::Rectangle<float>(x + 1.5f, y + 1.5f, w + 8.0f, h), juce::Justification::centredLeft, false);
                g.setColour(c);
                g.drawText(ch, juce::Rectangle<float>(x, y, w + 8.0f, h), juce::Justification::centredLeft, false);
            }
            x += (ch == " ") ? 14.0f * s : w + 1.0f * s;
        }
    }

    {
        juce::Graphics::ScopedSaveState ss(g);
        g.addTransform(juce::AffineTransform::scale(uiScale));
        drawGrid(g, juce::Rectangle<int>(14, kHeaderHeight + 4, kBaseWidth - 28, kGridHeight));
    }

    // Lane strip panels
    const float ch = 8.0f * s;
    for (int i = 0; i < scattered::kLanes; ++i) {
        const auto c = LAF::laneColour(i);
        const float colW = (float) (kBaseWidth - 28) / (float) scattered::kLanes;
        juce::Rectangle<float> r((14.0f + (float) i * colW + 3.0f) * s,
                                 (float) (kHeaderHeight + 4 + kGridHeight + kControlsHeight + 12) * s,
                                 (colW - 6.0f) * s, (float) (kBaseHeight - (kHeaderHeight + kGridHeight + kControlsHeight + 12) - 12) * s);
        juce::Path p;
        p.startNewSubPath(r.getX() + ch, r.getY()); p.lineTo(r.getRight(), r.getY());
        p.lineTo(r.getRight(), r.getBottom() - ch); p.lineTo(r.getRight() - ch, r.getBottom());
        p.lineTo(r.getX(), r.getBottom()); p.lineTo(r.getX(), r.getY() + ch); p.closeSubPath();
        g.setColour(LAF::panel);
        g.fillPath(p);
        g.setColour(c.withAlpha(0.10f + 0.35f * flash[i]));
        g.strokePath(p, juce::PathStrokeType(4.0f * s));
        g.setColour(c.withAlpha(0.7f));
        g.strokePath(p, juce::PathStrokeType(1.0f));
    }
}

void ScatteredAudioProcessorEditor::drawGrid(juce::Graphics& g, juce::Rectangle<int> area) {
    const auto f = area.toFloat();
    g.setColour(juce::Colour(0xff08080d));
    g.fillRect(f);
    g.setColour(juce::Colours::white.withAlpha(0.08f));
    g.drawRect(f, 1.0f);

    const float labelW = 112.0f, pad = 8.0f;
    const float left = f.getX() + labelW, right = f.getRight() - pad;
    const float top = f.getY() + 24.0f, bottom = f.getBottom() - 8.0f;
    const float rowH = (bottom - top) / (float) scattered::kLanes;
    const float L = displayPattern->loopBeats;
    auto xFor = [&](float beat) { return left + (right - left) * beat / L; };

    // beat and bar lines
    for (int b = 0; b <= (int) L; ++b) {
        const bool bar = b % 4 == 0;
        g.setColour(juce::Colours::white.withAlpha(bar ? 0.22f : 0.07f));
        g.drawVerticalLine((int) xFor((float) b), top, bottom);
        if (bar && b < (int) L) {
            g.setFont(LAF::monoFont(9.0f, true));
            g.setColour(LAF::dimText);
            g.drawText(juce::String(b / 4 + 1), (int) xFor((float) b) + 3, (int) f.getY() + 6, 24, 12, juce::Justification::left, false);
        }
    }

    for (int lane = 0; lane < scattered::kLanes; ++lane) {
        const auto c = LAF::laneColour(lane);
        const float y0 = top + rowH * (float) lane;
        const bool muted = param((juce::String("lane") + juce::String(lane + 1) + "_mute").toRawUTF8()) > 0.5f;

        g.setColour(c.withAlpha(0.05f + 0.20f * flash[lane]));
        g.fillRect(left, y0 + 1.0f, right - left, rowH - 2.0f);
        g.setColour(juce::Colours::white.withAlpha(0.05f));
        g.drawHorizontalLine((int) (y0 + rowH), left, right);

        g.setFont(LAF::monoFont(10.0f, true));
        g.setColour(c.withAlpha(muted ? 0.35f : 1.0f));
        g.drawText(juce::String(lane + 1) + "  " + laneName[lane].getButtonText(), (int) f.getX() + 8, (int) y0, (int) labelW - 8, (int) rowH, juce::Justification::centredLeft, false);

        if (!displayPattern->active[lane] && displayPattern->count[lane] == 0) continue;
        for (int i = 0; i < displayPattern->count[lane]; ++i) {
            const auto& h = displayPattern->hits[lane][i];
            const float x = xFor(h.beat);
            const float height = (rowH - 6.0f) * (0.28f + 0.72f * h.velocity);
            const float yMid = y0 + rowH * 0.5f - (h.pitch / 12.0f) * (rowH * 0.28f);   // pitched hits ride higher or lower
            juce::Rectangle<float> r(x - 1.6f, yMid - height * 0.5f, 3.2f, height);
            const float alpha = muted ? 0.25f : 0.95f;
            if (h.reverse) {                                             // reversed hits: hollow, with a swell wedge
                g.setColour(c.withAlpha(alpha));
                g.drawRect(r.expanded(0.5f), 1.2f);
                juce::Path wedge;
                wedge.addTriangle(x - 7.0f, yMid, x - 1.0f, yMid - height * 0.3f, x - 1.0f, yMid + height * 0.3f);
                g.fillPath(wedge);
            } else {
                g.setColour(c.withAlpha(alpha * 0.30f));
                g.fillRect(r.expanded(2.0f, 1.0f));
                g.setColour(c.withAlpha(alpha));
                g.fillRect(r);
            }
        }
    }

    const bool destroy = audioProcessor.destroyMode();
    if (destroy && displayPattern->totalHits() == 0 && shownFile == nullptr) {
        g.setFont(LAF::monoFont(13.0f, true));
        g.setColour(LAF::dimText);
        g.drawText("PLAY NOTES INTO SCATTERED, OR DROP A .MID FILE HERE",
                   juce::Rectangle<float>(left, top, right - left, bottom - top), juce::Justification::centred, false);
    }

    // playhead
    if (audioProcessor.running.load() || (destroy && !liveTrail.empty())) {
        const float x = xFor(std::min(audioProcessor.playheadBeat.load(), L));
        g.setColour(juce::Colours::white.withAlpha(0.22f));
        g.fillRect(x - 3.0f, top - 4.0f, 6.0f, bottom - top + 4.0f);
        g.setColour(juce::Colours::white);
        g.fillRect(x - 0.75f, top - 4.0f, 1.5f, bottom - top + 4.0f);
    }

    g.setFont(LAF::monoFont(9.5f, true));
    g.setColour(LAF::dimText);
    juce::String info = juce::String(displayPattern->totalHits()) + " HITS   LOOP " + juce::String(shownLoop + 1);
    if (shownMutate > 0.f) info += "   EVOLVING";
    if (destroy) info = "DESTROY   " + info;
    g.drawText(info, f.toNearestInt().removeFromRight(300).withTrimmedRight(10).withHeight(20), juce::Justification::centredRight, false);
}

void ScatteredAudioProcessorEditor::resized() {
    uiScale = (float) getWidth() / (float) kBaseWidth;
    const float s = uiScale;
    auto area = getLocalBounds();

    // ---- header: presets on the right; sync / length / play / midi seed / tempo after the title
    auto header = area.removeFromTop((int) (kHeaderHeight * s));
    const int padY = (int) (20 * s);
    savePresetButton.setBounds(header.removeFromRight((int) (72 * s)).reduced((int) (3 * s), padY));
    nextPresetButton.setBounds(header.removeFromRight((int) (32 * s)).reduced((int) (2 * s), padY));
    presetBox.setBounds(header.removeFromRight((int) (210 * s)).reduced((int) (2 * s), padY));
    prevPresetButton.setBounds(header.removeFromRight((int) (32 * s)).reduced((int) (2 * s), padY));

    int x = (int) (300 * s);
    syncBox.box.setBounds(x, padY, (int) (112 * s), (int) (28 * s));              x += (int) (122 * s);
    barsBox.box.setBounds(x, padY, (int) (96 * s), (int) (28 * s));               x += (int) (110 * s);
    playToggle.button.setBounds(x, padY, (int) (86 * s), (int) (28 * s));         x += (int) (96 * s);
    midiSeedToggle.button.setBounds(x, padY, (int) (118 * s), (int) (28 * s));    x += (int) (128 * s);
    tempoKnob.label.setBounds(x, (int) (4 * s), (int) (110 * s), (int) (14 * s));
    tempoKnob.slider.setBounds(x, (int) (16 * s), (int) (110 * s), (int) (52 * s));
    tempoKnob.slider.setTextBoxStyle(juce::Slider::TextBoxRight, false, (int) (62 * s), (int) (16 * s));

    gridArea = juce::Rectangle<int>((int) (14 * s), (int) ((kHeaderHeight + 4) * s), (int) ((kBaseWidth - 28) * s), (int) (kGridHeight * s));
    area.removeFromTop((int) ((kGridHeight + 8) * s));

    // ---- generator row
    auto controls = area.removeFromTop((int) (kControlsHeight * s)).reduced((int) (14 * s), 0);
    auto rollCol = controls.removeFromLeft((int) (300 * s));
    const int rh = (int) (30 * s);
    auto rowTop = rollCol.removeFromTop(rh + 4);
    rollAll.setBounds(rowTop.removeFromLeft((int) (92 * s)).reduced(2));
    rollBeats.setBounds(rowTop.removeFromLeft((int) (100 * s)).reduced(2));
    rollSounds.setBounds(rowTop.reduced(2));
    rollCol.removeFromTop((int) (4 * s));
    auto seedRow = rollCol.removeFromTop((int) (28 * s));
    beatSeed.setBounds(seedRow.removeFromLeft((int) (150 * s)).reduced(2));
    soundSeed.setBounds(seedRow.reduced(2));
    // (seed captions are drawn by the tooltip text; the two boxes sit under their buttons)
    rollCol.removeFromTop((int) (4 * s));
    auto modeRow = rollCol.removeFromTop((int) (28 * s));
    modeBox.box.setBounds(modeRow.removeFromLeft((int) (104 * s)).reduced(2));
    loadMidiButton.setBounds(modeRow.removeFromLeft((int) (94 * s)).reduced(2));
    midiOutToggle.button.setBounds(modeRow.reduced(2));
    rollCol.removeFromTop((int) (2 * s));
    auto exportRow = rollCol.removeFromTop((int) (28 * s));
    exportButton.setBounds(exportRow.removeFromLeft((int) (198 * s)).reduced(2));
    exportLoops.setBounds(exportRow.reduced(2));
    auto fileRow = rollCol.removeFromTop((int) (20 * s));
    clearMidiButton.setBounds(fileRow.removeFromRight((int) (32 * s)).reduced(2));
    fileLabel.setBounds(fileRow);
    fileLabel.setFont(LAF::monoFont(10.5f * s, true));

    const int numKnobs = 6;
    const int cellW = controls.getWidth() / numKnobs;
    Knob* knobs[numKnobs] = { &density, &chaos, &mutate, &swing, &reverb, &master };
    for (int i = 0; i < numKnobs; ++i) {
        auto cell = controls.removeFromLeft(cellW);
        knobs[i]->label.setBounds(cell.removeFromTop((int) (16 * s)));
        knobs[i]->label.setFont(LAF::monoFont(11.0f * s, true));
        knobs[i]->slider.setBounds(cell);
        knobs[i]->slider.setTextBoxStyle(juce::Slider::TextBoxBelow, false, juce::jmin(cellW - 4, (int) (72 * s)), (int) (16 * s));
    }
    // In Destroy mode, Drop takes Density's place and the two chop menus take Chaos's.
    drop.label.setBounds(density.label.getBounds());
    drop.label.setFont(LAF::monoFont(11.0f * s, true));
    drop.slider.setBounds(density.slider.getBounds());
    drop.slider.setTextBoxStyle(juce::Slider::TextBoxBelow, false, juce::jmin(cellW - 4, (int) (72 * s)), (int) (16 * s));
    auto chopCell = chaos.label.getBounds().getUnion(chaos.slider.getBounds()).reduced((int) (16 * s), 0);
    for (auto pair : { std::make_pair(&spanLabel, &spanBox), std::make_pair(&gridLabel, &gridBox) }) {
        pair.first->setBounds(chopCell.removeFromTop((int) (18 * s)));
        pair.first->setFont(LAF::monoFont(11.0f * s, true));
        pair.second->box.setBounds(chopCell.removeFromTop((int) (28 * s)));
        chopCell.removeFromTop((int) (10 * s));
    }

    // ---- lane strips
    area.removeFromTop((int) (12 * s));
    auto strips = area.reduced((int) (14 * s), (int) (12 * s));
    const int colW = strips.getWidth() / scattered::kLanes;
    for (int i = 0; i < scattered::kLanes; ++i) {
        auto col = strips.removeFromLeft(colW).reduced((int) (8 * s), (int) (6 * s));
        laneName[i].setBounds(col.removeFromTop((int) (22 * s)));
        laneMute[i].button.setBounds(col.removeFromBottom((int) (22 * s)));
        laneVol[i].label.setBounds(col.removeFromTop((int) (14 * s)));
        laneVol[i].label.setFont(LAF::monoFont(9.5f * s, true));
        laneVol[i].slider.setBounds(col);
        laneVol[i].slider.setTextBoxStyle(juce::Slider::TextBoxBelow, false, juce::jmin(colW - 8, (int) (62 * s)), (int) (16 * s));
    }
}
