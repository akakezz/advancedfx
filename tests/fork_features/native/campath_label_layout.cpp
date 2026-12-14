#include "AfxHookSource/CampathLabelLayout.h"

#include <cmath>
#include <iostream>
#include <limits>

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

bool Near(float actual, float expected)
{
	return std::isfinite(actual) && std::abs(actual - expected) < 1e-5f;
}
}

int main()
{
	using AfxHookSource::CampathLabelLayout::PlaceWorldLabel;
	using AfxHookSource::CampathLabelLayout::Reset;

	Reset();
	Check(Near(PlaceWorldLabel(100, 100, 0, 0, 18), 0),
		"first label keeps its base anchor");
	Check(Near(PlaceWorldLabel(100, 100, 0, 0, 18), 1.35f),
		"coincident label reserves the next three glyph rows");
	Check(Near(PlaceWorldLabel(100, 100, 0, 0, 18), 2.7f),
		"third coincident label reserves the third stack slot");

	Reset();
	Check(Near(PlaceWorldLabel(100, 200, 0, 0, 18), 0),
		"first unrelated world position keeps its anchor");
	Check(Near(PlaceWorldLabel(100, 200, 100, 0, 18), 0),
		"a separated depth does not reserve the same stack");
	Check(Near(PlaceWorldLabel(100, 200, 0, 0, 18), 1.35f),
		"the original world position retains its own occupied rows");

	Reset();
	PlaceWorldLabel(100, 100, 0, 0, 10);
	Check(Near(PlaceWorldLabel(101, 100, 0, 0, 10), 1.35f),
		"adjacent quantized cells share neighboring occupied rows");

	Reset();
	PlaceWorldLabel(100, 100, 0, 0, 10);
	Check(Near(PlaceWorldLabel(103, 100, 0, 0, 10), 0),
		"cells outside the neighboring-cell search remain independent");

	Reset();
	Check(Near(PlaceWorldLabel(0, 0, 0, 2, 10), 2.25f),
		"base offsets round upward to the next available glyph row");

	const double nan = std::numeric_limits<double>::quiet_NaN();
	const double inf = std::numeric_limits<double>::infinity();
	const float floatNan = std::numeric_limits<float>::quiet_NaN();
	const float floatInf = std::numeric_limits<float>::infinity();
	Reset();
	Check(PlaceWorldLabel(nan, 0, 0, 0, 18) == -1,
		"NaN world coordinates are rejected");
	Check(PlaceWorldLabel(0, inf, 0, 0, 18) == -1,
		"infinite world coordinates are rejected");
	Check(PlaceWorldLabel(0, 0, 0, -0.1f, 18) == -1,
		"negative base offsets are rejected");
	Check(PlaceWorldLabel(0, 0, 0, floatNan, 18) == -1,
		"NaN base offsets are rejected");
	Check(PlaceWorldLabel(0, 0, 0, 80.01f, 18) == -1,
		"base offsets beyond the supported range are rejected");
	Check(PlaceWorldLabel(0, 0, 0, 0, 0) == -1,
		"zero label size is rejected");
	Check(PlaceWorldLabel(0, 0, 0, 0, -1) == -1,
		"negative label size is rejected");
	Check(PlaceWorldLabel(0, 0, 0, 0, floatNan) == -1,
		"NaN label size is rejected");
	Check(PlaceWorldLabel(0, 0, 0, 0, floatInf) == -1,
		"infinite label size is rejected");

	Reset();
	for (int i = 0; i < 64; ++i)
		Check(Near(PlaceWorldLabel(0, 0, 0, 0, 18), float(i) * 1.35f),
			"each world cluster can allocate all 64 three-row slots");
	Check(PlaceWorldLabel(0, 0, 0, 0, 18) == -1,
		"an exhausted world cluster rejects additional labels");

	Reset();
	Check(Near(PlaceWorldLabel(0, 0, 0, 0, 18), 0),
		"reset clears previously occupied world-label slots");

	if (failures)
	{
		std::cerr << failures << " campath label layout checks failed\n";
		return 1;
	}
	std::cout << "Campath label layout tests passed\n";
	return 0;
}
