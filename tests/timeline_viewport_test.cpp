#include "wave/timeline_viewport.h"

#include <cmath>
#include <iostream>
#include <limits>

namespace {
int failures = 0;

void check(const bool condition, const char* message)
{
    if (condition) return;
    ++failures;
    std::cerr << "FAIL: " << message << '\n';
}
} // namespace

int main()
{
    wave::TimelineViewport viewport(100, 1'100, 0.5, 230.0, 50.0);
    check(std::abs(viewport.pixelForTick(300) - 280.0) < 0.001,
          "tick-to-pixel mapping includes domain, origin, and offset");
    check(viewport.tickAtPixel(280.0) == 300,
          "pixel-to-tick mapping is the exact inverse");
    check(viewport.tickAtPixel(-1000.0) == 100,
          "pixel mapping clamps to the domain start");
    check(viewport.tickAtPixel(10000.0) == 1'100,
          "pixel mapping clamps to the domain end");
    check(std::abs(wave::TimelineViewport::fittedPixelsPerTick(
                       100, 1'100, 500.0)
                   - 0.5)
              < 0.001,
          "fit scale uses the full domain");

    viewport.setDomain(20, -20);
    check(viewport.domainStart() == -20 && viewport.domainEnd() == 20,
          "reversed domains are normalized");
    viewport.setPixelsPerTick(0.0);
    check(viewport.pixelsPerTick() > 0.0,
          "invalid scales are clamped to a usable value");

    const auto minTick = std::numeric_limits<wave::Tick>::min();
    const auto maxTick = std::numeric_limits<wave::Tick>::max();
    for (const auto first : {minTick + 100, maxTick - 100}) {
        wave::TimelineViewport fine(first, first + 64, 8.0, 230.0, 24.0);
        for (wave::Tick offset = 0; offset <= 64; ++offset) {
            const auto pixel = fine.pixelForTick(first + offset);
            check(pixel == 206.0 + 8.0 * offset && fine.tickAtPixel(pixel) == first + offset,
                  "adjacent ticks at a large signed origin must have distinct, reversible pixels");
        }
        check(fine.pixelForTick(first - 1) == 198.0 && fine.tickAtPixel(190.0) == first
                  && fine.visibleEnd(900.0) == first + 64,
              "out-of-domain positions clamp only in the inverse mapping");
        check(wave::TimelineViewport::fittedPixelsPerTick(first, first + 64, 512) == 8.0,
              "fit uses the integer distance between large timestamps");
    }
    wave::TimelineViewport crossing(-2, 2, 1.0);
    check(crossing.tickAtPixel(0.5) == -2 && crossing.tickAtPixel(2.5) == 1,
          "half ticks still round away from zero on both sides of the origin");
    wave::TimelineViewport full(minTick, maxTick, 1.0);
    check(full.tickAtPixel(0x1p63) == 0 && full.tickAtPixel(0x1p64) == maxTick,
          "a full signed domain can cross zero and clamp without overflowing");

    std::cout << "timeline viewport failures: " << failures << '\n';
    return failures == 0 ? 0 : 1;
}
