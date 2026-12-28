#pragma once

#include <cstdint>

namespace advancedfx
{
namespace Tf2SniperPov
{
constexpr std::uint32_t ZoomCondition = 1u << 1;

constexpr std::uint32_t ClearZoomCondition(std::uint32_t conditions)
{
    return conditions & ~ZoomCondition;
}

constexpr std::uint32_t RestoreZoomCondition(std::uint32_t current, std::uint32_t original)
{
    return (current & ~ZoomCondition) | (original & ZoomCondition);
}
} // namespace Tf2SniperPov
} // namespace advancedfx
