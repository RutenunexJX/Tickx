#pragma once

#include "wave/widgets_export.h"

#include "wave/appearance.h"

namespace wave {

struct WAVEWIDGETS_API WaveformMetrics {
    int spacingUnit{4};
    int controlHeight{32};
    int compactControlHeight{28};
    int radius{6};
    int panelHeaderHeight{32};
    int noticePadding{8};
    int focusRingWidth{2};
};

[[nodiscard]] WAVEWIDGETS_API WaveformTheme waveformTheme(WaveformColorScheme scheme);
[[nodiscard]] WAVEWIDGETS_API WaveformColorScheme waveformColorScheme(const QPalette& palette);
[[nodiscard]] WAVEWIDGETS_API WaveformMetrics waveformMetrics() noexcept;
[[nodiscard]] WAVEWIDGETS_API double waveColorContrastRatio(
    const QColor& foreground,
    const QColor& background) noexcept;
[[nodiscard]] WAVEWIDGETS_API bool waveReducedMotionEnabled();
[[nodiscard]] WAVEWIDGETS_API QString waveApplicationStyleSheet(
    WaveformColorScheme scheme);

} // namespace wave
