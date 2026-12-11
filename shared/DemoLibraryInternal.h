#pragma once

#include <algorithm>
#include <string>

namespace advancedfx
{
namespace DemoLibrary
{
namespace Internal
{

inline std::string Lower(std::string value)
{
    for (auto &c : value)
        if ('A' <= c && c <= 'Z')
            c = char(c - 'A' + 'a');
    return value;
}

inline bool IsWeaponSuggestionValue(const std::string &value)
{
    // player_death.weapon can contain a kill-icon token rather than an actual
    // weapon classname. For example, deflect_rocket describes how the kill
    // happened; presenting it as "Deflect Rocket" makes the weapon catalogue
    // misleading. Keep the original field in the index/search data, but omit
    // these deflection kill-icon values from weapon-name suggestions.
    std::string compact = Lower(value);
    compact.erase(std::remove_if(compact.begin(), compact.end(), [](unsigned char c) {
        return c == ' ' || c == '_' || c == '-' || c == '\t';
    }), compact.end());
    if (compact.empty()) return false;
    // "Deflector" can be a real item label; only filter the kill-icon family
    // whose names begin with "deflect" followed by a projectile descriptor.
    return compact == "deflector" || compact.compare(0, 7, "deflect") != 0;
}

} // namespace Internal
} // namespace DemoLibrary
} // namespace advancedfx
