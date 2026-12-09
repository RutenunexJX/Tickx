#pragma once

#include "wave/widgets_export.h"

#include <cstddef>

class QWidget;

namespace wave {

inline constexpr int kWaveWidgetsAbiVersion = 1;
inline constexpr const char* kWaveformViewContract =
    "wave-workbench.waveform-view/v1";
inline constexpr const char* kWavePreviewPayloadContract = "wave-preview/v1";

inline constexpr const char* kProjectEditorContract = "wave-workbench.project-editor/v1";
inline constexpr const char* kWaveEditorContract = "wave-workbench.wave-editor/v1";
inline constexpr const char* kWaveEditorStyleCapability = "wave-style/v1";
using WaveEditorCallback = void (*)(void* context, const char* eventJson, std::size_t size);

} // namespace wave

extern "C" {

WAVEWIDGETS_API int wavewidgets_abi_version() noexcept;

// Path-based SuiteApp surface for a saved drawing project.
WAVEWIDGETS_API int wavewidgets_create_project_editor_v1(
    const char* projectPathUtf8, QWidget* parent, QWidget** editor,
    char* errorUtf8, std::size_t errorCapacity) noexcept;

// Complete editor. Null project / zero size creates a blank project in Preview.
// Call on the matching Qt GUI thread. Callback bytes last for the callback;
// queue mutations and destruction. project/state required sizes include NUL.
WAVEWIDGETS_API int wavewidgets_create_wave_editor_v1(
    const char* projectJson, std::size_t projectSize, const char* hostQtVersion,
    QWidget* parent, QWidget** editor, char* error, std::size_t errorCapacity) noexcept;
WAVEWIDGETS_API int wavewidgets_wave_editor_project_v1(
    QWidget* editor, char* destination, std::size_t capacity, std::size_t* required,
    char* error, std::size_t errorCapacity) noexcept;
WAVEWIDGETS_API int wavewidgets_wave_editor_state_v1(
    QWidget* editor, char* destination, std::size_t capacity, std::size_t* required,
    char* error, std::size_t errorCapacity) noexcept;
WAVEWIDGETS_API int wavewidgets_configure_wave_editor_v1(
    QWidget* editor, const char* json, std::size_t size, char* error, std::size_t errorCapacity) noexcept;
WAVEWIDGETS_API int wavewidgets_sync_wave_editor_v1(
    QWidget* editor, const char* projectJson, std::size_t size, char* error, std::size_t errorCapacity) noexcept;
WAVEWIDGETS_API int wavewidgets_wave_editor_action_v1(
    QWidget* editor, const char* action, char* error, std::size_t errorCapacity) noexcept;
WAVEWIDGETS_API int wavewidgets_set_wave_editor_callback_v1(
    QWidget* editor, wave::WaveEditorCallback callback, void* context,
    char* error, std::size_t errorCapacity) noexcept;

WAVEWIDGETS_API int wavewidgets_create_waveform_view_v1(
    QWidget* parent,
    QWidget** view,
    char* errorUtf8,
    std::size_t errorCapacity) noexcept;

WAVEWIDGETS_API int wavewidgets_set_waveform_preview_v1(
    QWidget* view,
    const char* payloadUtf8,
    std::size_t payloadSize,
    char* errorUtf8,
    std::size_t errorCapacity) noexcept;

}
