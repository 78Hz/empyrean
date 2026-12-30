#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

class EmpyreanProcessor;

/** Factory presets, which are built in, and user presets, which are files in the user's folder. */
class PresetManager
{
public:
    explicit PresetManager (EmpyreanProcessor&);

    struct Entry
    {
        juce::String name, category;
        juce::File file;            // empty for factory presets
    };

    /** Factory presets first, then the user's, in the order of the menu. */
    const std::vector<Entry>& entries() const noexcept { return list; }
    void refresh();

    void load (int index);
    void step (int direction);
    bool save (const juce::File&);
    void remove (int index);

    int currentIndex() const;
    juce::String currentName() const;
    static juce::File userFolder();

    /** Keeps the mix as it is when presets change, as on a send. */
    bool mixLocked = false;

    static constexpr auto extension = ".empyrean";

private:
    EmpyreanProcessor& processor;
    std::vector<Entry> list;
};
