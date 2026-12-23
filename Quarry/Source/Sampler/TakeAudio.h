#pragma once

#include "SampleMath.h"

#include <cstdint>
#include <cstring>
#include <memory>
#include <vector>

//
// The sound of one take, held in memory in fixed blocks.
//
// Appending never moves what is already held, so a long take costs an occasional small
// allocation. Everything that reads a take back walks the blocks in place, a range at a time,
// because a two hour take is 2.8 GB and there is no room for a second copy of it.
//
// juce_core only, so it can be tested without the recorder.
//

namespace quarry::sampler
{

class TakeAudio
{
public:
    /** Frames per block. */
    static constexpr int blockFrames = 1 << 15;

    void clear()
    {
        blocks.clear();
        framesInLast = 0;
        channelCount = 0;
        frameCount = 0;
    }

    /** Settles the channel count, which the first block to arrive decides. */
    void setChannels(int channels)
    {
        jassert(blocks.empty());
        channelCount = channels;
    }

    int channels() const noexcept { return channelCount; }
    std::int64_t frames() const noexcept { return frameCount; }

    /** Adds `count` frames. Channels past `available` are left silent. */
    void append(const float* const* source, int available, int count)
    {
        const auto usable = juce::jmin(available, channelCount);
        int done = 0;

        while (done < count)
        {
            if (blocks.empty() || framesInLast >= blockFrames)
            {
                blocks.push_back(std::make_unique<std::vector<float>>((size_t) channelCount * (size_t) blockFrames, 0.0f));
                framesInLast = 0;
            }

            const auto taking = juce::jmin(blockFrames - framesInLast, count - done);

            for (int ch = 0; ch < usable; ++ch)
                std::memcpy(blocks.back()->data() + (size_t) ch * (size_t) blockFrames + (size_t) framesInLast,
                            source[ch] + done,
                            (size_t) taking * sizeof(float));

            framesInLast += taking;
            frameCount += taking;
            done += taking;
        }
    }

    /** Calls `use(pointers, count)` for each run of frames in [from, to), in order. `use` returns
        false to stop early, and then so does this. */
    template <typename Use>
    bool forEachRun(std::int64_t from, std::int64_t to, Use&& use) const
    {
        from = juce::jlimit((std::int64_t) 0, frameCount, from);
        to = juce::jlimit(from, frameCount, to);

        std::vector<const float*> pointers((size_t) juce::jmax(0, channelCount));

        while (from < to)
        {
            const auto& block = *blocks[(size_t) (from / blockFrames)];
            const auto offset = (int) (from % blockFrames);
            const auto taking = (int) juce::jmin((std::int64_t) (blockFrames - offset), to - from);

            for (int ch = 0; ch < channelCount; ++ch)
                pointers[(size_t) ch] = block.data() + (size_t) ch * (size_t) blockFrames + (size_t) offset;

            if (! use(pointers.data(), taking))
                return false;

            from += taking;
        }

        return true;
    }

    /** The loudest sample in [from, to). */
    float peak(std::int64_t from, std::int64_t to) const
    {
        PeakFinder finder;
        forEachRun(from, to, [&](const float* const* run, int count)
        {
            finder.add(run, channelCount, count);
            return true;
        });
        return finder.loudest;
    }

    /** findTrimBounds() over [from, to), counted from `from`. */
    TrimBounds trimBounds(std::int64_t from, std::int64_t to, float thresholdDb, int paddingFrames) const
    {
        return bounds(TrimFinder(peak(from, to), thresholdDb), from, to, paddingFrames);
    }

    /** The same, but leaving off nothing except silence. */
    TrimBounds soundBounds(std::int64_t from, std::int64_t to, int paddingFrames) const
    {
        return bounds(TrimFinder::forAnySound(), from, to, paddingFrames);
    }

    /** measureLoudness() over [from, to). */
    Loudness loudness(std::int64_t from, std::int64_t to, double sampleRate) const
    {
        LoudnessMeter meter(channelCount, sampleRate);
        forEachRun(from, to, [&](const float* const* run, int count)
        {
            meter.add(run, count);
            return true;
        });
        return meter.finish();
    }

private:
    TrimBounds bounds(TrimFinder finder, std::int64_t from, std::int64_t to, int paddingFrames) const
    {
        forEachRun(from, to, [&](const float* const* run, int count)
        {
            finder.add(run, channelCount, count);
            return true;
        });
        return finder.finish(paddingFrames);
    }

    std::vector<std::unique_ptr<std::vector<float>>> blocks; // each channels * blockFrames, planar
    int framesInLast = 0;
    int channelCount = 0;
    std::int64_t frameCount = 0;
};

} // namespace quarry::sampler
