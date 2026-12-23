#pragma once

#include "VideoSplit.h"

//
// Cutting a stretch out of an mp4 with Media Foundation, without decoding it.
//

#if JUCE_WINDOWS

namespace quarry::sampler
{

/**
 * Copies [fromSec, toSec) of `source` into a new mp4 at `target`, byte for byte. Times are in the
 * source's own time.
 *
 * All of the picture and sound asked for is in it. It starts early, at the last keyframe that is
 * two sound packets (about 45 ms) or more before `fromSec`, because a file's sound can only open on
 * a whole packet and needs one more to come up to full. Its sound ends up to a packet late.
 *
 * Any thread, and it takes as long as reading that much of the file does. `shouldStop` is asked
 * throughout; when it says so, or on any failure, `target` is deleted. Proven, and measured, in
 * tools/split_spike.
 */
CutVideo cutVideo(const juce::File& source, const juce::File& target, double fromSec, double toSec,
                  const std::function<bool()>& shouldStop);

} // namespace quarry::sampler

#endif // JUCE_WINDOWS
