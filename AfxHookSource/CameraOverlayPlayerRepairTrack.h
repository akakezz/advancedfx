#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace advancedfx
{
class PlayerRepair;
}

namespace AfxHookSource
{
namespace CameraOverlay
{

// Owns the PlayerRepair Sequencer row's drag gesture and cached readiness
// reports. The selected range/tick remain owned by the PlayerRepair editor.
class PlayerRepairTimelineTrack
{
public:
	void UpdateReports(const advancedfx::PlayerRepair &model);

	const std::vector<std::string> &RangeReports() const { return m_RangeReports; }
	const std::vector<unsigned> &RangeReady() const { return m_RangeReady; }

	void Draw(const advancedfx::PlayerRepair &model, int visibleStart, int visibleEnd,
		int &first, int &last, int &tick, bool &follow);

private:
	bool m_Drag = false;
	bool m_DragMoved = false;
	float m_DragMouseX = 0;
	int m_DragStart = 0;

	std::uint64_t m_ReportRevision = ~std::uint64_t(0);
	int m_ReportBridge = -1;
	std::vector<std::string> m_RangeReports;
	std::vector<unsigned> m_RangeReady;
};

} // namespace CameraOverlay
} // namespace AfxHookSource
