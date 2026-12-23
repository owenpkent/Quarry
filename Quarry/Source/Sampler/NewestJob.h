#pragma once

#include <juce_core/juce_core.h>

#include <functional>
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
 * The thread starts with the first job. Destroying this drops what is waiting and then waits for
 * the job in hand, so a job must not be able to run for ever.
 */
class NewestJob : private juce::Thread
{
public:
    NewestJob() : juce::Thread("Quarry source reader") { idle.signal(); }

    ~NewestJob() override
    {
        {
            const juce::ScopedLock lock(mutex);
            waiting = nullptr;
        }

        signalThreadShouldExit();
        wake.signal();
        stopThread(-1);
    }

    /** Runs `job` as soon as the one in hand is done, in place of any that was waiting. */
    void post(std::function<void()> job)
    {
        {
            const juce::ScopedLock lock(mutex);
            waiting = std::move(job);
            idle.reset();
        }

        startThread();
        wake.signal();
    }

    /** True once nothing is running or waiting; false if that took longer than asked. */
    bool waitUntilIdle(int milliseconds) { return idle.wait(milliseconds); }

private:
    void run() override
    {
        while (! threadShouldExit())
        {
            std::function<void()> job;

            {
                const juce::ScopedLock lock(mutex);
                job = std::exchange(waiting, nullptr);

                if (job == nullptr)
                    idle.signal();
            }

            if (job != nullptr)
                job();
            else
                wake.wait(-1);
        }
    }

    juce::CriticalSection mutex;
    std::function<void()> waiting;
    juce::WaitableEvent wake;                 // resets itself: one signal, one look
    juce::WaitableEvent idle { true };        // stays up until the next job

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(NewestJob)
};

} // namespace quarry::sampler
