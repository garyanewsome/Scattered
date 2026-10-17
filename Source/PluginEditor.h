#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "PluginProcessor.h"

// Temporary stub: replaced by the real editor.
class ScatterAudioProcessorEditor : public juce::AudioProcessorEditor {
public:
    explicit ScatterAudioProcessorEditor(ScatterAudioProcessor& p) : AudioProcessorEditor(&p) { setSize(400, 200); }
    void paint(juce::Graphics& g) override { g.fillAll(juce::Colours::black); g.setColour(juce::Colours::white); g.drawText("Scatter", getLocalBounds(), juce::Justification::centred); }
};
