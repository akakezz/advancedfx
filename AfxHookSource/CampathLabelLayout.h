#pragma once

// CPU-only world-space slot allocator used by CampathDrawer.
// Rendering, text measurement, and camera projection stay in CampathDrawer.

namespace AfxHookSource
{
namespace CampathLabelLayout
{

// Clear all occupied world-space slots. This is primarily useful when the
// caller starts a new layout pass or when a deterministic test needs isolation.
void Reset();

// Reserve a three-row slot near the supplied world position. Returns the
// vertical label offset, or -1 when the inputs are invalid or no slot remains.
float PlaceWorldLabel(double x, double y, double z, float base, float size);

} // namespace CampathLabelLayout
} // namespace AfxHookSource
