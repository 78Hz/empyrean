#include "CurveDisplay.h"

namespace
{
    constexpr double kLowestFrequency = 20.0, kHighestFrequency = 20000.0;
    constexpr double kShortestDecay = 0.08, kLongestDecay = 40.0;
    constexpr double kDecibelRange = 27.0;
    constexpr float kSpectrumFloor = -96.0f;
    constexpr float kColumnWidth = 3.0f;
    constexpr float kPointRadius = 6.5f;

    bool isCut (emp::FilterShape s) { return s == emp::FilterShape::lowCut || s == emp::FilterShape::highCut; }
}

//==============================================================================
class CurveDisplay::BandStrip : public juce::Component
{
public:
    BandStrip (EmpyreanProcessor& p, BandRef ref, std::function<void()> onRemove)
        : state (p.getParameters()), ids (param::bandIds (ref.curve, ref.index)),
          active (state, ids.enabled, "On", "Switch this band on or off", colourOf (ref.curve)),
          shape (state, ids.shape, "Shape of this band")
    {
        addAndMakeVisible (active);
        addAndMakeVisible (shape);

        for (auto* slider : { &frequency, &gain, &q })
        {
            slider->setSliderStyle (juce::Slider::LinearBar);
            slider->setMouseDragSensitivity (400);
            slider->setSliderSnapsToMousePosition (false);
            addAndMakeVisible (slider);
        }

        frequency.setTitle ("Frequency");
        gain.setTitle (ref.curve == Curve::decayEq ? "Decay time" : "Gain");
        q.setTitle ("Q");
        frequency.setTooltip ("Frequency. Drag sideways, or double-click to type");
        gain.setTooltip (ref.curve == Curve::decayEq ? "Decay time relative to the rest of the spectrum" : "Gain");
        q.setTooltip ("Q: higher is narrower. The mouse wheel over a point changes it too");
        attachments[0].emplace (state, ids.frequency, frequency);
        attachments[1].emplace (state, ids.gain, gain);
        attachments[2].emplace (state, ids.q, q);
        q.textFromValueFunction = [] (double v) { return "Q " + juce::String (v, 2); };
        q.updateText();

        remove.setTooltip ("Remove this band");
        remove.onClick = std::move (onRemove);
        addAndMakeVisible (remove);
    }

    void paint (juce::Graphics& g) override
    {
        g.setColour (colours::panel.withAlpha (0.94f));
        g.fillRoundedRectangle (getLocalBounds().toFloat(), 7.0f);
        g.setColour (colours::outline);
        g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (0.5f), 7.0f, 1.0f);
    }

    void resized() override
    {
        auto area = getLocalBounds().reduced (6, 5);
        const auto place = [&area] (juce::Component& c, int width)
        {
            c.setBounds (area.removeFromLeft (width));
            area.removeFromLeft (5);
        };
        place (active, 34);
        place (shape, 98);
        place (frequency, 78);
        place (gain, 72);
        place (q, 60);
        remove.setBounds (area);
    }

    static constexpr int kWidth = 450, kHeight = 34;

private:
    juce::AudioProcessorValueTreeState& state;
    param::BandIds ids;
    ParameterToggle active;
    ParameterChoice shape;
    juce::Slider frequency, gain, q;
    std::array<std::optional<juce::AudioProcessorValueTreeState::SliderAttachment>, 3> attachments;
    juce::TextButton remove { "Remove" };
};

//==============================================================================
CurveDisplay::CurveDisplay (EmpyreanProcessor& p)
    : processor (p), fftData (static_cast<std::size_t> (2 * kFftSize), 0.0f)
{
    setTitle ("Decay and EQ display");
    decayTab.setTooltip ("Edit how long each part of the spectrum rings");
    outputTab.setTooltip ("Edit the level of each part of the spectrum");
    decayTab.setColour (juce::TextButton::buttonOnColourId, colours::decay);
    outputTab.setColour (juce::TextButton::buttonOnColourId, colours::output);
    decayTab.setConnectedEdges (juce::Button::ConnectedOnRight);
    outputTab.setConnectedEdges (juce::Button::ConnectedOnLeft);
    decayTab.onClick = [this] { selectCurve (Curve::decayEq); };
    outputTab.onClick = [this] { selectCurve (Curve::outputEq); };
    addAndMakeVisible (decayTab);
    addAndMakeVisible (outputTab);

    settings = processor.getReader().engineSettings (processor.getTempo());
    responseShape = processor.getReader().responseShape();
    response = processor.getResponseLoader().getResponse();
    selectCurve (Curve::decayEq);
    startTimerHz (30);
}

CurveDisplay::~CurveDisplay() = default;

void CurveDisplay::resized()
{
    decayTab.setBounds (12, 10, 88, 24);
    outputTab.setBounds (101, 10, 88, 24);
    spectrum.assign (static_cast<std::size_t> (static_cast<float> (getWidth()) / kColumnWidth) + 2, kSpectrumFloor);
    if (strip != nullptr)
        strip->setBounds (getLocalBounds().removeFromBottom (BandStrip::kHeight + 26).withSizeKeepingCentre (BandStrip::kWidth, BandStrip::kHeight));
}

void CurveDisplay::selectCurve (Curve curve)
{
    activeCurve = curve;
    decayTab.setToggleState (curve == Curve::decayEq, juce::dontSendNotification);
    outputTab.setToggleState (curve == Curve::outputEq, juce::dontSendNotification);
    if (selected.has_value() && selected->curve != curve)
        select ({});
    repaint();
}

void CurveDisplay::select (std::optional<BandRef> ref)
{
    if (selected == ref && (strip != nullptr) == ref.has_value())
        return;

    selected = ref;
    strip.reset();
    if (ref.has_value())
    {
        if (activeCurve != ref->curve)
            selectCurve (ref->curve);

        strip = std::make_unique<BandStrip> (processor, *ref, [this, band = *ref]
        {
            // Removing destroys the strip, and with it the button that is calling.
            juce::MessageManager::callAsync ([safe = juce::Component::SafePointer (this), band] { if (safe != nullptr) safe->removeBand (band); });
        });
        addAndMakeVisible (*strip);
        resized();
    }
    repaint();
}

//==============================================================================
void CurveDisplay::timerCallback()
{
    const auto newSettings = processor.getReader().engineSettings (processor.getTempo());
    const auto newShape = processor.getReader().responseShape();
    auto newResponse = processor.getResponseLoader().getResponse();
    const auto changed = ! (newSettings == settings) || ! (newShape == responseShape) || newResponse != response;

    settings = newSettings;
    responseShape = newShape;
    response = std::move (newResponse);

    if (selected.has_value() && ! band (*selected).enabled && ! dragged.has_value() && strip != nullptr && ! strip->isMouseOver (true))
        select ({});

    const auto wasVisible = spectrumVisible;
    updateSpectrum();
    if (changed || spectrumVisible || wasVisible)
        repaint();
}

void CurveDisplay::updateSpectrum()
{
    const auto& meters = processor.getMeters();
    const auto end = meters.wetTapPosition.load (std::memory_order_acquire);
    auto peak = 0.0f;

    for (std::uint32_t n = 0; n < kFftSize; ++n)
    {
        const auto value = meters.wetTap[(end - kFftSize + n) % emp::EngineMeters::kTapSize].load (std::memory_order_relaxed);
        fftData[n] = value;
        peak = juce::jmax (peak, std::abs (value));
    }

    const auto isSilent = peak < 1.0e-6f;
    if (! isSilent)
    {
        std::fill (fftData.begin() + kFftSize, fftData.end(), 0.0f);
        window.multiplyWithWindowingTable (fftData.data(), static_cast<std::size_t> (kFftSize));
        fft.performFrequencyOnlyForwardTransform (fftData.data(), true);
    }

    const auto binWidth = processor.getSampleRate() > 0.0 ? processor.getSampleRate() / kFftSize : 48000.0 / kFftSize;
    spectrumVisible = false;

    for (std::size_t i = 0; i < spectrum.size(); ++i)
    {
        auto level = kSpectrumFloor;
        if (! isSilent)
        {
            const auto centre = frequencyForX (static_cast<float> (i) * kColumnWidth);
            const auto low = juce::jlimit (1, kFftSize / 2 - 1, static_cast<int> (centre * 0.96 / binWidth));
            const auto high = juce::jlimit (low, kFftSize / 2 - 1, static_cast<int> (std::ceil (centre * 1.04 / binWidth)));

            // Between the widely spaced bins of the bass, interpolate instead of drawing steps.
            const auto position = juce::jlimit (0.0, kFftSize / 2 - 1.0, centre / binWidth);
            const auto below = static_cast<std::size_t> (position);
            auto power = emp::lerp (fftData[below], fftData[below + 1], static_cast<float> (position - static_cast<double> (below)));
            for (int bin = low; high - low > 2 && bin <= high; ++bin)
                power = juce::jmax (power, fftData[static_cast<std::size_t> (bin)]);

            // Tilted by 3 dB per octave, so that pink-ish programme material looks level.
            level = juce::Decibels::gainToDecibels (power * 4.0f / kFftSize, -120.0f) + 3.0f * static_cast<float> (std::log2 (centre / 1000.0));
        }

        auto& value = spectrum[i];
        value += (level - value) * (level > value ? 0.6f : 0.14f);
        spectrumVisible = spectrumVisible || value > kSpectrumFloor + 1.0f;
    }
}

//==============================================================================
juce::RangedAudioParameter& CurveDisplay::parameter (const juce::String& id) const
{
    return *processor.getParameters().getParameter (id);
}

const emp::EqBand& CurveDisplay::band (const BandRef& ref) const
{
    return (ref.curve == Curve::decayEq ? settings.decayEq : settings.outputEq)[static_cast<std::size_t> (ref.index)];
}

bool CurveDisplay::showsResponse() const
{
    return settings.blend >= 1.0f && response != nullptr && response->analysis.valid;
}

double CurveDisplay::baseDecay (double frequency) const
{
    const auto brightness = std::exp2 (emp::brightnessOctaves (settings.brightness, frequency));
    if (! showsResponse())
        return settings.decaySeconds * brightness * std::exp2 (emp::styleDecayOctaves (settings.style, frequency));

    const auto stretch = static_cast<double> (responseShape.stretch);
    const auto position = juce::jlimit (0.0, emp::FrequencyGrid::points - 1.001,
                                        std::log2 (frequency * stretch / emp::FrequencyGrid::lowest) * emp::FrequencyGrid::pointsPerBand / emp::FrequencyGrid::octavesPerBand);
    const auto i = static_cast<std::size_t> (position);
    const auto& t = response->analysis.decaySeconds;
    return static_cast<double> (emp::lerp (t[i], t[i + 1], static_cast<float> (position - static_cast<double> (i)))) * stretch * responseShape.decay * brightness;
}

double CurveDisplay::decayAt (double frequency) const
{
    auto octaves = 0.0;
    for (const auto& b : settings.decayEq)
        octaves += emp::decayBandOctaves (b, frequency);
    return baseDecay (frequency) * std::exp2 (octaves);
}

double CurveDisplay::outputAt (double frequency) const
{
    auto sum = 0.0;
    for (const auto& b : settings.outputEq)
        sum += emp::eqBandDecibels (b, frequency);
    return sum;
}

float CurveDisplay::xForFrequency (double f) const
{
    return static_cast<float> (std::log (f / kLowestFrequency) / std::log (kHighestFrequency / kLowestFrequency) * getWidth());
}

double CurveDisplay::frequencyForX (float x) const
{
    return kLowestFrequency * std::pow (kHighestFrequency / kLowestFrequency, static_cast<double> (x) / juce::jmax (1, getWidth()));
}

float CurveDisplay::yForDecay (double seconds) const
{
    const auto t = std::log (seconds / kShortestDecay) / std::log (kLongestDecay / kShortestDecay);
    return static_cast<float> ((1.0 - t) * getHeight());
}

double CurveDisplay::decayForY (float y) const
{
    return kShortestDecay * std::pow (kLongestDecay / kShortestDecay, 1.0 - static_cast<double> (y) / getHeight());
}

float CurveDisplay::yForDecibels (double dB) const
{
    return static_cast<float> ((0.5 - 0.5 * dB / kDecibelRange) * getHeight());
}

double CurveDisplay::decibelsForY (float y) const
{
    return (0.5 - static_cast<double> (y) / getHeight()) * 2.0 * kDecibelRange;
}

juce::Point<float> CurveDisplay::positionOf (const BandRef& ref) const
{
    const auto& b = band (ref);
    const auto f = static_cast<double> (b.frequency);
    const auto hasGain = ! isCut (b.shape) && b.shape != emp::FilterShape::notch;
    const auto y = ref.curve == Curve::decayEq ? yForDecay (baseDecay (f) * std::exp2 (static_cast<double> (b.gain)))
                                             : yForDecibels (hasGain ? static_cast<double> (b.gain) : 0.0);
    return { xForFrequency (f), juce::jlimit (kPointRadius, static_cast<float> (getHeight()) - kPointRadius, y) };
}

std::optional<CurveDisplay::BandRef> CurveDisplay::bandAt (juce::Point<float> position) const
{
    std::optional<BandRef> nearest;
    auto best = 14.0f;

    // The curve being edited wins when points lie on top of each other.
    for (const auto curve : { activeCurve, activeCurve == Curve::decayEq ? Curve::outputEq : Curve::decayEq })
    {
        for (int i = 0; i < emp::kEqBands; ++i)
            if (const BandRef ref { curve, i }; band (ref).enabled)
                if (const auto distance = positionOf (ref).getDistanceFrom (position); distance < best)
                {
                    best = distance;
                    nearest = ref;
                }
        if (nearest.has_value())
            break;
    }
    return nearest;
}

//==============================================================================
void CurveDisplay::mouseMove (const juce::MouseEvent& e)
{
    cursor = e.position;
    hovered = bandAt (e.position);
    setMouseCursor (hovered.has_value() ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
    repaint();
}

void CurveDisplay::mouseExit (const juce::MouseEvent&)
{
    cursor.reset();
    hovered.reset();
    repaint();
}

void CurveDisplay::mouseDown (const juce::MouseEvent& e)
{
    const auto ref = bandAt (e.position);
    select (ref);

    if (! ref.has_value())
        return;

    if (e.mods.isPopupMenu())
    {
        showBandMenu (*ref);
        return;
    }

    dragged = ref;
    dragOffset = positionOf (*ref) - e.position;
    const auto ids = param::bandIds (ref->curve, ref->index);
    parameter (ids.frequency).beginChangeGesture();
    parameter (ids.gain).beginChangeGesture();
}

void CurveDisplay::mouseDrag (const juce::MouseEvent& e)
{
    cursor = e.position;
    if (! dragged.has_value())
        return;

    // With shift, a drag moves the point a tenth of the way, for fine adjustment.
    const auto scale = e.mods.isShiftDown() ? 0.1f : 1.0f;
    const auto start = e.mouseDownPosition + dragOffset;
    const auto target = start + (e.position - e.mouseDownPosition) * scale;

    const auto ids = param::bandIds (dragged->curve, dragged->index);
    const auto frequency = juce::jlimit (kLowestFrequency, kHighestFrequency, frequencyForX (target.x));
    const auto gain = dragged->curve == Curve::decayEq ? std::log2 (decayForY (target.y) / baseDecay (frequency)) : decibelsForY (target.y);

    const auto set = [this] (const juce::String& id, double value)
    {
        auto& p = parameter (id);
        p.setValueNotifyingHost (p.convertTo0to1 (static_cast<float> (value)));
    };
    set (ids.frequency, frequency);
    if (! isCut (band (*dragged).shape))
        set (ids.gain, gain);

    settings = processor.getReader().engineSettings (processor.getTempo());
    repaint();
}

void CurveDisplay::mouseUp (const juce::MouseEvent&)
{
    if (! dragged.has_value())
        return;

    const auto ids = param::bandIds (dragged->curve, dragged->index);
    parameter (ids.frequency).endChangeGesture();
    parameter (ids.gain).endChangeGesture();
    dragged.reset();
}

void CurveDisplay::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (const auto ref = bandAt (e.position))
        processor.setParameterValue (param::bandIds (ref->curve, ref->index).gain, 0.0f);
    else
        addBand (e.position);
}

void CurveDisplay::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    const auto ref = bandAt (e.position);
    const auto target = ref.has_value() ? ref : selected;
    if (! target.has_value())
        return;

    const auto delta = (std::abs (wheel.deltaY) > std::abs (wheel.deltaX) ? wheel.deltaY : wheel.deltaX) * (wheel.isReversed ? -1.0f : 1.0f);
    auto& q = parameter (param::bandIds (target->curve, target->index).q);
    q.beginChangeGesture();
    q.setValueNotifyingHost (juce::jlimit (0.0f, 1.0f, q.getValue() + 0.2f * delta));
    q.endChangeGesture();
}

void CurveDisplay::addBand (juce::Point<float> position)
{
    const auto& bands = activeCurve == Curve::decayEq ? settings.decayEq : settings.outputEq;
    const auto free = std::find_if (bands.begin(), bands.end(), [] (const auto& b) { return ! b.enabled; });
    if (free == bands.end())
        return;

    const BandRef ref { activeCurve, static_cast<int> (free - bands.begin()) };
    const auto ids = param::bandIds (ref.curve, ref.index);
    const auto frequency = frequencyForX (position.x);
    const auto gain = activeCurve == Curve::decayEq ? std::log2 (decayForY (position.y) / baseDecay (frequency)) : decibelsForY (position.y);

    // Points near the edges are most likely meant as shelves.
    const auto shape = frequency < 90.0 ? emp::FilterShape::lowShelf : (frequency > 9000.0 ? emp::FilterShape::highShelf : emp::FilterShape::bell);

    processor.getUndoManager().beginNewTransaction ("Add band");
    processor.setParameterValue (ids.shape, static_cast<float> (shape));
    processor.setParameterValue (ids.frequency, static_cast<float> (frequency));
    processor.setParameterValue (ids.gain, static_cast<float> (gain));
    processor.setParameterValue (ids.q, shape == emp::FilterShape::bell ? 1.0f : 0.71f);
    processor.setParameterValue (ids.enabled, 1.0f);

    settings = processor.getReader().engineSettings (processor.getTempo());
    select (ref);
}

void CurveDisplay::removeBand (const BandRef& ref)
{
    processor.setParameterValue (param::bandIds (ref.curve, ref.index).enabled, 0.0f);
    select ({});
}

void CurveDisplay::showBandMenu (const BandRef& ref)
{
    const auto ids = param::bandIds (ref.curve, ref.index);
    const auto* choice = dynamic_cast<juce::AudioParameterChoice*> (&parameter (ids.shape));
    juce::PopupMenu menu;
    for (int i = 0; i < choice->choices.size(); ++i)
        menu.addItem (choice->choices[i], true, choice->getIndex() == i, [this, ids, i] { processor.setParameterValue (ids.shape, static_cast<float> (i)); });
    menu.addSeparator();
    menu.addItem ("Reset gain", [this, ids] { processor.setParameterValue (ids.gain, 0.0f); });
    menu.addItem ("Remove", [this, ref] { removeBand (ref); });
    menu.showMenuAsync (juce::PopupMenu::Options().withDeletionCheck (*this).withMousePosition());
}

//==============================================================================
void CurveDisplay::paint (juce::Graphics& g)
{
    juce::Path clip;
    clip.addRoundedRectangle (getLocalBounds().toFloat(), 8.0f);
    g.reduceClipRegion (clip);
    g.fillAll (juce::Colour (0xff0c1015));

    paintSpectrum (g);
    paintGrid (g);

    const auto background = activeCurve == Curve::decayEq ? Curve::outputEq : Curve::decayEq;
    paintCurve (g, background);
    paintPoints (g, background);
    paintCurve (g, activeCurve);
    paintPoints (g, activeCurve);
    paintReadout (g);
}

void CurveDisplay::paintGrid (juce::Graphics& g) const
{
    const auto width = static_cast<float> (getWidth()), height = static_cast<float> (getHeight());
    g.setFont (EmpyreanLookAndFeel::font (11.0f));

    for (const auto f : { 30.0, 40.0, 50.0, 100.0, 200.0, 300.0, 400.0, 500.0, 1000.0, 2000.0, 3000.0, 4000.0, 5000.0, 10000.0 })
    {
        const auto x = xForFrequency (f);
        const auto isMajor = f == 100.0 || f == 1000.0 || f == 10000.0;
        g.setColour (colours::outline.withAlpha (isMajor ? 0.8f : 0.35f));
        g.drawVerticalLine (juce::roundToInt (x), 0.0f, height);
    }

    g.setColour (colours::dimText);
    for (const auto f : { 50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0 })
        g.drawText (f < 1000.0 ? juce::String (juce::roundToInt (f)) : juce::String (juce::roundToInt (f / 1000.0)) + "k",
                    juce::Rectangle<float> (40.0f, 14.0f).withCentre ({ xForFrequency (f), height - 10.0f }), juce::Justification::centred);

    for (const auto t : { 0.2, 0.5, 1.0, 2.0, 5.0, 10.0 })
    {
        const auto y = yForDecay (t);
        g.setColour (colours::outline.withAlpha (activeCurve == Curve::decayEq ? 0.5f : 0.0f));
        g.drawHorizontalLine (juce::roundToInt (y), 0.0f, width);
        g.setColour (colours::decay.withAlpha (activeCurve == Curve::decayEq ? 0.75f : 0.35f));
        g.drawText (juce::String (t, t < 1.0 ? 1 : 0) + " s", juce::Rectangle<float> (12.0f, y - 7.0f, 40.0f, 14.0f), juce::Justification::centredLeft);
    }

    for (const auto dB : { -18, -12, -6, 0, 6, 12, 18 })
    {
        const auto y = yForDecibels (dB);
        g.setColour (colours::outline.withAlpha (activeCurve == Curve::outputEq ? 0.5f : 0.0f));
        g.drawHorizontalLine (juce::roundToInt (y), 0.0f, width);
        g.setColour (colours::output.withAlpha (activeCurve == Curve::outputEq ? 0.75f : 0.35f));
        g.drawText ((dB > 0 ? "+" : "") + juce::String (dB), juce::Rectangle<float> (width - 42.0f, y - 7.0f, 30.0f, 14.0f), juce::Justification::centredRight);
    }
}

void CurveDisplay::paintSpectrum (juce::Graphics& g) const
{
    if (! spectrumVisible)
        return;

    const auto height = static_cast<float> (getHeight());
    juce::Path path;
    path.startNewSubPath (0.0f, height);
    for (std::size_t i = 0; i < spectrum.size(); ++i)
        path.lineTo (static_cast<float> (i) * kColumnWidth, height * juce::jmap (juce::jlimit (kSpectrumFloor, 0.0f, spectrum[i]), kSpectrumFloor, 0.0f, 1.0f, 0.06f));
    path.lineTo (static_cast<float> (getWidth()), height);
    path.closeSubPath();

    g.setGradientFill (juce::ColourGradient::vertical (juce::Colour (0xff4d6278).withAlpha (0.75f), 0.0f, juce::Colour (0xff1c2530).withAlpha (0.5f), height));
    g.fillPath (path);
}

void CurveDisplay::paintCurve (juce::Graphics& g, Curve curve) const
{
    juce::Path path;
    for (float x = 0.0f; x <= static_cast<float> (getWidth()) + 2.0f; x += 2.0f)
    {
        const auto f = frequencyForX (x);
        const auto y = curve == Curve::decayEq ? yForDecay (decayAt (f)) : yForDecibels (juce::jmax (-60.0, outputAt (f)));
        x == 0.0f ? path.startNewSubPath (x, y) : path.lineTo (x, y);
    }

    const auto isActive = curve == activeCurve;
    const auto colour = colourOf (curve);

    if (isActive)
    {
        auto fill = path;
        const auto base = curve == Curve::decayEq ? static_cast<float> (getHeight()) : yForDecibels (0.0);
        fill.lineTo (static_cast<float> (getWidth()) + 2.0f, base);
        fill.lineTo (0.0f, base);
        fill.closeSubPath();
        g.setColour (colour.withAlpha (curve == Curve::decayEq ? 0.07f : 0.12f));
        g.fillPath (fill);
    }

    g.setColour (colour.withAlpha (isActive ? 1.0f : 0.45f));
    g.strokePath (path, juce::PathStrokeType (isActive ? 2.2f : 1.4f, juce::PathStrokeType::curved));
}

void CurveDisplay::paintPoints (juce::Graphics& g, Curve curve) const
{
    for (int i = 0; i < emp::kEqBands; ++i)
    {
        const BandRef ref { curve, i };
        if (! band (ref).enabled)
            continue;

        const auto isSelected = selected == ref, isHovered = hovered == ref || dragged == ref;
        const auto radius = kPointRadius * (isHovered ? 1.2f : 1.0f);
        const auto circle = juce::Rectangle<float> (2.0f * radius, 2.0f * radius).withCentre (positionOf (ref));
        const auto colour = colourOf (curve).withAlpha (curve == activeCurve || isSelected || isHovered ? 1.0f : 0.6f);

        g.setColour (isSelected ? juce::Colours::white : colours::background);
        g.fillEllipse (circle.expanded (2.0f));
        g.setColour (colour);
        g.fillEllipse (circle);
    }
}

void CurveDisplay::paintReadout (juce::Graphics& g) const
{
    g.setFont (EmpyreanLookAndFeel::font (12.5f));
    const auto area = getLocalBounds().toFloat().reduced (12.0f, 10.0f).removeFromTop (24.0f).withTrimmedLeft (200.0f).withTrimmedRight (36.0f);

    if (! cursor.has_value())
    {
        const auto isEmpty = std::none_of (settings.decayEq.begin(), settings.decayEq.end(), [] (const auto& b) { return b.enabled; })
                          && std::none_of (settings.outputEq.begin(), settings.outputEq.end(), [] (const auto& b) { return b.enabled; });
        g.setColour (colours::dimText);
        if (isEmpty)
            g.drawText ("Double-click the display to add a point", area, juce::Justification::centredLeft);
        else if (showsResponse())
            g.drawText ("Decay of the impulse response", area, juce::Justification::centredLeft);
        return;
    }

    const auto f = hovered.has_value() ? static_cast<double> (band (*hovered).frequency) : frequencyForX (cursor->x);
    const auto dB = outputAt (f);

    juce::AttributedString text;
    text.setJustification (juce::Justification::centredLeft);
    const auto font = EmpyreanLookAndFeel::font (12.5f);
    text.append (param::formatFrequency (static_cast<float> (f)) + "    ", font, colours::text);
    text.append (param::formatSeconds (static_cast<float> (decayAt (f))) + "    ", font, colours::decay);
    text.append ((dB > 0.0 ? "+" : "") + juce::String (juce::jmax (-99.0, dB), 1) + " dB", font, colours::output);
    text.draw (g, area);
}
