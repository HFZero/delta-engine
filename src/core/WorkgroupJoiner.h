// Joins render-pool workers to the audio device's workgroup (macOS: the OS then schedules them together with the
// audio thread, with the same deadline). Where the device has no workgroup (other platforms, no device) join() is a
// no-op and the workers simply run as ordinary threads.
#pragma once
#include "RenderPool.h"
#include <juce_audio_devices/juce_audio_devices.h>
#include <mutex>

namespace delta
{

class WorkgroupJoiner
{
public:
    explicit WorkgroupJoiner(RenderPool& p) : pool(p) {}

    /** Message thread: the device (re)started. Stores its workgroup and tells the workers to join it again. */
    void setDevice(juce::AudioIODevice* device)
    {
        {
            const std::lock_guard<std::mutex> lock(mutex);
            workgroup = device != nullptr ? device->getWorkgroup() : juce::AudioWorkgroup();
        }
        pool.rerunStartHook();
    }

    /** RenderPool start hook; runs on the worker thread (never on the audio thread). */
    static void hook(void* self, int workerIndex) { static_cast<WorkgroupJoiner*>(self)->join(workerIndex); }

private:
    void join(int workerIndex)
    {
        if (workerIndex < 0 || workerIndex >= RenderPool::maxThreads - 1)
            return;
        // The token must leave the workgroup on the thread that joined it: thread_local ends with the worker.
        thread_local juce::WorkgroupToken token;
        token.reset(); // leave the old workgroup first
        juce::AudioWorkgroup wg;
        {
            const std::lock_guard<std::mutex> lock(mutex);
            wg = workgroup;
        }
        if (wg)
            wg.join(token);
        pool.noteWorkgroupJoined(workerIndex, static_cast<bool>(token));
    }

    RenderPool& pool;
    std::mutex mutex;
    juce::AudioWorkgroup workgroup;
};

} // namespace delta
