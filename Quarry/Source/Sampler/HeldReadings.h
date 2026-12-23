#pragma once

#include <juce_core/juce_core.h>

#include <map>
#include <optional>
#include <utility>

namespace quarry::sampler
{

/**
 * What was read from a window during a take, held back until it is certain which window it was.
 *
 * A closed window's handle can go to another window of the same process, title and all, and
 * Windows says that the first one closed by a message that waits its turn. So a reading made on
 * another thread can be of the wrong window with nothing yet to show for it. No check made while
 * reading can rule that out, but a later one can: by the second look after a reading was handed
 * in, the thread that hears of windows closing has been round its messages in between, and would
 * have been told.
 *
 * A reading therefore counts only after two looks that found the window still open. If one finds
 * it gone, everything still held is dropped and nothing more is taken in. What counted before that
 * stays, since it was of the right window. A take that ends sooner goes without.
 *
 * keep() may be called on any thread; look() and find() are for the one that hears of it.
 */
template <typename Reading>
class HeldReadings
{
public:
    /** Hands in what was read for piece `index`. */
    void keep(int index, Reading reading)
    {
        const juce::ScopedLock lock(mutex);

        if (! closed)
            held[index] = { std::move(reading), false };
    }

    /** Says whether the window is still open, each time that is looked at. */
    void look(bool stillOpen)
    {
        const juce::ScopedLock lock(mutex);

        if (! stillOpen)
        {
            closed = true;
            held.clear();
            return;
        }

        for (auto item = held.begin(); item != held.end();)
        {
            if (! std::exchange(item->second.seenOpen, true))
            {
                ++item;
                continue;
            }

            certain[item->first] = std::move(item->second.reading);
            item = held.erase(item);
        }
    }

    /** What is certain about piece `index`, if anything is. */
    std::optional<Reading> find(int index) const
    {
        const juce::ScopedLock lock(mutex);
        const auto found = certain.find(index);
        return found != certain.end() ? std::optional<Reading>(found->second) : std::nullopt;
    }

private:
    struct Held
    {
        Reading reading;
        bool seenOpen = false;
    };

    juce::CriticalSection mutex;
    std::map<int, Held> held;
    std::map<int, Reading> certain;
    bool closed = false;
};

} // namespace quarry::sampler
