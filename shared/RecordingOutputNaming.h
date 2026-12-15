#pragma once

#include <algorithm>
#include <cctype>
#include <string>

namespace advancedfx
{
namespace RecordingOutputNaming
{
struct Values
{
	std::string Demo;
	std::string Map;
	std::string StartTick;
	std::string EndTick;
	std::string Date;
	std::string Time;
	std::string Index;
	std::string Name;
	std::string Stream;
};

inline std::string FormatIndex(unsigned value)
{
	std::string result = std::to_string(value);
	while (result.size() < 3) result.insert(result.begin(), '0');
	return result;
}

inline const char *PresetTemplate(unsigned mode)
{
	switch (mode)
	{
	case 1: return "{demo}_{startTick}-{endTick}";
	case 2: return "{map}_{startTick}-{endTick}";
	case 3: return "{demo}_{date}_{time}";
	default: return "";
	}
}

inline std::string Expand(const std::string &format, const Values &values)
{
	std::string result;
	result.reserve(format.size() + 32);
	for (std::size_t i = 0; i < format.size();)
	{
		if (format[i] != '{')
		{
			result.push_back(format[i++]);
			continue;
		}
		const std::size_t end = format.find('}', i + 1);
		if (end == std::string::npos)
		{
			result.append(format, i, std::string::npos);
			break;
		}
		const std::string token = format.substr(i + 1, end - i - 1);
		const std::string *replacement = nullptr;
		if (token == "demo") replacement = &values.Demo;
		else if (token == "map") replacement = &values.Map;
		else if (token == "startTick") replacement = &values.StartTick;
		else if (token == "endTick") replacement = &values.EndTick;
		else if (token == "date") replacement = &values.Date;
		else if (token == "time") replacement = &values.Time;
		else if (token == "index") replacement = &values.Index;
		else if (token == "name") replacement = &values.Name;
		else if (token == "stream") replacement = &values.Stream;
		if (replacement) {
			if (token == "stream" && !replacement->empty()) result += "_" + *replacement;
			else result += *replacement;
		}
		else result.append(format, i, end - i + 1);
		i = end + 1;
	}
	while (!result.empty() && (result.front() == '_' || result.front() == '-' || result.front() == '.'))
		result.erase(result.begin());
	while (!result.empty() && (result.back() == '_' || result.back() == '-' || result.back() == '.' || result.back() == ' '))
		result.pop_back();
	return result;
}

inline std::string SanitizeComponent(const std::string &input)
{
	std::string result;
	result.reserve((std::min)(input.size(), std::size_t(120)));
	bool previousUnderscore = false;
	for (unsigned char c : input)
	{
		const bool invalid = c < 32 || c == '<' || c == '>' || c == ':' || c == '"' ||
			c == '/' || c == '\\' || c == '|' || c == '?' || c == '*';
		const char value = invalid ? '_' : static_cast<char>(c);
		if (value == '_' && previousUnderscore) continue;
		result.push_back(value);
		previousUnderscore = value == '_';
		if (result.size() >= 120) break;
	}
	while (!result.empty() && (result.back() == ' ' || result.back() == '.'))
		result.pop_back();
	while (!result.empty() && (result.front() == ' ' || result.front() == '.'))
		result.erase(result.begin());
	std::string device = result.substr(0, result.find('.'));
	std::transform(device.begin(), device.end(), device.begin(),
		[](unsigned char c) { return static_cast<char>(std::toupper(c)); });
	const bool numberedDevice = device.size() == 4 &&
		((device.compare(0, 3, "COM") == 0) || (device.compare(0, 3, "LPT") == 0)) &&
		device[3] >= '1' && device[3] <= '9';
	if (device == "CON" || device == "PRN" || device == "AUX" || device == "NUL" || numberedDevice)
		result.insert(result.begin(), '_');
	return result;
}
inline std::string ExpandAndSanitize(const std::string &format, const Values &values, const std::string &fallback)
{
	std::string component = SanitizeComponent(Expand(format, values));
	if (component.empty())
		component = SanitizeComponent(fallback);
	return component;
}
} // namespace RecordingOutputNaming
} // namespace advancedfx
