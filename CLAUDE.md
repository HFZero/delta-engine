# DELTA Engine — instructions for Claude

Instrument server and audio engine of DELTA (one background process). Owner: composer.
Plan: Claude Doc "Delta DAW z serwerem instrumentów — plan budowy" (milestones M0–M7).

- Everything in this repository is English: code, comments, docs, commits, PR text.
- The engine owns no musical truth. Projects, parts, time and origin live in DELTA; the engine executes commands (DELTA Core 09).
- Instruments are addressed by DELTA Registry tokens. Plugin state is stored by DELTA under the token.
- The real-time audio thread does not allocate, lock, wait or do I/O. There is a test that proves zero allocations on the render path; keep it green.
- Every operation is a described command in `contracts/` (gesture, CLI and agent call the same one).
- Positions in time that leave the engine use the DELTA time contract v1 (Delta-Studio `docs/TIME_CONTRACT.md`).
- The engine never calls fork(); child processes start with posix_spawn (`SpawnedProcess`). A test greps `src/` for fork/vfork/popen/system/juce::ChildProcess.
- Work on a working branch; merge to `main` only on the Owner's command "merge" (in any language).
- Before closing work: build with no warnings and all tests pass. Do not claim something works on macOS, with a real plugin or on hardware unless it was run there.
