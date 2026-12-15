#ifndef CT_CONTACT_H
#define CT_CONTACT_H

#include <Model/VCard.h>
#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

/**
 * What a card says about a person (or a company), and the lists cards are in.
 *
 * Both are kept as vCards (VCard.h), also in the servers: these are read from them and written
 * back over them, so only what changed here changes there.
 */
namespace CT
{

/// The texts a contact has one of.
enum class Field
{
    Prefix, First, PhoneticFirst, Middle, PhoneticLast, Last, Maiden, Suffix,
    Nickname, JobTitle, Department, Company, Birthday, Note, Count
};

const char *FieldName(Field field) noexcept; ///< "Job Title"

/// What it may have several of, each with a label.
enum class Kind { Phone, Email, Url, Date, Related, Social, Message, Count };

const char *KindName(Kind kind) noexcept;                           ///< "Phone"
const std::vector<std::string> &KindLabels(Kind kind) noexcept;     ///< Its usual labels, the first one for new ones

struct Value
{
    std::string label;      ///< "mobile", or the user's own
    std::string value;

    bool operator==(const Value &) const noexcept = default;
};

struct Address
{
    std::string label;
    std::string street, city, state, zip, country;

    bool empty() const noexcept { return street.empty() && city.empty() && state.empty() && zip.empty() && country.empty(); }
    std::string text() const noexcept; ///< As it's shown: in lines
    bool operator==(const Address &) const noexcept = default;
};

/// Its file (JPEG, PNG...). Shared by the copies of a contact.
struct Photo
{
    std::shared_ptr<const std::string> data;
    std::string url;                        ///< Where it is instead (iCloud's), read by the task

    explicit operator bool() const noexcept { return data && !data->empty(); }
    bool operator==(const Photo &o) const noexcept;
};

struct Contact
{
    std::string id;                         ///< Of its card: its URL in the server, or a local one (Store)
    std::string account;                    ///< SVAccount::id, empty: on this computer
    std::string uid;                        ///< What lists tell it by

    std::array<std::string, size_t(Field::Count)> text;
    std::array<std::vector<Value>, size_t(Kind::Count)> values;
    std::vector<Address> addresses;
    bool company { false };                 ///< It's a company, not a person: shown by Field::Company
    Photo photo;

    std::string &operator[](Field f) noexcept { return text[size_t(f)]; }
    const std::string &operator[](Field f) const noexcept { return text[size_t(f)]; }
    std::vector<Value> &operator[](Kind k) noexcept { return values[size_t(k)]; }
    const std::vector<Value> &operator[](Kind k) const noexcept { return values[size_t(k)]; }

    bool operator==(const Contact &) const noexcept = default;

    /// It says nothing.
    bool empty() const noexcept;

    /// Without empty values (rows the user left blank).
    void clean() noexcept;

    static Contact Read(const VCard &card) noexcept;

    /// Changes in @p card what's different in it.
    void write(VCard &card) const noexcept;
};

/// Cards put together by the user ("Lists" in the sidebar), in the same account as they are.
struct List
{
    std::string id;
    std::string account;
    std::string uid;
    std::string name;
    std::vector<std::string> members;       ///< Contact::uid

    bool has(const std::string &uid) const noexcept;
    bool operator==(const List &) const noexcept = default;

    /// @p card is a list, not a contact.
    static bool Is(const VCard &card) noexcept;
    static List Read(const VCard &card) noexcept;
    void write(VCard &card) const noexcept;
};

/* ------------------------------------------- Names ------------------------------------------- */

/// Its name in two parts, the second one (drawn bold) is what it's sorted by.
struct ShownName
{
    std::string before, bold, after;

    std::string text() const noexcept;
};

/**
 * @param lastFirst "Doe Jane" instead of "Jane Doe"
 * @param byLast Sorted by last name (else by first name)
 */
ShownName NameOf(const Contact &c, bool lastFirst = false, bool byLast = true) noexcept;

/// With prefix, middle name and suffix too, as its card shows it.
std::string FullName(const Contact &c, bool lastFirst = false) noexcept;

/// What it's sorted by: lower case, without accents.
std::string SortKey(const Contact &c, bool byLast = true) noexcept;

/// The letter it's under in the list ("#" if it isn't one).
std::string Initial(const std::string &sortKey) noexcept;

/// Lower case and without accents, to compare and search.
std::string Fold(std::string_view s) noexcept;

/// All the words of @p query (folded) are in it.
bool Matches(const Contact &c, const std::string &query) noexcept;

/* ------------------------------------------- Dates ------------------------------------------- */

/// "1990-03-01", or "--03-01" without a year.
struct Date
{
    int year { 0 }, month { 0 }, day { 0 };

    static std::optional<Date> Parse(std::string_view s) noexcept;         ///< Also "19900301", "1990-03-01T00:00:00Z"
    static std::optional<Date> FromUser(std::string_view s) noexcept;      ///< As typed: "3/1/1990", "March 1, 1990", "Mar 1"...
    std::string text() const noexcept;                                     ///< As kept
    std::string shown() const noexcept;                                    ///< "March 1, 1990"
};

/* ------------------------------------------ Changes ------------------------------------------ */

/// @p now with what was changed from @p before to @p after (@p now may have changed meanwhile).
Contact ApplyChanges(const Contact &before, const Contact &after, const Contact &now) noexcept;

/// All of them in one: the first one's texts, and the values of all.
Contact Merge(const std::vector<Contact> &contacts) noexcept;

}

#endif // CT_CONTACT_H
