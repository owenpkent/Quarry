//
// Reading a folder of captures back.
//

#include "SampleLibrary.h"

#include "TakeTags.h"

#include <algorithm>
#include <cstring>

namespace quarry::sampler
{

namespace
{
juce::String textOf(const juce::var& object, const char* property)
{
    // A null in the sidecar parses to a void var, which is exactly what an absent field
    // should look like here: the schema writes null for everything not yet gathered.
    const auto value = object.getProperty(property, juce::var());
    return value.isVoid() ? juce::String() : value.toString();
}

double numberOf(const juce::var& object, const char* property, double fallback)
{
    const auto value = object.getProperty(property, juce::var());
    return value.isDouble() || value.isInt() || value.isInt64() ? (double) value : fallback;
}

} // namespace

/**
 * This string arrives from a file, and the whole point of the sidecar design is that
 * captures travel between machines, so it is not ours and must not be trusted. JUCE resolves
 * "../" inside getSiblingFile, and the result is later handed to moveToTrash: a crafted
 * sidecar in a downloaded sample pack could otherwise delete something else entirely.
 *
 * Checked twice on purpose. The character test rejects the obvious shapes, and comparing the
 * resolved parent catches whatever the first test did not think of.
 */
juce::File SampleLibrary::siblingNamed(const juce::File& sidecar, const juce::String& name)
{
    if (name.isEmpty() || name.containsAnyOf("/\\:") || name.contains(".."))
        return {};

    const auto resolved = sidecar.getSiblingFile(name);

    if (resolved.getParentDirectory() != sidecar.getParentDirectory())
        return {};

    return resolved;
}

LibraryEntry SampleLibrary::parse(const juce::File& sidecar)
{
    LibraryEntry entry;
    entry.sidecarFile = sidecar;
    entry.audioFile = sidecar.getSiblingFile(sidecar.getFileNameWithoutExtension() + ".wav");

    const auto parsed = juce::JSON::parse(sidecar.loadFileAsString());

    if (! parsed.isObject())
        return entry;

    const auto source = parsed.getProperty("source", juce::var());
    const auto audio = parsed.getProperty("audio", juce::var());

    if (source.isObject())
    {
        entry.appName = textOf(source, "processName");
        entry.windowTitle = textOf(source, "windowTitle");
        entry.url = textOf(source, "url");
        entry.isolatedToProcess = textOf(source, "isolation") != "endpoint";

        entry.imageFile = siblingNamed(sidecar, textOf(source, "screenshot"));
    }

    // Absent on every take made before the picture existed, and on any take without one. Kept
    // only if the file is there, because the row draws a tag from it and a tag for a video
    // someone deleted in Explorer would be a lie; scan() runs off the message thread, so the
    // disk check costs the page nothing.
    if (const auto video = parsed.getProperty("video", juce::var()); video.isObject())
    {
        entry.videoFile = siblingNamed(sidecar, textOf(video, "file"));

        if (! entry.videoFile.existsAsFile())
            entry.videoFile = juce::File();
    }

    if (audio.isObject())
    {
        entry.durationSec = numberOf(audio, "durationSec", 0.0);
        entry.lufs = (float) numberOf(audio, "lufs", -144.0);
        entry.peakDb = (float) numberOf(audio, "peakDb", -144.0);
    }

    if (const auto tags = parsed.getProperty("tags", juce::var()); tags.isArray())
    {
        for (const auto& tag : *tags.getArray())
            entry.tags.add(tag.toString());

        // Written the way the page writes them, so a hand-edited "drums" is the Drums tag.
        entry.tags = taketags::normalise(entry.tags);
    }

    // The timestamp is the one field worth falling back for: without it the browser cannot
    // order itself, and the file's own modification time is close enough to be useful.
    const auto stamped = juce::Time::fromISO8601(textOf(parsed, "capturedAt"));
    entry.capturedAt = stamped.toMilliseconds() > 0 ? stamped : sidecar.getLastModificationTime();

    entry.searchText = searchTextFor(entry);

    return entry;
}

juce::String SampleLibrary::searchTextFor(const LibraryEntry& entry)
{
    return (entry.displayName() + " " + entry.appName + " " + entry.windowTitle + " " + entry.url + " "
            + entry.tags.joinIntoString(" "))
        .toLowerCase();
}

std::vector<LibraryEntry> SampleLibrary::scan(const juce::File& root)
{
    std::vector<LibraryEntry> found;

    if (! root.isDirectory())
        return found;

    for (const auto& item : juce::RangedDirectoryIterator(root, true, "*.json", juce::File::findFiles))
    {
        auto entry = parse(item.getFile());

        // A sidecar whose audio has gone describes nothing, and a row that fails when
        // clicked is worse than a row that is not there.
        if (entry.audioFile.existsAsFile())
            found.push_back(std::move(entry));
    }

    std::sort(found.begin(), found.end(), [](const LibraryEntry& a, const LibraryEntry& b) {
        return a.capturedAt > b.capturedAt;
    });

    return found;
}

std::vector<LibraryEntry> SampleLibrary::filter(const std::vector<LibraryEntry>& entries,
                                                const juce::String& query)
{
    const auto trimmed = query.trim().toLowerCase();

    if (trimmed.isEmpty())
        return entries;

    // Every whitespace separated word has to appear somewhere, so "chrome drum" narrows
    // rather than widening, which is what typing a second word is for.
    juce::StringArray words;
    words.addTokens(trimmed, false);
    words.removeEmptyStrings();

    std::vector<LibraryEntry> kept;

    for (const auto& entry : entries)
    {
        auto matches = true;

        for (const auto& word : words)
        {
            if (! entry.searchText.contains(word))
            {
                matches = false;
                break;
            }
        }

        if (matches)
            kept.push_back(entry);
    }

    return kept;
}

bool SampleLibrary::setTag(const LibraryEntry& entry, const juce::String& name, bool on, juce::StringArray& tagsAfter)
{
    // Never creates one: a take without a sidecar has nowhere to keep tags, and a file made here
    // would be a sidecar describing nothing else about the take.
    if (! entry.sidecarFile.existsAsFile())
        return false;

    // One change at a time in this process. Two writers that both read before either wrote would
    // each put back the other's tag as absent, and both would report success. The application
    // only ever calls this on the message thread, where two calls cannot overlap anyway; this
    // makes the same true for any other caller. It is held for one small read and write, so
    // nobody waits on it for long.
    //
    // There is no lock across processes, on purpose. One was tried, named for the sidecar's
    // path, and it was wrong twice: a second spelling of the same path (a short name, a mapped
    // drive) was a second lock, and waiting for it held the message thread for up to two
    // seconds. Two Quarry processes changing one take's tags within the same few milliseconds
    // are therefore not kept apart; docs/SAMPLER.md says so.
    static juce::CriticalSection oneAtATime;
    const juce::ScopedLock inProcess(oneAtATime);

    // Read fresh, not taken from the entry: the entry is what the last scan saw, and the file may
    // have gained properties since (a transcript, a picture finishing, another tag) that must
    // survive this.
    juce::StringArray after;
    const auto rewritten = taketags::withTag(entry.sidecarFile.loadFileAsString(), name, on, after);

    if (rewritten.isEmpty())
        return false;

    if (! replaceText(entry.sidecarFile, rewritten))
        return false;

    tagsAfter = after;
    return true;
}

bool SampleLibrary::replaceText(const juce::File& target, const juce::String& text)
{
    // Refused before any work when the answer is already known: a read-only file would fail at
    // the swap, after the retries below.
    if (target.existsAsFile() && ! target.hasWriteAccess())
        return false;

    // A file in the same folder, so the swap is one rename on one volume and a scan running at
    // that moment reads the old file or the new one, never half of either. Deleted on the way out
    // if it was not swapped in.
    const juce::TemporaryFile staged(target);

    {
        juce::FileOutputStream out(staged.getFile());

        if (! out.openedOk())
            return false;

        out.setPosition(0);
        out.truncate();

        const auto* utf8 = text.toRawUTF8();

        // JUCE's own replaceWithText throws this answer away and swaps the file in regardless.
        if (! out.write(utf8, text.getNumBytesAsUTF8()))
            return false;

        out.flush();

        if (out.getStatus().failed())
            return false;
    }

    return publishIfIntact(staged.getFile(), target, text);
}

bool SampleLibrary::publishIfIntact(const juce::File& staged, const juce::File& target, const juce::String& text)
{
    // Read back from disk, not trusted from the write: a write can report success and still
    // have left less than it was given.
    juce::MemoryBlock onDisk;

    if (! staged.loadFileAsData(onDisk))
        return false;

    const auto wanted = text.getNumBytesAsUTF8();

    if (onDisk.getSize() != wanted || std::memcmp(onDisk.getData(), text.toRawUTF8(), wanted) != 0)
        return false;

    // A scan reading the sidecar at this instant makes the swap fail on Windows, so it gets a few
    // quick goes: 60 ms at most, on the message thread, in place of the half second JUCE's own
    // helper sleeps through.
    for (int attempt = 0; attempt < 4; ++attempt)
    {
        if (attempt > 0)
            juce::Thread::sleep(20);

        if (staged.replaceFileIn(target))
            return true;
    }

    return false;
}

bool SampleLibrary::remove(const LibraryEntry& entry)
{
    // To the recycle bin rather than deleted outright. This is someone's capture, and the
    // one thing worse than a browser without a delete button is one that is final.
    auto removed = entry.audioFile.moveToTrash();

    if (entry.sidecarFile.existsAsFile())
        removed = entry.sidecarFile.moveToTrash() && removed;

    if (entry.imageFile.existsAsFile())
        entry.imageFile.moveToTrash();

    if (entry.videoFile.existsAsFile())
        entry.videoFile.moveToTrash();

    return removed;
}

} // namespace quarry::sampler
