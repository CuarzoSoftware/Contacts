#ifndef CT_VCARD_H
#define CT_VCARD_H

#include <string>
#include <string_view>
#include <utility>
#include <vector>

/**
 * A vCard (RFC 2426, 6350) as its lines: everything in it is kept as it came, also what Contacts
 * doesn't know, so a card edited here doesn't lose what other programs put in it.
 */
namespace CT
{

struct VCard
{
    struct Property
    {
        std::string group;      ///< "item1" in "item1.TEL"
        std::string name;       ///< Upper case
        std::vector<std::pair<std::string, std::string>> params; ///< Names upper case, one per value ("TYPE=HOME,WORK": two)
        std::string value;      ///< As written (escaped)

        /// It has the parameter @p param with @p value (any case).
        bool has(std::string_view param, std::string_view value) const noexcept;

        /// The value of @p param, empty if it has none.
        std::string param(std::string_view param) const noexcept;

        bool operator==(const Property &) const noexcept = default;
    };

    std::vector<Property> properties;

    /// Every card in @p text. Ones of version 2.1 are turned into 3.0.
    static std::vector<VCard> Parse(std::string_view text) noexcept;

    /// Its text, lines ending in \r\n and folded.
    std::string text() const noexcept;

    Property *find(std::string_view name) noexcept;
    const Property *find(std::string_view name) const noexcept;

    /// The value of the first property @p name unescaped, empty if it has none.
    std::string value(std::string_view name) const noexcept;

    /// Sets the (only) property @p name, or removes it if @p value (escaped) is empty.
    void set(const std::string &name, const std::string &value) noexcept;
    void remove(std::string_view name) noexcept;

    /// The X-ABLabel of @p group ("_$!<Mother>!$_" as "mother"), empty if it has none.
    std::string label(const std::string &group) const noexcept;

    /// Removes the labels and such of groups with nothing else left.
    void cleanGroups() noexcept;

    /// A group name not used yet.
    std::string newGroup() const noexcept;
};

/// "a\, b\nc" as it reads, and back.
std::string Unescape(std::string_view s) noexcept;
std::string Escape(std::string_view s) noexcept;

/// The parts of a structured value ("Doe;Jane;;"), unescaped.
std::vector<std::string> SplitValue(std::string_view s) noexcept;

std::string Base64Encode(std::string_view data) noexcept;
std::string Base64Decode(std::string_view text) noexcept;

std::string Lower(std::string_view s) noexcept;
std::string Upper(std::string_view s) noexcept;
std::string Trim(std::string_view s) noexcept;

}

#endif // CT_VCARD_H
