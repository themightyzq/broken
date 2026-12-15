#pragma once
// Preset browsing (docs/PANEL.md "Preset bar"). Factory presets are compiled into the
// binary so they travel inside the AU/VST3 bundle; user presets are the same JSON format,
// written to userDirectory().
//
// User presets live in the OS's per-user folder (PresetFolder.h): ~/Library/Audio/Presets/
// ZQ SFX/<product> on macOS, %APPDATA%/ZQ SFX/<product> on Windows, ~/.config/ZQ SFX/<product>
// on Linux (<product> = Broken or Broken FX). Builds before 2026-10-01 used the macOS-style
// path on every OS; those presets are copied over once (never moved or overwritten).
//
// A preset is a SOUND DESIGN, not a sample: loading one never disturbs the loaded sample or
// its path, and keeps the region markers unless the file lists them. Every preset is applied
// on top of Init, so it sounds the same whichever preset came before it (AT-141; see
// BrokenProcessor::loadSnapshotJson).

#include <algorithm>
#include <vector>
#include <juce_audio_processors/juce_audio_processors.h>
#include <BinaryData.h>
#include "PresetFolder.h"

namespace broken
{
class BrokenProcessor;

class PresetManager
{
public:
    struct Entry
    {
        juce::String name;      // file stem, e.g. "10-death-vocal"
        bool isUser = false;
        int binaryIndex = -1;   // factory: index into BinaryData
        juce::File file;        // user: the file on disk
    };

    explicit PresetManager (BrokenProcessor& p) : processor (p)
    {
        // One-time copy of presets saved where builds before 2026-10-01 put them on every OS.
        // A no-op on macOS (same folder), on a fresh install (no old folder) and after the
        // first run (marker file); it never moves, deletes or overwrites anything.
        // A gate's test folder never takes copies of the real presets.
        if (userDirectoryOverride() == juce::File())
            presetfolder::migrateLegacyUserPresets (legacyUserDirectory(), userDirectory());
        rescan();
    }

    static juce::File userDirectory()
    {
        if (userDirectoryOverride() != juce::File())
            return userDirectoryOverride();
        return presetfolder::userPresetDir (
            presetfolder::currentPlatform(),
            juce::File::getSpecialLocation (juce::File::userHomeDirectory),
            juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory),
            presetfolder::productFolderName());
    }

    static juce::File legacyUserDirectory()
    {
        return presetfolder::legacyUserPresetDir (
            juce::File::getSpecialLocation (juce::File::userHomeDirectory),
            presetfolder::productFolderName());
    }

    void rescan()
    {
        entries.clear();

        for (int i = 0; i < BinaryData::namedResourceListSize; ++i)
        {
            const juce::String original (BinaryData::originalFilenames[i]);
            if (! original.endsWithIgnoreCase (".json")) continue;
            entries.push_back ({ original.dropLastCharacters (5), false, i, {} });
        }
        std::sort (entries.begin(), entries.end(),
                   [] (const Entry& a, const Entry& b) { return a.name < b.name; });

        auto dir = userDirectory();
        if (dir.isDirectory())
        {
            auto files = dir.findChildFiles (juce::File::findFiles, false, "*.json");
            files.sort();
            for (const auto& f : files)
                entries.push_back ({ f.getFileNameWithoutExtension(), true, -1, f });
        }
    }

    const std::vector<Entry>& getEntries() const { return entries; }
    int getCurrentIndex() const { return currentIndex; }

    bool load (int index, juce::String& errorOut);
    // Writes the current sound as a USER preset. A USER preset of that name is never replaced
    // unless replaceExisting is true (SAVE asks first, Overwrite means it): through v0.39.0
    // SAVE silently replaced it, and every fresh instance suggested the same "my sound" (AT-125).
    bool saveUser (const juce::String& name, juce::String& errorOut, bool replaceExisting = false);
    // true when SAVE under `name` would replace a USER preset (same file name, after the same
    // clean-up of the typed name that saveUser does)
    bool userPresetExists (const juce::String& name) const
    {
        const auto safe = juce::File::createLegalFileName (name.trim());
        return safe.isNotEmpty() && userDirectory().getChildFile (safe + ".json").existsAsFile();
    }
    // The name SAVE offers: `base`, or "base 2", "base 3"... the first that no USER preset has.
    juce::String uniqueUserName (const juce::String& base) const
    {
        if (! userPresetExists (base)) return base;
        for (int n = 2; n < 10000; ++n)
            if (! userPresetExists (base + " " + juce::String (n)))
                return base + " " + juce::String (n);
        return base;
    }

    // The name the SAVE box opens with: "my sound" with no preset loaded, else the loaded preset's
    // name counted up ("my sound" -> "my sound 2" -> "my sound 3"), always one no USER preset has,
    // so pressing Return replaces nothing (AT-125). It used to add " edit" every time, which
    // stacked up as "my sound edit edit" (AT-162).
    juce::String suggestedUserName() const
    {
        if (currentIndex < 0) return uniqueUserName ("my sound");

        auto base = entries[(size_t) currentIndex].name;
        int n = 2;
        // Only a plain 1 to 3 digit number after a space counts as a counter, so a year
        // ("winter 2026"), "hit 07" and "808" keep their digits.
        const auto tail = base.fromLastOccurrenceOf (" ", false, false);
        if (base.containsChar (' ') && tail.isNotEmpty() && tail.length() <= 3
            && tail.containsOnly ("0123456789") && tail[0] != '0')
        {
            base = base.upToLastOccurrenceOf (" ", false, false);
            n = tail.getIntValue() + 1;
        }
        while (userPresetExists (base + " " + juce::String (n))) ++n;
        return base + " " + juce::String (n);
    }

    // USER-preset management (v0.34); each refuses factory entries.
    bool renameUser (int index, const juce::String& newName, juce::String& errorOut);
    bool deleteUser (int index, juce::String& errorOut);
    bool overwriteUser (int index, juce::String& errorOut); // current sound over the entry

    bool step (int delta, juce::String& errorOut)
    {
        if (entries.empty()) return false;
        const int n = (int) entries.size();
        const int idx = currentIndex < 0 ? 0 : ((currentIndex + delta) % n + n) % n;
        return load (idx, errorOut);
    }

    int indexOf (const juce::String& name) const // used by broken_cli --preset
    {
        for (size_t i = 0; i < entries.size(); ++i)
            if (entries[i].name.equalsIgnoreCase (name)) return (int) i;
        return -1;
    }
    // The USER entry of that name. After a save or rename the current preset is the USER file,
    // even when a factory preset has the same name (indexOf would find the factory one first).
    int indexOfUser (const juce::String& name) const
    {
        for (size_t i = 0; i < entries.size(); ++i)
            if (entries[i].isUser && entries[i].name.equalsIgnoreCase (name)) return (int) i;
        return -1;
    }

    // Test seam: the gates point the USER folder at a temp folder, so no test ever writes to
    // the real one. Empty (the default) means the real per-user folder.
    static void setUserDirectoryForTesting (const juce::File& dir) { userDirectoryOverride() = dir; }

private:
    static juce::File& userDirectoryOverride() { static juce::File dir; return dir; }

    BrokenProcessor& processor;
    std::vector<Entry> entries;
    int currentIndex = -1;
};
} // namespace broken
