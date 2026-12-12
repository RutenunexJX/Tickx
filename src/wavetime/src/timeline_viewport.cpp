#include "wave/timeline_viewport.h"

#include <algorithm>
#include <cmath>

namespace wave {
namespace {

// A one-pixel viewport can cover even the full signed 64-bit domain.
constexpr double kMinimumScale = 0x1p-64;
constexpr double kMaximumScale = 1.0e6;

std::uint64_t tickDistance(const Tick lower, const Tick upper) noexcept
{
    return static_cast<std::uint64_t>(upper) - static_cast<std::uint64_t>(lower);
}

double finiteOr(const double value, const double fallback) noexcept
{
    return std::isfinite(value) ? value : fallback;
}

} // namespace

TimelineViewport::TimelineViewport(
    const Tick domainStart,
    const Tick domainEnd,
    const double pixelsPerTick,
    const double originPixel,
    const double pixelOffset) noexcept
{
    setDomain(domainStart, domainEnd);
    setPixelsPerTick(pixelsPerTick);
    setOriginPixel(originPixel);
    setPixelOffset(pixelOffset);
}

void TimelineViewport::setDomain(const Tick start, const Tick end) noexcept
{
    domainStart_ = std::min(start, end);
    domainEnd_ = std::max(start, end);
}

void TimelineViewport::setPixelsPerTick(const double value) noexcept
{
    pixelsPerTick_ = std::clamp(
        finiteOr(value, 1.0), kMinimumScale, kMaximumScale);
}

void TimelineViewport::setOriginPixel(const double value) noexcept
{
    originPixel_ = finiteOr(value, 0.0);
}

void TimelineViewport::setPixelOffset(const double value) noexcept
{
    pixelOffset_ = finiteOr(value, 0.0);
}

Tick TimelineViewport::domainStart() const noexcept
{
    return domainStart_;
}

Tick TimelineViewport::domainEnd() const noexcept
{
    return domainEnd_;
}

double TimelineViewport::pixelsPerTick() const noexcept
{
    return pixelsPerTick_;
}

double TimelineViewport::originPixel() const noexcept
{
    return originPixel_;
}

double TimelineViewport::pixelOffset() const noexcept
{
    return pixelOffset_;
}

double TimelineViewport::pixelForTick(const Tick tick) const noexcept
{
    const double delta = tick < domainStart_
        ? -static_cast<double>(tickDistance(tick, domainStart_))
        : static_cast<double>(tickDistance(domainStart_, tick));
    return originPixel_ + delta * pixelsPerTick_ - pixelOffset_;
}

Tick TimelineViewport::tickAtPixel(const double pixel) const noexcept
{
    const auto relative =
        (static_cast<long double>(finiteOr(pixel, originPixel_))
         - static_cast<long double>(originPixel_)
         + static_cast<long double>(pixelOffset_))
        / static_cast<long double>(pixelsPerTick_);
    if (!(relative > 0.0L)) return domainStart_;
    if (relative >= 0x1p64L) return domainEnd_;
    const auto whole = static_cast<std::uint64_t>(relative);
    if (whole >= tickDistance(domainStart_, domainEnd_)) return domainEnd_;

    // Add in the integer domain so a one-tick offset survives even at INT64_MAX.
    const Tick tick = static_cast<Tick>(static_cast<std::uint64_t>(domainStart_) + whole);
    const auto fraction = relative - static_cast<long double>(whole);
    return tick + (fraction > 0.5L || (fraction == 0.5L && tick >= 0));
}

Tick TimelineViewport::visibleEnd(const double viewportRightPixel) const noexcept
{
    return tickAtPixel(viewportRightPixel);
}

double TimelineViewport::fittedPixelsPerTick(
    const Tick domainStart,
    const Tick domainEnd,
    const double drawablePixels) noexcept
{
    const auto duration = std::max<std::uint64_t>(
        1, tickDistance(std::min(domainStart, domainEnd), std::max(domainStart, domainEnd)));
    return std::clamp(
        finiteOr(drawablePixels, 1.0) / static_cast<double>(duration),
        kMinimumScale,
        kMaximumScale);
}

} // namespace wave
