// Resident set size of this process (diagnostics only; not real-time).
#pragma once
#include <cstdint>

namespace delta
{
/** Bytes of resident memory of the current process; 0 if unknown on this platform. */
std::int64_t processRssBytes();
} // namespace delta
