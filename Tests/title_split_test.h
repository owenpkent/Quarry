//
// Splitting a recording where the window's title changed, and the filing underneath it: sound
// read where it lies in memory, and what is said and kept when a disk will not take it.
//

#ifndef QUARRY_TITLE_SPLIT_TEST_H
#define QUARRY_TITLE_SPLIT_TEST_H

#include <cmath>
#include <atomic>
#include <thread>
#include <iostream>
#include <random>
#include <tuple>
#include <vector>

#include "Sampler/NewestJob.h"
#include "Sampler/NowPlaying.h"
#include "Sampler/TakeAudio.h"
#include "Sampler/TakeFiler.h"
#include "Sampler/LibraryBrowse.h"
#include "Sampler/TitleSplit.h"
#include "UIDefines.h"

namespace title_split_test_utils
{
using namespace quarry::sampler;

static int failures = 0;

static void check(bool condition, const std::string& what)
{
    if (! condition)
    {
        std::cout << "  FAILED: " << what << std::endl;
        ++failures;
    }
}

constexpr double rate = 8000.0; // low, so that minutes of sound are quick to make and to read

/** Stretches of steady noise, given as { seconds, amplitude }, held the way a take is. */
static TakeAudio makeTake(const std::vector<std::pair<double, float>>& stretches, double sampleRate = rate)
{
    TakeAudio audio;
    audio.setChannels(2);
    std::mt19937 random(7);
    std::uniform_real_distribution<float> noise(-1.0f, 1.0f);

    for (const auto& [length, amplitude] : stretches)
    {
        std::vector<float> left((size_t) (length * sampleRate)), right(left.size());

        for (size_t i = 0; i < left.size(); ++i)
        {
            left[i] = noise(random) * amplitude;
            right[i] = noise(random) * amplitude;
        }

        // In uneven runs, as a sound card hands them over.
        for (size_t at = 0; at < left.size();)
        {
            const auto count = juce::jmin((size_t) 441, left.size() - at);
            const float* run[2] = { left.data() + at, right.data() + at };
            audio.append(run, 2, (int) count);
            at += count;
        }
    }

    return audio;
}

/** "a 0-10 b 10-20": which title each piece got and where it lies, to the nearest second. */
static std::string planned(const TakeAudio& audio, const std::vector<std::pair<double, const char*>>& changes,
                           const char* first)
{
    juce::StringArray titles { first };
    std::vector<TitleMark> marks;

    for (const auto& [at, title] : changes)
    {
        marks.push_back({ at, title });
        titles.add(title);
    }

    juce::StringArray out;

    for (const auto& piece : planPieces(audio, marks, titles, rate))
        out.add(titles[piece.titleIndex] + " " + juce::String(juce::roundToInt((double) piece.from / rate)) + "-"
                + juce::String(juce::roundToInt((double) piece.to / rate)));

    return out.joinIntoString(" ").toStdString();
}

static void checkPlan(const std::string& got, const std::string& wanted, const std::string& what)
{
    check(got == wanted, what + " (got \"" + got + "\", wanted \"" + wanted + "\")");
}

/** A disk with room for so many bytes. */
class SmallDisk : public juce::OutputStream
{
public:
    /** `forGood` is how a file behaves: once a write has failed, no other succeeds. */
    SmallDisk(juce::MemoryBlock& into, size_t room, bool forGood = false) : block(into), limit(room), lasting(forGood) { block.reset(); }

    void flush() override {}
    juce::int64 getPosition() override { return position; }
    bool setPosition(juce::int64 to) override { position = to; return true; }

    bool write(const void* data, size_t count) override
    {
        if (failed || (size_t) position + count > limit)
        {
            failed = lasting;
            return false;
        }

        block.ensureSize((size_t) position + count, true);
        block.copyFrom(data, (int) position, count);
        position += (juce::int64) count;
        return true;
    }

private:
    juce::MemoryBlock& block;
    size_t limit;
    bool lasting, failed = false;
    juce::int64 position = 0;
};

/** A file on a disk with room for so many more bytes. */
class SmallDiskFile : public juce::OutputStream
{
public:
    SmallDiskFile(const juce::File& file, juce::int64 room) : stream(file), limit(stream.getPosition() + room) {}

    void flush() override { stream.flush(); }
    juce::int64 getPosition() override { return stream.getPosition(); }
    bool setPosition(juce::int64 to) override { return stream.setPosition(to); }

    bool write(const void* data, size_t count) override
    {
        full = full || stream.getPosition() + (juce::int64) count > limit;
        return ! full && stream.write(data, count);
    }

private:
    juce::FileOutputStream stream;
    juce::int64 limit;
    bool full = false;
};

/** measureLoudness() as it was when it had to have the whole take in one buffer, and made
    another in doubles. LoudnessMeter has to agree with it to the last bit. */
static Loudness wholeBufferLoudness(const float* const* channels, int numChannels, int numSamples,
                                    double sampleRate)
{
    Loudness result;

    if (channels == nullptr || numChannels <= 0 || numSamples <= 0 || sampleRate <= 0.0)
        return result;

    // Sample peak, and the interpolated peak between samples.
    double peak = 0.0;
    double truePeak = 0.0;

    for (int ch = 0; ch < numChannels; ++ch)
    {
        const auto* data = channels[ch];

        for (int i = 0; i < numSamples; ++i)
        {
            peak = juce::jmax(peak, (double) std::fabs(data[i]));

            const auto p0 = (double) data[juce::jmax(0, i - 1)];
            const auto p1 = (double) data[i];
            const auto p2 = (double) data[juce::jmin(numSamples - 1, i + 1)];
            const auto p3 = (double) data[juce::jmin(numSamples - 1, i + 2)];

            for (int step = 1; step < 4; ++step)
            {
                const auto t = (double) step * 0.25;
                const auto interpolated = 0.5 * ((2.0 * p1)
                                                 + (-p0 + p2) * t
                                                 + (2.0 * p0 - 5.0 * p1 + 4.0 * p2 - p3) * t * t
                                                 + (-p0 + 3.0 * p1 - 3.0 * p2 + p3) * t * t * t);
                truePeak = juce::jmax(truePeak, std::fabs(interpolated));
            }
        }
    }

    result.peakDb     = quarry::sampler::detail::toDb(peak);
    result.truePeakDb = quarry::sampler::detail::toDb(juce::jmax(peak, truePeak));

    //==========================================================================
    // Integrated loudness.
    const auto blockSamples = (int) std::llround(sampleRate * 0.4);
    const auto stepSamples  = juce::jmax(1, (int) std::llround(sampleRate * 0.1));

    if (blockSamples <= 0 || numSamples < blockSamples)
        return result; // Shorter than one gating block: there is no integrated value to give.

    // K-weight every channel once, into its own buffer.
    std::vector<std::vector<double>> weighted((size_t) numChannels);

    for (int ch = 0; ch < numChannels; ++ch)
    {
        auto shelf    = quarry::sampler::detail::kWeightingShelf(sampleRate);
        auto highPass = quarry::sampler::detail::kWeightingHighPass(sampleRate);

        auto& out = weighted[(size_t) ch];
        out.resize((size_t) numSamples);

        for (int i = 0; i < numSamples; ++i)
            out[(size_t) i] = highPass.process(shelf.process((double) channels[ch][i]));
    }

    // Channel weights: 1.0 for left, right and centre. Surround would be 1.41, and nothing
    // here produces surround, so anything past the first few channels is weighted 1.0 too
    // rather than guessing at a layout we were never told.
    const auto weightFor = [](int) { return 1.0; };

    std::vector<double> blockLoudness;
    std::vector<double> blockPower;

    for (int start = 0; start + blockSamples <= numSamples; start += stepSamples)
    {
        double summed = 0.0;

        for (int ch = 0; ch < numChannels; ++ch)
        {
            double meanSquare = 0.0;
            const auto& data = weighted[(size_t) ch];

            for (int i = start; i < start + blockSamples; ++i)
                meanSquare += data[(size_t) i] * data[(size_t) i];

            meanSquare /= (double) blockSamples;
            summed += weightFor(ch) * meanSquare;
        }

        if (summed <= 0.0)
            continue;

        blockPower.push_back(summed);
        blockLoudness.push_back(-0.691 + 10.0 * std::log10(summed));
    }

    if (blockPower.empty())
        return result;

    // Absolute gate, then the relative gate 10 LU below what survived it.
    const auto meanPowerAbove = [&](double thresholdLoudness) -> double
    {
        double total = 0.0;
        int counted = 0;

        for (size_t i = 0; i < blockPower.size(); ++i)
        {
            if (blockLoudness[i] > thresholdLoudness)
            {
                total += blockPower[i];
                ++counted;
            }
        }

        return counted > 0 ? total / (double) counted : 0.0;
    };

    const auto absoluteGated = meanPowerAbove(-70.0);

    if (absoluteGated <= 0.0)
        return result;

    const auto relativeThreshold = -0.691 + 10.0 * std::log10(absoluteGated) - 10.0;
    const auto finalPower = meanPowerAbove(juce::jmax(-70.0, relativeThreshold));

    if (finalPower > 0.0)
        result.lufs = (float) (-0.691 + 10.0 * std::log10(finalPower));

    return result;
}
} // namespace title_split_test_utils

inline bool title_split_test()
{
    using namespace title_split_test_utils;
    failures = 0;

    //==========================================================================
    // Reading a take where it lies gives what reading one long buffer gives.
    for (const auto sampleRate : { 11025.0, 44100.0, 48000.0 })
    {
        const auto audio = makeTake({ { 0.3, 0.0f }, { 1.7, 0.4f }, { 0.5, 0.0002f }, { 1.1, 0.9f }, { 0.4, 0.0f } }, sampleRate);
        const auto frames = (int) audio.frames();
        std::vector<std::vector<float>> whole(2);

        audio.forEachRun(0, frames, [&](const float* const* run, int count)
        {
            for (int ch = 0; ch < 2; ++ch)
                whole[(size_t) ch].insert(whole[(size_t) ch].end(), run[ch], run[ch] + count);
            return true;
        });

        check((int) whole[0].size() == frames, "every frame is read once");

        // The whole of it, a middle that starts and ends inside blocks, and the very short.
        for (const auto& [from, to] : std::vector<std::pair<int, int>> { { 0, frames }, { 12345, frames - 777 }, { 500, 501 }, { 500, 502 }, { 500, 503 } })
        {
            const float* pointers[2] = { whole[0].data() + from, whole[1].data() + from };
            const auto was = wholeBufferLoudness(pointers, 2, to - from, sampleRate);
            const auto is = audio.loudness(from, to, sampleRate);

            check(was.peakDb == is.peakDb && was.truePeakDb == is.truePeakDb && was.lufs == is.lufs,
                  "loudness read in runs is identical, " + std::to_string(to - from) + " frames at " + std::to_string((int) sampleRate));

            const auto a = findTrimBounds(pointers, 2, to - from, -60.0f, 100);
            const auto b = audio.trimBounds(from, to, -60.0f, 100);
            check(a.startSample == b.startSample && a.endSample == b.endSample && a.foundSound == b.foundSound,
                  "trimming read in runs is identical");
        }
    }

    //==========================================================================
    // Which titles count as a change.
    {
        TitleWatch watch("chrome.exe", "(413) First Song - YouTube - Google Chrome");

        check(! watch.see("(414) First Song - YouTube - Google Chrome", 1.0), "a notification count is not a change");
        check(! watch.see("(414) First Song - YouTube - Google Chrome", 9.0), "however long it stays");
        check(! watch.see("Second Song - YouTube - Google Chrome", 10.0), "a new title is not accepted at once");
        check(! watch.see("", 10.5), "an empty title says nothing");
        check(! watch.see("(1) Second Song - YouTube - Google Chrome", 11.0), "and does not restart the wait");

        const auto mark = watch.see("(1) Second Song - YouTube - Google Chrome", 12.0);
        check(mark && mark->atSeconds == 10.0, "accepted once it has held, and dated from when it appeared");
        check(mark && mark->title.contains("Second Song"), "with its title");
        check(! watch.see("Second Song - YouTube - Google Chrome", 20.0), "and only once");
    }
    {
        TitleWatch watch("app.exe", "A");
        check(! watch.see("B", 1.0) && ! watch.see("A", 2.0) && ! watch.see("B", 2.5) && ! watch.see("A", 5.0),
              "a title that comes and goes never happened");
        check(! watch.see("B", 6.0) && ! watch.see("C", 7.0) && ! watch.see("C", 8.5), "a title on the way to another is skipped");
        const auto mark = watch.see("C", 9.0);
        check(mark && mark->title == "C" && mark->atSeconds == 7.0, "and the one that stays is dated from itself");
    }

    {
        // Two artists, and a title that says neither.
        const auto song = [](double at, const char* artist, const char* title)
        {
            return TitleMark { at, {}, PlayingTrack { title, artist, {} } };
        };
        const auto north = song(0.0, "North", "Intro - Live");
        const auto south = song(9.0, "South", "Intro - Live");
        check(mediaName("North", "Intro - Live") != mediaName("South", "Intro - Live"), "each is called by its artist");

        TitleWatch watch("chrome.exe", north);
        check(! watch.see(song(5.0, "North", "Intro - Live")), "the same song is not a change");
        check(! watch.see(south), "another artist's is not accepted at once");
        const auto mark = watch.see(song(11.0, "South", "Intro - Live"));
        check(mark && mark->atSeconds == 9.0 && mark->song && mark->song->artist == "South",
              "but it is a change, and keeps its own artist");
        check(identityOf(north, "chrome.exe") != identityOf(south, "chrome.exe"), "so the two are never joined as one");
        check(! watch.see("", 20.0), "nothing said is not a change after a song either");
    }

    {
        // What the take started with, when that is only known after it started.
        const auto title = [](double at, const char* text) { return TitleMark { at, text, {} }; };
        const TitleMark song { 1.0, {}, PlayingTrack { "First Song", "North", {} } };
        const TitleMark lateSong { 40.0, {}, PlayingTrack { "First Song", "North", {} } };

        check(namesOpening(title(0.0, ""), true, false, title(0.3, "First"), "a.exe"), "a blank title that is filled in is no change");
        check(namesOpening(title(0.0, ""), true, true, lateSong, "a.exe"), "nor is the first song under a blank one, however late");
        check(! namesOpening(title(0.0, ""), true, false, title(0.3, ""), "a.exe"), "still blank says nothing");
        check(namesOpening(title(0.0, "Page"), true, true, song, "a.exe"), "the first song, told at once, names the start");
        check(! namesOpening(title(0.0, "Page"), true, true, lateSong, "a.exe"), "told late, it is a change");
        check(! namesOpening(title(0.0, "Page"), true, false, title(0.3, "Other"), "a.exe"), "and so is another title");
        check(! namesOpening(title(0.0, ""), false, false, title(9.0, "Other"), "a.exe"), "nothing is renamed once it has changed");
    }

    //==========================================================================
    // What becomes a file.
    checkPlan(planned(makeTake({ { 20, 0.5f } }), {}, "a"), "a 0-20", "no change is one piece");
    checkPlan(planned(makeTake({ { 30, 0.5f } }), { { 10, "b" }, { 20, "c" } }, "a"), "a 0-10 b 10-20 c 20-30",
              "music that runs on is cut where the title changed");
    checkPlan(planned(makeTake({ { 10, 0.5f }, { 6, 0.0f }, { 14, 0.5f } }), { { 10, "Paused" }, { 16, "a" } }, "a"), "a 0-30",
              "pausing and going on is one piece");
    checkPlan(planned(makeTake({ { 10, 0.5f }, { 6, 0.0f }, { 14, 0.5f } }), { { 10, "Paused" }, { 16, "b" } }, "a"), "a 0-10 b 16-30",
              "a silent piece between two others is not filed");
    checkPlan(planned(makeTake({ { 10, 0.5f }, { 10, 0.0f } }), { { 10, "Paused" } }, "a"), "a 0-20", "nor is one at the end");
    checkPlan(planned(makeTake({ { 10, 0.0f }, { 20, 0.5f } }), { { 10, "b" } }, "a"), "b 0-30", "or at the start: the one take left is all of the recording");

    // Far below the loudest, but there, and it would be kept if it had been recorded alone.
    checkPlan(planned(makeTake({ { 10, 1.0f }, { 10, 0.0005f }, { 10, 0.5f } }), { { 10, "b" }, { 20, "c" } }, "a"),
              "a 0-10 b 10-20 c 20-30", "a loud track does not cost its quiet neighbour its file");

    // The title comes back ten seconds after the music does. What is under it has sound, and
    // nothing says it is not a track of its own, so it is filed as one and none of it is lost.
    checkPlan(planned(makeTake({ { 30, 0.5f }, { 20, 0.0f }, { 40, 0.5f } }), { { 30, "Paused" }, { 60, "a" } }, "a"),
              "a 0-30 Paused 30-60 a 60-90", "a title that comes back late leaves a piece of its own");
    checkPlan(planned(makeTake({ { 30, 0.5f } }), { { 10, "b" }, { 13, "a" } }, "a"), "a 0-30", "a short visit elsewhere leaves one piece");
    checkPlan(planned(makeTake({ { 30, 0.5f } }), { { 10, "b" }, { 13, "c" } }, "a"), "a 0-13 c 13-30", "a short piece joins the one before");
    checkPlan(planned(makeTake({ { 30, 0.5f } }), { { 3, "b" } }, "a"), "b 0-30", "a short first piece joins the one after, which names it");
    checkPlan(planned(makeTake({ { 4, 0.5f } }), { { 3, "b" } }, "a"), "a 0-4", "a short recording stays whole, under what it mostly was");
    checkPlan(planned(makeTake({ { 20, 0.0f } }), { { 10, "b" } }, "a"), "a 0-20", "a recording with no sound at all is one piece");
    checkPlan(planned(makeTake({ { 60, 0.5f } }), { { 8, "b" }, { 9, "a" }, { 10, "b" }, { 11, "a" }, { 12, "b" }, { 13, "a" } }, "a"),
              "a 0-60", "a title that flickers does not fill the library");
    check(planPieces(TakeAudio(), {}, { "a" }, rate).empty(), "nothing recorded is no pieces");

    {
        // The title changes 0.8 s before the sound stops, and 1.4 s after.
        const auto audio = makeTake({ { 10, 0.5f }, { 0.4, 0.0f }, { 20, 0.5f } });
        const auto cut = [&](double at) { return (double) planPieces(audio, { { at, "b" } }, { "a", "b" }, rate)[0].to / rate; };

        check(cut(9.2) > 10.0 && cut(9.2) < 10.4, "an early title is moved to the gap");
        check(cut(11.6) > 10.0 && cut(11.6) < 10.4, "and so is a late one");
        check(std::abs(cut(15.0) - 15.0) < 0.001, "with no gap in reach the title decides");
    }
    {
        // Two changes with one gap between them. Each keeps its own side of the other.
        const auto audio = makeTake({ { 10, 0.5f }, { 0.4, 0.0f }, { 20, 0.5f } });
        const auto pieces = planPieces(audio, { { 9.5, "b" }, { 10.9, "c" }, { 11.0, "d" } }, { "a", "b", "c", "d" }, rate);
        auto ordered = true;

        for (size_t i = 0; i < pieces.size(); ++i)
            ordered = ordered && pieces[i].from < pieces[i].to && (i == 0 || pieces[i].from >= pieces[i - 1].to);

        check(ordered && pieces.back().to == audio.frames(), "cuts never cross");
    }

    //==========================================================================
    // No sound is lost. Whatever was recorded, everything outside the stretches that are filed is
    // silence, and no stretch is filed twice.
    {
        std::mt19937 random(11);
        const auto pick = [&](int count) { return (int) (random() % (unsigned) count); };
        const float levels[] = { 0.0f, silenceFloor * 0.99f, silenceFloor * 1.5f, 0.0005f, 1.0f };
        const char* names[] = { "a", "b", "c", "Paused" };
        auto divided = 0, sound = 0, lost = 0, twice = 0;

        for (int round = 0; round < 300; ++round)
        {
            std::vector<std::pair<double, float>> stretches;
            std::vector<TitleMark> marks;
            juce::StringArray titles { "a" };
            double at = 0.0;

            for (int i = 0, count = 2 + pick(5); i < count; ++i)
            {
                stretches.push_back({ 0.5 + pick(24) * 0.5, levels[pick(5)] });
                at += stretches.back().first;

                // Near the change in the sound, on either side of it, as real titles are.
                if (i + 1 < count && pick(4) != 0)
                {
                    const auto when = juce::jmax(marks.empty() ? 0.0 : marks.back().atSeconds, at + (pick(5) - 2) * 0.6);
                    marks.push_back({ when, names[pick(4)] });
                    titles.add(marks.back().title);
                }
            }

            if (marks.empty())
                continue;

            const auto audio = makeTake(stretches);
            const auto heard = [&](std::int64_t from, std::int64_t to) { return from < to && audio.peak(from, to) >= silenceFloor; };
            const auto pieces = planPieces(audio, marks, titles, rate);
            std::int64_t done = 0;

            for (const auto& piece : pieces)
            {
                const auto kept = trimmed(audio, piece.from, piece.to, rate, Trim::silenceOnly);
                twice += piece.from + kept.startSample < done;
                lost += heard(done, piece.from + kept.startSample);
                done = piece.from + kept.endSample;
            }

            lost += heard(done, audio.frames());
            divided += pieces.size() > 1;
            sound += heard(0, audio.frames());
        }

        check(divided > 100 && sound > 200, "enough of the recordings made up had sound and were divided, "
                                                + std::to_string(divided) + " of " + std::to_string(sound));
        check(lost == 0, "no sound is left out of the files, " + std::to_string(lost) + " times");
        check(twice == 0, "and none is in two of them");
    }

    //==========================================================================
    // What an application says it is playing.
    {
        check(isPlayerOf("Chrome", "chrome.exe") && isPlayerOf("MSEdge", "msedge.exe") && isPlayerOf("Spotify.exe", "Spotify.exe"),
              "a session is matched to its application");
        check(isPlayerOf("SpotifyAB.SpotifyMusic_zpdnekdrzrea0!Spotify", "Spotify.exe") && isPlayerOf("Chrome.UserData.Profile1", "chrome.exe"),
              "by a whole word of a longer name");
        check(! isPlayerOf("Chromium", "chrome.exe") && ! isPlayerOf("Chrome", "msedge.exe") && ! isPlayerOf("308046B0AF4A39CB", "firefox.exe"),
              "and a near miss is no match");
        check(! isPlayerOf("Some.Thing_1!App", "app.exe") && ! isPlayerOf("Chrome", "") && ! isPlayerOf("", "chrome.exe"),
              "nor is a word that many have, or none");

        check(mediaName("Some Band", "First Song") == "Some Band - First Song", "a song is called by artist and title");
        check(mediaName("SomeBandVEVO", "Some Band - First Song") == "Some Band - First Song", "once, when the title has both");
        check(mediaName("Some Band - Topic", "Some Band - First Song") == "Some Band - First Song", "and from a channel of theirs");
        check(mediaName("First Song", "Some Band: first song") == "Some Band: first song", "however it is written");
        check(mediaName("North", "Intro - Live") == "North - Intro - Live", "a dash in the title is not an artist");
        check(mediaName("Introverts", "Intro - Live") == "Introverts - Intro - Live" && mediaName("Art", "Artful - Live") == "Art - Artful - Live",
              "and part of a word is not a name");
        check(mediaName("", "First Song") == "First Song" && mediaName("Some Band", "") == "", "or by what there is");
    }

    //==========================================================================
    // When a take is not divided although it was asked for.
    {
        const SplitChances good { false, true, false, true };
        check(whyOneTake(good).isEmpty(), "a tagged window is divided");

        auto without = good;
        without.everything = true;
        check(whyOneTake(without).contains("everything"), "everything is not");
        without = good;
        without.hasWindow = without.tagged = false;
        check(whyOneTake(without).contains("no window"), "nor is a source with no window");
        without = good;
        without.withPicture = true;
        check(whyOneTake(without).contains("picture"), "nor one with a picture");
        without = good;
        without.tagged = false;
        check(whyOneTake(without).contains("followed"), "nor a window that took no tag");

        check(splitProgress(true, true, 1) == ", song 2 (now playing)", "the status line counts songs");
        check(splitProgress(true, false, 0) == ", title 1 (window title)", "or titles");
        check(splitProgress(false, true, 1).contains("closed") && ! splitProgress(false, true, 1).contains("now playing"),
              "and says so when the window has gone");
    }

    //==========================================================================
    // Filing.
    const auto root = juce::File::createTempFile("quarry-title-split");
    root.deleteFile();
    root.createDirectory();

    const auto describe = [](const juce::String& title)
    {
        SampleMetadata about;
        about.capturedAt = juce::Time(2026, 11, 23, 12, 30, 15);
        about.source.processName = "app.exe";
        about.source.windowTitle = title;
        return about;
    };

    juce::AudioFormatManager formats;
    formats.registerBasicFormats();

    {
        const auto audio = makeTake({ { 10, 0.5f }, { 1, 0.0f }, { 9, 0.5f } });
        auto about = describe("Second");
        about.split.recording = "abc";
        about.split.index = 2;
        about.split.count = 2;
        about.split.startSec = 10.5;
        about.split.endSec = 20.0;

        const auto from = (std::int64_t) (10.5 * rate);
        const auto filed = fileTake(audio, from, audio.frames(), rate, about, juce::Image(juce::Image::RGB, 8, 8, true), root);
        check(filed.ok && filed.message.startsWith("Kept 9."), "a piece is filed");
        check(filed.metadata.trim.foundSound && std::abs(filed.metadata.trim.startSec - 0.498) < 0.001, "and trimmed from its own start");

        const std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(filed.audioFile));
        check(reader != nullptr && reader->lengthInSamples == (juce::int64) std::llround(9.002 * rate) && reader->numChannels == 2,
              "to the length it says");

        if (reader != nullptr)
        {
            juce::AudioBuffer<float> back(2, (int) reader->lengthInSamples);
            reader->read(&back, 0, back.getNumSamples(), 0, true, true);
            auto same = true;
            int at = 0;

            audio.forEachRun(audio.frames() - reader->lengthInSamples, audio.frames(), [&](const float* const* run, int count)
            {
                for (int i = 0; i < count; ++i, ++at)
                    same = same && back.getSample(0, at) == run[0][i] && back.getSample(1, at) == run[1][i];
                return true;
            });
            check(same, "with exactly the samples that were recorded");
        }

        const auto sidecar = juce::JSON::parse(filed.sidecarFile);
        const auto split = sidecar.getProperty("split", juce::var());
        check(split.getProperty("recording", {}).toString() == "abc" && (int) split.getProperty("index", {}) == 2
                  && (double) split.getProperty("startSec", {}) == 10.5, "the sidecar says which part of what it is");
        check(! describe("x").toJson().contains("\"split\""), "a take that was not divided has no split block");

        auto song = describe("");
        song.media.known = true;
        song.media.title = "First Song";
        song.media.artist = "Some Band";
        const auto named = fileTake(audio, 0, from, rate, song, {}, root);
        check(named.ok && named.audioFile.getFileName().startsWith("Some Band - First Song 2026-12-23"), "a song that is known names the file");
        const auto media = juce::JSON::parse(named.sidecarFile).getProperty("media", {});
        check(media.getProperty("title", {}).toString() == "First Song" && media.getProperty("artist", {}).toString() == "Some Band", "and is in the sidecar");
        named.audioFile.deleteFile();
        named.sidecarFile.deleteFile();

        // The same title by two artists, filed, read back, shown and searched for.
        {
            const auto shelf = root.getChildFile("two artists");

            for (const auto* artist : { "North", "South" })
            {
                song.media.title = "Intro - Live";
                song.media.artist = artist;
                const auto one = fileTake(audio, 0, from, rate, song, {}, shelf);
                check(one.ok && one.audioFile.getFileName().startsWith(juce::String(artist) + " - Intro - Live 2026-12-23"), "the file says whose it is");
            }

            const auto all = SampleLibrary::scan(shelf);
            check(all.size() == 2, "both are in the library");

            for (const auto* artist : { "North", "South" })
            {
                const auto found = SampleLibrary::filter(all, artist);
                check(found.size() == 1 && browse::takeTitle(found.front()) == juce::String(artist) + " - Intro - Live", "the row says it, and search finds that one");
            }

            // A song that is called what the application is, and one that ends like a site's page.
            for (const auto* title : { "Chrome", "Goodbye - Google Chrome" })
            {
                song.media.title = title;
                song.media.artist = "East";
                song.source.processName = "chrome.exe";
                const auto one = fileTake(audio, 0, from, rate, song, {}, shelf);
                const auto found = SampleLibrary::filter(SampleLibrary::scan(shelf), title);
                check(one.audioFile.getFileName().startsWith("East - " + juce::String(title) + " 2026-12-23"), "a song keeps its whole name in the file's");
                check(! found.empty() && std::any_of(found.begin(), found.end(), [&](const LibraryEntry& entry) { return browse::takeTitle(entry) == "East - " + juce::String(title); }),
                      "and in the row");
            }

            // Found by what the application called the artist, when that is not in the name.
            song.media.title = "Some Band - First Song";
            song.media.artist = "SomeBandVEVO";
            check(fileTake(audio, 0, from, rate, song, {}, shelf).ok, "a channel's song is filed");
            const auto channel = SampleLibrary::filter(SampleLibrary::scan(shelf), "somebandvevo");
            check(channel.size() == 1 && browse::takeTitle(channel.front()) == "Some Band - First Song", "and found by the channel");
        }
        check(filed.audioFile.withFileExtension("png").existsAsFile()
                  && sidecar.getProperty("source", {}).getProperty("screenshot", {}).toString() == filed.audioFile.withFileExtension("png").getFileName(),
              "its picture is beside it");

        const auto again = fileTake(audio, from, audio.frames(), rate, about, {}, root);
        check(again.ok && again.audioFile != filed.audioFile, "the same name twice does not overwrite");
    }

    // Two takes of one title in one second, as from two Quarrys. Neither may touch the other's files.
    {
        const auto level = [&](float value)
        {
            TakeAudio audio;
            audio.setChannels(1);
            const std::vector<float> run((size_t) rate, value);
            const float* pointers[1] = { run.data() };
            audio.append(pointers, 1, (int) run.size());
            return audio;
        };
        const auto by = [&](const char* process)
        {
            auto about = describe("Same Song");
            about.source.processName = process;
            return about;
        };
        // Its own sound and nothing else in the wav, and its own name in the sidecar.
        const auto whole = [&](const FiledTake& take, float value, const char* process)
        {
            const std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(take.audioFile));

            if (! take.ok || reader == nullptr || reader->lengthInSamples != (juce::int64) rate)
                return false;

            juce::AudioBuffer<float> back(1, (int) rate);
            reader->read(&back, 0, (int) rate, 0, true, false);
            return back.getSample(0, 0) == value && back.getSample(0, (int) rate - 1) == value
                && juce::JSON::parse(take.sidecarFile).getProperty("source", {}).getProperty("processName", {}).toString() == process;
        };
        const auto a = level(0.25f), b = level(0.5f);

        // A finishes just as B, which has settled on its name, is about to open the file. B then has a
        // whole disk, room for a header and nothing more, or no room at all.
        for (const auto room : { (juce::int64) 1 << 40, (juce::int64) 1500, (juce::int64) 0 })
        {
            const auto shelf = root.getChildFile("same second " + juce::String(room));
            FiledTake first;
            const auto second = fileTake(b, 0, b.frames(), rate, by("b.exe"), {}, shelf, nullptr, Trim::farBelowPeak, [&](const juce::File& file)
            {
                first = fileTake(a, 0, a.frames(), rate, by("a.exe"), {}, shelf);
                return std::make_unique<SmallDiskFile>(file, room);
            });

            const auto what = " (room for " + std::to_string(room) + ")";
            check(whole(first, 0.25f, "a.exe"), "the take that finished first is all there" + what);
            check(first.audioFile != second.audioFile, "and is not the other one" + what);
            check(room > 1500 ? whole(second, 0.5f, "b.exe") : ! second.ok && ! second.audioFile.exists(), "which is itself, or says it failed" + what);
            check(shelf.findChildFiles(juce::File::findFiles, true, "*.wav").size() == (room > 1500 ? 2 : 1), "and leaves nothing behind" + what);
        }

        // And with nobody taking turns.
        {
            constexpr int rounds = 25, together = 4;
            const auto shelf = root.getChildFile("together");
            const char* names[together] = { "a.exe", "b.exe", "c.exe", "d.exe" };
            std::vector<TakeAudio> sounds;

            for (int i = 0; i < together; ++i)
                sounds.push_back(level(0.1f * (float) (i + 1)));

            std::vector<FiledTake> takes((size_t) (rounds * together));

            for (int round = 0; round < rounds; ++round)
            {
                std::atomic<int> ready { 0 };
                std::vector<std::thread> threads;

                // A File of its own for each: asking Windows about one rewrites its text, const or not.
                for (int i = 0; i < together; ++i)
                    threads.emplace_back([&, round, i, mine = shelf]
                    {
                        for (++ready; ready < together;)
                            std::this_thread::yield();

                        takes[(size_t) (round * together + i)] = fileTake(sounds[(size_t) i], 0, sounds[(size_t) i].frames(), rate, by(names[i]), {}, mine);
                    });

                for (auto& thread : threads)
                    thread.join();
            }

            int right = 0;
            juce::StringArray paths;

            for (int i = 0; i < rounds * together; ++i)
            {
                right += whole(takes[(size_t) i], 0.1f * (float) (i % together + 1), names[i % together]) ? 1 : 0;
                paths.addIfNotAlreadyThere(takes[(size_t) i].audioFile.getFullPathName());
            }

            check(right == rounds * together && paths.size() == right,
                  "takes saved at the same moment are each whole: " + std::to_string(right) + " of " + std::to_string(rounds * together)
                      + ", in " + std::to_string(paths.size()) + " files");
        }
    }

    // A finished picture outlives whatever goes wrong with the take it belongs to.
    {
        const auto audio = makeTake({ { 2, 0.5f } });
        const auto captures = root.getChildFile("pictures");
        captures.createDirectory();

        const auto finished = [&](const juce::String& content)
        {
            CompanionVideo video;
            video.tempFile = captures.getChildFile(".quarry-picture-test.mp4.part");
            video.tempFile.replaceWithText(content);
            return video;
        };
        const auto stop = [&](const CompanionVideo& video)
        {
            const auto about = describe("Film");
            auto take = fileTake(audio, 0, audio.frames(), rate, about, {}, captures, &video);
            keepPicture(take, &video, about.capturedAt);
            return take;
        };

        const auto first = finished("first");
        const auto good = stop(first);
        check(good.ok && good.videoFile.loadFileAsString() == "first" && good.looseVideo == juce::File() && ! first.tempFile.exists(),
              "a picture is filed beside its sound, and nothing is left over");
        check(filedStatus(good).startsWith("Kept 2.00 s  ->  Film"), "and the status line says what was kept");

        // The wav is deleted and its picture is not: the next take gets the name.
        good.audioFile.deleteFile();
        const auto second = stop(finished("second"));
        check(second.ok && good.videoFile.loadFileAsString() == "first" && second.looseVideo.loadFileAsString() == "second",
              "a take does not replace another's picture, and keeps its own");
        check(filedStatus(second).contains(second.looseVideo.getFileName()), "and says where it is");

        // Nothing of the sound can be written.
        const auto month = captures.getChildFile(dateFolder(describe("Film").capturedAt));
        check(month.deleteRecursively() && month.replaceWithText("not a folder"), "the month's folder cannot be made");
        const auto third = stop(finished("third"));
        check(! third.ok && third.looseVideo.loadFileAsString() == "third" && third.looseVideo != second.looseVideo
                  && third.looseVideo.hasFileExtension("mp4") && second.looseVideo.loadFileAsString() == "second",
              "a take that cannot be written leaves its picture, under a name of its own");
        check(filedStatus(third) == "Sound not saved. Picture saved in " + third.looseVideo.getFileName(), "and the status line says both");
        check(filedDetails(third).contains(month.getFullPathName()) && filedDetails(third).contains(third.looseVideo.getFullPathName()),
              "and the paths are there for whoever points at it");

        // Nothing was heard, so fileTake() was never asked.
        FiledTake silent;
        silent.message = "Nothing was captured.";
        const auto fourth = finished("fourth");
        keepPicture(silent, &fourth, juce::Time(2026, 11, 23, 12, 30, 15));
        check(silent.looseVideo.loadFileAsString() == "fourth", "so does a recording with no sound at all");

       #if JUCE_WINDOWS
        // Another program has it open, and it cannot even be renamed. JUCE's own output stream lets
        // others read and nothing else.
        const auto held = finished("fifth");
        {
            juce::FileOutputStream holder(held.tempFile);
            FiledTake stuck;
            keepPicture(stuck, &held, juce::Time(2026, 11, 23, 12, 30, 15));
            check(stuck.looseVideo == held.tempFile, "one that cannot be renamed is reported where it is");
        }
        check(held.tempFile.loadFileAsString() == "fifth", "and is still there");
       #endif

        // Several at the same moment, all wanting the one name. Each has to come out with its own.
        {
            constexpr int rounds = 40, together = 4;
            const auto crowd = root.getChildFile("crowd");
            crowd.createDirectory();
            juce::StringArray wanted;
            std::atomic<int> wrong { 0 };

            for (int round = 0; round < rounds; ++round)
            {
                std::atomic<int> ready { 0 };
                std::vector<std::thread> threads;

                for (int i = 0; i < together; ++i)
                {
                    const auto content = juce::String(round) + "." + juce::String(i);
                    wanted.add(content);

                    threads.emplace_back([&, round, content]
                    {
                        CompanionVideo video;
                        video.tempFile = crowd.getChildFile(content + ".part");
                        video.tempFile.replaceWithText(content);

                        for (++ready; ready < together;)
                            std::this_thread::yield();

                        FiledTake take;
                        keepPicture(take, &video, juce::Time(2026, 11, 23, 12, 0, round % 60));

                        if (take.looseVideo.loadFileAsString() != content || ! take.looseVideo.hasFileExtension("mp4"))
                            ++wrong;
                    });
                }

                for (auto& thread : threads)
                    thread.join();
            }

            juce::StringArray there;

            for (const auto& file : crowd.findChildFiles(juce::File::findFiles, false))
                there.add(file.loadFileAsString());

            there.sort(false);
            wanted.sort(false);
            check(there == wanted, "pictures kept at the same moment do not replace each other: " + std::to_string(there.size())
                                       + " of " + std::to_string(wanted.size()) + " are left");
            check(wrong == 0, "and each is where its take says");
        }

        // A name that is taken after it was looked at is the same as one that was taken before.
        {
            const auto mine = captures.getChildFile("mine.part"), taken = captures.getChildFile("taken.mp4");
            mine.replaceWithText("mine");
            taken.replaceWithText("theirs");
            check(! moveWithoutReplacing(mine, taken) && mine.loadFileAsString() == "mine" && taken.loadFileAsString() == "theirs",
                  "a move to a name that is taken leaves both files");
            check(moveWithoutReplacing(mine, captures.getChildFile("free.mp4")) && ! mine.exists()
                      && captures.getChildFile("free.mp4").loadFileAsString() == "mine", "and to a free one it moves");
        }

        FiledTake none;
        keepPicture(none, nullptr, juce::Time());
        check(none.looseVideo == juce::File(), "a take without a picture has none to keep");
    }

    // What the status line says of a recording that ended by itself.
    {
        FiledTake whole;
        whole.ok = true;
        whole.message = "Kept 10.00 s";
        whole.audioFile = root.getChildFile("a.wav");
        check(filedStatus(whole, {}, "The time limit was reached.") == "The time limit was reached. Kept 10.00 s  ->  a.wav",
              "all saved: why it stopped, then what was kept");
        check(filedStatus(whole, "the window closed", {}) == "Kept 10.00 s. No picture: the window closed  ->  a.wav", "a missing picture is said");
        check(filedDetails(whole).isEmpty(), "a take that is all there needs no more words");

        auto partial = whole;
        partial.ok = false;
        partial.message = "Only the first 4.1 s of 10.0 s saved";
        partial.details = "The disk may be full.";
        check(filedStatus(partial) == partial.message + "  ->  a.wav", "a partial save says so when Stop was pressed");
        check(filedStatus(partial, {}, "The time limit was reached.") == partial.message + ". The time limit was reached  ->  a.wav",
              "and when the recording ended by itself, before why");

        check(filedStatus(std::vector<FiledTake> { whole }, "The time limit was reached.") == filedStatus(whole, {}, "The time limit was reached."),
              "a divided take of one piece reads like any other");
        check(filedStatus(std::vector<FiledTake> { whole, whole, whole }, "The time limit was reached.") == "The time limit was reached. Kept 3 takes",
              "one of several is counted");
        const auto some = filedStatus(std::vector<FiledTake> { whole, partial }, "The time limit was reached.");
        check(some == partial.message + ". 1 of 2 takes kept. The time limit was reached",
              "and a piece that was not saved is said first, whatever ended it");
        check(filedDetails(std::vector<FiledTake> { whole, partial }) == filedDetails(partial), "with its own details");

        check(filedDetails(partial).contains("full") && filedDetails(partial).contains(partial.audioFile.getFullPathName()), "with where it is");

        // Laid out as the page draws it: two lines, in the narrow window and in the rail. A long title
        // may push its own name off the end, and nothing else.
        const auto fits = [](const juce::String& text, const juce::String& part)
        {
            // The font draws "fi" as one glyph, which reports only the f.
            const auto solid = [](const juce::String& s) { return s.removeCharacters(" ").replace("fi", "f"); };
            auto everywhere = true;

            for (const auto width : { 276.0f, 328.0f })
            {
                juce::GlyphArrangement glyphs;
                glyphs.addFittedText(UIDefines::LABEL_FONT(), text, 0.0f, 0.0f, width, 34.0f, juce::Justification::bottomLeft, 2);
                juce::String drawn;

                for (int i = 0; i < glyphs.getNumGlyphs(); ++i)
                    if (! glyphs.getGlyph(i).isWhitespace())
                        drawn << glyphs.getGlyph(i).getCharacter();

                everywhere = everywhere && drawn.contains(solid(part));
            }

            return everywhere;
        };
        auto longest = partial;
        longest.audioFile = root.getChildFile("A live performance at the Royal Festival Hall in London 2026-12-23 100000.wav");

        FiledTake lost;
        lost.message = "Sound not saved";
        lost.looseVideo = root.getChildFile("Recovered picture 2026-12-23 100000.mp4");

        auto both = longest;
        both.looseVideo = lost.looseVideo;

        FiledTake refused;
        refused.message = "Sound not saved";
        refused.details = "Could not create " + root.getFullPathName();
        const std::vector<FiledTake> divided { whole, refused, longest };

        // Every reason a recording ends by itself.
        for (const juce::String why : { "Stopped: time limit reached", "The audio stream stopped: the application may have closed." })
        {
            const auto reason = why.trimCharactersAtEnd(".");
            check(fits(filedStatus(longest, {}, why), partial.message + ". " + reason), "what was saved and why it stopped can both be read");
            check(fits(filedStatus(lost, {}, why), lost.looseVideo.getFileName() + ". " + reason), "so can the name of a picture that was kept");
            check(fits(filedStatus(both, {}, why), lost.looseVideo.getFileName()), "even when some of the sound was saved too");
            check(fits(filedStatus(divided, why), "Sound not saved. 1 of 3 takes kept. " + reason), "and a divided take's failure, count and reason");
            check(fits(filedStatus(std::vector<FiledTake> { whole, longest }, why), longest.message + ". 1 of 2 takes kept. " + reason), "whichever failure it is");
        }

        check(filedDetails(divided).contains(refused.details) && filedDetails(divided).contains(longest.audioFile.getFullPathName()), "and the paths are in the details");
    }

    // A quiet track between loud ones, one long enough for a file of its own and one that is not, and
    // one at the end, which leaves a single piece. Put back together from the files, frame by frame.
    for (const auto& [quiet, after, wanted] : std::vector<std::tuple<double, double, size_t>> { { 10, 12, 3 }, { 4, 12, 2 }, { 4, 0, 1 } })
    {
        const auto what = " (" + std::to_string((int) quiet) + " s, then " + std::to_string((int) after) + " s)";
        std::vector<std::pair<double, float>> stretches { { 12, 1.0f }, { quiet, 0.0005f } };
        std::vector<TitleMark> marks { { 12, "b" } };
        juce::StringArray titles { "a", "b" };

        if (after > 0.0)
        {
            stretches.push_back({ after, 0.5f });
            marks.push_back({ 12 + quiet, "c" });
            titles.add("c");
        }

        const auto audio = makeTake(stretches);
        const auto pieces = planPieces(audio, marks, titles, rate);
        check(pieces.size() == wanted, "a quiet track makes the files it should" + what);

        std::vector<float> was, is;
        audio.forEachRun(0, audio.frames(), [&](const float* const* run, int count)
        {
            was.insert(was.end(), run[0], run[0] + count);
            return true;
        });

        for (const auto& piece : pieces)
        {
            const auto filed = fileTake(audio, piece.from, piece.to, rate, describe("quiet"), {}, root, nullptr, Trim::silenceOnly);
            const std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(filed.audioFile));
            check(filed.ok && reader != nullptr, "and they are filed" + what);

            if (reader == nullptr)
                continue;

            juce::AudioBuffer<float> back(2, (int) reader->lengthInSamples);
            reader->read(&back, 0, back.getNumSamples(), 0, true, true);
            is.insert(is.end(), back.getReadPointer(0), back.getReadPointer(0) + back.getNumSamples());
        }

        check(was == is, "with every frame of the recording, once" + what);
    }
    {
        // Without a title change, what is far below the loudest is still left off the end.
        const auto audio = makeTake({ { 12, 1.0f }, { 4, 0.0005f } });
        const auto kept = trimmed(audio, 0, audio.frames(), rate, Trim::farBelowPeak);
        const auto was = audio.trimBounds(0, audio.frames(), -60.0f, (int) (rate * 0.002));
        check(kept.endSample == was.endSample && kept.startSample == was.startSample && kept.endSample < (std::int64_t) (12.1 * rate),
              "a take that was not divided is trimmed as it always was");
    }

    //==========================================================================
    // A disk that will not take it.
    {
        const auto audio = makeTake({ { 60, 0.5f } });
        juce::MemoryBlock all, some;
        const auto full = writeWav(std::make_unique<SmallDisk>(all, 100000000), audio, 0, audio.frames(), rate, {});
        check(full.frames == audio.frames() && full.headerBytes > 0
                  && (std::int64_t) all.getSize() >= full.headerBytes + full.frames * 8, "a wav that fits is all there");

        const auto part = writeWav(std::make_unique<SmallDisk>(some, 1000000), audio, 0, audio.frames(), rate, {});
        check(part.frames > 0 && part.frames < audio.frames(), "a full disk is noticed, not reported as written");

        const std::unique_ptr<juce::AudioFormatReader> reader(
            juce::WavAudioFormat().createReaderFor(new juce::MemoryInputStream(some, false), true));
        check(reader != nullptr && reader->lengthInSamples == part.frames, "and what did fit is still a wav");

        // As a real file does it: the header cannot be put right afterwards either.
        juce::MemoryBlock stuck;
        const auto cutOff = writeWav(std::make_unique<SmallDisk>(stuck, 1000000, true), audio, 0, audio.frames(), rate, {});
        const auto file = root.getChildFile("cut-off.wav");
        const auto framesIn = [&file]() -> std::int64_t
        {
            const std::unique_ptr<juce::AudioFormatReader> r(juce::WavAudioFormat().createReaderFor(file.createInputStream().release(), true));
            return r != nullptr ? (std::int64_t) r->lengthInSamples : -1;
        };
        stuck.append("odd", 3); // part of a frame that did not make it
        file.replaceWithData(stuck.getData(), stuck.getSize());
        check(cutOff.frames > 0 && framesIn() == 0, "a wav cut off for good says it is empty");
        check(repairWav(file, cutOff.headerBytes, cutOff.frames, 2) == cutOff.frames && framesIn() == cutOff.frames, "and is made to say what it holds");
        check((std::int64_t) file.getSize() == cutOff.headerBytes + cutOff.frames * 8, "to the last whole frame");

        const std::unique_ptr<juce::AudioFormatReader> repaired(juce::WavAudioFormat().createReaderFor(file.createInputStream().release(), true));
        juce::AudioBuffer<float> was(2, 1000), is(2, 1000);
        const auto at = cutOff.frames - 1000;
        repaired->read(&is, 0, 1000, at, true, true);
        audio.forEachRun(at, at + 1000, [&, done = 0](const float* const* run, int count) mutable
        {
            for (int ch = 0; ch < 2; ++ch)
                was.copyFrom(ch, done, run[ch], count);
            done += count;
            return true;
        });
        auto same = true;
        for (int i = 0; i < 1000; ++i)
            same = same && was.getSample(0, i) == is.getSample(0, i) && was.getSample(1, i) == is.getSample(1, i);
        check(same, "with the sound as it was");

        file.replaceWithData(all.getData(), all.getSize());
        check(repairWav(file, full.headerBytes, full.frames, 2) == full.frames, "a wav that is whole stays as it is");
        check(file.getSize() == (juce::int64) all.getSize(), "to the byte");

        // The end of it never reached the disk, and the header that says it did cannot be changed.
        file.replaceWithData(all.getData(), all.getSize() - 8000);
        file.setReadOnly(true);
        check(framesIn() == full.frames, "a wav can say it holds more than it does");
        check(repairWav(file, full.headerBytes, full.frames, 2) == full.frames - 1000, "and is not believed when it cannot be put right");
        file.setReadOnly(false);
        check(repairWav(file, full.headerBytes, full.frames, 2) == full.frames - 1000 && framesIn() == full.frames - 1000, "or is, when it can");
    }
    {
        // What was silent before the only take is in its trim, or its picture could not be lined up.
        const auto audio = makeTake({ { 10, 0.0f }, { 3, 0.5f } });
        const auto pieces = planPieces(audio, { { 10.0, "b" } }, { "a", "b" }, rate);
        const auto filed = fileTake(audio, pieces[0].from, pieces[0].to, rate, describe("b"), {}, root);
        check(filed.ok && std::abs(filed.metadata.trim.startSec - 10.0) < 0.01 && std::abs(filed.metadata.audio.durationSec - 3.0) < 0.01,
              "a silent start is trimmed off and written down");
    }
    {
        // The library folder's name is taken by a file, so nothing can be made inside it.
        const auto blocked = root.getChildFile("not-a-folder");
        blocked.replaceWithText("x");
        const auto filed = fileTake(makeTake({ { 2, 0.5f } }), 0, (std::int64_t) (2 * rate), rate, describe("x"), {}, blocked);
        check(! filed.ok && filed.audioFile == juce::File() && filed.message.isNotEmpty(), "a folder that cannot be made is said so");
    }

    root.deleteRecursively();

    //==========================================================================
    // Asking a slow application.
    {
        juce::WaitableEvent begun, release;
        juce::StringArray ran;
        juce::CriticalSection lock;
        const auto note = [&](const char* name) { const juce::ScopedLock l(lock); ran.add(name); };

        NewestJob jobs;
        check(jobs.waitUntilIdle(0), "idle before anything is asked");
        jobs.post([&] { begun.signal(); release.wait(5000); note("first"); });
        check(begun.wait(5000), "the first job starts");
        jobs.post([&] { note("overtaken"); });
        jobs.post([&] { note("newest"); });
        check(! jobs.waitUntilIdle(20), "not idle while one is running");
        release.signal();
        check(jobs.waitUntilIdle(5000), "idle again after");
        const juce::ScopedLock l(lock);
        check(ran.joinIntoString(" ") == "first newest", "only the newest of those waiting ran");
    }
    {
        // One that never answers, as far as anybody closing the page can wait for.
        struct Shared { juce::WaitableEvent begun, release, ended; };
        const auto shared = std::make_shared<Shared>();
        auto abandoned = 0, late = 0;
        const auto before = juce::Time::getMillisecondCounter();
        {
            NewestJob jobs([&abandoned] { ++abandoned; }, 50);
            jobs.post([shared] { shared->begun.signal(); shared->release.wait(10000); shared->ended.signal(); });
            check(shared->begun.wait(5000), "the stuck job starts");
            jobs.post([&late] { ++late; });
        }
        check(juce::Time::getMillisecondCounter() - before < 3000 && abandoned == 1, "a job that is stuck is left behind");
        check(! shared->ended.wait(0), "while it is still running");
        shared->release.signal();
        check(shared->ended.wait(5000), "and ends by itself when it can");
        juce::Thread::sleep(20);
        check(late == 0, "without starting what was waiting");
    }
    {
        // The next take asks on a worker of its own, so it does not wait behind the one before it.
        struct Shared { juce::WaitableEvent begun, release; };
        const auto shared = std::make_shared<Shared>();
        auto worker = std::make_unique<NewestJob>(nullptr, 0);
        worker->post([shared] { shared->begun.signal(); shared->release.wait(10000); });
        check(shared->begun.wait(5000), "a stuck job in one take");
        const auto before = juce::Time::getMillisecondCounter();
        worker.reset();
        check(juce::Time::getMillisecondCounter() - before < 500, "holds up neither the end of it");
        worker = std::make_unique<NewestJob>(nullptr, 0);
        auto ran = false;
        worker->post([&ran] { ran = true; });
        check(worker->waitUntilIdle(5000) && ran, "nor the one after");
        shared->release.signal();
    }
    {
        auto abandoned = 0;
        {
            NewestJob never([&abandoned] { ++abandoned; });
            NewestJob quick([&abandoned] { ++abandoned; });
            quick.post([] {});
        }
        check(abandoned == 0, "one that answers, or was never asked, is not left behind");
    }

    if (failures == 0)
        std::cout << "All title split tests passed" << std::endl;

    return failures == 0;
}

#endif // QUARRY_TITLE_SPLIT_TEST_H
