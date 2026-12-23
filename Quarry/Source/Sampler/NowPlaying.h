#pragma once

#include "SampleMath.h"

#include <juce_core/juce_core.h>

#include <memory>
#include <optional>

//
// What an application tells the system it is playing.
//
// Windows keeps this for its media keys: title, artist, playing or paused, one session per
// application. It is a better guide to where one song ends than a window's title, which in a
// browser is the tab in front and not the tab playing.
//
// Only the reading of it is Windows'. Linux has the same thing in MPRIS, and what decides where to
// divide a recording (TitleSplit.h) takes either.
//

namespace quarry::sampler
{

class NewestJob;

struct PlayingTrack
{
    juce::String title;
    juce::String artist;
    juce::String album;
};

/**
 * Whether a media session belongs to an application.
 *
 * Windows names the session's application its own way, and gives no process: "Chrome", "MSEdge",
 * "Spotify.exe", "SpotifyAB.SpotifyMusic_zpdnekdrzrea0!Spotify". So the executable's name has to be
 * one whole word of it. A near miss is no answer, since a wrong one would name a recording after
 * something else. Firefox signs with a number, and so is not recognised.
 */
inline bool isPlayerOf(const juce::String& sessionApp, const juce::String& processName)
{
    const auto stem = processName.upToLastOccurrenceOf(".exe", false, true).toLowerCase();

    // "!App" ends the name of many a packaged application, and says nothing.
    if (stem.length() < 3 || stem == "app")
        return false;

    if (sessionApp.equalsIgnoreCase(processName) || sessionApp.equalsIgnoreCase(stem))
        return true;

    juce::StringArray words;
    words.addTokens(sessionApp.toLowerCase(), "._!\\/ ", {});
    return words.contains(stem);
}

/**
 * Whether a window is showing the page or player that a track is playing in.
 *
 * What says so is its title having the track's in it. A short one could be in anything, so that has
 * to be all of it.
 */
inline bool showsTrack(const juce::String& windowTitle, const juce::String& trackTitle, const juce::String& processName)
{
    const auto track = trackTitle.trim();
    const auto shown = tidyWindowTitle(windowTitle, processName);
    return track.length() < 4 ? track.isNotEmpty() && shown.equalsIgnoreCase(track) : shown.containsIgnoreCase(track);
}

#if JUCE_WINDOWS

/**
 * Keeps an eye on what one application says it is playing, on a thread of its own, for as long as
 * this lives. Asking can take a while, and nobody waits for it.
 */
class NowPlaying
{
public:
    explicit NowPlaying(const juce::String& processName);
    ~NowPlaying();

    /** As of a quarter of a second ago. Nothing when it is paused, or has not said. */
    std::optional<PlayingTrack> now() const;

private:
    struct State;
    std::shared_ptr<State> state;
    std::unique_ptr<NewestJob> worker;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(NowPlaying)
};

#endif

} // namespace quarry::sampler
