cmake_minimum_required(VERSION 3.22)
project(DeltaEngine VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

# Optional AddressSanitizer build (all targets, JUCE included): cmake -B build-asan -DDELTA_ASAN=ON
option(DELTA_ASAN "Build with AddressSanitizer" OFF)
if(DELTA_ASAN)
  add_compile_options(-fsanitize=address -fno-omit-frame-pointer)
  add_link_options(-fsanitize=address)
  message(STATUS "AddressSanitizer enabled")
endif()

# Optional ThreadSanitizer build (render pool, docs/MULTICORE_RENDER.md): cmake -B build-tsan -DDELTA_TSAN=ON
option(DELTA_TSAN "Build with ThreadSanitizer" OFF)
if(DELTA_TSAN)
  add_compile_options(-fsanitize=thread -fno-omit-frame-pointer)
  add_link_options(-fsanitize=thread)
  message(STATUS "ThreadSanitizer enabled")
endif()

include(FetchContent)
set(FETCHCONTENT_QUIET OFF)

# Pinned dependency versions.
FetchContent_Declare(JUCE
  GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
  GIT_TAG        8.0.12
  GIT_SHALLOW    TRUE)
FetchContent_Declare(Catch2
  GIT_REPOSITORY https://github.com/catchorg/Catch2.git
  GIT_TAG        v3.5.4
  GIT_SHALLOW    TRUE)
FetchContent_MakeAvailable(JUCE Catch2)

# ---- optional: DELTA Acoustics (reverb / room engine, static library, no dependencies on JUCE) ----------
# cmake -B build -DDELTA_ACOUSTICS_DIR=/path/to/delta-acoustics   (turns DELTA_WITH_ACOUSTICS ON by default)
# Without it the engine builds and runs exactly as before; acoustics.* commands then report "available": false.
set(DELTA_ACOUSTICS_DIR "" CACHE PATH "Path to the delta-acoustics checkout (enables DELTA_WITH_ACOUSTICS)")
if(DELTA_ACOUSTICS_DIR AND EXISTS "${DELTA_ACOUSTICS_DIR}/CMakeLists.txt")
  set(_delta_acoustics_default ON)
else()
  set(_delta_acoustics_default OFF)
endif()
option(DELTA_WITH_ACOUSTICS "Link DELTA Acoustics into the engine output" ${_delta_acoustics_default})
if(DELTA_WITH_ACOUSTICS)
  if(NOT EXISTS "${DELTA_ACOUSTICS_DIR}/CMakeLists.txt")
    message(FATAL_ERROR "DELTA_WITH_ACOUSTICS=ON needs -DDELTA_ACOUSTICS_DIR=<delta-acoustics checkout> (not found: '${DELTA_ACOUSTICS_DIR}')")
  endif()
  # EXCLUDE_FROM_ALL: only the static target we link is built (not the shared library, tools or tests).
  add_subdirectory("${DELTA_ACOUSTICS_DIR}" "${CMAKE_BINARY_DIR}/delta-acoustics" EXCLUDE_FROM_ALL)
  message(STATUS "DELTA Acoustics: ON (${DELTA_ACOUSTICS_DIR})")
else()
  message(STATUS "DELTA Acoustics: OFF")
endif()

# Shared JUCE configuration for all of our targets.
add_library(delta_juce_config INTERFACE)
target_compile_definitions(delta_juce_config INTERFACE
  JUCE_WEB_BROWSER=0
  JUCE_USE_CURL=0
  JUCE_PLUGINHOST_VST3=1
  JUCE_PLUGINHOST_AU=$<IF:$<PLATFORM_ID:Darwin>,1,0>
  JUCE_PLUGINHOST_LADSPA=0
  JUCE_PLUGINHOST_LV2=0
  JUCE_USE_FLAC=0
  JUCE_USE_OGGVORBIS=0
  JUCE_USE_MP3AUDIOFORMAT=0
  JUCE_USE_WINDOWS_MEDIA_FORMAT=0
  JUCE_JACK=0
  JUCE_REPORT_APP_USAGE=0
  JUCE_STRICT_REFCOUNTEDPOINTER=1
  JUCE_MODAL_LOOPS_PERMITTED=0)

# ---- core library: everything testable without devices or plugins -----------
add_library(delta_engine_core STATIC
  src/core/Protocol.cpp
  src/core/Engine.cpp
  src/core/RenderPool.cpp
  src/core/EngineSettings.cpp
  src/core/Capture.cpp
  src/core/LatencyProbe.cpp
  src/core/Params.cpp
  src/core/TestSineProcessor.cpp
  src/core/SamplerProcessor.cpp
  src/core/SamplerCommands.cpp
  src/core/PluginLoader.cpp
  src/core/PluginScanService.cpp
  src/core/SpawnedProcess.cpp
  src/core/StateStore.cpp
  src/core/Controller.cpp
  src/core/ProcessMemory.cpp
  src/core/TemplateService.cpp
  src/core/EventHub.cpp
  src/core/Dispatcher.cpp
  src/core/SocketServer.cpp
  src/core/RenderClock.cpp
  src/core/Acoustics.cpp
  src/core/Master.cpp
  src/core/Performer.cpp
  src/core/AppMode.cpp)
target_include_directories(delta_engine_core PUBLIC src)
target_link_libraries(delta_engine_core
  PUBLIC  delta_juce_config
          juce::juce_core juce::juce_events juce::juce_audio_basics
          juce::juce_audio_formats juce::juce_audio_processors juce::juce_cryptography
  )
target_compile_options(delta_engine_core PRIVATE -Wall -Wextra)
if(DELTA_WITH_ACOUSTICS)
  target_compile_definitions(delta_engine_core PUBLIC DELTA_WITH_ACOUSTICS=1
                             DELTA_ACOUSTICS_DEFAULT_DIR="${DELTA_ACOUSTICS_DIR}")
  target_link_libraries(delta_engine_core PUBLIC delta_acoustics_live)
else()
  target_compile_definitions(delta_engine_core PUBLIC DELTA_WITH_ACOUSTICS=0)
endif()
if(APPLE)
  # JUCE's AudioUnit hosting (juce_AudioUnitPluginFormat.mm, AUGenericView) needs CoreAudioKit, but the
  # juce_audio_processors module does not link it (only plugin-client AU targets and juce_audio_utils do).
  # Propagated PUBLIC so the app and the tests link it too.
  target_link_libraries(delta_engine_core PUBLIC "-framework CoreAudioKit")
endif()

# ---- engine app ---------------------------------------------------------------
# Background agent app: LSUIElement = no Dock icon, no menu bar. Plugin editor windows are still ordinary
# windows and can become key (see docs/M0_TRIAL.md section 4 for what to verify on macOS).
juce_add_gui_app(delta-engine
  PRODUCT_NAME "delta-engine"
  COMPANY_NAME "DELTA"
  BUNDLE_ID "com.delta.engine"
  PLIST_TO_MERGE "<plist><dict><key>LSUIElement</key><true/></dict></plist>")
target_sources(delta-engine PRIVATE src/app/Main.cpp src/app/PluginWindows.cpp)
target_compile_definitions(delta-engine PRIVATE JUCE_USE_CURL=0 JUCE_WEB_BROWSER=0)
target_link_libraries(delta-engine
  PRIVATE delta_engine_core juce::juce_audio_devices juce::juce_gui_basics
          juce::juce_recommended_config_flags)
target_compile_options(delta-engine PRIVATE -Wall -Wextra)

# ---- out-of-process plugin scanner (the only code that calls findAllTypesForFile) ----------------
juce_add_console_app(delta-engine-scan PRODUCT_NAME "delta-engine-scan" COMPANY_NAME "DELTA")
target_sources(delta-engine-scan PRIVATE src/scan/Scan.cpp)
target_link_libraries(delta-engine-scan
  PRIVATE delta_juce_config juce::juce_audio_processors juce::juce_events juce::juce_recommended_config_flags)
target_compile_options(delta-engine-scan PRIVATE -Wall -Wextra)
if(APPLE)
  target_link_libraries(delta-engine-scan PRIVATE "-framework CoreAudioKit")
endif()

# The engine looks for delta-engine-scan next to its own executable (inside the .app bundle on macOS:
# delta-engine.app/Contents/MacOS), so copy it there after every build.
add_dependencies(delta-engine delta-engine-scan)
add_custom_command(TARGET delta-engine POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy $<TARGET_FILE:delta-engine-scan> $<TARGET_FILE_DIR:delta-engine>/
  COMMENT "Copying delta-engine-scan next to delta-engine")

# ---- ctl client ---------------------------------------------------------------
juce_add_console_app(delta-engine-ctl PRODUCT_NAME "delta-engine-ctl" COMPANY_NAME "DELTA")
target_sources(delta-engine-ctl PRIVATE src/ctl/Ctl.cpp)
target_include_directories(delta-engine-ctl PRIVATE src)
target_compile_definitions(delta-engine-ctl PRIVATE JUCE_USE_CURL=0 JUCE_WEB_BROWSER=0)
target_link_libraries(delta-engine-ctl
  PRIVATE juce::juce_core juce::juce_recommended_config_flags)
target_compile_options(delta-engine-ctl PRIVATE -Wall -Wextra)

# ---- tests (headless: no audio device, no display, no plugins) -------------------
enable_testing()
add_executable(delta-engine-tests
  tests/TestMain.cpp
  tests/ProtocolTests.cpp
  tests/EngineTests.cpp
  tests/CaptureTests.cpp
  tests/StateTests.cpp
  tests/ServerTests.cpp
  tests/ScanTests.cpp
  tests/TemplateTests.cpp
  tests/ParamTests.cpp
  tests/InitTests.cpp
  tests/AcousticsTests.cpp
  tests/MasterTests.cpp
  tests/NanGuardTests.cpp
  tests/AppModeTests.cpp
  tests/PerformerTests.cpp
  tests/SleepTests.cpp
  tests/RenderPoolTests.cpp
  tests/SettingsTests.cpp
  tests/CapacityTests.cpp
  tests/SamplerTests.cpp
  tests/PrerenderTests.cpp)
add_dependencies(delta-engine-tests delta-engine-scan)
target_compile_definitions(delta-engine-tests PRIVATE DELTA_TEST_SCANNER="$<TARGET_FILE:delta-engine-scan>"
  DELTA_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(delta-engine-tests
  PRIVATE delta_engine_core Catch2::Catch2 juce::juce_recommended_config_flags)
target_compile_options(delta-engine-tests PRIVATE -Wall -Wextra)
add_test(NAME delta-engine-tests COMMAND delta-engine-tests)
