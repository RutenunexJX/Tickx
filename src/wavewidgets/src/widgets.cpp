#include "wave/widgets.h"

#include "main_window.h"
#include "waveform_view.h"
#include "wave/project_io.h"

#include <QByteArray>
#include <QFileInfo>
#include <QString>
#include <QVariant>
#include <QWidget>

#include <algorithm>
#include <cstring>
#include <utility>

namespace {

void writeError(
    const QString& message,
    char* destination,
    const std::size_t capacity) noexcept
{
    if (!destination || capacity == 0) return;
    const QByteArray utf8 = message.toUtf8();
    const auto count = std::min(capacity - 1, static_cast<std::size_t>(utf8.size()));
    if (count > 0) std::memcpy(destination, utf8.constData(), count);
    destination[count] = '\0';
}

} // namespace

int wavewidgets_abi_version() noexcept
{
    return wave::kWaveWidgetsAbiVersion;
}

int wavewidgets_create_project_editor_v1(
    const char* projectPathUtf8, QWidget* parent, QWidget** editor,
    char* errorUtf8, const std::size_t errorCapacity) noexcept
{
    if (editor) *editor = nullptr;
    if (!editor || !projectPathUtf8 || !*projectPathUtf8) {
        writeError(QStringLiteral("A drawing project path and output pointer are required."), errorUtf8, errorCapacity);
        return 1;
    }
    try {
        const auto path = wave::preferredProjectLoadPath(QString::fromUtf8(projectPathUtf8));
        auto loaded = wave::loadProjectFile(path);
        if (!loaded.ok()) {
            writeError(loaded.error, errorUtf8, errorCapacity);
            return 2;
        }
        auto* window = new wave::MainWindow(std::move(*loaded.project), path, parent);
        window->setWindowFlag(Qt::Window, false);
        window->setAttribute(Qt::WA_DeleteOnClose, false);
        window->setProperty("wavewidgets.contract", QString::fromLatin1(wave::kProjectEditorContract));
        window->setProperty("wavewidgets.abiVersion", wave::kWaveWidgetsAbiVersion);
        window->setProperty("wavewidgets.projectPath", QFileInfo(path).absoluteFilePath());
        window->setProperty("wavewidgets.projectId", QString::fromStdString(window->project().id));
        window->setProperty("wavewidgets.scenarioCount", static_cast<int>(window->project().scenarios.size()));
        *editor = window;
        writeError({}, errorUtf8, errorCapacity);
        return 0;
    } catch (const std::exception& exception) {
        writeError(QString::fromUtf8(exception.what()), errorUtf8, errorCapacity);
    } catch (...) {
        writeError(QStringLiteral("The drawing editor could not be created."), errorUtf8, errorCapacity);
    }
    return 3;
}

int wavewidgets_create_waveform_view_v1(
    QWidget* parent,
    QWidget** view,
    char* errorUtf8,
    const std::size_t errorCapacity) noexcept
{
    if (view) *view = nullptr;
    if (!view) {
        writeError(QStringLiteral("A waveform view output pointer is required."),
                   errorUtf8, errorCapacity);
        return 1;
    }
    try {
        auto* created = new wave::WaveformView(parent);
        created->setProperty(
            "wavewidgets.contract",
            QString::fromLatin1(wave::kWaveformViewContract));
        created->setProperty(
            "wavewidgets.previewContract",
            QString::fromLatin1(wave::kWavePreviewPayloadContract));
        created->setProperty("wavewidgets.abiVersion", wave::kWaveWidgetsAbiVersion);
        *view = created;
        writeError({}, errorUtf8, errorCapacity);
        return 0;
    } catch (const std::exception& exception) {
        writeError(QString::fromUtf8(exception.what()), errorUtf8, errorCapacity);
        return 2;
    } catch (...) {
        writeError(QStringLiteral("The waveform view could not be created."),
                   errorUtf8, errorCapacity);
        return 3;
    }
}

int wavewidgets_set_waveform_preview_v1(
    QWidget* view,
    const char* payloadUtf8,
    const std::size_t payloadSize,
    char* errorUtf8,
    const std::size_t errorCapacity) noexcept
{
    if (!view || !payloadUtf8 || payloadSize == 0) {
        writeError(QStringLiteral("A waveform view and non-empty payload are required."),
                   errorUtf8, errorCapacity);
        return 1;
    }
    if (payloadSize > 8U * 1024U * 1024U) {
        writeError(QStringLiteral("wave-preview/v1 payload exceeds the 8 MiB limit."),
                   errorUtf8, errorCapacity);
        return 2;
    }
    auto* waveformView = qobject_cast<wave::WaveformView*>(view);
    if (!waveformView
        || view->property("wavewidgets.contract").toString()
               != QString::fromLatin1(wave::kWaveformViewContract)) {
        writeError(QStringLiteral("The target widget is not a waveform-view/v1 instance."),
                   errorUtf8, errorCapacity);
        return 3;
    }
    try {
        const QByteArray payload(payloadUtf8, static_cast<qsizetype>(payloadSize));
        if (!waveformView->replacePreviewPayload(payload)) {
            writeError(waveformView->lastError(), errorUtf8, errorCapacity);
            return 4;
        }
        writeError({}, errorUtf8, errorCapacity);
        return 0;
    } catch (const std::exception& exception) {
        writeError(QString::fromUtf8(exception.what()), errorUtf8, errorCapacity);
        return 5;
    } catch (...) {
        writeError(QStringLiteral("The waveform preview payload could not be applied."),
                   errorUtf8, errorCapacity);
        return 6;
    }
}
