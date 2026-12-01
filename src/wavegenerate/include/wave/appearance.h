#pragma once

#include "wave/model.h"

#include <QPalette>
#include <QPainterPath>
#include <QPen>
#include <QStringList>

#if defined(_WIN32) && defined(wavewidgets_EXPORTS)
#define WAVE_APPEARANCE_API __declspec(dllexport)
#else
#define WAVE_APPEARANCE_API
#endif

namespace wave {

enum class WaveformColorScheme {
    Light,
    Dark
};

struct WAVE_APPEARANCE_API WaveformTheme {
    QColor application;
    QColor canvas;
    QColor panel;
    QColor raised;
    QColor gridMajor;
    QColor gridMinor;
    QColor border;
    QColor text;
    QColor mutedText;
    QColor bit;
    QColor bus;
    QColor clock;
    QColor unknown;
    QColor expected;
    QColor actual;
    QColor difference;
    QColor cursor;
    QColor selection;
    QColor focus;
    QColor status;
    QColor diagnostic;
    QColor accent;
    QColor accentSecondary;
    QColor selectionText;
    QColor success;
    QColor warning;
    QColor error;
    QColor information;
    QColor successSurface;
    QColor warningSurface;
    QColor errorSurface;
    QColor informationSurface;
};

namespace appearance {
WaveformTheme theme(WaveformColorScheme scheme);
WaveformColorScheme colorScheme(const QPalette& palette);
}

struct WAVE_APPEARANCE_API SignalStyleSettings {
    QString preset{QStringLiteral("inherit")};
    QString edge{QStringLiteral("preset")};
    QString corners{QStringLiteral("preset")};
    QString palette{QStringLiteral("inherit")};
    double stroke{0};
    QColor fill;
    [[nodiscard]] bool operator==(const SignalStyleSettings&) const = default;
};

struct WAVE_APPEARANCE_API SignalStyle {
    QColor color;
    QColor fill;
    double stroke{1.8};
    double bevel{7};
    double ramp{3};
    bool trapezoid{false};
    bool rounded{false};
    bool doubleOutline{false};
    bool facets{false};
    bool halo{false};
    bool pixel{false};
    [[nodiscard]] QPen pen(bool preview = false) const;
    [[nodiscard]] QPainterPath valuePath(const QRectF& rect) const;
};

struct WAVE_APPEARANCE_API SignalBackgroundStyle {
    enum class Ruling { None, Ruled, Graph, Crosses };
    WaveformTheme theme{appearance::theme(WaveformColorScheme::Light)};
    QColor cycleBand;
    Qt::PenStyle minorGrid{Qt::SolidLine};
    Ruling ruling{Ruling::None};
};

namespace appearance {
QStringList presetIds();
QStringList presetNames();
SignalStyleSettings settings(const JsonExtensions& extensions);
void storeSettings(JsonExtensions& extensions, const SignalStyleSettings& settings);
SignalStyle signal(const Project* project, const Lane& lane, WaveformColorScheme scheme);
SignalBackgroundStyle background(const Project* project, WaveformColorScheme scheme);
QPainterPath valuePath(const SignalStyle& style, const QRectF& rect);
}

inline QPen SignalStyle::pen(bool preview) const
{
    return QPen(color, stroke, preview ? Qt::DashLine : Qt::SolidLine,
                rounded ? Qt::RoundCap : Qt::FlatCap, rounded ? Qt::RoundJoin : Qt::MiterJoin);
}

inline QPainterPath SignalStyle::valuePath(const QRectF& rect) const
{ return appearance::valuePath(*this, rect); }

} // namespace wave

#undef WAVE_APPEARANCE_API
