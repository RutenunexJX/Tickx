cmake_minimum_required(VERSION 3.24)

project(Tickx VERSION 0.15.17 LANGUAGES CXX)

include(GNUInstallDirs)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

if(WIN32)
    enable_language(RC)
endif()

option(WAVEWORKBENCH_BUILD_TESTS "Build automated tests" ON)
option(WAVEWORKBENCH_ENABLE_WELLEN "Build the Wellen FST reader" ON)

find_package(Qt6 6.10.2 EXACT REQUIRED COMPONENTS Core Gui Widgets WidgetsPrivate Svg Concurrent)
find_package(SuiteApp 1.0.2 CONFIG QUIET)

# Pinned, in-tree source; see third_party/elawidgettools/WAVEWORKBENCH.md.
# Ela includes Qt private headers, so the Qt patch version is part of the pin.
set(QT_VERSION_MAJOR 6)
set(ELAWIDGETTOOLS_BUILD_STATIC_LIB OFF CACHE BOOL "Build Ela as a private runtime" FORCE)
add_subdirectory(third_party/elawidgettools EXCLUDE_FROM_ALL)
set_target_properties(ElaWidgetTools PROPERTIES
    OUTPUT_NAME "WaveWorkbenchEla"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")

if(WAVEWORKBENCH_ENABLE_WELLEN)
    find_program(CARGO_EXECUTABLE
        NAMES cargo
        HINTS "$ENV{USERPROFILE}/.cargo/bin"
    )
    if(NOT CARGO_EXECUTABLE)
        message(FATAL_ERROR
            "WAVEWORKBENCH_ENABLE_WELLEN=ON requires the Rust cargo executable")
    endif()
    set(WAVE_WELLEN_READER_CARGO_OUTPUT
        "${CMAKE_BINARY_DIR}/cargo-target/release/wave-wellen-reader${CMAKE_EXECUTABLE_SUFFIX}")
    set(WAVE_WELLEN_READER_OUTPUT
        "${CMAKE_BINARY_DIR}/wave-wellen-reader${CMAKE_EXECUTABLE_SUFFIX}")
    add_custom_command(
        OUTPUT "${WAVE_WELLEN_READER_OUTPUT}"
        COMMAND "${CMAKE_COMMAND}" -E env
            "CARGO_TARGET_DIR=${CMAKE_BINARY_DIR}/cargo-target"
            "${CARGO_EXECUTABLE}" build --release --locked
            --manifest-path "${CMAKE_SOURCE_DIR}/tools/wellen_reader/Cargo.toml"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "${WAVE_WELLEN_READER_CARGO_OUTPUT}"
            "${WAVE_WELLEN_READER_OUTPUT}"
        DEPENDS
            tools/wellen_reader/Cargo.toml
            tools/wellen_reader/Cargo.lock
            tools/wellen_reader/src/main.rs
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
        COMMENT "Building the Wellen on-demand FST reader"
        VERBATIM
    )
    add_custom_target(wave-wellen-reader ALL
        DEPENDS "${WAVE_WELLEN_READER_OUTPUT}")
endif()

function(wave_enable_warnings target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /permissive-)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endfunction()

add_library(wavetime STATIC
    src/wavetime/src/time.cpp
    src/wavetime/src/timeline_viewport.cpp
)
target_include_directories(wavetime
    PUBLIC src/wavetime/include
)
wave_enable_warnings(wavetime)

add_library(wavecore STATIC
    src/wavecore/src/model.cpp
)
target_include_directories(wavecore
    PUBLIC src/wavecore/include
)
target_link_libraries(wavecore PUBLIC wavetime)
wave_enable_warnings(wavecore)

add_library(waveedit STATIC
    src/waveedit/src/commands.cpp
)
target_include_directories(waveedit
    PUBLIC src/waveedit/include
)
target_link_libraries(waveedit PUBLIC wavecore)
wave_enable_warnings(waveedit)

add_library(waveproject STATIC
    src/waveproject/src/project_io.cpp
)
target_include_directories(waveproject
    PUBLIC src/waveproject/include
)
target_link_libraries(waveproject PUBLIC wavecore Qt6::Core)
wave_enable_warnings(waveproject)

add_library(wavevalidate STATIC
    src/wavevalidate/src/condition.cpp
    src/wavevalidate/src/validation.cpp
)
target_include_directories(wavevalidate
    PUBLIC src/wavevalidate/include
)
target_link_libraries(wavevalidate PUBLIC wavecore)
wave_enable_warnings(wavevalidate)

add_library(wavetrace STATIC
    src/waveimport/src/trace.cpp
    src/waveimport/src/trace_hierarchy.cpp
)
target_include_directories(wavetrace
    PUBLIC src/waveimport/include
)
target_link_libraries(wavetrace PUBLIC wavecore)
wave_enable_warnings(wavetrace)

# Compatibility target for existing consumers. Trace parsing now has a
# dedicated ownership boundary without forcing downstream source changes.
add_library(waveimport INTERFACE)
target_link_libraries(waveimport INTERFACE wavetrace)

add_library(wavefst STATIC
    src/waveimport/src/fst_trace.cpp
)
target_include_directories(wavefst
    PUBLIC src/waveimport/include
)
target_link_libraries(wavefst PUBLIC wavetrace Qt6::Core)
wave_enable_warnings(wavefst)
if(WAVEWORKBENCH_ENABLE_WELLEN)
    add_dependencies(wavefst wave-wellen-reader)
endif()

add_library(wavecompare STATIC
    src/wavecompare/src/compare.cpp
    src/wavecompare/src/simulation_check.cpp
)
target_include_directories(wavecompare
    PUBLIC src/wavecompare/include
)
target_link_libraries(
    wavecompare PUBLIC wavecore waveimport wavevalidate waveintegration)
wave_enable_warnings(wavecompare)

add_library(waveintegration STATIC
    src/waveintegration/src/integration.cpp
    src/waveintegration/src/module_manifest.cpp
    src/waveintegration/src/simulation_source_navigation.cpp
    src/waveintegration/src/simulation_scenario_store.cpp
    src/waveintegration/src/stimulus_scenario.cpp
)
target_include_directories(waveintegration
    PUBLIC src/waveintegration/include
)
target_link_libraries(
    waveintegration PUBLIC wavecore waveimport wavevalidate Qt6::Core)
wave_enable_warnings(waveintegration)

add_library(wavesim STATIC
    src/wavesim/src/simulation_runner.cpp
    src/wavesim/src/simulation_build_cache.cpp
    src/wavesim/src/simulation_batch.cpp
    src/wavesim/src/simulation_pipeline.cpp
    src/wavesim/src/simulation_session.cpp
)
target_include_directories(wavesim
    PUBLIC src/wavesim/include
)
target_link_libraries(wavesim PUBLIC waveintegration waveimport waveproject Qt6::Core)
wave_enable_warnings(wavesim)

add_library(wavegenerate STATIC
    src/wavegenerate/src/appearance.cpp
    src/wavegenerate/src/waveform_painter.cpp
    src/wavegenerate/src/export.cpp
    src/wavegenerate/src/image_pair_transaction.cpp
)
target_include_directories(wavegenerate
    PUBLIC src/wavegenerate/include
)
target_link_libraries(wavegenerate
    PUBLIC wavecore Qt6::Core Qt6::Gui Qt6::Svg
)
wave_enable_warnings(wavegenerate)

add_library(waveautomation STATIC
    src/waveautomation/src/automation.cpp
)
target_include_directories(waveautomation
    PUBLIC src/waveautomation/include
)
target_link_libraries(waveautomation
    PUBLIC wavecore wavetime waveedit wavevalidate Qt6::Core
)
wave_enable_warnings(waveautomation)

add_library(wavewidgets SHARED
    src/app/quick_waveform.cpp
    src/app/quick_waveform.h
    src/app/signal_style.cpp
    src/app/signal_style.h
    src/app/signal_style_preview.cpp
    src/app/signal_style_preview.h
    src/app/signal_style_dialog.cpp
    src/app/signal_style_dialog.h
    src/app/ui_controls.cpp
    src/app/ui_feedback.cpp
    src/app/ui_icons.cpp
    src/app/ui_controls.h
    src/app/main_window.cpp
    src/app/lane_editing.cpp
    src/app/lane_editing.h
    src/app/main_window_automation.cpp
    src/app/main_window.h
    src/app/trace_canvas.cpp
    src/app/trace_canvas.h
    src/app/trace_signal_browser.cpp
    src/app/trace_signal_browser.h
    src/app/waveform_theme.cpp
    src/app/waveform_theme.h
    src/app/waveform_view.cpp
    src/app/waveform_view.h
    src/app/wave_canvas.cpp
    src/app/wave_canvas.h
    src/wavewidgets/src/widgets.cpp
    src/wavewidgets/src/stimulus_editor.cpp
    src/wavewidgets/src/wave_editor.cpp
    src/wavewidgets/include/wave/widgets.h
    src/wavewidgets/include/wave/widgets_export.h
)
target_include_directories(wavewidgets
    PUBLIC
        src/app
        src/wavewidgets/include
)
target_link_libraries(wavewidgets
    PUBLIC wavecore wavetime waveedit waveproject wavevalidate wavegenerate wavetrace wavefst wavecompare waveintegration wavesim
            Qt6::Core Qt6::Gui Qt6::Widgets Qt6::Concurrent ${CMAKE_DL_LIBS}
    PRIVATE Ela::WidgetTools waveautomation
)
if(SuiteApp_FOUND)
    target_sources(wavewidgets PRIVATE
        src/app/suite_integration.cpp
        src/app/suite_integration.h)
    target_link_libraries(wavewidgets PRIVATE SuiteApp::suiteapp)
endif()
if(WAVEWORKBENCH_ENABLE_WELLEN)
    add_dependencies(wavewidgets wave-wellen-reader)
endif()
set_target_properties(wavewidgets PROPERTIES
    PREFIX ""
    OUTPUT_NAME "wavewidgets"
    WINDOWS_EXPORT_ALL_SYMBOLS ON
)
wave_enable_warnings(wavewidgets)

add_executable(Tickx WIN32
    src/app/main.cpp
    resources/wave-workbench.qrc
)
if(WIN32)
    find_package(Qt6 6.10.2 EXACT REQUIRED COMPONENTS Network)
    target_sources(Tickx PRIVATE resources/wave-workbench.rc
        src/app/deskgrid_session.cpp src/app/deskgrid_session.h)
    target_link_libraries(Tickx PRIVATE Qt6::Network user32)
    configure_file(resources/tickx-version.rc.in "${CMAKE_CURRENT_BINARY_DIR}/tickx-version.rc" @ONLY)
    target_sources(Tickx PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/tickx-version.rc")
endif()
target_link_libraries(Tickx PRIVATE wavewidgets)
target_compile_definitions(Tickx
    PRIVATE WAVEWORKBENCH_VERSION="${PROJECT_VERSION}")
if(SuiteApp_FOUND)
    target_link_libraries(Tickx PRIVATE SuiteApp::suiteapp)
    target_compile_definitions(Tickx
        PRIVATE WAVEWORKBENCH_HAS_SUITEAPP=1)
endif()
wave_enable_warnings(Tickx)

add_executable(wave-generate
    src/cli/generate_main.cpp
    src/cli/scenario_selection.h
)
target_link_libraries(wave-generate
    PRIVATE waveproject wavegenerate Qt6::Core Qt6::Gui
)
wave_enable_warnings(wave-generate)

add_executable(wave-compare
    src/cli/compare_main.cpp
    src/cli/scenario_selection.h
)
target_link_libraries(wave-compare
    PRIVATE waveproject waveimport wavefst wavecompare Qt6::Core
)
if(WAVEWORKBENCH_ENABLE_WELLEN)
    add_dependencies(wave-compare wave-wellen-reader)
endif()
wave_enable_warnings(wave-compare)

add_executable(wave-bridge
    src/cli/bridge_main.cpp
    src/cli/scenario_selection.h
)
target_link_libraries(wave-bridge
    PRIVATE waveproject waveintegration Qt6::Core
)
wave_enable_warnings(wave-bridge)

add_executable(wave-sim-runner
    src/cli/simulation_runner_main.cpp
)
target_link_libraries(wave-sim-runner PRIVATE wavesim Qt6::Core)
wave_enable_warnings(wave-sim-runner)

add_executable(wave-cli
    src/cli/wave_cli_main.cpp
    src/cli/session_cli.cpp
    src/cli/scenario_selection.h
)
target_link_libraries(wave-cli
    PRIVATE waveautomation waveproject Qt6::Core
)
if(SuiteApp_FOUND)
    target_link_libraries(wave-cli PRIVATE SuiteApp::suiteapp)
    target_compile_definitions(wave-cli PRIVATE WAVEWORKBENCH_HAS_SUITEAPP=1)
endif()
wave_enable_warnings(wave-cli)

set(WAVEWORKBENCH_PORTABLE_TARGETS
    ElaWidgetTools
    wavewidgets
    Tickx
    wave-cli
    wave-generate
    wave-compare
    wave-bridge
    wave-sim-runner
)

file(GENERATE OUTPUT "${CMAKE_BINARY_DIR}/tickx-build-config.json" CONTENT
    "{\"application\":\"Tickx\",\"version\":\"${PROJECT_VERSION}\",\"suiteApp\":$<IF:$<BOOL:${SuiteApp_FOUND}>,true,false>,\"wellen\":$<IF:$<BOOL:${WAVEWORKBENCH_ENABLE_WELLEN}>,true,false>}\n")

configure_file(
    "${CMAKE_SOURCE_DIR}/docs/PACKAGE-README.txt.in"
    "${CMAKE_BINARY_DIR}/PACKAGE-README.txt"
    @ONLY
)

install(
    TARGETS ${WAVEWORKBENCH_PORTABLE_TARGETS}
    RUNTIME DESTINATION . COMPONENT Portable
    LIBRARY DESTINATION . COMPONENT Portable
    ARCHIVE DESTINATION lib COMPONENT Portable
)
install(
    FILES
        "${CMAKE_SOURCE_DIR}/README.md"
        "${CMAKE_SOURCE_DIR}/LICENSE"
        "${CMAKE_SOURCE_DIR}/NOTICE"
        "${CMAKE_SOURCE_DIR}/THIRD-PARTY-NOTICES.md"
        "${CMAKE_BINARY_DIR}/PACKAGE-README.txt"
    DESTINATION .
    COMPONENT Portable
)
install(FILES third_party/elawidgettools/LICENSE
    third_party/elawidgettools/UPSTREAM-REVISION.md
    third_party/elawidgettools/WAVEWORKBENCH.md
    third_party/elawidgettools/ZeroSlack-Apache-2.0.txt
    third_party/elawidgettools/Font/FontAwesome-LICENSE.txt
    DESTINATION licenses/ElaWidgetTools COMPONENT Portable)
install(DIRECTORY third_party/elawidgettools/patches/
    DESTINATION licenses/ElaWidgetTools/patches COMPONENT Portable
    FILES_MATCHING PATTERN "*.patch")
install(DIRECTORY third_party/runtime-licenses/
    DESTINATION licenses COMPONENT Portable)
if(WAVEWORKBENCH_ENABLE_WELLEN)
    include(cmake/VerifyWellenNotices.cmake)
    install(PROGRAMS "${WAVE_WELLEN_READER_OUTPUT}"
        DESTINATION .
        COMPONENT Portable)
    install(FILES tools/wellen_reader/LICENSE
        DESTINATION licenses/wave-wellen-reader COMPONENT Portable)
    install(DIRECTORY third_party/wellen-licenses/
        DESTINATION licenses/Wellen COMPONENT Portable)
    install(DIRECTORY third_party/rust-runtime-notices/
        DESTINATION licenses/Rust COMPONENT Portable)
endif()
install(
    FILES
        "${CMAKE_SOURCE_DIR}/docs/interaction.md"
        "${CMAKE_SOURCE_DIR}/docs/ASSET-PROVENANCE.md"
        "${CMAKE_SOURCE_DIR}/docs/PUBLIC-RELEASE-REVIEW.md"
        "${CMAKE_SOURCE_DIR}/docs/ela-migration.md"
        "${CMAKE_SOURCE_DIR}/docs/automation-cli.md"
        "${CMAKE_SOURCE_DIR}/docs/cli-sessions.md"
        "${CMAKE_SOURCE_DIR}/docs/cli-quick-start.md"
        "${CMAKE_SOURCE_DIR}/docs/integration-contracts.md"
        "${CMAKE_SOURCE_DIR}/docs/simulation-runner.md"
        "${CMAKE_SOURCE_DIR}/docs/project-format.md"
        "${CMAKE_SOURCE_DIR}/docs/fst-reader.md"
        "${CMAKE_SOURCE_DIR}/docs/wave-preview-v1.md"
    DESTINATION docs
    COMPONENT Portable
)
install(
    FILES
        "${CMAKE_SOURCE_DIR}/docs/examples/quick-start.operations.json"
    DESTINATION docs/examples
    COMPONENT Portable
)
install(
    DIRECTORY "${CMAKE_SOURCE_DIR}/src/waveautomation/schemas/automation/"
    DESTINATION schemas/automation
    COMPONENT Portable
)
install(
    DIRECTORY "${CMAKE_SOURCE_DIR}/src/waveintegration/schemas/stimulus/"
    DESTINATION schemas/stimulus
    COMPONENT Portable
)
install(
    DIRECTORY "${CMAKE_SOURCE_DIR}/src/wavewidgets/schemas/wave-preview/"
    DESTINATION schemas/wave-preview
    COMPONENT Portable
)
install(
    DIRECTORY "${CMAKE_SOURCE_DIR}/examples/cli-session/"
    DESTINATION examples/cli-session
    COMPONENT Portable
)
install(
    DIRECTORY "${CMAKE_SOURCE_DIR}/examples/handshake/"
    DESTINATION examples/handshake
    COMPONENT Portable
)

if(WIN32)
    set_property(TARGET Tickx PROPERTY WIN32_EXECUTABLE TRUE)
endif()

if(WAVEWORKBENCH_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
