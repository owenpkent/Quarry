//
// Filing a stretch of recorded sound: wav, screenshot, video, sidecar.
//

#include <juce_audio_formats/juce_audio_formats.h>

#include "TakeFiler.h"

#if JUCE_WINDOWS
// After the JUCE headers, and only here: windows.h defines macros that collide with JUCE's names.
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
#else
 #include <fcntl.h>
 #include <unistd.h>
#endif

namespace quarry::sampler
{

bool moveWithoutReplacing(const juce::File& from, const juce::File& to)
{
   #if JUCE_WINDOWS
    // With no flags it refuses a name that is taken, and a move that would have to be a copy.
    return MoveFileExW(from.getFullPathName().toWideCharPointer(), to.getFullPathName().toWideCharPointer(), 0) != 0;
   #else
    // rename() replaces. A second name for the file does not.
    return link(from.getFullPathName().toRawUTF8(), to.getFullPathName().toRawUTF8()) == 0
        && unlink(from.getFullPathName().toRawUTF8()) == 0;
   #endif
}

bool claimName(const juce::File& file)
{
   #if JUCE_WINDOWS
    const auto handle = CreateFileW(file.getFullPathName().toWideCharPointer(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                                    CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);

    if (handle == INVALID_HANDLE_VALUE)
        return false;

    CloseHandle(handle);
    return true;
   #else
    const auto handle = open(file.getFullPathName().toRawUTF8(), O_WRONLY | O_CREAT | O_EXCL, 0644);

    if (handle < 0)
        return false;

    close(handle);
    return true;
   #endif
}

WavWritten writeWav(std::unique_ptr<juce::OutputStream> stream, const TakeAudio& audio, std::int64_t from,
                    std::int64_t to, double sampleRate, const juce::StringPairArray& tags)
{
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::AudioFormatWriter> writer(
        wav.createWriterFor(stream.get(), sampleRate, (unsigned int) audio.channels(), 32, tags, 0));

    if (writer == nullptr)
        return {};

    // The writer owns the stream from here, and has already put the header in it.
    WavWritten written;
    written.headerBytes = stream.release()->getPosition();

    // Float32 straight through: what loopback handed us is what lands on disk, with no
    // conversion, no dither and no decision about peaks over 0 dBFS.
    audio.forEachRun(from, to, [&](const float* const* run, int count)
    {
        if (! writer->writeFromFloatArrays(run, audio.channels(), count))
            return false;

        written.frames += count;
        return true;
    });

    return written;
}

/** How many frames a reader finds in it. */
static std::int64_t readableFrames(const juce::File& file)
{
    auto stream = file.createInputStream();

    if (stream == nullptr)
        return 0;

    const std::unique_ptr<juce::AudioFormatReader> reader(juce::WavAudioFormat().createReaderFor(stream.release(), true));
    return reader != nullptr ? (std::int64_t) reader->lengthInSamples : 0;
}

std::int64_t repairWav(const juce::File& file, std::int64_t headerBytes, std::int64_t wanted, int channels)
{
    const auto frameBytes = (std::int64_t) channels * (std::int64_t) sizeof(float);
    const auto frames = juce::jmin(wanted, ((std::int64_t) file.getSize() - headerBytes) / frameBytes);

    if (headerBytes < 48 || frames <= 0)
        return 0;

    if (readableFrames(file) == frames)
        return frames;

    if (juce::FileOutputStream out(file); out.openedOk())
    {
        const auto soundBytes = frames * frameBytes;
        const auto riffBytes = headerBytes - 8 + soundBytes;

        // Nothing past the last whole frame. It also gives a full disk a little back.
        out.setPosition(headerBytes + soundBytes);
        out.truncate();

        // The writer leaves a chunk of padding after "WAVE" that is as big as the one a wav over
        // 4 GB needs, so either kind of header fits where the old one is.
        const auto large = riffBytes >= 0xffffffffLL;

        out.setPosition(0);
        out.write(large ? "RF64" : "RIFF", 4);
        out.writeInt(large ? -1 : (int) (juce::uint32) riffBytes);

        if (large)
        {
            out.setPosition(12);
            out.write("ds64", 4);
            out.setPosition(20);
            out.writeInt64(riffBytes);
            out.writeInt64(soundBytes);
            out.writeInt64(frames);
        }

        out.setPosition(headerBytes - 4);
        out.writeInt(large ? -1 : (int) (juce::uint32) soundBytes);
        out.flush();
    }

    // The header may be one that could not be put right, and says more than is there. A reader makes
    // up silence for the difference, so what it finds is not enough to go by.
    return juce::jmin(frames, readableFrames(file));
}

TrimBounds trimmed(const TakeAudio& audio, std::int64_t from, std::int64_t to, double sampleRate, Trim trim)
{
    const auto padding = (int) (sampleRate * 0.002);
    return trim == Trim::silenceOnly ? audio.soundBounds(from, to, padding) : audio.trimBounds(from, to, -60.0f, padding);
}

FiledTake fileTake(const TakeAudio& audio, std::int64_t from, std::int64_t to, double sampleRate,
                   SampleMetadata metadata, const juce::Image& screenshot, const juce::File& libraryRoot,
                   const CompanionVideo* video, Trim trim, const OpenWav& openWav)
{
    FiledTake result;

    // Trim to where the sound is. A capture with no sound keeps its whole range rather than
    // collapsing to nothing, and says so, because a zero length file downstream reads as a
    // bug rather than as an empty take.
    const auto bounds = trimmed(audio, from, to, sampleRate, trim);
    const auto first = from + bounds.startSample;
    const auto last = from + bounds.endSample;

    metadata.audio.sampleRate  = sampleRate;
    metadata.audio.channels    = audio.channels();
    metadata.audio.durationSec = (double) (last - first) / sampleRate;
    metadata.audio.loudness    = audio.loudness(first, last, sampleRate);

    metadata.trim.foundSound          = bounds.foundSound;
    metadata.trim.startSec            = (double) bounds.startSample / sampleRate;
    metadata.trim.endSec              = (double) bounds.endSample / sampleRate;
    metadata.trim.originalDurationSec = (double) (to - from) / sampleRate;

    //==========================================================================
    // Where it goes.
    const auto folder = libraryRoot.getChildFile(dateFolder(metadata.capturedAt));

    // Another Quarry can be making it too, and then only one of them is told that it did. What
    // counts is that it is there.
    libraryRoot.createDirectory();
    folder.createDirectory();

    if (! folder.isDirectory())
    {
        result.message = "Sound not saved";
        result.details = "Could not create " + folder.getFullPathName();
        return result;
    }

    const auto isSong = metadata.media.known && metadata.media.title.isNotEmpty();
    const auto titleForName = isSong
                                ? mediaName(metadata.media.artist, metadata.media.title)
                                : metadata.source.windowTitle;

    // The name is this take's from here on, and its other files go by it. A name that cannot be had
    // for another reason than being taken ends the search too.
    auto claimed = false;
    const auto stem = uniqueStem(sampleStem(metadata.capturedAt, metadata.source.processName, titleForName,
                                            metadata.source.url, isSong),
                                 [&](const juce::String& candidate)
                                 {
                                     const auto file = folder.getChildFile(candidate + ".wav");
                                     claimed = claimName(file);
                                     return ! claimed && file.exists();
                                 });

    const auto audioFile   = folder.getChildFile(stem + ".wav");
    const auto sidecarFile = folder.getChildFile(stem + ".json");

    //==========================================================================
    // The audio.
    juce::StringPairArray tags;
    tags.set(juce::WavAudioFormat::bwavDescription, metadata.description());
    tags.set(juce::WavAudioFormat::bwavOriginator, "Quarry");
    tags.set(juce::WavAudioFormat::bwavOriginationDate, metadata.capturedAt.formatted("%Y-%m-%d"));
    tags.set(juce::WavAudioFormat::bwavOriginationTime, metadata.capturedAt.formatted("%H:%M:%S"));
    tags.set(juce::WavAudioFormat::riffInfoSoftware, "Quarry");
    tags.set(juce::WavAudioFormat::riffInfoSource, metadata.source.processName);

    if (titleForName.isNotEmpty())
        tags.set(juce::WavAudioFormat::riffInfoTitle, titleForName);

    if (metadata.media.known && metadata.media.artist.isNotEmpty())
        tags.set(juce::WavAudioFormat::riffInfoArtist, metadata.media.artist);

    std::unique_ptr<juce::OutputStream> stream;

    if (claimed)
        stream = openWav ? openWav(audioFile) : audioFile.createOutputStream();

    if (stream == nullptr)
    {
        if (claimed)
            audioFile.deleteFile();

        result.message = "Sound not saved";
        result.details = "Could not write " + audioFile.getFullPathName() + ". The disk may be full.";
        return result;
    }

    const auto wav = writeWav(std::move(stream), audio, first, last, sampleRate, tags);

    // The last of it goes out of the stream's buffer as it closes, where a failure has nobody
    // to tell. What can be read back has the last word.
    const auto written = repairWav(audioFile, wav.headerBytes, wav.frames, audio.channels());
    const auto complete = written >= last - first;

    if (written <= 0)
    {
        // Sound that is there but cannot be opened is still sound. Only an empty file goes.
        if (wav.headerBytes > 0 && audioFile.getSize() > wav.headerBytes)
        {
            result.audioFile = audioFile;
            result.message = "Sound not finished, its file will not open as it is";
            result.details = "The disk may be full.";
            return result;
        }

        audioFile.deleteFile();
        result.message = "Sound not saved";
        result.details = "Could not write " + audioFile.getFullPathName() + ". The disk may be full.";
        return result;
    }

    result.audioFile = audioFile;

    if (! complete)
    {
        // Out of space, or the drive went away. The start of a take is worth more than nothing,
        // so it stays, described as what it is.
        metadata.audio.durationSec = (double) written / sampleRate;
        metadata.audio.loudness    = audio.loudness(first, first + written, sampleRate);
        metadata.trim.endSec       = metadata.trim.startSec + metadata.audio.durationSec;
    }

    //==========================================================================
    // The picture, if there is one.
    if (const auto imageFile = folder.getChildFile(stem + ".png"); screenshot.isValid() && ! imageFile.exists())
    {
        auto saved = false;

        if (juce::FileOutputStream imageStream(imageFile); imageStream.openedOk())
        {
            juce::PNGImageFormat png;
            saved = png.writeImageToStream(screenshot, imageStream);
            imageStream.flush();
            saved = saved && imageStream.getStatus().wasOk();
        }

        if (saved)
            metadata.source.screenshotFile = imageFile.getFileName();
        else
            imageFile.deleteFile();
    }

    //==========================================================================
    // The video, beside the wav and named for it. Moved, because it can be large, from the capture
    // folder it was recorded into.
    if (video != nullptr && video->tempFile.existsAsFile())
    {
        const auto videoFile = folder.getChildFile(stem + ".mp4");

        // Another take's picture can have the name, if its wav is gone. Then keepPicture() has this one.
        if (moveWithoutReplacing(video->tempFile, videoFile))
        {
            metadata.video.file = videoFile.getFileName();
            metadata.video.width = video->width;
            metadata.video.height = video->height;
            metadata.video.fps = video->fps;
            metadata.video.durationSec = video->durationSec;
            result.videoFile = videoFile;
        }
    }

    //==========================================================================
    // The sidecar, which is the complete record and the thing a browser reads.
    // Its size is checked too: on a full disk the replacing can succeed with nothing in the file.
    const auto json = metadata.toJson();
    const auto described = sidecarFile.replaceWithText(json)
                        && sidecarFile.getSize() >= (juce::int64) json.getNumBytesAsUTF8();

    if (described)
        result.sidecarFile = sidecarFile;

    result.metadata = metadata;

    if (! complete)
    {
        result.message = "Only the first " + juce::String(metadata.audio.durationSec, 1) + " s of "
                       + juce::String((double) (last - first) / sampleRate, 1) + " s saved";
        result.details = "The disk may be full.";
    }
    else if (! described)
    {
        result.message = "Sound saved, but not its details";
        result.details = "Could not write " + sidecarFile.getFullPathName();
    }
    else
    {
        result.ok = true;
        result.message = bounds.foundSound
                           ? juce::String("Kept ") + juce::String(metadata.audio.durationSec, 2) + " s"
                           : "Kept a take with no sound in it";
    }

    return result;
}

void keepPicture(FiledTake& take, const CompanionVideo* video, juce::Time recordedAt)
{
    if (video == nullptr || take.videoFile != juce::File() || ! video->tempFile.existsAsFile())
        return;

    const auto folder = video->tempFile.getParentDirectory();
    const auto name = "Recovered picture " + recordedAt.formatted("%Y-%m-%d %H%M%S");

    // The next name only when this one is taken. Anything else that stops it stops them all.
    for (int number = 1; number <= 1000; ++number)
    {
        const auto kept = folder.getChildFile(name + (number > 1 ? " (" + juce::String(number) + ")" : juce::String()) + ".mp4");

        if (moveWithoutReplacing(video->tempFile, kept))
        {
            take.looseVideo = kept;
            return;
        }

        if (! kept.exists())
            break;
    }

    take.looseVideo = video->tempFile;
}

juce::String filedStatus(const FiledTake& take, const juce::String& pictureProblem, const juce::String& stoppedBecause)
{
    juce::StringArray said { take.message };

    if (take.looseVideo != juce::File())
        said.add("Picture saved in " + take.looseVideo.getFileName());
    else if (take.ok && pictureProblem.isNotEmpty())
        said.add("No picture: " + pictureProblem);

    // Why it stopped is the news when everything was saved, and otherwise it is not.
    if (stoppedBecause.isNotEmpty())
        said.insert(take.ok && said.size() == 1 ? 0 : -1, stoppedBecause);

    for (auto& part : said)
        part = part.trimCharactersAtEnd(".");

    const auto line = said.joinIntoString(". ");
    return take.audioFile != juce::File() ? line + "  ->  " + take.audioFile.getFileName() : line;
}

juce::String filedDetails(const FiledTake& take)
{
    if (take.details.isEmpty() && take.looseVideo == juce::File())
        return {};

    juce::StringArray lines { take.details };

    if (take.audioFile != juce::File())
        lines.add("Sound: " + take.audioFile.getFullPathName());

    if (take.looseVideo != juce::File())
        lines.add("Picture: " + take.looseVideo.getFullPathName());

    lines.removeEmptyStrings();
    return lines.joinIntoString("\n");
}

juce::String filedStatus(const std::vector<FiledTake>& pieces, const juce::String& stoppedBecause)
{
    if (pieces.size() == 1)
        return filedStatus(pieces.front(), {}, stoppedBecause);

    juce::String problem;
    int kept = 0;

    for (const auto& piece : pieces)
    {
        if (piece.ok)
            ++kept;
        else if (problem.isEmpty())
            problem = piece.message;
    }

    // No file is named: there are several, and the one that failed is in the details.
    juce::StringArray said;

    if (problem.isEmpty())
        said = { stoppedBecause, "Kept " + juce::String(kept) + " takes" };
    else
        said = { problem, juce::String(kept) + " of " + juce::String((int) pieces.size()) + " takes kept", stoppedBecause };

    said.removeEmptyStrings();

    for (auto& part : said)
        part = part.trimCharactersAtEnd(".");

    return said.joinIntoString(". ");
}

juce::String filedDetails(const std::vector<FiledTake>& pieces)
{
    juce::StringArray lines;

    for (const auto& piece : pieces)
        lines.add(filedDetails(piece));

    lines.removeEmptyStrings();
    return lines.joinIntoString("\n");
}

} // namespace quarry::sampler
