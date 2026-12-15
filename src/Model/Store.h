#ifndef CT_STORE_H
#define CT_STORE_H

#include <Model/Contact.h>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

/**
 * All the contacts and lists, shared by the app (cz-contacts, which edits them) and its task
 * (cz-contacts-sync, loaded by cz-taskd, which syncs the Internet accounts' ones).
 *
 * In `$XDG_DATA_HOME/cz-contacts/`:
 *
 * - `contacts.vcf`: the ones on this computer, as vCards (any program can read them).
 * - `settings.conf`: smart lists, the user's own card and how they're shown.
 * - `accounts/`: the Internet accounts' ones (see Model/Remote.h).
 */
namespace CT
{

/// The text of a card. Shared by the copies of the store (photos are in it).
using Text = std::shared_ptr<const std::string>;

/// A card as it's kept.
struct Resource
{
    std::string account;                    ///< SVAccount::id, empty: on this computer
    std::string book;                       ///< Its address book (Book::url)
    std::string etag;                       ///< Its version in the server, empty: not there yet
    Text vcard;

    bool sameText(const Resource &o) const noexcept { return vcard == o.vcard || (vcard && o.vcard && *vcard == *o.vcard); }
};

/// An address book of an Internet account (most have only one, so they aren't shown).
struct Book
{
    std::string account;
    std::string url;                        ///< Ends in /
    std::string name;
    bool readOnly { false };
};

/// "Card contains x", of a smart list.
struct Rule
{
    enum class What { Card, Name, Company, City, State, Country, Phone, Email, Note, Birthday, Photo, List, Count };
    enum class Is { Contains, NotContains, Is, IsNot, StartsWith, EndsWith, Set, NotSet, Within, Count }; ///< Within: so many days (birthdays)

    What what { What::Card };
    Is is { Is::Contains };
    std::string value;

    static const char *Name(What what) noexcept;
    static const char *Name(Is is) noexcept;
    static std::vector<Is> Choices(What what) noexcept;     ///< What can be asked about it
    static bool NeedsValue(Is is) noexcept { return is != Is::Set && is != Is::NotSet; }

    bool operator==(const Rule &) const noexcept = default;
};

/// A list of the cards that match some rules (only on this computer).
struct SmartList
{
    std::string id;
    std::string name;
    bool all { true };                      ///< All the rules, or any
    std::vector<Rule> rules;

    bool operator==(const SmartList &) const noexcept = default;
};

struct Settings
{
    bool lastFirst { false };               ///< Shown "Doe Jane"
    bool byLast { true };                   ///< Sorted by last name
    std::string me;                         ///< Contact::id
    std::optional<std::string> account;     ///< Where new cards go (empty: this computer), none: the first one
    std::vector<SmartList> smart;
    std::vector<std::string> lastImport;    ///< Contact::id

    bool operator==(const Settings &) const noexcept = default;
};

struct Store
{
    std::map<std::string, Resource> resources;  ///< By Contact::id, List::id
    std::vector<Contact> contacts;
    std::vector<List> lists;
    std::vector<Book> books;
    Settings settings;

    /* Files */

    static std::filesystem::path Dir() noexcept;    ///< CZ_CONTACTS_DIR, or $XDG_DATA_HOME/cz-contacts
    void load() noexcept;                           ///< Without the Internet accounts' ones: see LoadRemote()
    bool saveLocal() const noexcept;
    bool saveSettings() const noexcept;

    /* Contents */

    const Contact *contact(const std::string &id) const noexcept;
    Contact *contact(const std::string &id) noexcept;
    const List *list(const std::string &id) const noexcept;
    List *list(const std::string &id) noexcept;
    const SmartList *smartList(const std::string &id) const noexcept;

    bool editable(const std::string &id) const noexcept;                ///< It can be changed (and deleted)
    bool writable(const std::string &account) const noexcept;           ///< Cards can be added to the account
    bool matches(const Contact &c, const SmartList &list) const noexcept;
    std::vector<std::string> listsWith(const Contact &c) const noexcept; ///< List::id

    /// The id and uid of a new card (or list) of @p account, with its place in resources. Empty: it can't have them.
    std::string newId(const std::string &account, std::string &uid) noexcept;

    Contact &add(const std::string &account, Contact c) noexcept;       ///< As a new one (c.id and c.uid are made)
    Contact &addCard(const std::string &account, VCard card) noexcept;  ///< The same, with all that's in @p card (also what isn't known)
    List &addList(const std::string &account, const std::string &name) noexcept;
    void remove(const std::string &id) noexcept;                        ///< A contact (also from its lists) or a list

    /// Reads @p resource as a contact or a list (instead of what it was).
    void set(const std::string &id, Resource resource) noexcept;

    /// Writes the contacts and lists that aren't as their cards say. Returns their ids (also of ones removed), with how they were.
    std::map<std::string, std::optional<Resource>> write(const Store &before) noexcept;
};

/* ------------------------------------------- Helpers ------------------------------------------- */

std::string NewUid() noexcept;
bool WriteFile(const std::filesystem::path &path, const std::string &data) noexcept;
std::string ReadFile(const std::filesystem::path &path) noexcept;

/// `[section]` lines then `key=value` ones. Values are in one line (EscapeLine()).
bool ReadSections(const std::filesystem::path &path, const std::function<void(const std::string &section)> &begin,
                  const std::function<void(const std::string &key, const std::string &value)> &value) noexcept;
std::string EscapeLine(std::string_view value) noexcept;
std::string UnescapeLine(std::string_view value) noexcept;

/// "1 card", "2 cards"
std::string Count(size_t n, const std::string &one, const std::string &several) noexcept;

}

#endif // CT_STORE_H
