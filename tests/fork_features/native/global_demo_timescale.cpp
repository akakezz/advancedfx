#include "shared/GlobalDemoTimescale.h"
#include <cassert>
#include <limits>
int main() {
    using namespace advancedfx::GlobalDemoTimescale;
    Controller c;
    assert(!c.IsEnabled() && c.GetScale() == 1.0f);
    assert(ValidScale(0.0) && ValidScale(0.05) && ValidScale(0.5) && ValidScale(1.0) && ValidScale(8.0));
    assert(!ValidScale(-1.0) && !ValidScale(0.049) && !ValidScale(8.001));
    assert(!ValidScale(std::numeric_limits<double>::infinity()));
    assert(!ValidScale(std::numeric_limits<double>::quiet_NaN()));
    assert(c.SetScale(0.0) && c.GetScale() == 0.0f);
    c.SetEnabled(true);
    assert(c.IsEnabled() && c.SetScale(2.5) && c.GetScale() == 2.5f);
    assert(!c.SetScale(9.0) && c.GetScale() == 2.5f);
    c.SetEnabled(false);
    assert(!c.IsEnabled() && c.GetScale() == 2.5f);
}
