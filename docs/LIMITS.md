# Capacity limits

| Limit | Value | Where | Cost of raising |
|---|---|---|---|
| Instrument slots (hosted plugin instances) | **1024** (was 64) | `EngineConfig::maxInstruments` | memory only, about 100 bytes per slot plus lazy follower-mix scratch |
| Acoustics sources | **1024** (was 64) | `AcousticsSink::maxSources` = `DACOUST_LIVE_MAX_SOURCES` (delta-acoustics) | memory only; each *active* source costs one hall engine |
| Parts per performer | 32 | `Performer.cpp` (note -> part masks are 32-bit) | needs 64-bit masks; not changed here |
| Slot id in events | 16 bit | `ScheduledEvent::slot`, `PlayedRecord::slot` | was 8 bit (max 256) |

Design: fixed capacity, preallocated, no allocation on the audio thread. The audio loops (render, mix groups, routing)
walk only `0 .. slotHighWater()` (one past the highest occupied slot, kept by `attach` / `detach`), so empty capacity
costs nothing per block. Sleeping instances (see `PLUGIN_SLEEP.md`) are skipped in render but still cost a pointer check.

What really limits the number of instruments is CPU, not the table:
- Render is **single-threaded**. Measured (LOAD_SCALE.md, PLUGIN_SLEEP.md): about 12 performers play at once at buffer 64;
  buffer 128 is the default. Hundreds of loaded but sleeping instances are cheap; hundreds of *sounding* ones are not.
- Multithreaded render (audio workgroup) is a separate future stage; the limit in this file does not change with it,
  but the per-block walk over slots is the part that would be split across workers.
- RAM: every loaded instance holds its samples; the whole Cubase template is expected to fit (see HANDOFF / template notes).
