cmake_minimum_required(VERSION 3.22)
project(DeltaEngine VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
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
  JUCE_DISPLAY_SPLASH_SCREEN=0
  JUCE_REPORT_APP_USAGE=0
  JUCE_STRICT_REFCOUNTEDPOINTER=1
  JUCE_MODAL_LOOPS_PERMITTED=0)

# ---- core library: everything testable without devices or plugins -----------
add_library(delta_engine_core STATIC
  src/core/Protocol.cpp
  src/core/Engine.cpp
  src/core/TestSineProcessor.cpp
  src/core/PluginLoader.cpp
  src/core/StateStore.cpp
  src/core/Controller.cpp
  src/core/Dispatcher.cpp
  src/core/SocketServer.cpp
  src/core/RenderClock.cpp)
target_include_directories(delta_engine_core PUBLIC src)
target_link_libraries(delta_engine_core
  PUBLIC  delta_juce_config
          juce::juce_core juce::juce_events juce::juce_audio_basics
          juce::juce_audio_processors juce::juce_cryptography
  )
target_compile_options(delta_engine_core PRIVATE -Wall -Wextra)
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
  PLIST_TO_MERGE "<key>LSUIElement</key><true/>")
target_sources(delta-engine PRIVATE src/app/Main.cpp src/app/PluginWindows.cpp)
target_compile_definitions(delta-engine PRIVATE JUCE_USE_CURL=0 JUCE_WEB_BROWSER=0)
target_link_libraries(delta-engine
  PRIVATE delta_engine_core juce::juce_audio_devices juce::juce_gui_basics
          juce::juce_recommended_config_flags)
target_compile_options(delta-engine PRIVATE -Wall -Wextra)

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
  tests/StateTests.cpp
  tests/ServerTests.cpp)
target_link_libraries(delta-engine-tests
  PRIVATE delta_engine_core Catch2::Catch2 juce::juce_recommended_config_flags)
target_compile_options(delta-engine-tests PRIVATE -Wall -Wextra)
add_test(NAME delta-engine-tests COMMAND delta-engine-tests)
