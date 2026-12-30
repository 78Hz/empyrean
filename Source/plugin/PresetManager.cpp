#include "PresetManager.h"
#include "PluginProcessor.h"

namespace
{
    using Values = std::vector<std::pair<juce::String, float>>;

    struct FactoryPreset
    {
        const char* category;
        const char* name;
        Values values;
    };

    enum Style { hall, room, chamber, plate, vintage };
    enum Shape { bell, lowShelf, highShelf, lowCut, highCut, notch };

    Values band (param::Curve curve, int number, Shape shape, float frequency, float gain, float q = 0.71f)
    {
        const auto ids = param::bandIds (curve, number - 1);
        return { { ids.enabled, 1.0f }, { ids.shape, static_cast<float> (shape) }, { ids.frequency, frequency }, { ids.gain, gain }, { ids.q, q } };
    }

    /** `gain` in octaves of decay time. */
    Values decayBand (int number, Shape shape, float frequency, float gain, float q = 0.71f)  { return band (param::Curve::decayEq, number, shape, frequency, gain, q); }
    Values eqBand (int number, Shape shape, float frequency, float gain = 0.0f, float q = 0.71f) { return band (param::Curve::outputEq, number, shape, frequency, gain, q); }

    Values operator+ (Values a, const Values& b)
    {
        a.insert (a.end(), b.begin(), b.end());
        return a;
    }

    Values core (Style style, float space, float decay, float distance, float character, float preDelay, float mix)
    {
        return { { param::style, static_cast<float> (style) }, { param::space, space }, { param::decay, decay }, { param::distance, distance },
                 { param::character, character }, { param::preDelay, preDelay }, { param::mix, mix } };
    }

    const std::vector<FactoryPreset>& factoryPresets()
    {
        static const std::vector<FactoryPreset> presets
        {
            { "Start", "Default", {} },

            { "Halls", "Concert Hall",       core (hall, 0.68f, 2.4f, 0.62f, 0.30f, 18.0f, 0.28f) + eqBand (1, lowCut, 45.0f) },
            { "Halls", "Dark Cathedral",     core (hall, 0.95f, 6.5f, 0.85f, 0.35f, 35.0f, 0.35f) + Values { { param::brightness, -0.45f } } + decayBand (1, lowShelf, 180.0f, 0.35f) + eqBand (1, lowCut, 60.0f) },
            { "Halls", "Clear Vocal Hall",   core (hall, 0.55f, 2.1f, 0.45f, 0.40f, 45.0f, 0.22f) + decayBand (1, lowShelf, 260.0f, -0.9f) + eqBand (1, lowCut, 140.0f) + eqBand (2, bell, 2800.0f, -2.5f, 0.8f) + Values { { param::duck, 5.0f } } },
            { "Halls", "Scoring Stage",      core (hall, 0.50f, 1.6f, 0.38f, 0.15f, 8.0f, 0.30f) + Values { { param::width, 1.15f } } },

            { "Rooms", "Live Room",          core (room, 0.45f, 0.65f, 0.40f, 0.15f, 0.0f, 0.25f) },
            { "Rooms", "Tight Drum Room",    core (room, 0.25f, 0.38f, 0.25f, 0.10f, 0.0f, 0.30f) + Values { { param::thickness, 0.35f } } + eqBand (1, lowCut, 90.0f) },
            { "Rooms", "Wooden Studio",      core (room, 0.35f, 0.5f, 0.30f, 0.10f, 2.0f, 0.22f) + decayBand (1, bell, 320.0f, 0.4f, 0.9f) + eqBand (1, highShelf, 6500.0f, -3.0f) },
            { "Rooms", "Tiled Bathroom",     core (room, 0.12f, 1.1f, 0.35f, 0.05f, 0.0f, 0.30f) + Values { { param::brightness, 0.7f } } + eqBand (1, lowCut, 220.0f) + eqBand (2, bell, 1900.0f, 3.0f, 0.9f) },

            { "Chambers", "Echo Chamber",    core (chamber, 0.50f, 1.5f, 0.60f, 0.30f, 12.0f, 0.28f) },
            { "Chambers", "Warm Chamber",    core (chamber, 0.42f, 1.2f, 0.55f, 0.35f, 20.0f, 0.28f) + Values { { param::thickness, 0.4f }, { param::brightness, -0.3f } } },

            { "Plates", "Bright Plate",      core (plate, 0.55f, 1.9f, 1.0f, 0.35f, 10.0f, 0.25f) + eqBand (1, lowCut, 160.0f) },
            { "Plates", "Vocal Plate",       core (plate, 0.60f, 2.3f, 1.0f, 0.45f, 32.0f, 0.22f) + decayBand (1, lowShelf, 300.0f, -0.6f) + eqBand (1, lowCut, 200.0f) + eqBand (2, highShelf, 9000.0f, -2.0f) + Values { { param::duck, 4.0f } } },
            { "Plates", "Snare Plate",       core (plate, 0.35f, 1.1f, 1.0f, 0.25f, 0.0f, 0.30f) + Values { { param::thickness, 0.5f } } + eqBand (1, lowCut, 250.0f) },

            { "Vintage", "Eighties Digital", core (vintage, 0.60f, 2.8f, 0.80f, 0.65f, 24.0f, 0.30f) },
            { "Vintage", "Gated Drums",      core (vintage, 0.45f, 2.6f, 0.75f, 0.30f, 0.0f, 0.45f) + Values { { param::thickness, 0.55f }, { param::gate, 1.0f }, { param::gateThreshold, -26.0f }, { param::gateHold, 220.0f }, { param::gateRelease, 25.0f } } },
            { "Vintage", "Chorused Space",   core (vintage, 0.80f, 4.5f, 0.90f, 1.0f, 30.0f, 0.35f) + Values { { param::width, 1.3f } } },

            { "Creative", "Octave Shimmer",  core (hall, 0.80f, 5.5f, 0.90f, 0.55f, 20.0f, 0.40f) + Values { { param::shimmer, 0.6f } } + eqBand (1, lowCut, 150.0f) },
            { "Creative", "Fifths Aurora",   core (hall, 0.90f, 8.0f, 1.0f, 0.70f, 0.0f, 0.45f) + Values { { param::shimmer, 0.5f }, { param::shimmerPitch, 7.0f }, { param::width, 1.4f } } + eqBand (1, lowCut, 200.0f) + eqBand (2, highCut, 9000.0f) },
            { "Creative", "Sub Resonance",   core (hall, 0.75f, 4.0f, 0.90f, 0.20f, 0.0f, 0.35f) + decayBand (1, lowShelf, 120.0f, 1.6f) + decayBand (2, highShelf, 900.0f, -1.6f) },
            { "Creative", "Air Only",        core (hall, 0.70f, 3.0f, 0.95f, 0.45f, 15.0f, 0.35f) + decayBand (1, lowShelf, 1200.0f, -2.0f) + decayBand (2, highShelf, 5000.0f, 1.2f) + eqBand (1, lowCut, 700.0f) },
            { "Creative", "Breathing Wash",  core (hall, 0.85f, 6.0f, 1.0f, 0.50f, 0.0f, 0.50f) + Values { { param::duck, 18.0f }, { param::duckRelease, 500.0f } } }
        };
        return presets;
    }
}

PresetManager::PresetManager (EmpyreanProcessor& p) : processor (p)
{
    refresh();
}

juce::File PresetManager::userFolder()
{
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("Empyrean").getChildFile ("Presets");
}

void PresetManager::refresh()
{
    list.clear();
    for (const auto& preset : factoryPresets())
        list.push_back ({ preset.name, preset.category, {} });

    auto files = userFolder().findChildFiles (juce::File::findFiles, true, juce::String ("*") + extension);
    files.sort();
    for (const auto& file : files)
        list.push_back ({ file.getFileNameWithoutExtension(), "User", file });
}

void PresetManager::load (int index)
{
    if (! juce::isPositiveAndBelow (index, static_cast<int> (list.size())))
        return;

    const auto entry = list[static_cast<std::size_t> (index)];

    if (entry.file != juce::File())
    {
        if (const auto xml = juce::parseXML (entry.file))
        {
            processor.applyState (juce::ValueTree::fromXml (*xml), mixLocked);
            processor.presetName = entry.name;
        }
        return;
    }

    // Factory presets describe their difference from the default. They leave the impulse response
    // and the settings around the sound (bypass, output level) alone.
    auto& undo = processor.getUndoManager();
    undo.beginNewTransaction ("Load preset");

    const auto& values = factoryPresets()[static_cast<std::size_t> (index)].values;
    for (auto* p : processor.AudioProcessor::getParameters())
    {
        auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (p);
        if (ranged == nullptr || ranged->paramID == param::bypass || ranged->paramID == param::output || ranged->paramID.startsWith ("ir")
            || (mixLocked && ranged->paramID == param::mix))
            continue;

        const auto match = std::find_if (values.begin(), values.end(), [ranged] (const auto& v) { return v.first == ranged->paramID; });
        const auto normalised = match != values.end() ? ranged->convertTo0to1 (match->second) : ranged->getDefaultValue();

        if (! juce::approximatelyEqual (normalised, ranged->getValue()))
        {
            ranged->beginChangeGesture();
            ranged->setValueNotifyingHost (normalised);
            ranged->endChangeGesture();
        }
    }

    processor.presetName = entry.name;
}

void PresetManager::step (int direction)
{
    const auto count = static_cast<int> (list.size());
    load ((juce::jmax (0, currentIndex()) + direction + count) % count);
}

bool PresetManager::save (const juce::File& file)
{
    const auto target = file.withFileExtension (extension);
    if (! target.getParentDirectory().createDirectory())
        return false;

    const auto previousName = std::exchange (processor.presetName, target.getFileNameWithoutExtension());
    const auto xml = processor.captureState().createXml();
    if (xml == nullptr || ! xml->writeTo (target))
    {
        processor.presetName = previousName;
        return false;
    }

    refresh();
    return true;
}

void PresetManager::remove (int index)
{
    if (juce::isPositiveAndBelow (index, static_cast<int> (list.size())))
        if (const auto& file = list[static_cast<std::size_t> (index)].file; file != juce::File())
        {
            file.moveToTrash();
            refresh();
        }
}

juce::String PresetManager::currentName() const
{
    return processor.presetName;
}

int PresetManager::currentIndex() const
{
    const auto match = std::find_if (list.begin(), list.end(), [this] (const Entry& e) { return e.name == processor.presetName; });
    return match != list.end() ? static_cast<int> (match - list.begin()) : -1;
}
