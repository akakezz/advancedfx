#include "shared/Tf2SniperPov.h"

#include <cstdint>
#include <iostream>

namespace
{
int failures = 0;

void Check(bool condition, const char *message)
{
    if (!condition)
    {
        ++failures;
        std::cerr << "FAIL: " << message << "\n";
    }
}
}

int main()
{
    using namespace advancedfx::Tf2SniperPov;

    constexpr std::uint32_t zoom = ZoomCondition;
    constexpr std::uint32_t otherConditions = (1u << 0) | (1u << 5) | (1u << 17);

    Check(ClearZoomCondition(zoom | otherConditions) == otherConditions,
          "The temporary visibility scope clears only TF_COND_ZOOMED");
    Check(ClearZoomCondition(otherConditions) == otherConditions,
          "Clearing an already-clear zoom bit preserves the condition word");

    const std::uint32_t original = zoom | otherConditions;
    const std::uint32_t changedDuringShouldDraw = (1u << 0) | (1u << 9) | (1u << 17);
    Check(RestoreZoomCondition(changedDuringShouldDraw, original) ==
              (changedDuringShouldDraw | zoom),
          "Restoration re-enables the original zoom bit and preserves unrelated condition changes");
    Check(RestoreZoomCondition(changedDuringShouldDraw, otherConditions) ==
              changedDuringShouldDraw,
          "Restoration does not introduce zoom when it was originally clear");

    if (failures)
    {
        std::cerr << failures << " Sniper POV condition checks failed\n";
        return 1;
    }
    std::cout << "Sniper POV condition tests passed\n";
    return 0;
}
