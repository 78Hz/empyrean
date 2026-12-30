#include "Parameters.h"

namespace param
{

namespace
{
    using Range = juce::NormalisableRange<float>;
    using Attributes = juce::AudioParameterFloatAttributes;

    constexpr int kVersion = 1;

    Range logRange (float low, float high)
    {
        return { low, high,
                 [] (float a, float b, float t) { return a * std::pow (b / a, t); },
                 [] (float a, float b, float v) { return std::log (v / a) / std::log (b / a); },
                 [] (float a, float b, float v) { return juce::jlimit (a, b, v); } };
    }

    Range centredRange (float low, float high, float centre)
    {
        Range range (low, high);
        range.setSkewForCentre (centre);
        return range;
    }

    Attributes percent (float scale = 100.0f)
    {
        return Attributes().withLabel ("%")
                           .withStringFromValueFunction ([scale] (float v, int) { return juce::String (juce::roundToInt (v * scale)) + " %"; })
                           .withValueFromStringFunction ([scale] (const juce::String& s) { return s.getFloatValue() / scale; });
    }

    Attributes decibels()
    {
        return Attributes().withLabel ("dB")
                           .withStringFromValueFunction ([] (float v, int) { return juce::String (v, 1) + " dB"; })
                           .withValueFromStringFunction ([] (const juce::String& s) { return s.getFloatValue(); });
    }

    Attributes milliseconds()
    {
        return Attributes().withLabel ("ms")
                           .withStringFromValueFunction ([] (float v, int) { return juce::String (v, v < 10.0f ? 1 : 0) + " ms"; })
                           .withValueFromStringFunction ([] (const juce::String& s)
                           {
                               const auto isSeconds = s.trim().endsWithIgnoreCase ("s") && ! s.trim().endsWithIgnoreCase ("ms");
                               return s.getFloatValue() * (isSeconds ? 1000.0f : 1.0f);
                           });
    }

    Attributes seconds()
    {
        return Attributes().withLabel ("s")
                           .withStringFromValueFunction ([] (float v, int) { return formatSeconds (v); })
                           .withValueFromStringFunction ([] (const juce::String& s) { return s.getFloatValue() * (s.containsIgnoreCase ("ms") ? 0.001f : 1.0f); });
    }

    Attributes frequency()
    {
        return Attributes().withLabel ("Hz")
                           .withStringFromValueFunction ([] (float v, int) { return formatFrequency (v); })
                           .withValueFromStringFunction ([] (const juce::String& s) { return s.getFloatValue() * (s.containsIgnoreCase ("k") ? 1000.0f : 1.0f); });
    }

    /** Decay EQ gains are stored in octaves and shown as a percentage of the decay time. */
    Attributes decayFactor()
    {
        return Attributes().withLabel ("%")
                           .withStringFromValueFunction ([] (float v, int) { return juce::String (juce::roundToInt (100.0f * std::exp2 (v))) + " %"; })
                           .withValueFromStringFunction ([] (const juce::String& s) { return std::log2 (juce::jmax (1.0f, s.getFloatValue()) / 100.0f); });
    }

    const juce::StringArray& syncChoices()
    {
        static const juce::StringArray choices { "Off", "1/64", "1/32", "1/16", "1/8", "1/4", "1/2", "1/1",
                                                 "1/16T", "1/8T", "1/4T", "1/16D", "1/8D", "1/4D" };
        return choices;
    }

    struct LayoutBuilder
    {
        juce::AudioProcessorValueTreeState::ParameterLayout layout;

        static juce::ParameterID id (const juce::String& name) { return { name, kVersion }; }

        void number (const juce::String& name, const juce::String& title, Range range, float initial, const Attributes& attributes)
        {
            layout.add (std::make_unique<juce::AudioParameterFloat> (id (name), title, std::move (range), initial, attributes));
        }

        void choice (const juce::String& name, const juce::String& title, const juce::StringArray& options, int initial)
        {
            layout.add (std::make_unique<juce::AudioParameterChoice> (id (name), title, options, initial));
        }

        void toggle (const juce::String& name, const juce::String& title, bool initial)
        {
            layout.add (std::make_unique<juce::AudioParameterBool> (id (name), title, initial));
        }
    };
}

juce::String formatSeconds (float s)
{
    return s < 1.0f ? juce::String (juce::roundToInt (s * 1000.0f)) + " ms" : juce::String (s, s < 10.0f ? 2 : 1) + " s";
}

juce::String formatFrequency (float hz)
{
    return hz < 1000.0f ? juce::String (juce::roundToInt (hz)) + " Hz" : juce::String (hz * 0.001f, hz < 10000.0f ? 2 : 1) + " kHz";
}

double syncQuarterNotes (int choice)
{
    static constexpr std::array lengths { 0.0, 1.0 / 16, 1.0 / 8, 1.0 / 4, 1.0 / 2, 1.0, 2.0, 4.0,
                                          1.0 / 6, 1.0 / 3, 2.0 / 3, 3.0 / 8, 3.0 / 4, 3.0 / 2 };
    return lengths[static_cast<std::size_t> (juce::jlimit (0, static_cast<int> (lengths.size()) - 1, choice))];
}

BandIds bandIds (Curve curve, int band)
{
    const auto prefix = (curve == Curve::decayEq ? "decayEq" : "outputEq") + juce::String (band + 1);
    return { prefix + "On", prefix + "Shape", prefix + "Freq", prefix + "Gain", prefix + "Q" };
}

juce::AudioProcessorValueTreeState::ParameterLayout createLayout()
{
    LayoutBuilder b;
    const Range unit (0.0f, 1.0f);

    b.number (blend,        "Engine Blend",      unit, 0.0f, percent());
    b.choice (routing,      "Routing",           { "Parallel", "IR into Algorithm" }, 0);

    b.choice (style,        "Style",             { "Hall", "Room", "Chamber", "Plate", "Vintage" }, 0);
    b.number (space,        "Space",             unit, 0.5f, percent());
    b.number (decay,        "Decay Time",        logRange (0.1f, 30.0f), 2.2f, seconds());
    b.number (brightness,   "Brightness",        { -1.0f, 1.0f }, 0.0f, percent());
    b.number (distance,     "Distance",          unit, 0.5f, percent());
    b.number (character,    "Character",         unit, 0.35f, percent());
    b.number (thickness,    "Thickness",         unit, 0.0f, percent());
    b.number (shimmer,      "Shimmer",           unit, 0.0f, percent());
    b.number (shimmerPitch, "Shimmer Pitch",     { -24.0f, 24.0f, 1.0f }, 12.0f,
              Attributes().withLabel ("st").withStringFromValueFunction ([] (float v, int) { return (v > 0.0f ? "+" : "") + juce::String (juce::roundToInt (v)) + " st"; }));
    b.toggle (freeze,       "Freeze",            false);

    b.number (preDelay,     "Pre-delay",         centredRange (0.0f, 500.0f, 60.0f), 10.0f, milliseconds());
    b.choice (preDelaySync, "Pre-delay Sync",    syncChoices(), 0);
    b.number (width,        "Stereo Width",      { 0.0f, 2.0f }, 1.0f, percent());
    b.number (mix,          "Mix",               unit, 0.3f, percent());
    b.number (output,       "Output Level",      { -24.0f, 12.0f }, 0.0f, decibels());
    b.toggle (bypass,       "Bypass",            false);

    b.number (duck,         "Ducking",           { 0.0f, 24.0f }, 0.0f, decibels());
    b.number (duckRelease,  "Ducking Release",   logRange (20.0f, 2000.0f), 250.0f, milliseconds());
    b.toggle (gate,         "Gate",              false);
    b.number (gateThreshold, "Gate Threshold",   { -60.0f, 0.0f }, -30.0f, decibels());
    b.number (gateHold,     "Gate Hold",         logRange (10.0f, 2000.0f), 200.0f, milliseconds());
    b.choice (gateHoldSync, "Gate Hold Sync",    syncChoices(), 0);
    b.number (gateRelease,  "Gate Release",      logRange (5.0f, 1000.0f), 60.0f, milliseconds());

    b.number (irGain,       "IR Level",          { -24.0f, 12.0f }, 0.0f, decibels());
    b.number (irStart,      "IR Start",          unit, 0.0f, percent());
    b.number (irEnd,        "IR End",            unit, 1.0f, percent());
    b.number (irStretch,    "IR Size",           logRange (0.5f, 2.0f), 1.0f, percent());
    b.number (irDecay,      "IR Decay",          logRange (0.1f, 4.0f), 1.0f, percent());
    b.number (irAttack,     "IR Attack",         centredRange (0.0f, 1000.0f, 120.0f), 0.0f, milliseconds());
    b.toggle (irReverse,    "IR Reverse",        false);

    static constexpr std::array defaultFrequencies { 80.0f, 250.0f, 700.0f, 2000.0f, 5000.0f, 10000.0f };

    for (const auto curve : { Curve::decayEq, Curve::outputEq })
        for (int i = 0; i < emp::kEqBands; ++i)
        {
            const auto ids = bandIds (curve, i);
            const auto title = juce::String (curve == Curve::decayEq ? "Decay EQ " : "Output EQ ") + juce::String (i + 1) + " ";

            b.toggle (ids.enabled, title + "Active", false);
            b.choice (ids.shape, title + "Shape",
                      curve == Curve::decayEq ? juce::StringArray { "Bell", "Low Shelf", "High Shelf" }
                                            : juce::StringArray { "Bell", "Low Shelf", "High Shelf", "Low Cut", "High Cut", "Notch" }, 0);
            b.number (ids.frequency, title + "Frequency", logRange (20.0f, 20000.0f), defaultFrequencies[static_cast<std::size_t> (i)], frequency());
            if (curve == Curve::decayEq)
                b.number (ids.gain, title + "Decay", { -2.0f, 2.0f }, 0.0f, decayFactor());
            else
                b.number (ids.gain, title + "Gain", { -24.0f, 24.0f }, 0.0f, decibels());
            b.number (ids.q, title + "Q", logRange (0.2f, 8.0f), 0.71f,
                      Attributes().withStringFromValueFunction ([] (float v, int) { return juce::String (v, 2); }));
        }

    return std::move (b.layout);
}

} // namespace param

//==============================================================================
ParameterReader::ParameterReader (juce::AudioProcessorValueTreeState& state)
{
    const auto get = [&state] (const juce::String& id)
    {
        const auto* value = state.getRawParameterValue (id);
        jassert (value != nullptr);
        return value;
    };

    const std::pair<Value*, const char*> scalars[]
    {
        { &blend, param::blend }, { &routing, param::routing }, { &style, param::style }, { &space, param::space }, { &decay, param::decay },
        { &brightness, param::brightness }, { &distance, param::distance }, { &character, param::character }, { &thickness, param::thickness },
        { &shimmer, param::shimmer }, { &shimmerPitch, param::shimmerPitch }, { &freeze, param::freeze }, { &preDelay, param::preDelay },
        { &preDelaySync, param::preDelaySync }, { &width, param::width }, { &mix, param::mix }, { &output, param::output }, { &bypass, param::bypass },
        { &duck, param::duck }, { &duckRelease, param::duckRelease }, { &gate, param::gate }, { &gateThreshold, param::gateThreshold },
        { &gateHold, param::gateHold }, { &gateHoldSync, param::gateHoldSync }, { &gateRelease, param::gateRelease }, { &irGain, param::irGain },
        { &irStart, param::irStart }, { &irEnd, param::irEnd }, { &irStretch, param::irStretch }, { &irDecay, param::irDecay },
        { &irAttack, param::irAttack }, { &irReverse, param::irReverse }
    };

    for (const auto& [member, id] : scalars)
        *member = get (id);

    for (int i = 0; i < emp::kEqBands; ++i)
        for (const auto curve : { param::Curve::decayEq, param::Curve::outputEq })
        {
            const auto ids = param::bandIds (curve, i);
            auto& band = (curve == param::Curve::decayEq ? decayEq : outputEq)[static_cast<std::size_t> (i)];
            band = { get (ids.enabled), get (ids.shape), get (ids.frequency), get (ids.gain), get (ids.q) };
        }
}

emp::EqBands ParameterReader::read (const Bands& bands)
{
    emp::EqBands result;
    for (std::size_t i = 0; i < bands.size(); ++i)
        result[i] = { bands[i].enabled->load() > 0.5f, static_cast<emp::FilterShape> (juce::roundToInt (bands[i].shape->load())),
                      bands[i].frequency->load(), bands[i].gain->load(), bands[i].q->load() };
    return result;
}

emp::EngineSettings ParameterReader::engineSettings (double beatsPerMinute) const
{
    const auto isOn = [] (Value v) { return v->load() > 0.5f; };
    const auto synced = [beatsPerMinute] (Value choice, Value ms)
    {
        const auto quarters = param::syncQuarterNotes (juce::roundToInt (choice->load()));
        return quarters > 0.0 ? static_cast<float> (quarters * 60000.0 / beatsPerMinute) : ms->load();
    };

    emp::EngineSettings s;
    s.blend = blend->load();
    s.routing = isOn (routing) ? emp::Routing::serial : emp::Routing::parallel;
    s.style = static_cast<emp::ReverbStyle> (juce::roundToInt (style->load()));
    s.space = space->load();
    s.decaySeconds = decay->load();
    s.brightness = brightness->load();
    s.distance = distance->load();
    s.character = character->load();
    s.thickness = thickness->load();
    s.shimmer = shimmer->load();
    s.shimmerSemitones = shimmerPitch->load();
    s.freeze = isOn (freeze);
    s.preDelayMs = synced (preDelaySync, preDelay);
    s.width = width->load();
    s.decayEq = read (decayEq);
    s.outputEq = read (outputEq);
    s.dynamics.duckDecibels = duck->load();
    s.dynamics.duckReleaseMs = duckRelease->load();
    s.dynamics.gateEnabled = isOn (gate);
    s.dynamics.gateThreshold = gateThreshold->load();
    s.dynamics.gateHoldMs = synced (gateHoldSync, gateHold);
    s.dynamics.gateReleaseMs = gateRelease->load();
    s.irGain = emp::decibelsToGain (irGain->load());
    s.mix = mix->load();
    s.outputGain = emp::decibelsToGain (output->load());
    s.bypass = isOn (bypass);
    return s;
}

emp::ResponseShape ParameterReader::responseShape() const
{
    emp::ResponseShape s;
    s.start = irStart->load();
    s.end = irEnd->load();
    s.stretch = irStretch->load();
    s.decay = irDecay->load();
    s.attackMs = irAttack->load();
    s.reverse = irReverse->load() > 0.5f;
    s.decayEq = read (decayEq);
    s.brightness = brightness->load();
    return s;
}
