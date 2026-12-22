#pragma once

#include <juce_core/juce_core.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

//
// The tags a take can carry, and how they are kept in its sidecar.
//
// Header-only and juce_core only, like LibraryBrowse.h, so the parts that can quietly lose
// someone's data (rewriting a file that may hold properties this version has never heard of) are
// plain functions a test can run.
//
// There are five tags, fixed, and no editor for them: a tag set that grows by typing is a tag set
// that ends up with "drum", "drums" and "Drums". A sidecar that arrived from another machine may
// carry any other name, and that name is kept and shown rather than dropped, because dropping it
// on the next write would be deleting something the person did not touch.
//

namespace quarry::sampler::taketags
{

struct KnownTag
{
    const char* name;
    std::uint32_t rgb; // 0xRRGGBB, from the round 6 mockup
};

inline const std::array<KnownTag, 5>& knownTags() noexcept
{
    static const std::array<KnownTag, 5> tags { {
        { "Keeper", 0xf2c94c },
        { "Loop",   0x35c4d7 },
        { "Vocal",  0xe77fb3 },
        { "Drums",  0xf2994a },
        { "Idea",   0xb08cf0 },
    } };

    return tags;
}

/** The place of a known tag in the fixed order, ignoring case; -1 for any other name. */
inline int knownIndex(const juce::String& name)
{
    const auto trimmed = name.trim();
    const auto& known = knownTags();

    for (int i = 0; i < (int) known.size(); ++i)
        if (trimmed.equalsIgnoreCase(known[(size_t) i].name))
            return i;

    return -1;
}

/** The name as it is written down: the known spelling when it is a known tag, else as given
    with the ends trimmed. */
inline juce::String canonicalName(const juce::String& name)
{
    if (const auto index = knownIndex(name); index >= 0)
        return knownTags()[(size_t) index].name;

    return name.trim();
}

/** The list as it is stored and shown: blanks dropped, a name written once whatever case it
    came in, the five known tags first in their fixed order, then any others A to Z. */
inline juce::StringArray normalise(const juce::StringArray& tags)
{
    std::array<bool, 5> haveKnown {};
    juce::StringArray others;

    for (const auto& tag : tags)
    {
        const auto name = canonicalName(tag);

        if (name.isEmpty())
            continue;

        if (const auto index = knownIndex(name); index >= 0)
            haveKnown[(size_t) index] = true;
        else
            others.addIfNotAlreadyThere(name, true);
    }

    // Case-insensitive sort, with the plain order as the tie-break so equal names never shuffle.
    others.sort(true);

    juce::StringArray result;

    for (size_t i = 0; i < haveKnown.size(); ++i)
        if (haveKnown[i])
            result.add(knownTags()[i].name);

    result.addArray(others);
    return result;
}

inline bool has(const juce::StringArray& tags, const juce::String& name)
{
    const auto wanted = canonicalName(name);

    for (const auto& tag : tags)
        if (canonicalName(tag).equalsIgnoreCase(wanted))
            return true;

    return false;
}

/** True when there is nothing in the list worth showing: no tags, or only blanks. */
inline bool isUntagged(const juce::StringArray& tags)
{
    for (const auto& tag : tags)
        if (tag.trim().isNotEmpty())
            return false;

    return true;
}

/** The list with `name` taken out if it was there and put in if it was not, normalised. */
inline juce::StringArray toggled(const juce::StringArray& tags, const juce::String& name)
{
    const auto wanted = canonicalName(name);
    const auto present = has(tags, wanted);

    juce::StringArray result;

    for (const auto& tag : tags)
        if (! (present && canonicalName(tag).equalsIgnoreCase(wanted)))
            result.add(tag);

    if (! present && wanted.isNotEmpty())
        result.add(wanted);

    return normalise(result);
}

/**
 * A sidecar's text with only its `tags` replaced.
 *
 * Every other property comes through as it was, including ones this code has never heard of,
 * because a sidecar travels between machines and a newer version may have put something there.
 * An empty string comes back when the text is not a JSON object, so the caller can tell "nothing
 * to write" from a document, and never writes over a file it could not read.
 */
inline juce::String replaceTags(const juce::String& sidecarJson, const juce::StringArray& tags)
{
    juce::var parsed;

    if (! juce::JSON::parse(sidecarJson, parsed).wasOk())
        return {};

    auto* object = parsed.getDynamicObject();

    if (object == nullptr)
        return {};

    juce::Array<juce::var> list;

    for (const auto& tag : normalise(tags))
        list.add(tag);

    object->setProperty("tags", juce::var(list));

    return juce::JSON::toString(parsed, false);
}

/**
 * The names a take's tag controls are made for: the known tags, then the take's other tags (so
 * one this version does not know can still be taken off), `limit` names at most. The take keeps
 * every tag it has; this only bounds how many controls are built for it, since the pane shows a
 * handful and a sidecar from elsewhere can carry thousands.
 */
inline juce::StringArray controlNames(const juce::StringArray& tags, int limit)
{
    juce::StringArray names;

    for (const auto& known : knownTags())
        names.add(known.name);

    for (const auto& tag : tags)
    {
        if (names.size() >= limit)
            break;

        if (knownIndex(tag) < 0)
            names.addIfNotAlreadyThere(tag, true);
    }

    return names;
}

/**
 * A sidecar's text with one tag put on or taken off, and what its tags then are.
 *
 * The change is made to the tags in the text, not to a list the caller holds. A caller's list is
 * what it last read, and writing that whole list back would take away a tag added since (by a
 * second window, another machine, or a scan that landed with an older reading). Putting on a tag
 * that is there, or taking off one that is not, is not an error: the text comes back with the
 * tags normalised and the caller learns what they are.
 */
inline juce::String withTag(const juce::String& sidecarJson, const juce::String& name, bool on,
                            juce::StringArray& tagsAfter)
{
    juce::var parsed;

    if (! juce::JSON::parse(sidecarJson, parsed).wasOk() || parsed.getDynamicObject() == nullptr)
        return {};

    juce::StringArray tags;

    if (const auto stored = parsed.getProperty("tags", juce::var()); stored.isArray())
        for (const auto& tag : *stored.getArray())
            tags.add(tag.toString());

    tags = normalise(tags);

    if (has(tags, name) != on)
        tags = toggled(tags, name);

    tagsAfter = tags;
    return replaceTags(sidecarJson, tags);
}

//==============================================================================
// Contrast. A filled pill carries its name in dark or light text, whichever reads better on that
// colour; both candidates are the page's own (VOID_BG and TEXT_MAIN), spelled here as numbers so
// this stays free of any drawing type.

constexpr std::uint32_t darkTextRgb = 0x0e0f12;
constexpr std::uint32_t lightTextRgb = 0xe9ecf0;

inline double relativeLuminance(std::uint32_t rgb)
{
    const auto channel = [](std::uint32_t value)
    {
        const auto c = (double) value / 255.0;
        return c <= 0.03928 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
    };

    return 0.2126 * channel((rgb >> 16) & 0xff) + 0.7152 * channel((rgb >> 8) & 0xff)
         + 0.0722 * channel(rgb & 0xff);
}

inline double contrastRatio(std::uint32_t a, std::uint32_t b)
{
    const auto la = relativeLuminance(a);
    const auto lb = relativeLuminance(b);

    return (std::max(la, lb) + 0.05) / (std::min(la, lb) + 0.05);
}

/** True when dark text reads better than light on a pill of this colour. */
inline bool darkTextOn(std::uint32_t rgb)
{
    return contrastRatio(rgb, darkTextRgb) >= contrastRatio(rgb, lightTextRgb);
}

} // namespace quarry::sampler::taketags
