#pragma once

#include <chrono>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>

namespace quarry::sampler
{

/**
 * Runs jobs one at a time on its own thread, and keeps only the newest of those waiting.
 *
 * For asking another application something that it may be slow to answer. While one question is
 * outstanding there is no point queueing up the ones that have since gone out of date, and a
 * window that never answers must not collect a queue behind it.
 *
 * The thread starts with the first job. Destroying this drops what is waiting and gives the job in
 * hand `patienceMs` to end. One that does not is left behind to end when it can, because a window that
 * never answers must not hold up closing this one either. So a job may only use what it owns or
 * shares, and `onAbandon` has to see to it that its code stays loaded.
 */
class NewestJob
{
public:
    explicit NewestJob(std::function<void()> onAbandonIn = {}, int patienceMsIn = 1000)
        : onAbandon(std::move(onAbandonIn)), patienceMs(patienceMsIn)
    {
    }

    ~NewestJob()
    {
        if (! thread.joinable())
            return;

        std::unique_lock<std::mutex> lock(state->mutex);
        state->waiting = nullptr;
        state->stopping = true;
        state->changed.notify_all();

        // Between jobs it has nothing left to wait for, however little patience there is.
        const auto ended = ! state->busy
                        || state->changed.wait_for(lock, std::chrono::milliseconds(patienceMs), [this] { return state->ended; });
        lock.unlock();

        if (ended)
        {
            thread.join();
            return;
        }

        if (onAbandon != nullptr)
            onAbandon();

        thread.detach();
    }

    NewestJob(const NewestJob&) = delete;
    NewestJob& operator=(const NewestJob&) = delete;

    /** Runs `job` as soon as the one in hand is done, in place of any that was waiting. */
    void post(std::function<void()> job)
    {
        {
            const std::lock_guard<std::mutex> lock(state->mutex);
            state->waiting = std::move(job);
        }

        if (! thread.joinable())
            thread = std::thread([shared = state] { run(*shared); });

        state->changed.notify_all();
    }

    /** True once nothing is running or waiting; false if that took longer than asked. */
    bool waitUntilIdle(int milliseconds)
    {
        std::unique_lock<std::mutex> lock(state->mutex);
        return state->changed.wait_for(lock, std::chrono::milliseconds(milliseconds),
                                       [this] { return state->waiting == nullptr && ! state->busy; });
    }

private:
    /** Shared with the thread, which may outlast this object. */
    struct State
    {
        std::mutex mutex;
        std::condition_variable changed;
        std::function<void()> waiting;
        bool busy = false, stopping = false, ended = false;
    };

    static void run(State& state)
    {
        std::unique_lock<std::mutex> lock(state.mutex);

        for (;;)
        {
            state.changed.wait(lock, [&] { return state.stopping || state.waiting != nullptr; });

            if (state.stopping)
                break;

            auto job = std::exchange(state.waiting, nullptr);
            state.busy = true;
            lock.unlock();
            job();
            job = nullptr; // what it holds goes before anybody is told it is done
            lock.lock();
            state.busy = false;
            state.changed.notify_all();
        }

        state.ended = true;
        state.changed.notify_all();
    }

    std::shared_ptr<State> state = std::make_shared<State>();
    std::function<void()> onAbandon;
    int patienceMs;
    std::thread thread;
};

} // namespace quarry::sampler
