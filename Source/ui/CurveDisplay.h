#pragma once

#include "../plugin/PluginProcessor.h"
#include "EmpyreanLookAndFeel.h"
#include <juce_dsp/juce_dsp.h>

/** The main display: decay time and output EQ over frequency, on top of the live spectrum of the
    reverb. Both curves are edited in place with draggable points. */
class CurveDisplay : public juce::Component,
                     private juce::Timer
{
public:
    explicit CurveDisplay (EmpyreanProcessor&);
    ~CurveDisplay() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

private:
    using Curve = param::Curve;

    struct BandRef
    {
        Curve curve;
        int index;
        bool operator== (const BandRef&) const = default;
    };

    /** Controls for the selected band, shown at the bottom edge. */
    class BandStrip;

    void timerCallback() override;
    void updateSpectrum();
    void selectCurve (Curve);
    void select (std::optional<BandRef>);
    void addBand (juce::Point<float>);
    void removeBand (const BandRef&);
    void showBandMenu (const BandRef&);

    juce::RangedAudioParameter& parameter (const juce::String& id) const;
    const emp::EqBand& band (const BandRef&) const;
    std::optional<BandRef> bandAt (juce::Point<float>) const;
    juce::Point<float> positionOf (const BandRef&) const;

    bool showsResponse() const;
    double baseDecay (double frequency) const;
    double decayAt (double frequency) const;
    double outputAt (double frequency) const;

    float xForFrequency (double) const;
    double frequencyForX (float) const;
    float yForDecay (double seconds) const;
    double decayForY (float) const;
    float yForDecibels (double) const;
    double decibelsForY (float) const;

    void paintGrid (juce::Graphics&) const;
    void paintSpectrum (juce::Graphics&) const;
    void paintCurve (juce::Graphics&, Curve) const;
    void paintPoints (juce::Graphics&, Curve) const;
    void paintReadout (juce::Graphics&) const;

    static juce::Colour colourOf (Curve c) { return c == Curve::decayEq ? colours::decay : colours::output; }

    EmpyreanProcessor& processor;
    emp::EngineSettings settings;
    emp::ResponseShape responseShape;
    std::shared_ptr<const LoadedResponse> response;

    Curve activeCurve = Curve::decayEq;
    std::optional<BandRef> selected, hovered, dragged;
    juce::Point<float> dragOffset;
    std::optional<juce::Point<float>> cursor;

    juce::TextButton decayTab { "Decay time" }, outputTab { "Output EQ" };
    std::unique_ptr<BandStrip> strip;

    static constexpr int kFftOrder = 12, kFftSize = 1 << kFftOrder;
    juce::dsp::FFT fft { kFftOrder };
    juce::dsp::WindowingFunction<float> window { static_cast<std::size_t> (kFftSize), juce::dsp::WindowingFunction<float>::hann };
    std::vector<float> fftData;
    std::vector<float> spectrum;            // smoothed level in dB per column
    bool spectrumVisible = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (CurveDisplay)
};
