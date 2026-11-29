#pragma once

#include "waveform_theme.h"

#include <QWidget>

class QComboBox;
class QDoubleSpinBox;
class QLineEdit;

namespace wave {

[[nodiscard]] WAVEWIDGETS_API QStringList signalStylePresetIds();
[[nodiscard]] WAVEWIDGETS_API QStringList signalStylePresetNames();
[[nodiscard]] WAVEWIDGETS_API SignalStyleSettings signalStyleSettings(const JsonExtensions& extensions);
WAVEWIDGETS_API void storeSignalStyleSettings(JsonExtensions& extensions, const SignalStyleSettings& settings);
[[nodiscard]] WAVEWIDGETS_API SignalStyle resolvedSignalStyle(const Project* project, const Lane& lane,
                                                              WaveformColorScheme scheme);
[[nodiscard]] WAVEWIDGETS_API SignalBackgroundStyle resolvedSignalBackground(const Project* project,
                                                                            WaveformColorScheme scheme);

class WAVEWIDGETS_API SignalStyleEditor final : public QWidget {
public:
    SignalStyleEditor(const SignalStyleSettings& initial, bool allowInherit, QWidget* parent = nullptr);
    [[nodiscard]] SignalStyleSettings settings() const;
    [[nodiscard]] bool valid() const;
    void setDetailsVisible(bool visible);
private:
    SignalStyleSettings initial_;
    QComboBox* preset_;
    QComboBox* edge_{nullptr};
    QComboBox* corners_{nullptr};
    QComboBox* palette_;
    QDoubleSpinBox* stroke_;
    QLineEdit* fill_;
};

} // namespace wave
