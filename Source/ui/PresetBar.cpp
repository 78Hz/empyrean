#include "PresetBar.h"

PresetBar::PresetBar (EmpyreanProcessor& p)
    : processor (p),
      bypass (p.getParameters(), param::bypass, "Bypass", "Hear the unprocessed input", colours::warning)
{
    const auto setUp = [this] (juce::TextButton& button, const juce::String& help, std::function<void()> action)
    {
        button.setTooltip (help);
        button.onClick = std::move (action);
        addAndMakeVisible (button);
    };

    setUp (previous, "Previous preset", [this] { processor.getPresets().step (-1); timerCallback(); });
    setUp (next, "Next preset", [this] { processor.getPresets().step (1); timerCallback(); });
    setUp (menu, "Choose, save or delete presets", [this] { showMenu(); });
    setUp (undo, "Undo the last change", [this] { processor.getUndoManager().undo(); });
    setUp (redo, "Redo", [this] { processor.getUndoManager().redo(); });
    setUp (compare, "Switch between two versions of your settings, A and B", [this] { processor.switchComparison(); timerCallback(); });
    setUp (copy, "Copy the current settings to the other version", [this] { processor.copyToOtherSlot(); });
    addAndMakeVisible (bypass);

    previous.setTitle ("Previous preset");
    next.setTitle ("Next preset");
    previous.setConnectedEdges (juce::Button::ConnectedOnRight);
    menu.setConnectedEdges (juce::Button::ConnectedOnLeft | juce::Button::ConnectedOnRight);
    next.setConnectedEdges (juce::Button::ConnectedOnLeft);
    menu.setColour (juce::TextButton::textColourOffId, colours::text);

    timerCallback();
    startTimerHz (8);
}

void PresetBar::timerCallback()
{
    menu.setButtonText (processor.getPresets().currentName());
    undo.setEnabled (processor.getUndoManager().canUndo());
    redo.setEnabled (processor.getUndoManager().canRedo());

    const auto slot = processor.isShowingSlotB() ? "Version B" : "Version A";
    if (compare.getButtonText() != slot)
    {
        compare.setButtonText (slot);
        copy.setButtonText (processor.isShowingSlotB() ? "Copy to A" : "Copy to B");
    }
}

void PresetBar::paint (juce::Graphics& g)
{
    // A star rising through an open orbit.
    const juce::Point<float> centre (27.0f, 25.0f);
    juce::Path orbit;
    orbit.addCentredArc (centre.x, centre.y, 11.0f, 11.0f, 0.0f, 0.95f, 5.75f, true);
    g.setGradientFill (juce::ColourGradient::vertical (colours::response, centre.y - 11.0f, colours::decay, centre.y + 11.0f));
    g.strokePath (orbit, { 2.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded });

    const auto star = [&g] (juce::Point<float> position, float radius)
    {
        juce::Path path;
        for (int i = 0; i < 4; ++i)
        {
            const auto angle = static_cast<float> (i) * juce::MathConstants<float>::halfPi;
            const auto tip = position.getPointOnCircumference (radius, angle), following = position.getPointOnCircumference (radius, angle + juce::MathConstants<float>::halfPi);
            if (i == 0)
                path.startNewSubPath (tip);
            path.quadraticTo (position, following);
        }
        path.closeSubPath();
        g.fillPath (path);
    };

    g.setColour (juce::Colours::white);
    star (centre, 7.5f);
    g.setColour (colours::output);
    star (centre.translated (8.6f, -8.6f), 4.0f);

    g.setColour (colours::text);
    g.setFont (EmpyreanLookAndFeel::font (19.0f, true));
    g.drawText ("Empyrean", getLocalBounds().withTrimmedLeft (48), juce::Justification::centredLeft);
}

void PresetBar::resized()
{
    auto area = getLocalBounds().reduced (12, 11);

    auto centre = area.withSizeKeepingCentre (300, area.getHeight());
    previous.setBounds (centre.removeFromLeft (30).withTrimmedRight (1));
    next.setBounds (centre.removeFromRight (30).withTrimmedLeft (1));
    menu.setBounds (centre);

    bypass.setBounds (area.removeFromRight (66));
    area.removeFromRight (14);
    copy.setBounds (area.removeFromRight (74));
    area.removeFromRight (4);
    compare.setBounds (area.removeFromRight (74));

    auto left = area.withLeft (centre.getX() - 30 - 14 - 116).withWidth (116);
    undo.setBounds (left.removeFromLeft (56));
    left.removeFromLeft (4);
    redo.setBounds (left);
}

void PresetBar::showMenu()
{
    auto& presets = processor.getPresets();
    presets.refresh();

    juce::PopupMenu popup, submenu;
    juce::String category;
    const auto current = presets.currentIndex();
    const auto flush = [&]
    {
        if (submenu.getNumItems() > 0)
            popup.addSubMenu (category, submenu);
        submenu.clear();
    };

    for (std::size_t i = 0; i < presets.entries().size(); ++i)
    {
        const auto& entry = presets.entries()[i];
        const auto index = static_cast<int> (i);
        const auto load = [this, index] { processor.getPresets().load (index); timerCallback(); };

        if (entry.category == "Start")
        {
            popup.addItem (entry.name, true, index == current, load);
            continue;
        }
        if (entry.category != category)
        {
            flush();
            category = entry.category;
        }
        submenu.addItem (entry.name, true, index == current, load);
    }
    flush();

    popup.addSeparator();
    popup.addItem ("Save as...", [this] { savePreset(); });
    if (current >= 0 && presets.entries()[static_cast<std::size_t> (current)].file != juce::File())
        popup.addItem ("Move \"" + presets.currentName() + "\" to the trash", [this, current] { processor.getPresets().remove (current); });
    popup.addItem ("Show preset folder", []
    {
        PresetManager::userFolder().createDirectory();
        PresetManager::userFolder().revealToUser();
    });
    popup.addSeparator();
    popup.addItem ("Keep mix when changing presets", true, presets.mixLocked, [this] { auto& p = processor.getPresets(); p.mixLocked = ! p.mixLocked; });

    popup.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (menu).withDeletionCheck (*this));
}

void PresetBar::savePreset()
{
    PresetManager::userFolder().createDirectory();
    chooser = std::make_unique<juce::FileChooser> ("Save preset", PresetManager::userFolder().getChildFile (processor.presetName), juce::String ("*") + PresetManager::extension);
    chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting,
                          [safe = juce::Component::SafePointer (this)] (const juce::FileChooser& result)
    {
        const auto file = result.getResult();
        if (safe == nullptr || file == juce::File())
            return;

        if (! safe->processor.getPresets().save (file))
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Preset not saved", "Could not write to " + file.getFullPathName());
        safe->timerCallback();
    });
}
