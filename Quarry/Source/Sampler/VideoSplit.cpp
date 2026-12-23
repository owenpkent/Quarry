//
// Giving each piece of a divided recording its own part of the picture.
//

#include "VideoSplit.h"

namespace quarry::sampler
{

static const char* const partPrefix = ".quarry-picture-";
static const char* const partSuffix = ".mp4.part";

juce::File newPartFile(const juce::File& folder)
{
    return folder.getChildFile(partPrefix + juce::String::toHexString(juce::Random::getSystemRandom().nextInt64())
                               + partSuffix);
}

void removeStaleParts(const juce::File& folder)
{
    const auto old = juce::Time::getCurrentTime() - juce::RelativeTime::days(1.0);

    for (const auto& item : juce::RangedDirectoryIterator(folder, true, juce::String(partPrefix) + "*" + partSuffix,
                                                          juce::File::findFiles))
        if (item.getFile().getLastModificationTime() < old)
            item.getFile().deleteFile();
}

std::vector<PictureRange> dividePicture(const std::vector<double>& starts, double durationSec)
{
    constexpr double worthAFile = 0.1;
    std::vector<PictureRange> ranges(starts.size());
    PictureRange* latest = nullptr;
    double given = 0.0;

    for (size_t i = 0; i < starts.size(); ++i)
    {
        const auto end = i + 1 < starts.size() ? juce::jlimit(0.0, durationSec, starts[i + 1]) : durationSec;

        // Too little for a file. It is not marked as given, so the next piece starts with it.
        if (end - given < worthAFile)
            continue;

        ranges[i] = { given, end };
        latest = &ranges[i];
        given = end;
    }

    // Past the end on purpose: the last frame must not depend on how the duration was rounded.
    if (latest != nullptr)
        latest->toSec = durationSec + 1.0;

    return ranges;
}

/** Writes the video into the take's sidecar, which is read again here and not remembered, so
    that whatever has been added to it since the take was filed is kept. */
static bool nameVideoIn(const juce::File& sidecar, const juce::String& file, const CutVideo& video,
                        const VideoSplitPlan& plan, bool wholeGoes)
{
    const auto parsed = juce::JSON::parse(sidecar);
    auto* root = parsed.getDynamicObject();

    if (root == nullptr)
        return false;

    auto* about = new juce::DynamicObject();
    about->setProperty("file", file);
    about->setProperty("width", plan.width);
    about->setProperty("height", plan.height);
    about->setProperty("fps", plan.fps);
    about->setProperty("durationSec", video.durationSec);
    about->setProperty("startSec", plan.wholeStartSec + video.startSec);
    root->setProperty("video", juce::var(about));

    if (auto* split = parsed.getProperty("split", {}).getDynamicObject(); split != nullptr && wholeGoes)
    {
        split->removeProperty("wholeVideo");
        split->removeProperty("wholeVideoStartSec");
    }

    const auto json = juce::JSON::toString(parsed, false);
    return sidecar.replaceWithText(json) && sidecar.getSize() >= (juce::int64) json.getNumBytesAsUTF8();
}

VideoSplitResult splitVideo(const VideoSplitPlan& plan, const CutFunction& cut, const std::function<bool()>& shouldStop)
{
    struct Part
    {
        const VideoSplitPiece* piece;
        juce::File file;
        CutVideo video;
    };

    std::vector<Part> parts;
    int missing = 0, placed = 0;
    auto someDeleted = false;

    // Whether the take is there to be given a video, noting why not.
    const auto isThere = [&](const VideoSplitPiece& piece)
    {
        const auto audio = piece.audioFile.existsAsFile(), sidecar = piece.sidecarFile.existsAsFile();

        if (audio && sidecar)
            return true;

        if (audio || sidecar)
            ++missing;
        else
            someDeleted = true;

        return false;
    };

    const auto wholeStays = [&](const juce::String& why)
    {
        for (const auto& part : parts)
            part.file.deleteFile();

        return VideoSplitResult { false, "The picture was not divided (" + why + "). All of it is in "
                                             + plan.whole.getFileName() };
    };

    for (const auto& piece : plan.pieces)
    {
        if (shouldStop())
            return wholeStays("stopped");

        if (! isThere(piece))
            continue;

        parts.push_back({ &piece, newPartFile(piece.audioFile.getParentDirectory()), {} });
        auto& part = parts.back();
        part.video = cut(plan.whole, part.file, piece.fromSec, piece.toSec, shouldStop);

        if (! part.video.ok)
            return wholeStays(part.video.message);
    }

    // From here on it is renames and small files, so it runs to the end.
    for (const auto& part : parts)
    {
        const auto& audio = part.piece->audioFile;
        const auto video = audio.withFileExtension("mp4");

        // It may have gone while the rest were being cut.
        if (! isThere(*part.piece))
        {
            part.file.deleteFile();
            continue;
        }

        if (video.exists() || ! part.file.moveFileTo(video))
        {
            part.file.deleteFile();
            ++missing;
            continue;
        }

        if (nameVideoIn(part.piece->sidecarFile, video.getFileName(), part.video, plan, ! plan.keepWhole))
        {
            ++placed;
            continue;
        }

        // A video no sidecar names would never be listed, nor deleted with its take.
        video.deleteFile();
        ++missing;
    }

    if (missing > 0)
        return { false, juce::String(missing) + " of " + juce::String(missing + placed)
                            + " takes did not get their picture. All of it is in " + plan.whole.getFileName() };

    if (plan.keepWhole)
        return { false, "Not all of the recording could be saved, so all of its picture is kept in " + plan.whole.getFileName() };

    // With no takes left there is nobody for the picture to belong to. They were put in the
    // recycle bin, so it follows them there.
    if (placed == 0)
    {
        plan.whole.moveToTrash();
        return { true, {} };
    }

    // Somebody who deleted a take can have it back, and then may want its picture too.
    const auto gone = someDeleted ? plan.whole.moveToTrash() : plan.whole.deleteFile();
    return { true, "Divided the picture between " + juce::String(placed) + (placed == 1 ? " take" : " takes")
                       + (gone ? juce::String() : ", but " + plan.whole.getFileName() + " could not be removed") };
}

//==============================================================================
VideoSplitter::~VideoSplitter()
{
    {
        const juce::ScopedLock lock(mutex);
        plans.clear();
    }

    signalThreadShouldExit();
    wake.signal();
    stopThread(-1);
}

void VideoSplitter::add(VideoSplitPlan plan)
{
    {
        const juce::ScopedLock lock(mutex);
        plans.push_back(std::move(plan));
    }

    startThread(juce::Thread::Priority::low);
    wake.signal();
}

void VideoSplitter::run()
{
    while (! threadShouldExit())
    {
        VideoSplitPlan plan;

        {
            const juce::ScopedLock lock(mutex);

            if (! plans.empty())
            {
                plan = std::move(plans.front());
                plans.pop_front();
            }
        }

        if (plan.whole == juce::File())
        {
            wake.wait(-1);
            continue;
        }

        const auto result = splitVideo(plan, cut, [this] { return threadShouldExit(); });

        if (onDone != nullptr && ! threadShouldExit())
            onDone(result);
    }
}

} // namespace quarry::sampler
