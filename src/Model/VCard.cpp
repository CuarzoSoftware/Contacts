#include <Model/VCard.h>
#include <algorithm>
#include <cstdint>
#include <cstdlib>

namespace CT
{

/* ------------------------------------------- Text ------------------------------------------- */

std::string Lower(std::string_view s) noexcept
{
    std::string out { s };
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c){ return c >= 'A' && c <= 'Z' ? char(c + 32) : char(c); });
    return out;
}

std::string Upper(std::string_view s) noexcept
{
    std::string out { s };
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c){ return c >= 'a' && c <= 'z' ? char(c - 32) : char(c); });
    return out;
}

std::string Trim(std::string_view s) noexcept
{
    const auto b { s.find_first_not_of(" \t\r\n") };
    return b == std::string_view::npos ? std::string() : std::string(s.substr(b, s.find_last_not_of(" \t\r\n") - b + 1));
}

std::string Unescape(std::string_view s) noexcept
{
    std::string out;
    out.reserve(s.size());

    for (size_t i = 0; i < s.size(); i++)
    {
        if (s[i] != '\\' || i + 1 == s.size())
        {
            out += s[i];
            continue;
        }

        const char c { s[++i] };

        if (c == 'n' || c == 'N')
            out += '\n';
        else if (c == ',' || c == ';' || c == '\\' || c == ':')
            out += c;
        else
            (out += '\\') += c;
    }

    return out;
}

std::string Escape(std::string_view s) noexcept
{
    std::string out;
    out.reserve(s.size());

    for (const char c : s)
        switch (c)
        {
        case '\\': out += "\\\\"; break;
        case ',':  out += "\\,"; break;
        case ';':  out += "\\;"; break;
        case '\n': out += "\\n"; break;
        case '\r': break;
        default:   out += c;
        }

    return out;
}

std::vector<std::string> SplitValue(std::string_view s) noexcept
{
    std::vector<std::string> out;
    size_t start { 0 };

    for (size_t i = 0; i < s.size(); i++)
        if (s[i] == '\\')
            i++;
        else if (s[i] == ';')
        {
            out.push_back(Unescape(s.substr(start, i - start)));
            start = i + 1;
        }

    out.push_back(Unescape(s.substr(start)));
    return out;
}

static constexpr char Base64Chars[] { "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/" };

std::string Base64Encode(std::string_view d) noexcept
{
    std::string out;
    out.reserve(d.size() * 4 / 3 + 4);

    for (size_t i = 0; i < d.size(); i += 3)
    {
        const uint32_t v { uint32_t(uint8_t(d[i])) << 16 | uint32_t(i + 1 < d.size() ? uint8_t(d[i + 1]) : 0) << 8 | uint32_t(i + 2 < d.size() ? uint8_t(d[i + 2]) : 0) };
        out += Base64Chars[v >> 18];
        out += Base64Chars[v >> 12 & 63];
        out += i + 1 < d.size() ? Base64Chars[v >> 6 & 63] : '=';
        out += i + 2 < d.size() ? Base64Chars[v & 63] : '=';
    }

    return out;
}

std::string Base64Decode(std::string_view text) noexcept
{
    static const auto table { []{
        std::vector<int8_t> t(256, -1);

        for (int i = 0; i < 64; i++)
            t[uint8_t(Base64Chars[i])] = int8_t(i);

        return t;
    }() };

    std::string out;
    out.reserve(text.size() * 3 / 4);
    uint32_t v { 0 };
    int bits { 0 };

    for (const char c : text)
    {
        const int8_t n { table[uint8_t(c)] };

        if (n < 0)
            continue; // Spaces, line ends and padding

        v = v << 6 | uint32_t(n);
        bits += 6;

        if (bits >= 8)
        {
            bits -= 8;
            out += char(v >> bits & 0xFF);
        }
    }

    return out;
}

static std::string QuotedPrintable(std::string_view s) noexcept
{
    const auto hex { [](char c){ return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; } };
    std::string out;

    for (size_t i = 0; i < s.size(); i++)
    {
        if (s[i] == '=' && i + 2 < s.size() && hex(s[i + 1]) >= 0 && hex(s[i + 2]) >= 0)
        {
            out += char(hex(s[i + 1]) << 4 | hex(s[i + 2]));
            i += 2;
        }
        else
            out += s[i];
    }

    return out;
}

static bool ValidUtf8(std::string_view s) noexcept
{
    for (size_t i = 0; i < s.size(); )
    {
        const uint8_t c { uint8_t(s[i]) };
        const size_t n { c < 0x80 ? 1u : c >= 0xC2 && c < 0xE0 ? 2u : c >= 0xE0 && c < 0xF0 ? 3u : c >= 0xF0 && c < 0xF5 ? 4u : 0u };

        if (n == 0 || i + n > s.size())
            return false;

        for (size_t k = 1; k < n; k++)
            if ((uint8_t(s[i + k]) & 0xC0) != 0x80)
                return false;

        i += n;
    }

    return true;
}

/// @p s as UTF-8 (read as Latin-1 if it isn't: old phones' cards).
static std::string ToUtf8(std::string s) noexcept
{
    if (ValidUtf8(s))
        return s;

    std::string out;

    for (const char c : s)
        if (const uint8_t b { uint8_t(c) }; b < 0x80)
            out += c;
        else
        {
            out += char(0xC0 | b >> 6);
            out += char(0x80 | (b & 0x3F));
        }

    return out;
}

/* ------------------------------------------ Property ------------------------------------------ */

bool VCard::Property::has(std::string_view param, std::string_view v) const noexcept
{
    const std::string wanted { Lower(v) };
    return std::any_of(params.begin(), params.end(), [&](const auto &p){ return p.first == param && Lower(p.second) == wanted; });
}

std::string VCard::Property::param(std::string_view param) const noexcept
{
    for (const auto &[name, v] : params)
        if (name == param)
            return v;

    return {};
}

/* ------------------------------------------- Parsing ------------------------------------------- */

static bool ParseLine(std::string_view line, VCard::Property &p) noexcept
{
    // Where its value starts: the first ':' not in quotes
    size_t colon { std::string_view::npos };
    bool quoted { false };

    for (size_t i = 0; i < line.size() && colon == std::string_view::npos; i++)
        if (line[i] == '"')
            quoted = !quoted;
        else if (line[i] == ':' && !quoted)
            colon = i;

    if (colon == std::string_view::npos || colon == 0)
        return false;

    p.value = line.substr(colon + 1);
    const std::string_view head { line.substr(0, colon) };
    std::vector<std::string_view> parts;
    size_t start { 0 };
    quoted = false;

    for (size_t i = 0; i <= head.size(); i++)
        if (i == head.size() || (head[i] == ';' && !quoted))
        {
            parts.push_back(head.substr(start, i - start));
            start = i + 1;
        }
        else if (head[i] == '"')
            quoted = !quoted;

    std::string_view name { parts.front() };

    if (const auto dot { name.find('.') }; dot != std::string_view::npos)
    {
        p.group = name.substr(0, dot);
        name.remove_prefix(dot + 1);
    }

    p.name = Upper(Trim(name));

    for (size_t i = 1; i < parts.size(); i++)
    {
        const auto eq { parts[i].find('=') };

        // "TEL;HOME" (2.1)
        if (eq == std::string_view::npos)
        {
            const std::string v { Upper(Trim(parts[i])) };
            p.params.emplace_back(v == "BASE64" || v == "QUOTED-PRINTABLE" || v == "8BIT" || v == "7BIT" ? "ENCODING" : "TYPE", Trim(parts[i]));
            continue;
        }

        const std::string key { Upper(Trim(parts[i].substr(0, eq))) };
        const std::string_view values { parts[i].substr(eq + 1) };
        size_t from { 0 };
        quoted = false;

        for (size_t k = 0; k <= values.size(); k++)
            if (k == values.size() || (values[k] == ',' && !quoted && key == "TYPE"))
            {
                std::string v { values.substr(from, k - from) };

                if (v.size() >= 2 && v.front() == '"' && v.back() == '"')
                {
                    v = v.substr(1, v.size() - 2);

                    // "TYPE="home,voice"" (4.0)
                    if (key == "TYPE")
                        for (size_t comma; (comma = v.find(',')) != std::string::npos; v.erase(0, comma + 1))
                            p.params.emplace_back(key, v.substr(0, comma));
                }

                p.params.emplace_back(key, v);
                from = k + 1;
            }
            else if (values[k] == '"')
                quoted = !quoted;
    }

    return !p.name.empty();
}

/// A card of version 2.1 as one of 3.0.
static void Upgrade(VCard &card) noexcept
{
    for (VCard::Property &p : card.properties)
    {
        if (p.name == "VERSION")
            p.value = "3.0";

        if (p.has("ENCODING", "QUOTED-PRINTABLE"))
        {
            const std::string decoded { QuotedPrintable(p.value) };
            p.value.clear();

            for (const char c : decoded)
                if (c == '\n')
                    p.value += "\\n";
                else if (c != '\r')
                    p.value += c;
        }

        p.value = ToUtf8(std::move(p.value));

        for (auto &[name, value] : p.params)
            if (name == "ENCODING" && Upper(value) == "BASE64")
                value = "b";

        std::erase_if(p.params, [](const auto &param){ return param.first == "CHARSET" || (param.first == "ENCODING" && param.second != "b"); });
    }
}

std::vector<VCard> VCard::Parse(std::string_view text) noexcept
{
    if (text.starts_with("\xEF\xBB\xBF"))
        text.remove_prefix(3);

    // Its lines, unfolded
    std::vector<std::string> lines;
    bool soft { false }; // The last one ended in a quoted-printable "="

    for (size_t i = 0; i < text.size(); )
    {
        size_t end { std::min(text.find('\n', i), text.size()) };
        std::string_view line { text.substr(i, end - i) };
        i = end + 1;

        if (line.ends_with('\r'))
            line.remove_suffix(1);

        if (soft && !lines.empty())
        {
            lines.back().pop_back();
            lines.back() += line;
        }
        else if (!line.empty() && (line[0] == ' ' || line[0] == '\t') && !lines.empty())
            lines.back() += line.substr(1);
        else if (!line.empty())
            lines.emplace_back(line);

        soft = !lines.empty() && line.ends_with('=') && Upper(std::string_view(lines.back()).substr(0, 120)).find("QUOTED-PRINTABLE") != std::string::npos;
    }

    std::vector<VCard> cards;
    bool in { false };

    for (const std::string &line : lines)
    {
        const std::string upper { Upper(Trim(std::string_view(line).substr(0, 16))) };

        if (upper == "BEGIN:VCARD")
        {
            cards.emplace_back();
            in = true;
        }
        else if (upper == "END:VCARD")
            in = false;
        else if (in)
        {
            Property p;

            if (ParseLine(line, p))
                cards.back().properties.push_back(std::move(p));
        }
    }

    std::erase_if(cards, [](const VCard &c){ return c.properties.empty(); });

    for (VCard &card : cards)
    {
        const Property *version { card.find("VERSION") };

        if (!version || version->value == "2.1")
            Upgrade(card);

        if (!version)
            card.properties.insert(card.properties.begin(), { {}, "VERSION", {}, "3.0" });
    }

    return cards;
}

/// As Apple writes @p name: any case is the same, but not for every program.
static std::string WrittenName(const std::string &name) noexcept
{
    static const char *const known[] { "X-ABLabel", "X-ABShowAs", "X-ABRELATEDNAMES", "X-ABDATE", "X-ABADR", "X-ABUID" };

    for (const char *k : known)
        if (Upper(k) == name)
            return k;

    return name;
}

std::string VCard::text() const noexcept
{
    std::string out { "BEGIN:VCARD\r\n" };

    const auto write { [&out](const Property &p){
        std::string line { (p.group.empty() ? "" : p.group + ".") + WrittenName(p.name) };

        for (const auto &[name, value] : p.params)
        {
            const bool quote { value.find_first_of(",;:") != std::string::npos };
            line += ";" + name + "=" + (quote ? "\"" : "") + value + (quote ? "\"" : "");
        }

        line += ":" + p.value;

        // 75 bytes at most, not cutting a character
        for (size_t i = 0, limit = 75; i < line.size(); limit = 74)
        {
            size_t n { std::min(limit, line.size() - i) };

            while (n > 1 && i + n < line.size() && (uint8_t(line[i + n]) & 0xC0) == 0x80)
                n--;

            if (i > 0)
                out += ' ';

            out.append(line, i, n);
            out += "\r\n";
            i += n;
        }
    } };

    // The version goes first
    for (const Property &p : properties)
        if (p.name == "VERSION")
            write(p);

    for (const Property &p : properties)
        if (p.name != "VERSION")
            write(p);

    return out + "END:VCARD\r\n";
}

/* -------------------------------------------- Card -------------------------------------------- */

const VCard::Property *VCard::find(std::string_view name) const noexcept
{
    for (const Property &p : properties)
        if (p.name == name)
            return &p;

    return nullptr;
}

VCard::Property *VCard::find(std::string_view name) noexcept
{
    return const_cast<Property*>(std::as_const(*this).find(name));
}

std::string VCard::value(std::string_view name) const noexcept
{
    const Property *p { find(name) };
    return p ? Unescape(p->value) : std::string();
}

void VCard::set(const std::string &name, const std::string &value) noexcept
{
    if (value.empty())
        remove(name);
    else if (Property *p { find(name) })
        p->value = value;
    else
        properties.push_back({ {}, name, {}, value });
}

void VCard::remove(std::string_view name) noexcept
{
    std::erase_if(properties, [name](const Property &p){ return p.name == name; });
    cleanGroups();
}

std::string VCard::label(const std::string &group) const noexcept
{
    if (group.empty())
        return {};

    for (const Property &p : properties)
        if (p.name == "X-ABLABEL" && p.group == group)
        {
            std::string label { Unescape(p.value) };

            // Apple's own ones, translated where they're shown
            if (label.starts_with("_$!<") && label.ends_with(">!$_"))
                return Lower(label.substr(4, label.size() - 8));

            return label;
        }

    return {};
}

void VCard::cleanGroups() noexcept
{
    const auto extra { [](const Property &p){ return p.name.starts_with("X-AB") && (p.name == "X-ABLABEL" || p.name == "X-ABADR"); } };

    std::vector<std::string> used;

    for (const Property &p : properties)
        if (!p.group.empty() && !extra(p))
            used.push_back(p.group);

    std::erase_if(properties, [&](const Property &p){
        return !p.group.empty() && extra(p) && std::find(used.begin(), used.end(), p.group) == used.end();
    });
}

std::string VCard::newGroup() const noexcept
{
    for (int i = 1; ; i++)
    {
        const std::string group { "item" + std::to_string(i) };

        if (std::none_of(properties.begin(), properties.end(), [&group](const Property &p){ return Lower(p.group) == group; }))
            return group;
    }
}

}
