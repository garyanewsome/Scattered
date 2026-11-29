#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <vector>

//==============================================================================
// Factory and user presets. A preset is a list of {parameter id, real value};
// anything it does not mention resets to the default. Master level, sync mode,
// play state and tempo describe how the plugin is used, so presets never touch them.
//==============================================================================
namespace Presets
{
    struct Preset
    {
        const char* name;
        std::vector<std::pair<const char*, float>> values;
    };

    // bars: 0 = 1 bar, 1 = 2 bars, 2 = 4 bars, 3 = 8 bars.
    inline const std::vector<Preset>& factory()
    {
        static const std::vector<Preset> presets = {
            { "Init", {} },
            { "Gentle Shuffle",
              { { "density", 0.45f }, { "chaos", 0.15f }, { "bars", 1 }, { "mutate", 0.05f },
                { "pattern_seed", 101 }, { "kit_seed", 12 }, { "swing", 0.35f } } },
            { "Busy Street",
              { { "density", 0.8f }, { "chaos", 0.3f }, { "bars", 1 }, { "mutate", 0.1f },
                { "pattern_seed", 4242 }, { "kit_seed", 333 } } },
            { "Broken Machine",
              { { "density", 0.6f }, { "chaos", 0.8f }, { "bars", 1 }, { "mutate", 0.1f },
                { "pattern_seed", 9001 }, { "kit_seed", 55 } } },
            { "Tribal Circle",
              { { "density", 0.6f }, { "chaos", 0.55f }, { "bars", 2 }, { "mutate", 0.1f },
                { "pattern_seed", 777 }, { "kit_seed", 2468 } } },
            { "Glitch Rain",
              { { "density", 0.75f }, { "chaos", 0.95f }, { "bars", 0 }, { "mutate", 0.3f },
                { "pattern_seed", 31337 }, { "kit_seed", 8080 } } },
            { "Sparse & Strange",
              { { "density", 0.2f }, { "chaos", 0.7f }, { "bars", 2 }, { "mutate", 0.15f },
                { "pattern_seed", 606 }, { "kit_seed", 1999 } } },
            { "Wall of Percussion",
              { { "density", 1.0f }, { "chaos", 0.5f }, { "bars", 1 }, { "mutate", 0.2f },
                { "pattern_seed", 1212 }, { "kit_seed", 64 } } },
            { "Evolving",
              { { "density", 0.55f }, { "chaos", 0.4f }, { "bars", 0 }, { "mutate", 0.6f },
                { "pattern_seed", 2024 }, { "kit_seed", 7 } } },
        };
        return presets;
    }

    inline bool isUsageParam (const juce::String& id)
    {
        return id == "master" || id == "sync" || id == "play" || id == "tempo" || id == "midi_seed"
            || id == "mode" || id == "midi_out";
    }

    inline void applyValues (juce::AudioProcessor& proc, const std::vector<std::pair<juce::String, float>>& values)
    {
        for (auto* p : proc.getParameters())
        {
            auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (p);
            if (ranged == nullptr || isUsageParam (ranged->getParameterID()))
                continue;

            float target = ranged->getDefaultValue();
            for (const auto& kv : values)
                if (kv.first == ranged->getParameterID())
                    target = ranged->convertTo0to1 (kv.second);

            ranged->beginChangeGesture();
            ranged->setValueNotifyingHost (target);
            ranged->endChangeGesture();
        }
    }

    inline void applyFactory (juce::AudioProcessor& proc, int index)
    {
        const auto& list = factory();
        if (index < 0 || index >= (int) list.size())
            return;
        std::vector<std::pair<juce::String, float>> v;
        for (const auto& kv : list[(size_t) index].values)
            v.emplace_back (kv.first, kv.second);
        applyValues (proc, v);
    }

    inline juce::File userDirectory()
    {
        return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                   .getChildFile ("Scattered").getChildFile ("Presets");
    }

    inline juce::Array<juce::File> userPresetFiles()
    {
        juce::Array<juce::File> files;
        userDirectory().findChildFiles (files, juce::File::findFiles, false, "*.scatteredpreset");
        files.sort();
        return files;
    }

    inline bool saveUser (juce::AudioProcessor& proc, const juce::String& name)
    {
        auto dir = userDirectory();
        if (! dir.createDirectory().wasOk())
            return false;

        juce::XmlElement xml ("ScatteredPreset");
        xml.setAttribute ("name", name);
        for (auto* p : proc.getParameters())
            if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (p))
                if (! isUsageParam (ranged->getParameterID()))
                {
                    auto* e = xml.createNewChildElement ("PARAM");
                    e->setAttribute ("id", ranged->getParameterID());
                    e->setAttribute ("value", (double) ranged->convertFrom0to1 (ranged->getValue()));
                }

        return xml.writeTo (dir.getChildFile (juce::File::createLegalFileName (name) + ".scatteredpreset"));
    }

    inline bool loadUser (juce::AudioProcessor& proc, const juce::File& file)
    {
        auto xml = juce::XmlDocument::parse (file);
        if (xml == nullptr || ! xml->hasTagName ("ScatteredPreset"))
            return false;

        std::vector<std::pair<juce::String, float>> values;
        for (auto* e : xml->getChildWithTagNameIterator ("PARAM"))
            values.emplace_back (e->getStringAttribute ("id"), (float) e->getDoubleAttribute ("value"));
        applyValues (proc, values);
        return true;
    }
} // namespace Presets
