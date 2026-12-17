#include <Model/Store.h>
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <random>
#include <set>
#include <sstream>
#include <fcntl.h>
#include <unistd.h>

namespace fs = std::filesystem;

namespace CT
{

/* ------------------------------------------- Helpers ------------------------------------------- */

std::string NewUid() noexcept
{
    // A random UUID
    std::random_device random;
    unsigned char b[16];

    for (size_t i = 0; i < sizeof(b); i += 4)
    {
        const uint32_t v { random() };
        std::copy_n(reinterpret_cast<const unsigned char*>(&v), 4, b + i);
    }

    b[6] = (b[6] & 0x0F) | 0x40;
    b[8] = (b[8] & 0x3F) | 0x80;
    char out[40];
    snprintf(out, sizeof(out), "%02X%02X%02X%02X-%02X%02X-%02X%02X-%02X%02X-%02X%02X%02X%02X%02X%02X",
             b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7], b[8], b[9], b[10], b[11], b[12], b[13], b[14], b[15]);
    return out;
}

bool WriteFile(const fs::path &path, const std::string &data) noexcept
{
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);

    // Written aside, then renamed over it: never seen half written
    const fs::path temp { path.parent_path() / ("." + path.filename().string() + "." + std::to_string(getpid())) };
    const int fd { open(temp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600) };

    if (fd < 0)
        return false;

    bool ok { true };

    for (size_t done = 0; ok && done < data.size(); )
    {
        const ssize_t n { ::write(fd, data.data() + done, data.size() - done) };

        if (n > 0)
            done += size_t(n);
        else if (n == 0 || errno != EINTR)
            ok = false;
    }

    ok = fsync(fd) == 0 && ok;
    close(fd);
    ok = ok && ::rename(temp.c_str(), path.c_str()) == 0;

    if (!ok)
        ::unlink(temp.c_str());

    return ok;
}

std::string ReadFile(const fs::path &path) noexcept
{
    std::ifstream in { path, std::ios::binary };
    std::stringstream text;
    text << in.rdbuf();
    return text.str();
}

std::string EscapeLine(std::string_view s) noexcept
{
    std::string out;
    out.reserve(s.size());

    for (const char c : s)
        if (c == '\\')      out += "\\\\";
        else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else                out += c;

    return out;
}

std::string UnescapeLine(std::string_view s) noexcept
{
    std::string out;
    out.reserve(s.size());

    for (size_t i = 0; i < s.size(); i++)
        if (s[i] == '\\' && i + 1 < s.size())
        {
            const char c { s[++i] };
            out += c == 'n' ? '\n' : c == 'r' ? '\r' : c;
        }
        else
            out += s[i];

    return out;
}

bool ReadSections(const fs::path &path, const std::function<void(const std::string&)> &begin,
                  const std::function<void(const std::string&, const std::string&)> &value) noexcept
{
    std::ifstream in { path };

    if (!in)
        return false;

    for (std::string line; std::getline(in, line); )
    {
        if (line.empty() || line[0] == '#')
            continue;

        if (line[0] == '[' && line.back() == ']')
            begin(line.substr(1, line.size() - 2));
        else if (const size_t eq { line.find('=') }; eq != std::string::npos)
            value(line.substr(0, eq), UnescapeLine(std::string_view(line).substr(eq + 1)));
    }

    return true;
}

std::string Count(size_t n, const std::string &one, const std::string &several) noexcept
{
    return std::to_string(n) + " " + (n == 1 ? one : several);
}

/* -------------------------------------------- Rules -------------------------------------------- */

const char *Rule::Name(What what) noexcept
{
    static const char *const names[] { "Card", "Name", "Company", "City", "State", "Country", "Phone", "Email", "Note", "Birthday", "Photo", "List" };
    return names[size_t(what)];
}

const char *Rule::Name(Is is) noexcept
{
    static const char *const names[] { "contains", "does not contain", "is", "is not", "starts with", "ends with", "is set", "is not set", "is within (days)" };
    return names[size_t(is)];
}

std::vector<Rule::Is> Rule::Choices(What what) noexcept
{
    switch (what)
    {
    case What::Card:     return { Is::Contains, Is::NotContains };
    case What::List:     return { Is::Is, Is::IsNot, Is::Contains };
    case What::Photo:    return { Is::Set, Is::NotSet };
    case What::Birthday: return { Is::Within, Is::Set, Is::NotSet, Is::Contains };
    default:             return { Is::Contains, Is::NotContains, Is::Is, Is::IsNot, Is::StartsWith, Is::EndsWith, Is::Set, Is::NotSet };
    }
}

/// Days from today to the next time @p date comes.
static int DaysUntil(const Date &date) noexcept
{
    const time_t now { time(nullptr) };
    tm today {};
    localtime_r(&now, &today);

    for (int year = 0; year < 2; year++)
    {
        tm a { today }, b {};
        a.tm_hour = b.tm_hour = 12;
        a.tm_min = a.tm_sec = 0;
        b.tm_year = today.tm_year + year;
        b.tm_mon = date.month - 1;
        b.tm_mday = date.day;
        b.tm_isdst = a.tm_isdst = -1;

        if (const double days { difftime(mktime(&b), mktime(&a)) / 86400. }; days > -0.5)
            return int(days + 0.5);
    }

    return 366;
}

static bool RuleMatches(const Store &store, const Contact &c, const Rule &r) noexcept
{
    // What it's asked about
    std::vector<std::string> texts;

    switch (r.what)
    {
    case Rule::What::Card:
        return Matches(c, r.value) == (r.is == Rule::Is::Contains);
    case Rule::What::Name:
        texts = { FullName(c), c[Field::Nickname] };
        break;
    case Rule::What::Company:
        texts = { c[Field::Company] };
        break;
    case Rule::What::City:
        for (const Address &a : c.addresses) texts.push_back(a.city);
        break;
    case Rule::What::State:
        for (const Address &a : c.addresses) texts.push_back(a.state);
        break;
    case Rule::What::Country:
        for (const Address &a : c.addresses) texts.push_back(a.country);
        break;
    case Rule::What::Phone:
        for (const Value &v : c[Kind::Phone]) texts.push_back(v.value);
        break;
    case Rule::What::Email:
        for (const Value &v : c[Kind::Email]) texts.push_back(v.value);
        break;
    case Rule::What::Note:
        texts = { c[Field::Note] };
        break;
    case Rule::What::Birthday:
    {
        const auto date { Date::Parse(c[Field::Birthday]) };

        if (r.is == Rule::Is::Within)
            return date && DaysUntil(*date) <= atoi(r.value.c_str());

        texts = { date ? date->shown() : c[Field::Birthday] };
        break;
    }
    case Rule::What::Photo:
        texts = { c.photo || !c.photo.url.empty() ? "yes" : "" };
        break;
    case Rule::What::List:
        for (const List &l : store.lists)
            if (l.account == c.account && l.has(c.uid))
                texts.push_back(l.name);
        break;
    default:
        return false;
    }

    const std::string wanted { Fold(r.value) };
    const auto any { [&](const std::function<bool(const std::string &)> &test){
        return std::any_of(texts.begin(), texts.end(), [&](const std::string &t){ return !t.empty() && test(Fold(t)); }); } };

    switch (r.is)
    {
    case Rule::Is::Contains:    return any([&](const std::string &t){ return t.find(wanted) != std::string::npos; });
    case Rule::Is::NotContains: return !any([&](const std::string &t){ return t.find(wanted) != std::string::npos; });
    case Rule::Is::Is:          return any([&](const std::string &t){ return t == wanted; });
    case Rule::Is::IsNot:       return !any([&](const std::string &t){ return t == wanted; });
    case Rule::Is::StartsWith:  return any([&](const std::string &t){ return t.starts_with(wanted); });
    case Rule::Is::EndsWith:    return any([&](const std::string &t){ return t.ends_with(wanted); });
    case Rule::Is::Set:         return any([](const std::string &){ return true; });
    case Rule::Is::NotSet:      return !any([](const std::string &){ return true; });
    default:                    return false;
    }
}

bool Store::matches(const Contact &c, const SmartList &list) const noexcept
{
    const auto test { [&](const Rule &r){ return RuleMatches(*this, c, r); } };
    return list.all ? std::all_of(list.rules.begin(), list.rules.end(), test) : std::any_of(list.rules.begin(), list.rules.end(), test);
}

/* -------------------------------------------- Files -------------------------------------------- */

fs::path Store::Dir() noexcept
{
    if (const char *dir { getenv("CZ_CONTACTS_DIR") }; dir && dir[0] == '/')
        return dir;

    if (const char *data { getenv("XDG_DATA_HOME") }; data && data[0] == '/')
        return fs::path(data) / "cz-contacts";

    const char *home { getenv("HOME") };
    return fs::path(home ? home : "/") / ".local" / "share" / "cz-contacts";
}

void Store::load() noexcept
{
    std::erase_if(resources, [](const auto &r){ return r.second.account.empty(); });
    std::erase_if(contacts, [](const Contact &c){ return c.account.empty(); });
    std::erase_if(lists, [](const List &l){ return l.account.empty(); });

    for (VCard &card : VCard::Parse(ReadFile(Dir() / "contacts.vcf")))
    {
        std::string uid { card.value("UID") };

        // Added by hand, or twice
        if (uid.empty() || resources.contains("local:" + uid))
        {
            uid = NewUid();
            card.set("UID", uid);
        }

        set("local:" + uid, { {}, {}, {}, std::make_shared<const std::string>(card.text()) });
    }

    settings = {};
    std::string section;
    ReadSections(Dir() / "settings.conf", [&](const std::string &name){
        section = name;

        if (section == "smart-list")
            settings.smart.emplace_back();
        else if (section == "rule" && !settings.smart.empty())
            settings.smart.back().rules.emplace_back();
    }, [&](const std::string &key, const std::string &value){
        if (section == "smart-list")
        {
            SmartList &l { settings.smart.back() };

            if (key == "id")        l.id = value;
            else if (key == "name") l.name = value;
            else if (key == "all")  l.all = value == "1";
        }
        else if (section == "rule" && !settings.smart.empty())
        {
            Rule &r { settings.smart.back().rules.back() };

            if (key == "what")       r.what = Rule::What(std::clamp(atoi(value.c_str()), 0, int(Rule::What::Count) - 1));
            else if (key == "is")    r.is = Rule::Is(std::clamp(atoi(value.c_str()), 0, int(Rule::Is::Count) - 1));
            else if (key == "value") r.value = value;
        }
        else if (key == "last-first")  settings.lastFirst = value == "1";
        else if (key == "by-last")     settings.byLast = value == "1";
        else if (key == "me")          settings.me = value;
        else if (key == "account")     settings.account = value;
        else if (key == "last-import") settings.lastImport.push_back(value);
    });

    std::erase_if(settings.smart, [](const SmartList &l){ return l.id.empty(); });
}

bool Store::saveLocal() const noexcept
{
    std::string out;

    for (const auto &[id, r] : resources)
        if (r.account.empty() && r.vcard)
            out += *r.vcard;

    return WriteFile(Dir() / "contacts.vcf", out);
}

bool Store::saveSettings() const noexcept
{
    std::ostringstream out;
    out << "# Cuarzo Contacts\n[settings]\n"
        << "last-first=" << settings.lastFirst << '\n'
        << "by-last=" << settings.byLast << '\n'
        << "me=" << EscapeLine(settings.me) << '\n';

    if (settings.account)
        out << "account=" << EscapeLine(*settings.account) << '\n';

    for (const std::string &id : settings.lastImport)
        out << "last-import=" << EscapeLine(id) << '\n';

    for (const SmartList &l : settings.smart)
    {
        out << "\n[smart-list]\nid=" << EscapeLine(l.id) << "\nname=" << EscapeLine(l.name) << "\nall=" << l.all << '\n';

        for (const Rule &r : l.rules)
            out << "[rule]\nwhat=" << int(r.what) << "\nis=" << int(r.is) << "\nvalue=" << EscapeLine(r.value) << '\n';
    }

    return WriteFile(Dir() / "settings.conf", out.str());
}

/* ------------------------------------------- Contents ------------------------------------------- */

template <class T>
static T *Find(std::vector<T> &all, const std::string &id) noexcept
{
    const auto it { std::find_if(all.begin(), all.end(), [&id](const T &x){ return x.id == id; }) };
    return it == all.end() ? nullptr : &*it;
}

Contact *Store::contact(const std::string &id) noexcept { return Find(contacts, id); }
List *Store::list(const std::string &id) noexcept { return Find(lists, id); }
const Contact *Store::contact(const std::string &id) const noexcept { return Find(const_cast<Store*>(this)->contacts, id); }
const List *Store::list(const std::string &id) const noexcept { return Find(const_cast<Store*>(this)->lists, id); }
const SmartList *Store::smartList(const std::string &id) const noexcept { return Find(const_cast<Store*>(this)->settings.smart, id); }

bool Store::editable(const std::string &id) const noexcept
{
    const auto it { resources.find(id) };

    if (it == resources.end() || it->second.account.empty())
        return it != resources.end();

    return std::any_of(books.begin(), books.end(), [&](const Book &b){ return b.url == it->second.book && b.account == it->second.account && !b.readOnly; });
}

bool Store::writable(const std::string &account) const noexcept
{
    return account.empty() || std::any_of(books.begin(), books.end(), [&account](const Book &b){ return b.account == account && !b.readOnly; });
}

std::vector<std::string> Store::listsWith(const Contact &c) const noexcept
{
    std::vector<std::string> out;

    for (const List &l : lists)
        if (l.account == c.account && l.has(c.uid))
            out.push_back(l.id);

    return out;
}

std::string Store::newId(const std::string &account, std::string &uid) noexcept
{
    uid = NewUid();

    if (account.empty())
    {
        resources["local:" + uid] = {};
        return "local:" + uid;
    }

    for (const Book &b : books)
        if (b.account == account && !b.readOnly)
        {
            const std::string id { b.url + uid + ".vcf" };
            resources[id] = { account, b.url, {}, {} };
            return id;
        }

    return {};
}

Contact &Store::add(const std::string &account, Contact c) noexcept
{
    std::string uid;
    const bool there { writable(account) };
    c.id = newId(there ? account : std::string(), uid);
    c.uid = uid;
    c.account = there ? account : std::string();
    contacts.push_back(std::move(c));
    return contacts.back();
}

Contact &Store::addCard(const std::string &account, VCard card) noexcept
{
    Contact &c { add(account, Contact::Read(card)) };
    card.set("UID", Escape(c.uid));
    resources[c.id].vcard = std::make_shared<const std::string>(card.text()); // What write() starts from
    return c;
}

List &Store::addList(const std::string &account, const std::string &name) noexcept
{
    List l;
    const bool there { writable(account) };
    l.id = newId(there ? account : std::string(), l.uid);
    l.account = there ? account : std::string();
    l.name = name;
    lists.push_back(std::move(l));
    return lists.back();
}

void Store::remove(const std::string &id) noexcept
{
    if (const Contact *c { contact(id) })
        for (List &l : lists)
            if (l.account == c->account && editable(l.id))
                std::erase(l.members, c->uid);

    std::erase_if(contacts, [&id](const Contact &c){ return c.id == id; });
    std::erase_if(lists, [&id](const List &l){ return l.id == id; });
    resources.erase(id);
}

void Store::set(const std::string &id, Resource resource) noexcept
{
    if (resources.contains(id))
    {
        std::erase_if(contacts, [&id](const Contact &c){ return c.id == id; });
        std::erase_if(lists, [&id](const List &l){ return l.id == id; });
    }

    const auto cards { resource.vcard ? VCard::Parse(*resource.vcard) : std::vector<VCard>() };

    if (cards.empty())
    {
        resources.erase(id);
        return;
    }

    if (List::Is(cards.front()))
    {
        List l { List::Read(cards.front()) };
        l.id = id;
        l.account = resource.account;
        lists.push_back(std::move(l));
    }
    else
    {
        Contact c { Contact::Read(cards.front()) };
        c.id = id;
        c.account = resource.account;
        contacts.push_back(std::move(c));
    }

    resources[id] = std::move(resource);
}

std::map<std::string, std::optional<Resource>> Store::write(const Store &before) noexcept
{
    std::map<std::string, std::optional<Resource>> changed;

    const auto card { [this](const std::string &id){
        const auto it { resources.find(id) };
        const auto cards { it != resources.end() && it->second.vcard ? VCard::Parse(*it->second.vcard) : std::vector<VCard>() };
        return cards.empty() ? VCard {} : cards.front();
    } };

    const auto was { [&before](const std::string &id) -> std::optional<Resource> {
        const auto it { before.resources.find(id) };
        return it == before.resources.end() ? std::nullopt : std::optional(it->second);
    } };

    const auto save { [&](const std::string &id, VCard &c){
        char now[32];
        const time_t t { time(nullptr) };
        tm utc {};
        gmtime_r(&t, &utc);
        strftime(now, sizeof(now), "%Y-%m-%dT%H:%M:%SZ", &utc);
        c.set("REV", now);

        if (!c.find("PRODID") && !was(id))
            c.set("PRODID", "-//Cuarzo//Contacts//EN");

        changed[id] = was(id);
        resources[id].vcard = std::make_shared<const std::string>(c.text());
    } };

    // Where each one was, not to look through all of them for each
    std::map<std::string, const Contact*> old;

    for (const Contact &c : before.contacts)
        old[c.id] = &c;

    for (const Contact &c : contacts)
        if (const auto it { old.find(c.id) }; it == old.end() || !(*it->second == c))
        {
            VCard v { card(c.id) };
            c.write(v);
            save(c.id, v);
        }

    for (const List &l : lists)
        if (const List *o { before.list(l.id) }; !o || !(*o == l))
        {
            VCard v { card(l.id) };
            l.write(v);
            save(l.id, v);
        }

    for (const auto &[id, r] : before.resources)
        if (!resources.contains(id))
            changed[id] = r;

    // Never filled
    std::erase_if(resources, [](const auto &r){ return !r.second.vcard; });
    return changed;
}

}
