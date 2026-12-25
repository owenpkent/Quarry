#pragma once

#include "SampleMetadata.h"
#include "TakeAudio.h"

#include <juce_core/juce_core.h>

#include <vector>
#include <juce_graphics/juce_graphics.h>

#include <functional>
#include <memory>

//
// Turning a stretch of recorded sound into files: the wav, its picture, its video and the
// sidecar that describes them.
//
// Apart from the recorder and free of Windows headers, so that what happens when a disk fills
// up is something a test can ask.
//

namespace quarry::sampler
{

/** What filing a take produced, or why it produced nothing. */
struct FiledTake
{
    bool ok = false;        // the whole take is on disk
    juce::String message;   // short, because the status line has two lines for all of it
    juce::String details;   // what went wrong, in full, when something did
    juce::File audioFile;   // set when any of the sound was saved, even if ok is false
    juce::File sidecarFile;
    juce::File videoFile;   // invalid unless a picture was recorded and filed beside the sound
    juce::File looseVideo;  // where a picture is that could not be: see keepPicture()
    SampleMetadata metadata;
};

/** A finished picture to file beside the wav. It is only moved and written down;
    ScreenRecorder is what made it. */
struct CompanionVideo
{
    juce::File tempFile;
    int width = 0;
    int height = 0;
    double fps = 0.0;
    double durationSec = 0.0;
};

/**
 * Gives a file another name on the same volume, or does nothing and returns false. Never replaces a
 * file that is there, however late it came: the file system decides that in the one step, where a
 * look beforehand could be out of date. (JUCE's own moveFileTo() and copyFileTo() delete whatever has
 * the name first.) Every finished picture is moved with this and with nothing else.
 */
bool moveWithoutReplacing(const juce::File& from, const juce::File& to);

/**
 * Makes an empty file, or returns false if the name is taken, in one step. Whoever gets true made the
 * file, and only they may write it, repair it or delete it. Seeing that a name is free is not that:
 * another Quarry can have it by the time the file is opened.
 */
bool claimName(const juce::File& file);

/**
 * Holds on to a finished picture that was not filed with its take, and says where in `looseVideo`.
 *
 * A finished recording is never deleted because something else went wrong. It may be the only thing
 * left of what was recorded, sound and all. So whoever has a finished picture calls this after
 * fileTake(), however that went, or without it when there was no sound to file, and nobody else
 * touches the file. It gets a name a person can find, in the folder it is already in. If even that
 * fails it stays under the name it has.
 *
 * Does nothing when the picture was filed, or there is none.
 */
void keepPicture(FiledTake& take, const CompanionVideo* video, juce::Time recordedAt);

/**
 * What the status line says once a take has been filed. `stoppedBecause` is empty when somebody
 * pressed Stop, and otherwise why the recording ended by itself.
 *
 * There is room for two lines, so whatever was not saved comes first, then where its picture is, then
 * the reason for stopping. The take's own name can be any length and comes last, where it does no
 * harm if it is cut off. What does not fit here is in filedDetails().
 */
juce::String filedStatus(const FiledTake& take, const juce::String& pictureProblem = {},
                         const juce::String& stoppedBecause = {});

/** The same of a take that was divided: how many pieces were kept, or what became of one that was
    not. */
juce::String filedStatus(const std::vector<FiledTake>& pieces, const juce::String& stoppedBecause = {});

/** The rest of it, for whoever points at the status line: what failed, and the whole path of
    everything that was saved. Empty for a take that is all there. */
juce::String filedDetails(const FiledTake& take);

/** The same for each piece of a divided take that has any. */
juce::String filedDetails(const std::vector<FiledTake>& pieces);

/** What a stream took of a wav. */
struct WavWritten
{
    std::int64_t frames = 0;       // less than asked for when the stream stopped taking them
    std::int64_t headerBytes = 0;  // where the sound starts in it
};

/**
 * Writes [from, to) as a float32 wav. When the stream gives out part way, what was written up
 * to then is still a readable wav, if the stream allows its header to be rewritten.
 */
WavWritten writeWav(std::unique_ptr<juce::OutputStream> stream, const TakeAudio& audio, std::int64_t from,
                    std::int64_t to, double sampleRate, const juce::StringPairArray& tags);

/**
 * Makes a wav that writeWav() could not finish readable, and returns how many frames of sound can be
 * read back from it, which is the only count worth telling anybody. Never more than the file holds,
 * whatever its header says.
 *
 * A stream that has failed once takes nothing more, not even the header that says how long the wav
 * is, so the file is opened afresh and told here. `wanted` is how many frames went out. Harmless on
 * a wav that is already right.
 */
std::int64_t repairWav(const juce::File& file, std::int64_t headerBytes, std::int64_t wanted, int channels);

/** What is left off the ends of a take. */
enum class Trim
{
    farBelowPeak, // whatever is 60 dB below the loudest of it: right for one thing, recorded alone
    silenceOnly   // nothing that could be heard: for a recording whose title changed, where the
                  // quiet end of a piece can be a track of its own that was too short for a file
};

/** The part of [from, to) that is filed, counted from `from`. */
TrimBounds trimmed(const TakeAudio& audio, std::int64_t from, std::int64_t to, double sampleRate, Trim trim);

/** Opens the wav that fileTake() writes, or returns null. For a test, to be somebody else at that
    moment or a disk that fills up. */
using OpenWav = std::function<std::unique_ptr<juce::OutputStream>(const juce::File&)>;

/**
 * Files [from, to) of a take under `libraryRoot`: trimmed, measured, named, then the wav, the
 * screenshot, the video and the sidecar, in that order, so the sidecar only ever names files
 * that are there.
 *
 * `metadata` arrives with who and when filled in and everything about the sound still to do.
 * `video`, if there is one, is moved to `<stem>.mp4`. When it is not, its temp file is left alone:
 * see keepPicture().
 *
 * Reads the sound in place. Nothing here copies the range, however long it is.
 */
FiledTake fileTake(const TakeAudio& audio, std::int64_t from, std::int64_t to, double sampleRate,
                   SampleMetadata metadata, const juce::Image& screenshot, const juce::File& libraryRoot,
                   const CompanionVideo* video = nullptr, Trim trim = Trim::farBelowPeak,
                   const OpenWav& openWav = {});

} // namespace quarry::sampler
