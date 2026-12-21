//
// The order of the Sample page's window list, apart from the page so it can be tested.
//

#ifndef SourceOrder_h
#define SourceOrder_h

#include <JuceHeader.h>

#include <algorithm>
#include <limits>
#include <utility>
#include <vector>

/**
 * Where each row of the window list goes, refresh after refresh.
 *
 * The list is re-enumerated four times a second and used to be re-sorted from scratch each time:
 * by live peak, and within an application in z-order. With the whole desktop in the list, that
 * moved rows under the pointer while it scrolled. Two applications playing swapped places on
 * every refresh, one pausing between notes dropped out of the audible block and came back, and
 * clicking another window reordered that application's rows. So the order now has memory:
 *
 *  - Applications rank audible first, then those holding an audio session, then by name. Audible
 *    is a yes or no the caller holds for a few seconds after the last sound, not a level, so two
 *    playing applications do not trade places and a gap between notes moves nothing.
 *  - Inside an application, a window keeps the place it had. Only a window not seen before goes
 *    to the end of its application's rows.
 *  - While the pointer is over the list (`holdApplications`), applications keep their previous
 *    order too, and only a new one is placed by rank, after the rest. The list re-ranks once the
 *    pointer leaves.
 */
namespace SourceOrder
{

/** A row as the order sees it: (process, window). */
using Identity = std::pair<juce::uint32, juce::uint64>;

struct Entry
{
    juce::uint32 processId = 0;
    juce::uint64 windowHandle = 0;

    /** Heard recently, as the caller defines it. The order never looks at the level itself. */
    bool audible = false;

    bool hasAudioSession = false;
    juce::String name;
};

/**
 * The rows in list order, as indices into `rows`. `previous` is the last refresh's order; empty
 * on the first one. Every index appears once, and an application's rows are always adjacent.
 */
inline std::vector<size_t> order(const std::vector<Entry>& rows,
                                 const std::vector<Identity>& previous,
                                 bool holdApplications)
{
    constexpr auto unseen = std::numeric_limits<size_t>::max();

    const auto previousIndexOf = [&](const Identity& identity) {
        const auto found = std::find(previous.begin(), previous.end(), identity);
        return found == previous.end() ? unseen : (size_t) std::distance(previous.begin(), found);
    };

    const auto previousIndexOfProcess = [&](juce::uint32 processId) {
        const auto found = std::find_if(previous.begin(), previous.end(),
                                        [&](const Identity& id) { return id.first == processId; });
        return found == previous.end() ? unseen : (size_t) std::distance(previous.begin(), found);
    };

    struct Application
    {
        juce::uint32 processId = 0;
        bool audible = false;
        bool hasAudioSession = false;
        juce::String name;
        size_t was = 0;
        std::vector<size_t> rows;
    };

    std::vector<Application> applications;

    for (size_t i = 0; i < rows.size(); ++i)
    {
        const auto& row = rows[i];

        auto existing = std::find_if(applications.begin(), applications.end(),
                                     [&](const Application& a) { return a.processId == row.processId; });

        if (existing == applications.end())
        {
            applications.push_back({row.processId, false, false, row.name.toLowerCase(),
                                    previousIndexOfProcess(row.processId), {}});
            existing = std::prev(applications.end());
        }

        existing->audible |= row.audible;
        existing->hasAudioSession |= row.hasAudioSession;
        existing->rows.push_back(i);
    }

    // Down to the pid, so two applications with one name cannot swap on a refresh either.
    const auto byRank = [](const Application& a, const Application& b) {
        if (a.audible != b.audible)
            return a.audible;

        if (a.hasAudioSession != b.hasAudioSession)
            return a.hasAudioSession;

        if (a.name != b.name)
            return a.name < b.name;

        return a.processId < b.processId;
    };

    std::sort(applications.begin(), applications.end(), [&](const Application& a, const Application& b) {
        if (holdApplications)
        {
            const auto seenA = a.was != unseen;
            const auto seenB = b.was != unseen;

            if (seenA != seenB)
                return seenA;

            if (seenA)
                return a.was < b.was;
        }

        return byRank(a, b);
    });

    std::vector<size_t> ordered;
    ordered.reserve(rows.size());

    for (auto& application : applications)
    {
        // Stable, so windows not seen before keep the order they were found in, after the rest.
        std::stable_sort(application.rows.begin(), application.rows.end(), [&](size_t a, size_t b) {
            return previousIndexOf({rows[a].processId, rows[a].windowHandle})
                 < previousIndexOf({rows[b].processId, rows[b].windowHandle});
        });

        ordered.insert(ordered.end(), application.rows.begin(), application.rows.end());
    }

    return ordered;
}

} // namespace SourceOrder

#endif // SourceOrder_h
