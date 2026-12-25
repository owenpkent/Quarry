#pragma once

#include <juce_core/juce_core.h>

#include <cmath>
#include <cstdint>
#include <functional>
#include <vector>

//
// The arithmetic behind a captured sample: where the sound starts and stops, how loud it is,
// and what to call the file.
//
// Header-only and juce_core only, deliberately. The recorder that uses this reaches
// juce_audio_formats and the Windows audio stack; none of that can be linked into a test
// runner without dragging the whole plugin in. Everything here is a pure function of its
// inputs, so Tests/sampler_test.h can cover it by including this one header.
//

namespace quarry::sampler
{

/** Where the sound actually is, in samples, within a captured buffer. In 64 bits, because two
    hours at 384 kHz is more samples than an int can count. */
struct TrimBounds
{
    std::int64_t startSample = 0;
    std::int64_t endSample   = 0;   // one past the last sample to keep
    bool foundSound = false;

    std::int64_t length() const noexcept { return juce::jmax((std::int64_t) 0, endSample - startSample); }
};

/** Peak, an estimate of inter-sample peak, and integrated loudness. All in dB, except that
    `lufs` is LUFS. Silence reports -144, not negative infinity, so it survives a JSON round
    trip and sorts sensibly in a library browser. */
struct Loudness
{
    float peakDb     = -144.0f;
    float truePeakDb = -144.0f;
    float lufs       = -144.0f;
};

namespace detail
{
constexpr float silenceFloorDb = -144.0f;

inline float toDb(double linear) noexcept
{
    return linear <= 1.0e-8 ? silenceFloorDb : (float) (20.0 * std::log10(linear));
}

/** One direct-form-1 biquad, which is all the K-weighting needs. */
struct Biquad
{
    double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;
    double x1 = 0.0, x2 = 0.0, y1 = 0.0, y2 = 0.0;

    void reset() noexcept { x1 = x2 = y1 = y2 = 0.0; }

    double process(double x) noexcept
    {
        const auto y = b0 * x + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
        x2 = x1;
        x1 = x;
        y2 = y1;
        y1 = y;
        return y;
    }
};

/** ITU-R BS.1770-4 K-weighting, stage one: the shelving filter that stands in for the head.

    Computed from the sample rate rather than pasted at 48 kHz, because this machine's
    endpoint mixes at 44.1 and reading a 48 kHz table at 44.1 is simply the wrong filter. */
inline Biquad kWeightingShelf(double sampleRate) noexcept
{
    constexpr double f0 = 1681.974450955533;
    constexpr double gain = 3.999843853973347;
    constexpr double q = 0.7071752369554196;

    const auto k  = std::tan(juce::MathConstants<double>::pi * f0 / sampleRate);
    const auto vh = std::pow(10.0, gain / 20.0);
    const auto vb = std::pow(vh, 0.4996667741545416);
    const auto a0 = 1.0 + k / q + k * k;

    Biquad f;
    f.b0 = (vh + vb * k / q + k * k) / a0;
    f.b1 = 2.0 * (k * k - vh) / a0;
    f.b2 = (vh - vb * k / q + k * k) / a0;
    f.a1 = 2.0 * (k * k - 1.0) / a0;
    f.a2 = (1.0 - k / q + k * k) / a0;
    return f;
}

/** Stage two: the RLB high-pass that discards rumble the ear does not weigh. */
inline Biquad kWeightingHighPass(double sampleRate) noexcept
{
    constexpr double f0 = 38.13547087602444;
    constexpr double q = 0.5003270373238773;

    const auto k  = std::tan(juce::MathConstants<double>::pi * f0 / sampleRate);
    const auto denominator = 1.0 + k / q + k * k;

    Biquad f;
    f.b0 = 1.0;
    f.b1 = -2.0;
    f.b2 = 1.0;
    f.a1 = 2.0 * (k * k - 1.0) / denominator;
    f.a2 = (1.0 - k / q + k * k) / denominator;
    return f;
}
} // namespace detail

//==============================================================================
/** The loudest sample in whatever it is shown, a run at a time. */
struct PeakFinder
{
    float loudest = 0.0f;

    void add(const float* const* channels, int numChannels, int numSamples) noexcept
    {
        for (int ch = 0; ch < numChannels; ++ch)
            for (int i = 0; i < numSamples; ++i)
                loudest = juce::jmax(loudest, std::fabs(channels[ch][i]));
    }
};

/**
 * Below this a sample is silence: half the smallest step 16 bits can hold.
 *
 * The one definition for a recording that is divided. What is not filed at all and what is trimmed
 * off a piece are both judged by it, so any sample that reaches it is in one of the files. Two
 * definitions could not promise that: whatever fell between them would be kept by the first and
 * thrown away by the second.
 */
constexpr float silenceFloor = 1.0f / 65536.0f;

/** The second half of findTrimBounds(): shown the same samples again, in order, once the loudest
    of them is known. In runs, so that a long take can be read where it lies. */
class TrimFinder
{
public:
    TrimFinder(float loudestSample, float thresholdDb) noexcept
        : silent(loudestSample <= 0.0f), threshold(loudestSample * std::pow(10.0f, thresholdDb / 20.0f))
    {
    }

    /** Finds everything that is not silence, however loud the rest of it is. */
    static TrimFinder forAnySound() noexcept
    {
        TrimFinder finder(1.0f, 0.0f);
        finder.threshold = silenceFloor;
        return finder;
    }

    void add(const float* const* channels, int numChannels, int numSamples) noexcept
    {
        for (int i = 0; i < numSamples && ! silent; ++i)
            for (int ch = 0; ch < numChannels; ++ch)
                if (std::fabs(channels[ch][i]) >= threshold)
                {
                    if (first < 0)
                        first = seen + i;

                    last = seen + i;
                    break;
                }

        seen += numSamples;
    }

    TrimBounds finish(int paddingSamples) const noexcept
    {
        TrimBounds bounds;
        bounds.endSample = seen;

        if (first < 0)
            return bounds;

        bounds.startSample = juce::jmax((std::int64_t) 0, first - paddingSamples);
        bounds.endSample   = juce::jmin(seen, last + 1 + paddingSamples);
        bounds.foundSound  = true;
        return bounds;
    }

private:
    bool silent;
    float threshold;
    std::int64_t seen = 0, first = -1, last = -1;
};

/**
 * Where to crop a capture so it starts on the sound.
 *
 * `thresholdDb` is measured against the loudest sample in the whole capture, not against
 * full scale: a quiet recording should still be trimmed at its own edges rather than
 * treated as silence throughout. `paddingSamples` gives back a little of what was cut, so
 * an attack is never shaved.
 *
 * A capture with no sound in it at all reports foundSound false and the full range, because
 * silently returning a zero-length sample would look like a bug at every later step.
 */
inline TrimBounds findTrimBounds(const float* const* channels, int numChannels, int numSamples,
                                 float thresholdDb = -60.0f, int paddingSamples = 0)
{
    if (channels == nullptr || numChannels <= 0 || numSamples <= 0)
    {
        TrimBounds bounds;
        bounds.endSample = juce::jmax(0, numSamples);
        return bounds;
    }

    PeakFinder peak;
    peak.add(channels, numChannels, numSamples);

    TrimFinder finder(peak.loudest, thresholdDb);
    finder.add(channels, numChannels, numSamples);
    return finder.finish(paddingSamples);
}

//==============================================================================
/**
 * Peak, inter-sample peak and integrated loudness, measured and never applied.
 *
 * `truePeakDb` is an estimate: 4x Catmull-Rom interpolation rather than the 48-tap
 * polyphase filter BS.1770 specifies. It lands within a few tenths of a dB, which is the
 * right investment for a field a library browser sorts by. It is not a certified meter and
 * this comment is here so nobody later mistakes it for one.
 *
 * `lufs` is the real thing: K-weighting computed for this sample rate, 400 ms blocks at 75%
 * overlap, absolute gate at -70 LUFS and the relative gate 10 LU below the ungated mean.
 *
 * Shown the sound in runs of any length, in order. It keeps less than half a second of it.
 */
class LoudnessMeter
{
public:
    LoudnessMeter(int numChannels, double rate)
        : sampleRate(rate), channels((size_t) juce::jmax(0, numChannels))
    {
        if (sampleRate <= 0.0)
            return;

        blockSamples = (int) std::llround(sampleRate * 0.4);
        stepSamples  = juce::jmax(1, (int) std::llround(sampleRate * 0.1));

        for (auto& channel : channels)
        {
            channel.shelf    = detail::kWeightingShelf(sampleRate);
            channel.highPass = detail::kWeightingHighPass(sampleRate);
            channel.weighted.assign((size_t) juce::jmax(0, blockSamples), 0.0);
        }
    }

    void add(const float* const* source, int numSamples)
    {
        if (sampleRate <= 0.0)
            return;

        for (int i = 0; i < numSamples; ++i)
        {
            for (size_t ch = 0; ch < channels.size(); ++ch)
            {
                auto& channel = channels[ch];
                const auto x = (double) source[ch][i];

                peak = juce::jmax(peak, std::fabs(x));

                // Two samples behind, because the curve between a pair needs the one after it.
                if (seen == 0)
                    channel.p0 = channel.p1 = channel.p2 = x;
                else
                {
                    if (seen >= 2)
                        between(channel.p0, channel.p1, channel.p2, x);

                    if (seen >= 2)
                    {
                        channel.p0 = channel.p1;
                        channel.p1 = channel.p2;
                    }

                    channel.p2 = x;
                }

                if (blockSamples > 0)
                    channel.weighted[(size_t) ringAt] = channel.highPass.process(channel.shelf.process(x));
            }

            ++seen;

            if (blockSamples <= 0)
                continue;

            if (++ringAt == blockSamples)
                ringAt = 0;

            if (seen >= blockSamples && (seen - blockSamples) % stepSamples == 0)
                closeBlock();
        }
    }

    Loudness finish()
    {
        Loudness result;

        if (seen <= 0 || channels.empty())
            return result;

        // The last pairs, whose curve runs off the end: the end stands in for what is not there.
        for (auto& channel : channels)
        {
            if (seen >= 2)
                between(channel.p0, channel.p1, channel.p2, channel.p2);

            between(seen >= 2 ? channel.p1 : channel.p2, channel.p2, channel.p2, channel.p2);
        }

        result.peakDb     = detail::toDb(peak);
        result.truePeakDb = detail::toDb(juce::jmax(peak, truePeak));

        // Shorter than one gating block, or silent throughout: there is no integrated value to
        // give.
        if (blockPower.empty())
            return result;

        // Absolute gate, then the relative gate 10 LU below what survived it.
        const auto absoluteGated = meanPowerAbove(-70.0);

        if (absoluteGated <= 0.0)
            return result;

        const auto relativeThreshold = -0.691 + 10.0 * std::log10(absoluteGated) - 10.0;
        const auto finalPower = meanPowerAbove(juce::jmax(-70.0, relativeThreshold));

        if (finalPower > 0.0)
            result.lufs = (float) (-0.691 + 10.0 * std::log10(finalPower));

        return result;
    }

private:
    struct Channel
    {
        detail::Biquad shelf, highPass;
        std::vector<double> weighted;            // the last blockSamples, as a ring
        double p0 = 0.0, p1 = 0.0, p2 = 0.0;     // the last three samples
    };

    /** The highest the curve gets between p1 and p2. */
    void between(double p0, double p1, double p2, double p3) noexcept
    {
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

    /** One gating block: the mean square of the last blockSamples, summed over the channels.

        Channel weights are all 1.0. Surround would be 1.41, and nothing here produces surround,
        so anything past the first few channels is weighted 1.0 too rather than guessing at a
        layout we were never told. */
    void closeBlock()
    {
        double summed = 0.0;

        for (const auto& channel : channels)
        {
            double meanSquare = 0.0;

            // Oldest first, which is from where the next sample would go round to it again.
            for (int i = ringAt; i < blockSamples; ++i)
                meanSquare += channel.weighted[(size_t) i] * channel.weighted[(size_t) i];

            for (int i = 0; i < ringAt; ++i)
                meanSquare += channel.weighted[(size_t) i] * channel.weighted[(size_t) i];

            summed += meanSquare / (double) blockSamples;
        }

        if (summed <= 0.0)
            return;

        blockPower.push_back(summed);
        blockLoudness.push_back(-0.691 + 10.0 * std::log10(summed));
    }

    double meanPowerAbove(double thresholdLoudness) const noexcept
    {
        double total = 0.0;
        int counted = 0;

        for (size_t i = 0; i < blockPower.size(); ++i)
            if (blockLoudness[i] > thresholdLoudness)
            {
                total += blockPower[i];
                ++counted;
            }

        return counted > 0 ? total / (double) counted : 0.0;
    }

    double sampleRate;
    std::vector<Channel> channels;
    int blockSamples = 0, stepSamples = 1, ringAt = 0;
    std::int64_t seen = 0;
    double peak = 0.0, truePeak = 0.0;
    std::vector<double> blockPower, blockLoudness; // ten a second, so small however long the take
};

/** LoudnessMeter over a buffer that is all in one place. */
inline Loudness measureLoudness(const float* const* channels, int numChannels, int numSamples,
                                double sampleRate)
{
    if (channels == nullptr || numChannels <= 0 || numSamples <= 0 || sampleRate <= 0.0)
        return {};

    LoudnessMeter meter(numChannels, sampleRate);
    meter.add(channels, numSamples);
    return meter.finish();
}

//==============================================================================
/**
 * Text reduced to something safe on every filesystem: lower case, ASCII, words joined by
 * single hyphens, length capped.
 *
 * Capping happens on a word boundary where one is close enough, because a title cut
 * mid-word reads like corruption rather than like a shortened name.
 */
inline juce::String slugify(const juce::String& text, int maxLength = 48)
{
    juce::String out;
    bool pendingSeparator = false;

    for (auto character : text)
    {
        const auto lower = juce::CharacterFunctions::toLowerCase(character);

        if ((lower >= 'a' && lower <= 'z') || (lower >= '0' && lower <= '9'))
        {
            if (pendingSeparator && out.isNotEmpty())
                out += '-';

            pendingSeparator = false;
            out += lower;
        }
        else
        {
            pendingSeparator = true;
        }
    }

    if (maxLength > 0 && out.length() > maxLength)
    {
        out = out.substring(0, maxLength);

        // Prefer the last whole word, unless that throws away most of the name.
        const auto lastHyphen = out.lastIndexOfChar('-');
        if (lastHyphen > maxLength / 2)
            out = out.substring(0, lastHyphen);

        out = out.trimCharactersAtEnd("-");
    }

    return out;
}

/**
 * Text reduced to something every filesystem accepts, but still readable: case, spaces and
 * Unicode letters are kept. Characters Windows, macOS or Linux refuse in a file name
 * (`<>:"/\|?*` and control characters) become spaces, runs of whitespace collapse to one
 * space, and trailing dots and spaces go, since Windows silently drops them.
 *
 * A run of dots becomes one dot ("Wait... What" is "Wait. What"). The library refuses any
 * companion file whose name holds "..", as a guard against a crafted sidecar reaching out of
 * its folder (SampleLibrary::siblingNamed), so a take named with an ellipsis would lose its
 * picture and its video in the list, and Delete would leave them on disk. The title as it
 * was is still in the sidecar.
 *
 * Capped on a word boundary under the same rule as slugify: keep the last whole word unless
 * that throws away more than half the name.
 */
inline juce::String fileSafeTitle(const juce::String& text, int maxLength = 60)
{
    juce::String out;
    bool pendingSpace = false;

    for (auto character : text)
    {
        const auto illegal = character < 32 || character == 127 || juce::String("<>:\"/\\|?*").containsChar(character);

        if (illegal || juce::CharacterFunctions::isWhitespace(character))
        {
            pendingSpace = true;
            continue;
        }

        if (character == '.' && ! pendingSpace && out.endsWithChar('.'))
            continue;

        if (pendingSpace && out.isNotEmpty())
            out += ' ';

        pendingSpace = false;
        out += character;
    }

    if (maxLength > 0 && out.length() > maxLength)
    {
        out = out.substring(0, maxLength);

        const auto lastSpace = out.lastIndexOfChar(' ');
        if (lastSpace > maxLength / 2)
            out = out.substring(0, lastSpace);
    }

    return out.trimCharactersAtEnd(" .");
}

/**
 * The part of a URL's host that names the site: "youtube" for youtube.com and for
 * music.youtube.com, "spotify" for open.spotify.com. Empty when there is no usable host.
 * Plain string parsing, no public suffix list: a two letter country code after a short
 * second level label ("bbc.co.uk") is treated as a two part suffix, which covers the
 * common cases.
 */
inline juce::String siteLabelFromUrl(const juce::String& url)
{
    auto host = url.trim();

    if (host.contains("://"))
        host = host.fromFirstOccurrenceOf("://", false, false);

    host = host.upToFirstOccurrenceOf("/", false, false)
               .upToFirstOccurrenceOf("?", false, false)
               .upToFirstOccurrenceOf("#", false, false)
               .fromLastOccurrenceOf("@", false, false)
               .upToLastOccurrenceOf(":", false, false)
               .toLowerCase();

    // upToLastOccurrenceOf returns the whole string when there is no colon, which is what
    // we want; with a port it drops the port.
    auto labels = juce::StringArray::fromTokens(host, ".", "");
    labels.removeEmptyStrings();

    while (labels.size() > 2 && (labels[0] == "www" || labels[0] == "m"))
        labels.remove(0);

    if (labels.size() < 2)
        return {};

    auto index = labels.size() - 2;

    if (labels.size() >= 3 && labels[labels.size() - 1].length() == 2 && labels[index].length() <= 3)
        --index;

    return labels[index];
}

/** What a download's sidecar gives as its source in place of a process name. */
inline const char* const downloadSourceName = "download";

/**
 * Text as it is compared when deciding whether a piece of a title is a name and nothing
 * else: lower case, with its spaces tidied and without the zero width characters some
 * applications put inside their own name. Every other character is kept, in any script.
 */
inline juce::String comparableText(const juce::String& text)
{
    juce::String out;
    bool pendingSpace = false;

    for (auto character : text)
    {
        if (character == 0x200b || character == 0x200c || character == 0x200d || character == 0xfeff)
            continue;

        if (juce::CharacterFunctions::isWhitespace(character) || character == 0xa0)
        {
            pendingSpace = true;
            continue;
        }

        if (pendingSpace && out.isNotEmpty())
            out += ' ';

        pendingSpace = false;
        out += juce::CharacterFunctions::toLowerCase(character);
    }

    return out;
}

/**
 * The names an application signs its window titles with, as comparableText gives them: its
 * process name ("spotify" for Spotify.exe), and for the browsers whose title says more than
 * that, what it says. A short list, kept here, is the price of comparing whole segments: a
 * rule loose enough to find "Google Chrome" from "chrome" without one also finds
 * "Chrome Hearts". A browser that is not listed keeps its name in the title, which costs a
 * longer take name and nothing else.
 */
inline juce::StringArray windowNamesOf(const juce::String& sourceName)
{
    const auto process = comparableText(sourceName.upToLastOccurrenceOf(".exe", false, true));

    if (process.isEmpty() || sourceName == downloadSourceName)
        return {};

    juce::StringArray names;
    names.add(process);

    if (process == "chrome")
    {
        names.add("google chrome");
    }
    else if (process == "firefox")
    {
        names.add("mozilla firefox");
        names.add("mozilla firefox private browsing");
    }
    else if (process == "msedge")
    {
        names.add("microsoft edge");
    }

    return names;
}

/**
 * A window title with the noise the application put in it taken back out.
 *
 * Browsers pad their titles at both ends. A real capture came back as
 * "(413) silence - YouTube - Google Chrome", of which the useful part is two words: the
 * leading count is unread notifications, and the trailing segment names the browser we
 * already recorded the name of.
 *
 * The trailing rule is general rather than a list of browsers: a segment goes only when it
 * names the source itself, so "silence - YouTube" keeps YouTube, and Spotify or a game does
 * the same thing without being enumerated here.
 *
 * When the page's URL is known, a trailing segment that names the site goes too, because
 * the site is also in the metadata and only crowds the name: with a youtube.com address,
 * "(273) 18+ / Demo - YouTube - Google Chrome" becomes "18+ / Demo". Without a URL the
 * site name stays, since there is nothing to say it is the site rather than the title.
 *
 * Both rules are narrow on purpose, because the words that name an application or a site
 * also turn up in titles. A segment goes only when the whole of it, as written, is a name
 * and nothing else: every character is compared (see comparableText), so nothing a title
 * says can be mistaken for a name by being left out of the comparison. The application is
 * only ever the very last segment, and it is the process's own name ("Spotify") or the name
 * that browser is known to sign with ("Google Chrome"), see windowNamesOf. The site is taken
 * off once, and it is the site ("YouTube") or the site and "Music" ("YouTube Music"). So
 * "Band - YouTube Star - YouTube - Google Chrome" keeps "Band - YouTube Star", and
 * "Band - Chrome Hearts" and a title with other words beside the site's name in its last
 * segment are left alone. The cost is that a name signed some other way ("Spotify Web
 * Player", a browser not listed) stays in the take's name.
 *
 * A download's title came from the site's own record of the item, not from a window, so
 * there is no branding in it to take out and it is returned as it is.
 *
 * One thing this cannot tell apart: a title that itself begins with a number in brackets
 * looks exactly like a notification count, and loses it.
 */
inline juce::String tidyWindowTitle(const juce::String& title, const juce::String& sourceName,
                                    const juce::String& url = {})
{
    if (sourceName == downloadSourceName)
        return title.trim();

    auto out = title.trim();

    // A leading "(413)" is a notification count, not part of what is playing.
    if (out.startsWithChar('('))
    {
        const auto close = out.indexOfChar(')');

        if (close > 1 && out.substring(1, close).containsOnly("0123456789"))
            out = out.substring(close + 1).trim();
    }

    const auto appNames = windowNamesOf(sourceName);
    auto siteLabel = siteLabelFromUrl(url);

    // A segment of one or two letters is as likely to be a title as a site.
    if (siteLabel.length() < 3)
        siteLabel = {};

    if (appNames.isEmpty() && siteLabel.isEmpty())
        return out;

    // Titles separate with a hyphen, sometimes an en or em dash. Peel trailing segments off
    // for as long as they are naming the application or the site rather than the thing
    // being played: the application first, if it is there, then the site, each once.
    auto peeled = 0;
    auto siteGone = false;

    for (;;)
    {
        auto cut = out.lastIndexOf(" - ");
        auto width = 3;

        for (const auto* dash : { " \xe2\x80\x93 ", " \xe2\x80\x94 " }) // en dash, em dash
        {
            const auto found = out.lastIndexOf(juce::String::fromUTF8(dash));

            if (found > cut)
            {
                cut = found;
                width = juce::String::fromUTF8(dash).length();
            }
        }

        if (cut <= 0)
            break;

        // The segment as written, every character of it: a comparison that had dropped the
        // characters it did not know would take "YouTube" followed by a word in another
        // script for the site's name, and the word would go with it.
        const auto tail = comparableText(out.substring(cut + width));

        const auto namesSource = peeled == 0 && appNames.contains(tail);
        const auto namesSite = ! siteGone && siteLabel.isNotEmpty()
                               && (tail == siteLabel || tail == siteLabel + " music");

        if (! namesSource && ! namesSite)
            break;

        siteGone = siteGone || (namesSite && ! namesSource);
        out = out.substring(0, cut).trim();
        ++peeled;
    }

    return out;
}

/** An application's name as a person would write it: "chrome.exe" is "Chrome". Empty when
    there is no name. What a take with no title is called, on disk and on its library row. */
inline juce::String appDisplayName(const juce::String& sourceName)
{
    const auto name = fileSafeTitle(sourceName.upToLastOccurrenceOf(".exe", false, true), 24);
    return name.isEmpty() ? name : name.substring(0, 1).toUpperCase() + name.substring(1);
}

/**
 * True when Windows would open a device and not a file of this name. The reserved names are
 * CON, PRN, AUX, NUL, CONIN$, CONOUT$, and COM and LPT followed by one digit, in any case,
 * and a name is reserved when the part before its first dot is one of them, whatever follows:
 * "NUL.demo 2026-11-21 130038.wav" is the null device, and a take written to it is gone.
 * Trailing spaces before the dot do not help ("NUL .txt" is still the device).
 */
inline bool isWindowsDeviceName(const juce::String& fileName)
{
    const auto base = fileName.upToFirstOccurrenceOf(".", false, false).trimEnd().toUpperCase();

    for (const auto* name : { "CON", "PRN", "AUX", "NUL", "CONIN$", "CONOUT$" })
        if (base == name)
            return true;

    // The digit may also be a superscript one, two or three, which Windows treats the same.
    return base.length() == 4 && (base.startsWith("COM") || base.startsWith("LPT"))
           && juce::String::fromUTF8("0123456789\xc2\xb9\xc2\xb2\xc2\xb3").containsChar(base[3]);
}

/** The folder a capture lands in: one per month, "2026-08". A month holds few enough files
    to browse, and the date and time are in each file's own name. */
inline juce::String dateFolder(juce::Time when)
{
    return when.formatted("%Y-%m");
}

/** True when a song's title says who it is by. Either the artist's name is in it as it stands, or the
    title starts with it ("Some Band - First Song") and the artist is the name of their channel
    ("SomeBandVEVO", "Some Band - Topic"). A dash alone says nothing: "Intro - Live" is a title. */
inline bool titleNamesArtist(const juce::String& title, const juce::String& artist)
{
    if (title.containsWholeWordIgnoreCase(artist))
        return true;

    const auto plain = [](const juce::String& text)
    {
        const auto lower = text.toLowerCase();
        juce::String letters;

        for (auto c = lower.getCharPointer(); ! c.isEmpty(); ++c)
            if (c.isLetterOrDigit())
                letters << juce::String::charToString(*c);

        return letters;
    };
    const auto first = plain(title.upToFirstOccurrenceOf(" - ", false, false));
    const auto channel = plain(artist);

    if (! title.contains(" - ") || first.isEmpty() || ! channel.startsWith(first))
        return false;

    static const juce::StringArray endings { "", "vevo", "topic", "official", "tv", "music", "channel", "officialchannel" };
    return endings.contains(channel.substring(first.length()));
}

/** What a song is called when there is an artist too. The artist is left out only when the title
    already says who it is, as a video's often does. */
inline juce::String mediaName(const juce::String& artist, const juce::String& title)
{
    if (artist.isEmpty() || title.isEmpty() || titleNamesArtist(title, artist))
        return title;

    return artist + " - " + title;
}

/**
 * The filename, without extension: "18+ Demo 2026-11-21 130038".
 *
 * Title first, as the person would say it, then the date and the time so a folder still sorts
 * by name within a title. The time is to the second, not the minute, so that a name is used
 * once: to the minute, a take deleted and recorded again within that minute got the first
 * one's name, and anything that had remembered the file by its path (a library catalog, a
 * project) would then be pointing at other audio. The title keeps its case and spaces. With no
 * title the application's name stands in, capitalised and without ".exe" ("Chrome 2026-12-20
 * 201105"), and with nothing known at all the name starts "Take".
 *
 * A name Windows reserves for a device gets an underscore in front ("_NUL.demo 2026-11-21
 * 130038"), see isWindowsDeviceName.
 *
 * `isSong` is that the title is what the application says it is playing, and not its window's.
 *
 * The time is the local wall clock, so "used once" has one known hole: in the hour that is
 * repeated when the clocks go back, the same second comes round twice. Two takes of one title
 * exactly an hour apart in that hour, the first deleted before the second is made, share a
 * name. uniqueStem covers the case where the first is still there.
 */
inline juce::String sampleStem(juce::Time when, const juce::String& sourceName, const juce::String& title,
                               const juce::String& url = {}, bool isSong = false)
{
    // A song's name is only a name. A window's has the application's and the site's at the end of it.
    auto name = fileSafeTitle(isSong ? title.trim() : tidyWindowTitle(title, sourceName, url));

    if (name.isEmpty())
        name = appDisplayName(sourceName);

    if (name.isEmpty())
        name = "Take";

    const auto stem = name + " " + when.formatted("%Y-%m-%d %H%M%S");
    return isWindowsDeviceName(stem) ? "_" + stem : stem;
}

/** `stem`, or `stem (2)`, or the first number after that which is not taken. Nothing a
    capture writes ever replaces something already on disk. */
inline juce::String uniqueStem(const juce::String& stem,
                               const std::function<bool(const juce::String&)>& isTaken)
{
    if (! isTaken(stem))
        return stem;

    for (int suffix = 2; suffix < 1000; ++suffix)
    {
        const auto candidate = stem + " (" + juce::String(suffix) + ")";

        if (! isTaken(candidate))
            return candidate;
    }

    return stem + " " + juce::String(juce::Time::getHighResolutionTicks());
}

} // namespace quarry::sampler
