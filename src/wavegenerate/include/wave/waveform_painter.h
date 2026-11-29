#pragma once

#include "wave/appearance.h"

#include <functional>

class QPainter;

namespace wave {

inline constexpr std::string_view kBusPresetExtension = "waveWorkbench.busPreset";
QString busPresetDisplayLabel(std::string_view presetId);
QString displayLaneValue(const Lane& lane, std::string_view value);
std::string busPresetId(const Segment& segment);

struct WaveformGrid { Tick major, minor, anchor, first; };
WaveformGrid waveformGrid(const ClockDomain* clock, Tick visibleStart, Tick major, double pixelsPerTick);
void paintWaveRuling(QPainter& painter, const QRect& rect, const SignalBackgroundStyle& background,
                     const std::vector<int>& majorGridX);
void paintBusStateIcon(QPainter& painter, bool reserved, const QRect& rect, const QColor& color);

struct WaveformPainter {
    const Project* project;
    const WaveformTheme& theme;
    WaveformColorScheme scheme;
    double pixelsPerTick;
    std::function<int(Tick)> xAtTick;
    void drawLane(QPainter& painter, const Lane& lane, const QRect& rect,
                  Tick start, Tick end, bool preview = false) const;
private:
    void drawClock(
        QPainter& painter,
        const Lane& lane,
        const QRect& rect,
        Tick visibleStart,
        Tick visibleEnd,
        bool preview) const;
    void drawBitSegments(
        QPainter& painter,
        const Lane& lane,
        const QRect& rect,
        Tick visibleStart,
        Tick visibleEnd,
        bool preview) const;
    void drawBusSegments(
        QPainter& painter,
        const Lane& lane,
        const QRect& rect,
        Tick visibleStart,
        Tick visibleEnd,
        bool preview) const;
};

} // namespace wave
