//
// Asking Windows what an application says it is playing.
//

// The compiler's macro and the Windows headers first, for the reasons at the top of
// ScreenRecorder.cpp.
#ifdef _WIN32

#define WIN32_LEAN_AND_MEAN 1
#define NOMINMAX 1
#define _SILENCE_EXPERIMENTAL_COROUTINE_DEPRECATION_WARNINGS

#include <windows.h>

#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Media.Control.h>

#include "NowPlaying.h"

#if JUCE_WINDOWS

#include "NewestJob.h"
#include "SourceIdentity.h"

#include <chrono>
#include <condition_variable>
#include <mutex>

namespace quarry::sampler
{

namespace wmc = winrt::Windows::Media::Control;

/** Shared with the thread, which may outlast the object that asked. */
struct NowPlaying::State
{
    juce::String processName;
    std::mutex mutex;
    std::condition_variable changed;
    std::optional<PlayingTrack> track;
    bool stopping = false;
};

namespace
{
/** What an operation came to, or nothing if it failed or took more than a second. */
template <typename Result>
std::optional<Result> resultOf(const winrt::Windows::Foundation::IAsyncOperation<Result>& operation)
{
    const auto done = std::make_shared<winrt::handle>(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    operation.Completed([done](const auto&, winrt::Windows::Foundation::AsyncStatus) { SetEvent(done->get()); });

    if (WaitForSingleObject(done->get(), 1000) != WAIT_OBJECT_0)
    {
        operation.Cancel();
        return {};
    }

    if (operation.Status() != winrt::Windows::Foundation::AsyncStatus::Completed)
        return {};

    return operation.GetResults();
}

juce::String textOf(const winrt::hstring& text) { return juce::String(text.c_str()).trim(); }

/** The track `processName` is playing. With several, `before` if it is still one of them, so that two
    playing at once do not take turns, and otherwise the one the media keys would act on. */
std::optional<PlayingTrack> look(const wmc::GlobalSystemMediaTransportControlsSessionManager& manager,
                                 const juce::String& processName, const std::optional<PlayingTrack>& before)
{
    std::optional<PlayingTrack> found;
    auto foundIsCurrent = false;
    const auto current = manager.GetCurrentSession();

    for (const auto& session : manager.GetSessions())
    {
        if (! isPlayerOf(textOf(session.SourceAppUserModelId()), processName))
            continue;

        const auto playback = session.GetPlaybackInfo();

        if (playback == nullptr
            || playback.PlaybackStatus() != wmc::GlobalSystemMediaTransportControlsSessionPlaybackStatus::Playing)
            continue;

        const auto properties = resultOf(session.TryGetMediaPropertiesAsync());

        if (! properties || *properties == nullptr)
            continue;

        PlayingTrack track { textOf(properties->Title()), textOf(properties->Artist()), textOf(properties->AlbumTitle()) };

        if (track.title.isEmpty())
            continue;

        if (before && before->title == track.title && before->artist == track.artist)
            return track;

        const auto isCurrent = current != nullptr && current == session;

        if (! found || (isCurrent && ! foundIsCurrent))
        {
            found = std::move(track);
            foundIsCurrent = isCurrent;
        }
    }

    return found;
}
} // namespace

NowPlaying::NowPlaying(const juce::String& processName)
    : state(std::make_shared<State>()), worker(std::make_unique<NewestJob>(keepThisModuleLoaded, 500))
{
    state->processName = processName;

    // One job for the whole of it: what Windows hands out here belongs to the thread that asked.
    worker->post([shared = state]
    {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);

        {
            wmc::GlobalSystemMediaTransportControlsSessionManager manager { nullptr };
            std::unique_lock<std::mutex> lock(shared->mutex);

            while (! shared->stopping)
            {
                const auto before = shared->track;
                lock.unlock();
                std::optional<PlayingTrack> track;

                try
                {
                    if (manager == nullptr)
                        if (const auto made = resultOf(wmc::GlobalSystemMediaTransportControlsSessionManager::RequestAsync()))
                            manager = *made;

                    if (manager != nullptr)
                        track = look(manager, shared->processName, before);
                }
                catch (const winrt::hresult_error&)
                {
                    // A player that closed while it was being asked. Ask afresh next time.
                    manager = nullptr;
                }

                lock.lock();
                shared->track = std::move(track);
                shared->changed.wait_for(lock, std::chrono::milliseconds(250), [&] { return shared->stopping; });
            }
        }

        winrt::uninit_apartment();
    });
}

NowPlaying::~NowPlaying()
{
    {
        const std::lock_guard<std::mutex> lock(state->mutex);
        state->stopping = true;
    }

    state->changed.notify_all();
}

std::optional<PlayingTrack> NowPlaying::now() const
{
    const std::lock_guard<std::mutex> lock(state->mutex);
    return state->track;
}

} // namespace quarry::sampler

#endif // JUCE_WINDOWS
#endif // _WIN32
