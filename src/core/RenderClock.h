// Drives Engine::process() at real-time pace into a discarded buffer. Used for --no-audio
// (no device) so the position/anchor advance and scheduling can be exercised without a sound card.
#pragma once
#include "Engine.h"
#include <atomic>
#include <thread>

namespace delta
{

class RenderClock
{
public:
    RenderClock(Engine& e, int blockSize) : engine(e), block(blockSize) {}
    ~RenderClock() { stop(); }

    void start();
    void stop();

private:
    Engine& engine;
    int block;
    std::atomic<bool> quit { false };
    std::thread thread;
};

} // namespace delta
