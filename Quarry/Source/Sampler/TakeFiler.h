#pragma once

#include "SampleMetadata.h"
#include "TakeAudio.h"

#include <juce_core/juce_core.h>
#include <juce_graphics/juce_graphics.h>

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
    juce::String message;
    juce::File audioFile;   // set when any of the sound was saved, even if ok is false
    juce::File sidecarFile;
    juce::File videoFile;   // invalid unless a picture was recorded and kept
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

/**
 * Files [from, to) of a take under `libraryRoot`: trimmed, measured, named, then the wav, the
 * screenshot, the video and the sidecar, in that order, so the sidecar only ever names files
 * that are there.
 *
 * `metadata` arrives with who and when filled in and everything about the sound still to do.
 * `video`, if there is one, is moved to `<stem>.mp4`; its temp file is left alone when the take
 * is not written.
 *
 * Reads the sound in place. Nothing here copies the range, however long it is.
 */
FiledTake fileTake(const TakeAudio& audio, std::int64_t from, std::int64_t to, double sampleRate,
                   SampleMetadata metadata, const juce::Image& screenshot, const juce::File& libraryRoot,
                   const CompanionVideo* video = nullptr, Trim trim = Trim::farBelowPeak);

} // namespace quarry::sampler
