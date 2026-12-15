#pragma once

#include <algorithm>
#include <cctype>
#include <string>
#include <vector>

namespace advancedfx
{
namespace RecordingMergeOptions
{

struct ParsedOutput
{
	std::string Target;
	std::string Extension;
	std::string Muxer;
};

inline bool Tokenize(const std::string &text, std::vector<std::string> &tokens)
{
	tokens.clear();
	std::string token;
	bool quoted = false;
	bool active = false;
	for (std::size_t i = 0; i < text.size();)
	{
		if (text.compare(i, 7, "{QUOTE}") == 0)
		{
			quoted = !quoted;
			active = true;
			i += 7;
			continue;
		}
		const char c = text[i++];
		if (c == '"')
		{
			quoted = !quoted;
			active = true;
		}
		else if (!quoted && std::isspace(static_cast<unsigned char>(c)))
		{
			if (active)
			{
				tokens.push_back(token);
				token.clear();
				active = false;
			}
		}
		else
		{
			token.push_back(c);
			active = true;
		}
	}
	if (quoted)
		return false;
	if (active)
		tokens.push_back(token);
	return true;
}

inline bool ParseOutputOptions(const std::string &options, ParsedOutput &output)
{
	output = ParsedOutput{};
	static const std::string marker = "{AFX_STREAM_PATH}";
	const std::size_t markerAt = options.find(marker);
	if (markerAt == std::string::npos ||
		options.find(marker, markerAt + marker.size()) != std::string::npos)
		return false;

	std::vector<std::string> tokens;
	if (!Tokenize(options, tokens)) return false;
	std::size_t targetIndex = std::string::npos;
	for (std::size_t i = 0; i < tokens.size(); ++i)
	{
		if (tokens[i].find(marker) == std::string::npos) continue;
		if (targetIndex != std::string::npos) return false;
		targetIndex = i;
	}
	if (targetIndex == std::string::npos) return false;

	output.Target = tokens[targetIndex];
	const std::size_t separator = output.Target.find_last_of("/\\");
	const std::size_t dot = output.Target.find_last_of('.');
	if (dot != std::string::npos && (separator == std::string::npos || dot > separator))
	{
		output.Extension = output.Target.substr(dot);
		std::transform(output.Extension.begin(), output.Extension.end(), output.Extension.begin(),
			[](unsigned char c) { return static_cast<char>(std::tolower(c)); });
	}

	// HLAE prepends its rawvideo input before profile options. The last -f
	// after the last profile input therefore describes the final output muxer.
	std::size_t lastInput = std::string::npos;
	for (std::size_t i = 0; i < targetIndex; ++i)
		if (tokens[i] == "-i") lastInput = i;
	const std::size_t outputOptionStart =
		lastInput == std::string::npos ? 0 : lastInput + 1;
	for (std::size_t i = outputOptionStart; i < targetIndex; ++i)
	{
		if (tokens[i] == "-f")
		{
			if (i + 1 >= targetIndex || tokens[i + 1].empty() ||
				tokens[i + 1][0] == '-' || tokens[i + 1].find(marker) != std::string::npos)
				return false;
			output.Muxer = tokens[++i];
		}
		else if (tokens[i].compare(0, 3, "-f=") == 0)
		{
			output.Muxer = tokens[i].substr(3);
			if (output.Muxer.empty()) return false;
		}
	}
	std::transform(output.Muxer.begin(), output.Muxer.end(), output.Muxer.begin(),
		[](unsigned char c) { return static_cast<char>(std::tolower(c)); });
	return true;
}

inline bool IsImageSequenceMuxer(const std::string &muxer)
{
	return muxer == "image2" || muxer == "image2pipe" ||
		muxer == "singlejpeg" || muxer == "gif" || muxer == "apng";
}

inline bool IsKnownVideoExtension(const std::string &extension)
{
	static const char *extensions[] = {
		".mp4", ".m4v", ".mkv", ".mov", ".avi", ".webm", ".wmv",
		".mxf", ".mpg", ".mpeg", ".ts", ".m2ts", ".flv", ".ogv", ".nut"
	};
	for (const char *candidate : extensions)
		if (extension == candidate) return true;
	return false;
}

inline bool IsMergeableOutput(const ParsedOutput &output)
{
	if (!output.Muxer.empty()) return !IsImageSequenceMuxer(output.Muxer);
	return IsKnownVideoExtension(output.Extension);
}

} // namespace RecordingMergeOptions
} // namespace advancedfx
