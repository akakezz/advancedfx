#include "DemoBookmarks.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <iterator>
#include <limits>
#include <sstream>
#include <system_error>
#include <unordered_map>
#include <utility>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace advancedfx
{
namespace DemoBookmarks
{
namespace
{
constexpr std::size_t NoIndex = static_cast<std::size_t>(-1);
constexpr std::uintmax_t MaxBookmarkFileBytes = 32u * 1024u * 1024u;

struct JsonValue
{
    enum class Type { Null, Boolean, Number, String, Array, Object } Kind = Type::Null;
    bool Boolean = false;
    std::string Scalar;
    std::vector<JsonValue> Array;
    std::vector<std::pair<std::string, JsonValue>> Object;
};

void AppendUtf8(std::string &out, std::uint32_t value)
{
    if (value <= 0x7fu) out.push_back(static_cast<char>(value));
    else if (value <= 0x7ffu)
    {
        out.push_back(static_cast<char>(0xc0u | (value >> 6)));
        out.push_back(static_cast<char>(0x80u | (value & 0x3fu)));
    }
    else if (value <= 0xffffu)
    {
        out.push_back(static_cast<char>(0xe0u | (value >> 12)));
        out.push_back(static_cast<char>(0x80u | ((value >> 6) & 0x3fu)));
        out.push_back(static_cast<char>(0x80u | (value & 0x3fu)));
    }
    else
    {
        out.push_back(static_cast<char>(0xf0u | (value >> 18)));
        out.push_back(static_cast<char>(0x80u | ((value >> 12) & 0x3fu)));
        out.push_back(static_cast<char>(0x80u | ((value >> 6) & 0x3fu)));
        out.push_back(static_cast<char>(0x80u | (value & 0x3fu)));
    }
}

class JsonParser
{
public:
    explicit JsonParser(const std::string &source) : m_Source(source) {}

    bool Parse(JsonValue &out, std::string &error)
    {
        SkipWhitespace();
        if (!ParseValue(out, 0))
        {
            error = m_Error.empty() ? "Invalid JSON document." : m_Error;
            return false;
        }
        SkipWhitespace();
        if (m_Position != m_Source.size())
        {
            error = "Unexpected data after the JSON root value.";
            return false;
        }
        return true;
    }

private:
    void Fail(const char *message)
    {
        if (m_Error.empty())
            m_Error = std::string(message) + " (byte " + std::to_string(m_Position) + ")";
    }

    void SkipWhitespace()
    {
        while (m_Position < m_Source.size())
        {
            const char c = m_Source[m_Position];
            if (c != ' ' && c != '\t' && c != '\r' && c != '\n') break;
            ++m_Position;
        }
    }

    bool Consume(char value)
    {
        if (m_Position < m_Source.size() && m_Source[m_Position] == value)
        {
            ++m_Position;
            return true;
        }
        return false;
    }

    static int Hex(char value)
    {
        if (value >= '0' && value <= '9') return value - '0';
        if (value >= 'a' && value <= 'f') return value - 'a' + 10;
        if (value >= 'A' && value <= 'F') return value - 'A' + 10;
        return -1;
    }

    bool ParseHex4(std::uint32_t &value)
    {
        if (m_Source.size() - m_Position < 4) return false;
        value = 0;
        for (int i = 0; i < 4; ++i)
        {
            const int digit = Hex(m_Source[m_Position++]);
            if (digit < 0) return false;
            value = (value << 4) | static_cast<std::uint32_t>(digit);
        }
        return true;
    }

    bool ParseString(std::string &out)
    {
        if (!Consume('"')) return false;
        out.clear();
        while (m_Position < m_Source.size())
        {
            const unsigned char c = static_cast<unsigned char>(m_Source[m_Position++]);
            if (c == '"') return true;
            if (c < 0x20u)
            {
                Fail("Unescaped control character in JSON string");
                return false;
            }
            if (c != '\\')
            {
                out.push_back(static_cast<char>(c));
                continue;
            }
            if (m_Position >= m_Source.size())
            {
                Fail("Incomplete JSON escape sequence");
                return false;
            }
            const char escape = m_Source[m_Position++];
            switch (escape)
            {
            case '"': out.push_back('"'); break;
            case '\\': out.push_back('\\'); break;
            case '/': out.push_back('/'); break;
            case 'b': out.push_back('\b'); break;
            case 'f': out.push_back('\f'); break;
            case 'n': out.push_back('\n'); break;
            case 'r': out.push_back('\r'); break;
            case 't': out.push_back('\t'); break;
            case 'u':
            {
                std::uint32_t codepoint = 0;
                if (!ParseHex4(codepoint))
                {
                    Fail("Invalid Unicode escape in JSON string");
                    return false;
                }
                if (codepoint >= 0xd800u && codepoint <= 0xdbffu)
                {
                    if (m_Source.size() - m_Position < 6 || m_Source[m_Position] != '\\' ||
                        m_Source[m_Position + 1] != 'u')
                    {
                        Fail("Unpaired high surrogate in JSON string");
                        return false;
                    }
                    m_Position += 2;
                    std::uint32_t low = 0;
                    if (!ParseHex4(low) || low < 0xdc00u || low > 0xdfffu)
                    {
                        Fail("Invalid low surrogate in JSON string");
                        return false;
                    }
                    codepoint = 0x10000u + ((codepoint - 0xd800u) << 10) + (low - 0xdc00u);
                }
                else if (codepoint >= 0xdc00u && codepoint <= 0xdfffu)
                {
                    Fail("Unpaired low surrogate in JSON string");
                    return false;
                }
                AppendUtf8(out, codepoint);
                break;
            }
            default:
                Fail("Unknown JSON escape sequence");
                return false;
            }
        }
        Fail("Unterminated JSON string");
        return false;
    }

    bool ParseNumber(JsonValue &out)
    {
        const std::size_t begin = m_Position;
        Consume('-');
        if (Consume('0'))
        {
            // A leading zero cannot be followed by another integer digit.
            if (m_Position < m_Source.size() && std::isdigit(static_cast<unsigned char>(m_Source[m_Position])))
                return false;
        }
        else
        {
            const std::size_t digits = m_Position;
            while (m_Position < m_Source.size() && std::isdigit(static_cast<unsigned char>(m_Source[m_Position])))
                ++m_Position;
            if (digits == m_Position) return false;
        }
        if (Consume('.'))
        {
            const std::size_t digits = m_Position;
            while (m_Position < m_Source.size() && std::isdigit(static_cast<unsigned char>(m_Source[m_Position])))
                ++m_Position;
            if (digits == m_Position) return false;
        }
        if (m_Position < m_Source.size() && (m_Source[m_Position] == 'e' || m_Source[m_Position] == 'E'))
        {
            ++m_Position;
            if (m_Position < m_Source.size() && (m_Source[m_Position] == '+' || m_Source[m_Position] == '-'))
                ++m_Position;
            const std::size_t digits = m_Position;
            while (m_Position < m_Source.size() && std::isdigit(static_cast<unsigned char>(m_Source[m_Position])))
                ++m_Position;
            if (digits == m_Position) return false;
        }
        out.Kind = JsonValue::Type::Number;
        out.Scalar = m_Source.substr(begin, m_Position - begin);
        return true;
    }

    bool ParseValue(JsonValue &out, unsigned depth)
    {
        if (depth > 128)
        {
            Fail("JSON nesting is too deep");
            return false;
        }
        SkipWhitespace();
        if (m_Position >= m_Source.size())
        {
            Fail("Unexpected end of JSON document");
            return false;
        }
        const char c = m_Source[m_Position];
        if (c == '{')
        {
            ++m_Position;
            out.Kind = JsonValue::Type::Object;
            out.Object.clear();
            SkipWhitespace();
            if (Consume('}')) return true;
            while (m_Position < m_Source.size())
            {
                SkipWhitespace();
                std::string key;
                if (!ParseString(key))
                {
                    Fail("Expected an object property name");
                    return false;
                }
                SkipWhitespace();
                if (!Consume(':'))
                {
                    Fail("Expected ':' after object property name");
                    return false;
                }
                JsonValue value;
                if (!ParseValue(value, depth + 1)) return false;
                out.Object.emplace_back(std::move(key), std::move(value));
                SkipWhitespace();
                if (Consume('}')) return true;
                if (!Consume(','))
                {
                    Fail("Expected ',' or '}' in object");
                    return false;
                }
            }
            Fail("Unterminated JSON object");
            return false;
        }
        if (c == '[')
        {
            ++m_Position;
            out.Kind = JsonValue::Type::Array;
            out.Array.clear();
            SkipWhitespace();
            if (Consume(']')) return true;
            while (m_Position < m_Source.size())
            {
                JsonValue value;
                if (!ParseValue(value, depth + 1)) return false;
                out.Array.emplace_back(std::move(value));
                SkipWhitespace();
                if (Consume(']')) return true;
                if (!Consume(','))
                {
                    Fail("Expected ',' or ']' in array");
                    return false;
                }
            }
            Fail("Unterminated JSON array");
            return false;
        }
        if (c == '"')
        {
            out.Kind = JsonValue::Type::String;
            return ParseString(out.Scalar);
        }
        if (c == '-' || std::isdigit(static_cast<unsigned char>(c)))
            return ParseNumber(out);
        if (m_Source.compare(m_Position, 4, "true") == 0)
        {
            m_Position += 4;
            out.Kind = JsonValue::Type::Boolean;
            out.Boolean = true;
            return true;
        }
        if (m_Source.compare(m_Position, 5, "false") == 0)
        {
            m_Position += 5;
            out.Kind = JsonValue::Type::Boolean;
            out.Boolean = false;
            return true;
        }
        if (m_Source.compare(m_Position, 4, "null") == 0)
        {
            m_Position += 4;
            out.Kind = JsonValue::Type::Null;
            return true;
        }
        Fail("Invalid JSON value");
        return false;
    }

    const std::string &m_Source;
    std::size_t m_Position = 0;
    std::string m_Error;
};

const JsonValue *FindMember(const JsonValue &object, const char *name)
{
    if (object.Kind != JsonValue::Type::Object) return nullptr;
    for (const auto &member : object.Object)
        if (member.first == name) return &member.second;
    return nullptr;
}

JsonValue *FindMember(JsonValue &object, const char *name)
{
    if (object.Kind != JsonValue::Type::Object) return nullptr;
    for (auto &member : object.Object)
        if (member.first == name) return &member.second;
    return nullptr;
}

void SetMember(JsonValue &object, const char *name, JsonValue value)
{
    if (auto *existing = FindMember(object, name))
    {
        *existing = std::move(value);
        return;
    }
    object.Object.emplace_back(name, std::move(value));
}

std::string CleanLabel(const std::string &label);

bool IsBookmarkJsonEvent(const JsonValue &event, std::string *label = nullptr, int *tick = nullptr)
{
    if (event.Kind != JsonValue::Type::Object) return false;
    const auto *name = FindMember(event, "name");
    const auto *tickValue = FindMember(event, "tick");
    if (!name || name->Kind != JsonValue::Type::String || name->Scalar != "Bookmark" ||
        !tickValue || tickValue->Kind != JsonValue::Type::Number)
        return false;
    char *end = nullptr;
    const long parsed = std::strtol(tickValue->Scalar.c_str(), &end, 10);
    if (end == tickValue->Scalar.c_str() || *end != '\0' ||
        parsed < 0 || parsed > (std::numeric_limits<int>::max)())
        return false;
    // TF2 stores the optional ds_mark description in the per-demo JSON
    // value field (defaulting to "General"). A matching _events.txt row
    // remains authoritative; JSON-only recovery uses this value as its label.
    if (label)
    {
        const auto *value = FindMember(event, "value");
        *label = value && value->Kind == JsonValue::Type::String
            ? CleanLabel(value->Scalar)
            : "General";
    }
    if (tick) *tick = static_cast<int>(parsed);
    return true;
}
JsonValue MakeString(const std::string &value)
{
    JsonValue result;
    result.Kind = JsonValue::Type::String;
    result.Scalar = value;
    return result;
}

JsonValue MakeNumber(int value)
{
    JsonValue result;
    result.Kind = JsonValue::Type::Number;
    result.Scalar = std::to_string(value);
    return result;
}

void UpdateBookmarkJsonEvent(JsonValue &event, const Bookmark &bookmark)
{
    SetMember(event, "name", MakeString("Bookmark"));
    // Preserve the per-demo ds_mark description. The matching _events.txt
    // row is authoritative when present; keeping this value allows a useful
    // label to be recovered if that master row is missing. Older entries
    // without a value use TF2's default "General" description.
    if (!FindMember(event, "value"))
        SetMember(event, "value", MakeString("General"));
    SetMember(event, "tick", MakeNumber(bookmark.Tick));
}

void AppendJsonString(std::string &out, const std::string &value)
{
    static const char hex[] = "0123456789abcdef";
    out.push_back('"');
    for (unsigned char c : value)
    {
        switch (c)
        {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\b': out += "\\b"; break;
        case '\f': out += "\\f"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (c < 0x20u)
            {
                out += "\\u00";
                out.push_back(hex[c >> 4]);
                out.push_back(hex[c & 0x0fu]);
            }
            else out.push_back(static_cast<char>(c));
            break;
        }
    }
    out.push_back('"');
}

void DumpJson(const JsonValue &value, std::string &out, unsigned depth)
{
    const auto indent = [&](unsigned level) { out.append(level * 2, ' '); };
    switch (value.Kind)
    {
    case JsonValue::Type::Null: out += "null"; break;
    case JsonValue::Type::Boolean: out += value.Boolean ? "true" : "false"; break;
    case JsonValue::Type::Number: out += value.Scalar.empty() ? "0" : value.Scalar; break;
    case JsonValue::Type::String: AppendJsonString(out, value.Scalar); break;
    case JsonValue::Type::Array:
        if (value.Array.empty()) { out += "[]"; break; }
        out += "[\n";
        for (std::size_t i = 0; i < value.Array.size(); ++i)
        {
            indent(depth + 1);
            DumpJson(value.Array[i], out, depth + 1);
            if (i + 1 != value.Array.size()) out.push_back(',');
            out.push_back('\n');
        }
        indent(depth);
        out.push_back(']');
        break;
    case JsonValue::Type::Object:
        if (value.Object.empty()) { out += "{}"; break; }
        out += "{\n";
        for (std::size_t i = 0; i < value.Object.size(); ++i)
        {
            indent(depth + 1);
            AppendJsonString(out, value.Object[i].first);
            out += ": ";
            DumpJson(value.Object[i].second, out, depth + 1);
            if (i + 1 != value.Object.size()) out.push_back(',');
            out.push_back('\n');
        }
        indent(depth);
        out.push_back('}');
        break;
    }
}

bool ReadTextFile(const std::filesystem::path &file, std::string &contents,
                  bool &exists, std::string &error)
{
    std::error_code ec;
    exists = std::filesystem::exists(file, ec);
    if (ec)
    {
        error = "Cannot inspect " + file.u8string() + ": " + ec.message();
        return false;
    }
    if (!exists)
    {
        contents.clear();
        return true;
    }
    const auto size = std::filesystem::file_size(file, ec);
    if (ec || size > MaxBookmarkFileBytes)
    {
        error = ec ? "Cannot determine file size for " + file.u8string() + ": " + ec.message()
                   : "Bookmark file is larger than the 32 MiB safety limit: " + file.u8string();
        return false;
    }
    std::ifstream input(file, std::ios::binary);
    if (!input)
    {
        error = "Cannot open " + file.u8string() + " for reading.";
        return false;
    }
    contents.assign(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
    if (!input.eof() && input.fail())
    {
        error = "Failed while reading " + file.u8string() + ".";
        return false;
    }
    return true;
}

std::uint64_t Fingerprint(const std::string &contents, bool exists)
{
    std::uint64_t hash = 14695981039346656037ull;
    const unsigned char marker = exists ? 1u : 0u;
    hash ^= marker;
    hash *= 1099511628211ull;
    for (unsigned char c : contents)
    {
        hash ^= c;
        hash *= 1099511628211ull;
    }
    hash ^= static_cast<std::uint64_t>(contents.size());
    hash *= 1099511628211ull;
    return hash;
}

std::string Trim(std::string value)
{
    auto notSpace = [](unsigned char c) { return c != ' ' && c != '\t' && c != '\r' && c != '\n'; };
    const auto begin = std::find_if(value.begin(), value.end(), [&](char c) { return notSpace(static_cast<unsigned char>(c)); });
    const auto end = std::find_if(value.rbegin(), value.rend(), [&](char c) { return notSpace(static_cast<unsigned char>(c)); }).base();
    if (begin >= end) return {};
    return std::string(begin, end);
}

std::string NormalizeDemoStem(std::string demoStem)
{
    for (auto &ch : demoStem)
        if ('A' <= ch && ch <= 'Z') ch = char(ch - 'A' + 'a');
    return demoStem;
}


struct MasterBookmark
{
    std::string Timestamp;
    std::string Label;
    std::string Demo;
    int Tick = 0;
    std::size_t LineIndex = 0;
};

bool ParseMasterBookmark(const std::string &line, MasterBookmark &out)
{
    if (line.empty() || line[0] != '[') return false;
    const auto closeDate = line.find("] ");
    if (closeDate == std::string::npos || closeDate < 2) return false;
    const std::string prefix = line.substr(closeDate + 2);
    if (prefix.compare(0, 9, "Bookmark ") != 0) return false;
    const auto demoOpen = prefix.rfind(" (\"");
    if (demoOpen == std::string::npos || demoOpen <= 9) return false;
    const auto tickOpen = prefix.find("\" at ", demoOpen + 3);
    if (tickOpen == std::string::npos) return false;
    const auto closeTick = prefix.find(')', tickOpen + 5);
    if (closeTick == std::string::npos || closeTick + 1 != prefix.size()) return false;
    const auto tickText = prefix.substr(tickOpen + 5, closeTick - (tickOpen + 5));
    char *end = nullptr;
    const long tick = std::strtol(tickText.c_str(), &end, 10);
    if (end == tickText.c_str() || *end != '\0' || tick < 0 || tick > (std::numeric_limits<int>::max)())
        return false;
    out.Timestamp = line.substr(1, closeDate - 1);
    out.Label = prefix.substr(9, demoOpen - 9);
    out.Demo = prefix.substr(demoOpen + 3, tickOpen - (demoOpen + 3));
    out.Tick = static_cast<int>(tick);
    return !out.Demo.empty();
}

void ApplyMasterBookmark(Bookmark &bookmark, const MasterBookmark &master)
{
    bookmark.Tick = master.Tick;
    bookmark.Label = master.Label;
    bookmark.RecordedAt = master.Timestamp;
    bookmark.MasterLineIndex = master.LineIndex;
    bookmark.OriginalTick = master.Tick;
    bookmark.OriginalLabel = master.Label;
}

std::string NowTimestamp()
{
    const auto now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &now);
#else
    localtime_r(&now, &local);
#endif
    char buffer[32]{};
    if (!std::strftime(buffer, sizeof(buffer), "%Y/%m/%d %H:%M", &local))
        return "1970/01/01 00:00";
    return buffer;
}

std::string CleanLabel(const std::string &label)
{
    std::string result;
    result.reserve(label.size());
    for (unsigned char c : label)
    {
        if (c == '\r' || c == '\n' || c == '\t') result.push_back(' ');
        else if (c < 0x20u) continue;
        else result.push_back(static_cast<char>(c));
    }
    result = Trim(std::move(result));
    if (result.empty()) result = "General";
    return result;
}

std::string QuoteMasterValue(const std::string &value)
{
    // TF2's text listing stores the label before the final ("demo" at tick)
    // delimiter. Preserve ordinary quotes; CleanLabel only removes control chars.
    return CleanLabel(value);
}

std::string MakeMasterLine(const std::string &timestamp, const std::string &label,
                           const std::string &demoName, int tick)
{
    return "[" + (timestamp.empty() ? NowTimestamp() : timestamp) + "] Bookmark " +
        QuoteMasterValue(label) + " (\"" + demoName + "\" at " + std::to_string(tick) + ")";
}

std::vector<std::string> SplitLines(const std::string &contents)
{
    std::vector<std::string> lines;
    std::istringstream stream(contents);
    std::string line;
    while (std::getline(stream, line))
    {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        lines.push_back(std::move(line));
    }
    return lines;
}

std::string JoinLines(const std::vector<std::string> &lines)
{
    std::string result;
    for (std::size_t i = 0; i < lines.size(); ++i)
    {
        result += lines[i];
        result += "\r\n";
    }
    return result;
}

bool ReadJson(const std::string &contents, JsonValue &root, std::string &error)
{
    std::string source = contents;
    if (source.size() >= 3 && static_cast<unsigned char>(source[0]) == 0xefu &&
        static_cast<unsigned char>(source[1]) == 0xbbu && static_cast<unsigned char>(source[2]) == 0xbfu)
        source.erase(0, 3);
    JsonParser parser(source);
    if (!parser.Parse(root, error)) return false;
    if (root.Kind != JsonValue::Type::Object)
    {
        error = "The per-demo JSON root must be an object.";
        return false;
    }
    return true;
}

bool BuildJsonForSave(const std::string &source, bool exists, const Document &document,
                      std::string &result, std::string &error)
{
    JsonValue root;
    if (exists)
    {
        if (!ReadJson(source, root, error)) return false;
    }
    else
    {
        root.Kind = JsonValue::Type::Object;
        JsonValue events;
        events.Kind = JsonValue::Type::Array;
        root.Object.emplace_back("events", std::move(events));
    }

    JsonValue *events = FindMember(root, "events");
    if (!events)
    {
        JsonValue created;
        created.Kind = JsonValue::Type::Array;
        SetMember(root, "events", std::move(created));
        events = FindMember(root, "events");
    }
    if (!events || events->Kind != JsonValue::Type::Array)
    {
        error = "The per-demo JSON 'events' property is not an array; refusing to replace it.";
        return false;
    }

    std::unordered_map<std::size_t, const Bookmark *> byOriginalIndex;
    std::vector<const Bookmark *> added;
    for (const auto &bookmark : document.Bookmarks)
    {
        if (bookmark.Tick < 0)
        {
            error = "Bookmark ticks cannot be negative.";
            return false;
        }
        if (bookmark.JsonEventIndex == NoIndex) added.push_back(&bookmark);
        else byOriginalIndex.emplace(bookmark.JsonEventIndex, &bookmark);
    }

    std::vector<JsonValue> rebuilt;
    rebuilt.reserve(events->Array.size() + added.size());
    for (std::size_t index = 0; index < events->Array.size(); ++index)
    {
        auto &event = events->Array[index];
        if (!IsBookmarkJsonEvent(event))
        {
            rebuilt.emplace_back(std::move(event));
            continue;
        }
        const auto found = byOriginalIndex.find(index);
        if (found == byOriginalIndex.end())
            continue; // A bookmark removed in the editor.
        UpdateBookmarkJsonEvent(event, *found->second);
        rebuilt.emplace_back(std::move(event));
    }
    for (const auto *bookmark : added)
    {
        JsonValue event;
        event.Kind = JsonValue::Type::Object;
        event.Object.emplace_back("name", MakeString("Bookmark"));
        event.Object.emplace_back("value", MakeString(CleanLabel(bookmark->Label)));
        event.Object.emplace_back("tick", MakeNumber(bookmark->Tick));
        rebuilt.emplace_back(std::move(event));
    }
    events->Array = std::move(rebuilt);
    DumpJson(root, result, 0);
    result.push_back('\n');
    return true;
}

bool BuildMasterForSave(const std::string &source, bool exists, const Document &document,
                        std::string &result, std::string &error)
{
    auto lines = SplitLines(source);
    const std::string demoName = document.DemoFile.stem().u8string();
    std::vector<bool> retainedBookmarkLine(lines.size(), false);
    std::vector<std::string> additions;
    additions.reserve(document.Bookmarks.size());

    // Update each existing bookmark at its original master-list position.
    // The file is a folder-wide chronological listing, so rebuilding all
    // records for one demo as a block would reorder bookmarks from other demos.
    for (const auto &bookmark : document.Bookmarks)
    {
        if (bookmark.Tick < 0)
        {
            error = "Bookmark ticks cannot be negative.";
            return false;
        }
        const std::string timestamp = bookmark.RecordedAt.empty() ? NowTimestamp() : bookmark.RecordedAt;
        if (bookmark.MasterLineIndex != NoIndex && bookmark.MasterLineIndex < lines.size())
        {
            MasterBookmark existing;
            if (!ParseMasterBookmark(lines[bookmark.MasterLineIndex], existing) ||
                NormalizeDemoStem(existing.Demo) != NormalizeDemoStem(demoName))
            {
                error = "The bookmark's original _events.txt line no longer identifies this demo. Reload before saving.";
                return false;
            }
            // Keep the master file's original demo-stem casing when editing a row.
            lines[bookmark.MasterLineIndex] = MakeMasterLine(timestamp, bookmark.Label,
                existing.Demo, bookmark.Tick);
            retainedBookmarkLine[bookmark.MasterLineIndex] = true;
        }
        else
            additions.push_back(MakeMasterLine(timestamp, bookmark.Label, demoName, bookmark.Tick));
    }

    // Remove only deleted bookmark records for this demo. Other demos, other
    // event types, and all separator lines remain at their original positions.
    std::vector<std::string> retained;
    retained.reserve(lines.size() + additions.size() + 1);
    for (std::size_t i = 0; i < lines.size(); ++i)
    {
        MasterBookmark parsed;
        if (ParseMasterBookmark(lines[i], parsed) &&
            NormalizeDemoStem(parsed.Demo) == NormalizeDemoStem(demoName) &&
            !retainedBookmarkLine[i])
            continue;
        retained.push_back(std::move(lines[i]));
    }

    if (!additions.empty())
    {
        if (retained.empty() || retained.back() != ">") retained.emplace_back(">");
        retained.insert(retained.end(), additions.begin(), additions.end());
    }

    // Don't create a brand-new master file merely because an empty bookmark
    // list was saved for a demo with no master listing.
    if (!exists && retained.empty() && additions.empty())
    {
        result.clear();
        return true;
    }
    result = JoinLines(retained);
    return true;
}

struct PendingFile
{
    std::filesystem::path Target;
    std::string Contents;
    std::filesystem::path Temp;
    std::filesystem::path Backup;
    bool Existed = false;
    bool Replaced = false;
    bool TempCreated = false;
    bool BackupCreated = false;
};

bool PreparePending(PendingFile &file, std::string &error)
{
    std::error_code ec;
    file.Existed = std::filesystem::exists(file.Target, ec);
    if (ec)
    {
        error = "Cannot inspect " + file.Target.u8string() + ": " + ec.message();
        return false;
    }
    file.Temp = file.Target;
    file.Temp += L".hlae-tmp";
    file.Backup = file.Target;
    file.Backup += L".hlae-bak";
    if (std::filesystem::exists(file.Temp, ec) || ec)
    {
        error = "A temporary bookmark file already exists beside " + file.Target.u8string() +
            ". Inspect the .hlae-tmp file before saving again.";
        return false;
    }
    if (std::filesystem::exists(file.Backup, ec) || ec)
    {
        error = "A recovery backup already exists beside " + file.Target.u8string() +
            ". It was left untouched; inspect the .hlae-bak file before saving again.";
        return false;
    }
    if (!file.Target.parent_path().empty())
        std::filesystem::create_directories(file.Target.parent_path(), ec);
    if (ec)
    {
        error = "Cannot create folder " + file.Target.parent_path().u8string() + ": " + ec.message();
        return false;
    }
    if (file.Existed)
    {
        std::filesystem::copy_file(file.Target, file.Backup, std::filesystem::copy_options::none, ec);
        if (ec)
        {
            error = "Cannot create recovery backup for " + file.Target.u8string() + ": " + ec.message();
            return false;
        }
        file.BackupCreated = true;
    }
    std::ofstream output(file.Temp, std::ios::binary | std::ios::trunc);
    if (!output)
    {
        error = "Cannot create temporary file " + file.Temp.u8string() + ".";
        return false;
    }
    file.TempCreated = true;
    if (!file.Contents.empty())
        output.write(file.Contents.data(), static_cast<std::streamsize>(file.Contents.size()));
    output.flush();
    if (!output)
    {
        error = "Failed writing temporary file " + file.Temp.u8string() + ".";
        output.close();
        std::filesystem::remove(file.Temp, ec);
        file.TempCreated = false;
        return false;
    }
    output.close();
    return true;
}

bool ReplacePending(PendingFile &file, std::string &error)
{
#ifdef _WIN32
    if (!MoveFileExW(file.Temp.c_str(), file.Target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
    {
        error = "Cannot replace " + file.Target.u8string() + " (Windows error " + std::to_string(GetLastError()) + ").";
        return false;
    }
#else
    std::error_code ec;
    std::filesystem::rename(file.Temp, file.Target, ec);
    if (ec)
    {
        error = "Cannot replace " + file.Target.u8string() + ": " + ec.message();
        return false;
    }
#endif
    file.Replaced = true;
    file.TempCreated = false;
    return true;
}

bool RollbackPending(PendingFile &file, std::string &error)
{
    if (!file.Replaced) return true;
    std::error_code ec;
    if (file.Existed)
    {
        if (!file.BackupCreated)
        {
            error = "The original file was replaced but no recovery backup is available: " + file.Target.u8string();
            return false;
        }
#ifdef _WIN32
        if (!MoveFileExW(file.Backup.c_str(), file.Target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        {
            error = "Could not restore " + file.Target.u8string() + " from its recovery backup (Windows error " +
                std::to_string(GetLastError()) + ").";
            return false;
        }
#else
        std::filesystem::copy_file(file.Backup, file.Target,
            std::filesystem::copy_options::overwrite_existing, ec);
        if (ec)
        {
            error = "Could not restore " + file.Target.u8string() + " from its recovery backup: " + ec.message();
            return false;
        }
#endif
#ifdef _WIN32
        file.BackupCreated = false; // Windows moved the backup back into place.
#endif
    }
    else
    {
        std::filesystem::remove(file.Target, ec);
        if (ec)
        {
            error = "Could not remove the partially written file " + file.Target.u8string() + ": " + ec.message();
            return false;
        }
    }
    file.Replaced = false;
    return true;
}

void CleanupPending(PendingFile &file)
{
    std::error_code ec;
    if (file.TempCreated) std::filesystem::remove(file.Temp, ec);
    if (file.BackupCreated) std::filesystem::remove(file.Backup, ec);
}

} // namespace

bool Load(const std::filesystem::path &demoFile, Document &document, std::string *error)
{
    document = {};
    document.DemoFile = demoFile;
    document.JsonFile = demoFile;
    document.JsonFile.replace_extension(".json");
    document.MasterFile = demoFile.parent_path() / L"_events.txt";

    std::string jsonText, masterText, failure;
    if (!ReadTextFile(document.JsonFile, jsonText, document.JsonExisted, failure) ||
        !ReadTextFile(document.MasterFile, masterText, document.MasterExisted, failure))
    {
        document.Error = failure;
        if (error) *error = failure;
        return false;
    }
    document.JsonFingerprint = Fingerprint(jsonText, document.JsonExisted);
    document.MasterFingerprint = Fingerprint(masterText, document.MasterExisted);

    std::vector<MasterBookmark> masterBookmarks;
    const auto masterLines = SplitLines(masterText);
    for (std::size_t lineIndex = 0; lineIndex < masterLines.size(); ++lineIndex)
    {
        MasterBookmark parsed;
        if (ParseMasterBookmark(masterLines[lineIndex], parsed) &&
            NormalizeDemoStem(parsed.Demo) == NormalizeDemoStem(demoFile.stem().u8string()))
        {
            parsed.LineIndex = lineIndex;
            masterBookmarks.emplace_back(std::move(parsed));
        }
    }

    if (document.JsonExisted)
    {
        JsonValue root;
        if (!ReadJson(jsonText, root, failure))
        {
            document.Error = document.JsonFile.u8string() + ": " + failure;
            if (error) *error = document.Error;
            return false;
        }
        const auto *events = FindMember(root, "events");
        if (events && events->Kind != JsonValue::Type::Array)
        {
            document.Error = "The per-demo JSON 'events' property is not an array.";
            if (error) *error = document.Error;
            return false;
        }
        if (events)
        {
            for (std::size_t i = 0; i < events->Array.size(); ++i)
            {
                Bookmark bookmark;
                if (!IsBookmarkJsonEvent(events->Array[i], &bookmark.Label, &bookmark.Tick))
                    continue;
                bookmark.JsonEventIndex = i;
                bookmark.OriginalTick = bookmark.Tick;
                bookmark.OriginalLabel = bookmark.Label;
                document.Bookmarks.emplace_back(std::move(bookmark));
            }
        }

        // Match exact ticks first. Some tools update _events.txt without
        // rewriting the corresponding per-demo JSON event, so remaining
        // records are paired one-to-one in their original order. The master
        // listing supplies the current tick, description and recorded time.
        std::vector<bool> used(masterBookmarks.size(), false);
        std::vector<bool> matchedJson(document.Bookmarks.size(), false);
        for (std::size_t jsonIndex = 0; jsonIndex < document.Bookmarks.size(); ++jsonIndex)
        {
            auto &bookmark = document.Bookmarks[jsonIndex];
            for (std::size_t i = 0; i < masterBookmarks.size(); ++i)
            {
                if (used[i] || masterBookmarks[i].Tick != bookmark.Tick) continue;
                ApplyMasterBookmark(bookmark, masterBookmarks[i]);
                used[i] = true;
                matchedJson[jsonIndex] = true;
                break;
            }
        }

        // A changed tick makes an otherwise valid JSON event look unrelated.
        // Pair only the still-unmatched records, preserving each file's order.
        std::size_t nextJson = 0;
        std::size_t nextMaster = 0;
        while (true)
        {
            while (nextJson < matchedJson.size() && matchedJson[nextJson]) ++nextJson;
            while (nextMaster < used.size() && used[nextMaster]) ++nextMaster;
            if (nextJson >= matchedJson.size() || nextMaster >= used.size()) break;

            ApplyMasterBookmark(document.Bookmarks[nextJson], masterBookmarks[nextMaster]);
            matchedJson[nextJson] = true;
            used[nextMaster] = true;
            ++nextJson;
            ++nextMaster;
        }

        std::size_t recoveredFromMaster = 0;
        for (std::size_t i = 0; i < masterBookmarks.size(); ++i)
        {
            if (used[i]) continue;
            Bookmark bookmark;
            ApplyMasterBookmark(bookmark, masterBookmarks[i]);
            document.Bookmarks.emplace_back(std::move(bookmark));
            ++recoveredFromMaster;
        }
        const auto missingMasterEntries = static_cast<std::size_t>(
            std::count(matchedJson.begin(), matchedJson.end(), false));
        if (recoveredFromMaster)
            document.Warning = std::to_string(recoveredFromMaster) +
                " bookmark entr" + (recoveredFromMaster == 1 ? "y was" : "ies were") +
                " recovered from _events.txt and will be merged into the per-demo JSON when saved.";
        if (missingMasterEntries)
        {
            if (!document.Warning.empty()) document.Warning += " ";
            document.Warning += std::to_string(missingMasterEntries) +
                " JSON bookmark entr" + (missingMasterEntries == 1 ? "y has" : "ies have") +
                " no matching _events.txt record; saving will add it to the master listing.";
        }
    }
    else
    {
        // Recovery path for older/missing per-demo JSON files: the master file
        // still provides the demo name, bookmark label and tick.
        for (const auto &master : masterBookmarks)
        {
            Bookmark bookmark;
            bookmark.Tick = bookmark.OriginalTick = master.Tick;
            bookmark.Label = bookmark.OriginalLabel = master.Label;
            bookmark.RecordedAt = master.Timestamp;
            bookmark.MasterLineIndex = master.LineIndex;
            document.Bookmarks.emplace_back(std::move(bookmark));
        }
        if (!document.Bookmarks.empty())
            document.Warning = "Per-demo JSON is missing; bookmarks were recovered from _events.txt. Saving will create the JSON file.";
    }

    // Recovery files are deliberately not restored or overwritten during load:
    // a previous interrupted two-file save may need manual inspection first.
    auto appendRecoveryWarning = [&](const std::filesystem::path &target) {
        auto backup = target; backup += L".hlae-bak";
        auto temporary = target; temporary += L".hlae-tmp";
        std::error_code ec;
        const bool hasBackup = std::filesystem::exists(backup, ec);
        const bool backupError = bool(ec);
        ec.clear();
        const bool hasTemporary = std::filesystem::exists(temporary, ec);
        const bool temporaryError = bool(ec);
        if (hasBackup || hasTemporary || backupError || temporaryError)
        {
            if (!document.Warning.empty()) document.Warning += " ";
            document.Warning += "A bookmark save recovery file exists beside " + target.filename().u8string() +
                ". Inspect the .hlae-bak/.hlae-tmp files before editing; HLAE will not overwrite them automatically.";
        }
    };
    appendRecoveryWarning(document.JsonFile);
    appendRecoveryWarning(document.MasterFile);

    // Preserve the JSON/master event order in the editable document. UI views
    // may sort a copy by tick, but saving must not silently reorder user data.
    document.Loaded = true;
    return true;
}

bool ListFolderBookmarks(const std::filesystem::path &demoFolder,
                         std::vector<FolderBookmark> &bookmarks,
                         std::string *error)
{
    bookmarks.clear();
    if (error) error->clear();

    // The folder-wide master file is the authoritative index for the browser.
    // Do not enumerate or parse per-demo JSON here; that is deferred until a
    // demo is selected in the editor.
    std::string masterContents, failure;
    bool masterExists = false;
    if (!ReadTextFile(demoFolder / L"_events.txt", masterContents, masterExists, failure))
    {
        if (error) *error = failure;
        return false;
    }
    if (!masterExists) return true;

    const auto lines = SplitLines(masterContents);
    for (std::size_t lineIndex = 0; lineIndex < lines.size(); ++lineIndex)
    {
        MasterBookmark parsed;
        if (!ParseMasterBookmark(lines[lineIndex], parsed)) continue;

        // The master listing stores a demo stem, not a relative or absolute path.
        const std::filesystem::path demoStem = std::filesystem::u8path(parsed.Demo);
        if (demoStem.empty() || demoStem.has_parent_path() ||
            demoStem.filename().u8string() != parsed.Demo || demoStem.has_extension())
            continue;

        FolderBookmark entry;
        entry.DemoFile = demoFolder / demoStem;
        entry.DemoFile += L".dem";
        entry.Label = std::move(parsed.Label);
        entry.RecordedAt = std::move(parsed.Timestamp);
        entry.Tick = parsed.Tick;
        entry.MasterLineIndex = lineIndex;
        bookmarks.emplace_back(std::move(entry));
    }

    return true;
}

bool ListFolderJsonOnlyBookmarks(const std::filesystem::path &demoFolder,
                                 std::vector<FolderBookmark> &bookmarks,
                                 std::string *error)
{
    bookmarks.clear();
    if (error) error->clear();

    // This deliberately expensive recovery path is only called by the
    // explicit "Find JSON-only bookmarks" action in the overlay.
    std::vector<FolderBookmark> masterBookmarks;
    std::string failure;
    if (!ListFolderBookmarks(demoFolder, masterBookmarks, &failure))
    {
        if (error) *error = failure;
        return false;
    }

    std::unordered_map<std::string, std::vector<std::size_t>> masterByDemo;
    masterByDemo.reserve(masterBookmarks.size());
    for (std::size_t i = 0; i < masterBookmarks.size(); ++i)
        masterByDemo[NormalizeDemoStem(masterBookmarks[i].DemoFile.stem().u8string())].push_back(i);

    std::error_code iteratorError;
    std::filesystem::directory_iterator it(demoFolder, iteratorError), end;
    if (iteratorError)
    {
        if (error) *error = "Cannot enumerate JSON bookmark recovery folder '" + demoFolder.u8string() +
            "': " + iteratorError.message();
        return false;
    }

    struct JsonBookmarkRecord
    {
        std::size_t EventIndex = 0;
        std::string Label;
        int Tick = 0;
    };

    for (; it != end; it.increment(iteratorError))
    {
        if (iteratorError)
        {
            if (error && error->empty())
                *error = "Error while enumerating JSON bookmark recovery folder '" + demoFolder.u8string() +
                    "': " + iteratorError.message();
            iteratorError.clear();
            continue;
        }

        std::error_code fileError;
        if (!it->is_regular_file(fileError) || fileError) continue;
        auto extension = it->path().extension().u8string();
        for (auto &ch : extension)
            if ('A' <= ch && ch <= 'Z') ch = char(ch - 'A' + 'a');
        if (extension != ".json") continue;

        const auto demoStem = it->path().stem().u8string();
        if (demoStem.empty()) continue;

        std::string jsonText, jsonFailure;
        bool jsonExists = false;
        if (!ReadTextFile(it->path(), jsonText, jsonExists, jsonFailure) || !jsonExists)
        {
            if (error && error->empty()) *error = it->path().u8string() + ": " + jsonFailure;
            continue;
        }

        JsonValue root;
        if (!ReadJson(jsonText, root, jsonFailure))
        {
            if (error && error->empty()) *error = it->path().u8string() + ": " + jsonFailure;
            continue;
        }
        const auto *events = FindMember(root, "events");
        if (!events || events->Kind != JsonValue::Type::Array) continue;

        std::vector<JsonBookmarkRecord> jsonBookmarks;
        for (std::size_t eventIndex = 0; eventIndex < events->Array.size(); ++eventIndex)
        {
            JsonBookmarkRecord record;
            record.EventIndex = eventIndex;
            if (IsBookmarkJsonEvent(events->Array[eventIndex], &record.Label, &record.Tick))
                jsonBookmarks.emplace_back(std::move(record));
        }
        if (jsonBookmarks.empty()) continue;

        std::vector<std::size_t> matchedMaster;
        const auto masters = masterByDemo.find(NormalizeDemoStem(demoStem));
        if (masters != masterByDemo.end()) matchedMaster = masters->second;
        std::vector<bool> usedJson(jsonBookmarks.size(), false);
        std::vector<bool> usedMaster(matchedMaster.size(), false);

        // Match exact ticks first, including duplicates, then pair leftovers
        // by their original order for workflows that update only _events.txt.
        for (std::size_t j = 0; j < jsonBookmarks.size(); ++j)
        {
            for (std::size_t m = 0; m < matchedMaster.size(); ++m)
            {
                if (usedMaster[m] ||
                    masterBookmarks[matchedMaster[m]].Tick != jsonBookmarks[j].Tick)
                    continue;
                usedJson[j] = true;
                usedMaster[m] = true;
                break;
            }
        }
        std::size_t nextJson = 0, nextMaster = 0;
        while (true)
        {
            while (nextJson < usedJson.size() && usedJson[nextJson]) ++nextJson;
            while (nextMaster < usedMaster.size() && usedMaster[nextMaster]) ++nextMaster;
            if (nextJson >= usedJson.size() || nextMaster >= usedMaster.size()) break;
            usedJson[nextJson++] = true;
            usedMaster[nextMaster++] = true;
        }

        for (std::size_t j = 0; j < jsonBookmarks.size(); ++j)
        {
            if (usedJson[j]) continue;
            FolderBookmark entry;
            entry.DemoFile = it->path();
            entry.DemoFile.replace_extension(".dem");
            entry.Label = std::move(jsonBookmarks[j].Label);
            entry.Tick = jsonBookmarks[j].Tick;
            entry.JsonEventIndex = jsonBookmarks[j].EventIndex;
            bookmarks.emplace_back(std::move(entry));
        }
    }

    return true;
}

bool Save(Document &document, std::string *error)
{
    auto fail = [&](const std::string &message) {
        document.Error = message;
        if (error) *error = message;
        return false;
    };
    if (!document.Loaded || document.DemoFile.empty())
        return fail("Bookmarks were not loaded for a demo file.");

    std::string jsonText, masterText, failure;
    bool jsonExists = false, masterExists = false;
    if (!ReadTextFile(document.JsonFile, jsonText, jsonExists, failure) ||
        !ReadTextFile(document.MasterFile, masterText, masterExists, failure))
        return fail(failure);
    if (Fingerprint(jsonText, jsonExists) != document.JsonFingerprint ||
        Fingerprint(masterText, masterExists) != document.MasterFingerprint)
        return fail("TF2 bookmark files changed outside HLAE since they were loaded. Reload before saving to avoid overwriting newer changes.");

    std::string updatedJson, updatedMaster;
    if (!BuildJsonForSave(jsonText, jsonExists, document, updatedJson, failure) ||
        !BuildMasterForSave(masterText, masterExists, document, updatedMaster, failure))
        return fail(failure);

    // Prepare both outputs and recovery copies before replacing either one.
    PendingFile jsonPending;
    jsonPending.Target = document.JsonFile;
    jsonPending.Contents = updatedJson;
    PendingFile masterPending;
    masterPending.Target = document.MasterFile;
    masterPending.Contents = updatedMaster;
    const bool writeMaster = masterExists || !document.Bookmarks.empty();
    if (!PreparePending(jsonPending, failure))
    {
        CleanupPending(jsonPending);
        return fail(failure);
    }
    if (writeMaster && !PreparePending(masterPending, failure))
    {
        CleanupPending(jsonPending);
        CleanupPending(masterPending);
        return fail(failure);
    }

    // Recheck both inputs after temporary files and backups are prepared. This
    // narrows the race with TF2 or another editor writing the files mid-save.
    std::string verifyJson, verifyMaster;
    bool verifyJsonExists = false, verifyMasterExists = false;
    if (!ReadTextFile(document.JsonFile, verifyJson, verifyJsonExists, failure) ||
        !ReadTextFile(document.MasterFile, verifyMaster, verifyMasterExists, failure))
    {
        CleanupPending(jsonPending);
        CleanupPending(masterPending);
        return fail(failure);
    }
    if (Fingerprint(verifyJson, verifyJsonExists) != document.JsonFingerprint ||
        Fingerprint(verifyMaster, verifyMasterExists) != document.MasterFingerprint)
    {
        CleanupPending(jsonPending);
        CleanupPending(masterPending);
        return fail("TF2 bookmark files changed while HLAE was preparing the save. Nothing was replaced; reload before trying again.");
    }

    // The JSON is the per-demo source of truth. If the master-file replacement
    // fails after the JSON succeeds, restore the JSON from its recovery copy.
    if (!ReplacePending(jsonPending, failure))
    {
        CleanupPending(jsonPending);
        CleanupPending(masterPending);
        return fail(failure);
    }
    if (writeMaster && !ReplacePending(masterPending, failure))
    {
        std::string rollbackError;
        const bool rolledBack = RollbackPending(jsonPending, rollbackError);
        if (!rolledBack) jsonPending.BackupCreated = false; // Preserve the recovery file for manual restoration.
        CleanupPending(jsonPending);
        CleanupPending(masterPending);
        return fail(failure + (rolledBack ? " The per-demo JSON was rolled back." :
            " WARNING: automatic rollback failed: " + rollbackError +
            " Recovery backup retained at " + jsonPending.Backup.u8string()));
    }
    CleanupPending(jsonPending);
    if (writeMaster) CleanupPending(masterPending);

    for (auto &bookmark : document.Bookmarks)
    {
        bookmark.OriginalTick = bookmark.Tick;
        bookmark.OriginalLabel = bookmark.Label;
    }
    Document refreshed;
    if (!Load(document.DemoFile, refreshed, &failure))
        return fail("Bookmark files were written, but reloading them failed: " + failure);
    document = std::move(refreshed);
    if (error) error->clear();
    return true;
}

} // namespace DemoBookmarks
} // namespace advancedfx
