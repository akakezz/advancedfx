#include "CampathLabelLayout.h"

#include <algorithm>
#include <bitset>
#include <cmath>
#include <map>
#include <tuple>

namespace AfxHookSource
{
namespace CampathLabelLayout
{
namespace
{
std::map<std::tuple<double, double, double>, std::bitset<192>> g_WorldLabelCells;
}

void Reset()
{
	g_WorldLabelCells.clear();
}

float PlaceWorldLabel(double x, double y, double z, float base, float size)
{
	if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z) || !std::isfinite(base) ||
		!std::isfinite(size) || size <= 0 || base < 0)
		return -1;
	const double cellSize = (std::max)(.01, double(size) * .1);
	const double cx = std::floor(x / cellSize), cy = std::floor(y / cellSize), cz = std::floor(z / cellSize);
	if (!std::isfinite(cx) || !std::isfinite(cy) || !std::isfinite(cz))
		return -1;
	std::bitset<192> occupied;
	for (int dx = -1; dx <= 1; ++dx)
		for (int dy = -1; dy <= 1; ++dy)
			for (int dz = -1; dz <= 1; ++dz)
			{
				const auto found = g_WorldLabelCells.find({cx + dx, cy + dy, cz + dz});
				if (found != g_WorldLabelCells.end())
					occupied |= found->second;
			}
	if (base > 80)
		return -1;
	for (size_t row = (size_t)std::ceil(base / .45f); row + 2 < occupied.size(); ++row)
		if (!occupied[row] && !occupied[row + 1] && !occupied[row + 2])
		{
			auto &slots = g_WorldLabelCells[{cx, cy, cz}];
			slots.set(row);
			slots.set(row + 1);
			slots.set(row + 2);
			return float(row) * .45f;
		}
	return -1;
}

} // namespace CampathLabelLayout
} // namespace AfxHookSource
