#include "RenderClock.h"
#include <chrono>
#include <vector>

namespace delta
{

void RenderClock::start()
{
    if (thread.joinable())
        return;
    quit = false;
    engine.setRunning(true);
    thread = std::thread([this] {
        std::vector<float> left(static_cast<size_t>(block)), right(static_cast<size_t>(block));
        float* chans[2] = { left.data(), right.data() };
        const auto period = std::chrono::duration<double>(block / engine.sampleRate());
        auto next = std::chrono::steady_clock::now();
        while (!quit)
        {
            engine.process(chans, 2, block);
            next += std::chrono::duration_cast<std::chrono::steady_clock::duration>(period);
            std::this_thread::sleep_until(next);
        }
    });
}

void RenderClock::stop()
{
    quit = true;
    if (thread.joinable())
        thread.join();
    engine.setRunning(false);
}

} // namespace delta
