#include <Model/Remote.h>
#include <algorithm>
#include <cerrno>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <set>
#include <sstream>
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>

namespace fs = std::filesystem;

namespace CT
{

fs::path AccountsDir() noexcept
{
    return Store::Dir() / "accounts";
}

fs::path SyncRequestPath() noexcept
{
    return AccountsDir() / "sync-now";
}

/* ------------------------------------------- Cache ------------------------------------------- */

bool RemoteCache::load(const std::string &account) noexcept
{
    RemoteCache loaded;
    std::string section;
    Item *item { nullptr };
    const bool read { ReadSections(AccountsDir() / (account + ".conf"), [&](const std::string &name){
        section = name;
        item = nullptr;

        if (section == "book")
        {
            loaded.books.emplace_back();
            loaded.books.back().account = account;
        }
    }, [&](const std::string &key, const std::string &value){
        if (section == "account")
        {
            if (key == "home")           loaded.home = value;
        }
        else if (section == "book")
        {
            Entry &e { loaded.books.back() };

            if (key == "url")            e.url = value;
            else if (key == "name")      e.name = value;
            else if (key == "readonly")  e.readOnly = value == "1";
            else if (key == "ctag")      e.ctag = value;
        }
        else if (section == "resource")
        {
            if (key == "href")
            {
                item = &loaded.resources[value];
                item->account = account;
            }
            else if (!item)
                return;
            else if (key == "book")      item->book = value;
            else if (key == "etag")      item->etag = value;
            else if (key == "replaced")  item->replaced.push_back(value);
            else if (key == "vcard")     item->vcard = std::make_shared<const std::string>(value);
        }
    }) };

    if (read)
        *this = std::move(loaded);

    return read;
}

bool RemoteCache::save(const std::string &account) const noexcept
{
    std::string out { "# Cuarzo Contacts: the cards of an Internet account, as its server has them\n[account]\nhome=" + EscapeLine(home) + "\n" };

    for (const Entry &e : books)
        out += "\n[book]\nurl=" + EscapeLine(e.url) + "\nname=" + EscapeLine(e.name) + "\nreadonly=" + (e.readOnly ? "1" : "0") + "\nctag=" + EscapeLine(e.ctag) + "\n";

    for (const auto &[href, r] : resources)
    {
        out += "\n[resource]\nhref=" + EscapeLine(href) + "\nbook=" + EscapeLine(r.book) + "\netag=" + EscapeLine(r.etag) + "\n";

        for (const std::string &etag : r.replaced)
            out += "replaced=" + EscapeLine(etag) + "\n";

        if (r.vcard)
            out += "vcard=" + EscapeLine(*r.vcard) + "\n";
    }

    return WriteFile(AccountsDir() / (account + ".conf"), out);
}

void RemoteCache::Remove(const std::string &account) noexcept
{
    std::error_code ec;

    for (const char *suffix : { ".conf", ".outbox", ".lock", ".problem" })
        fs::remove(AccountsDir() / (account + suffix), ec);

    fs::remove_all(AccountsDir() / (account + ".photos"), ec);
}

std::vector<std::string> RemoteCache::Accounts() noexcept
{
    std::vector<std::string> out;
    std::error_code ec;

    for (fs::directory_iterator it { AccountsDir(), ec }, end; !ec && it != end; it.increment(ec))
        if (it->path().extension() == ".conf" && it->path().filename().string()[0] != '.')
            out.push_back(it->path().stem().string());

    std::sort(out.begin(), out.end());
    return out;
}

const RemoteCache::Entry *RemoteCache::book(const std::string &url) const noexcept
{
    for (const Entry &e : books)
        if (e.url == url)
            return &e;

    return nullptr;
}

void SetProblem(const std::string &account, const std::string &text) noexcept
{
    WriteFile(AccountsDir() / (account + ".problem"), text);
}

std::string TakeProblem(const std::string &account) noexcept
{
    const fs::path path { AccountsDir() / (account + ".problem") };
    const std::string text { ReadFile(path) };
    std::error_code ec;

    if (!text.empty())
        fs::remove(path, ec);

    return text;
}

/* ------------------------------------------- Photos ------------------------------------------- */

fs::path PhotoPath(const std::string &account, const std::string &url) noexcept
{
    // FNV-1a
    uint64_t hash { 0xCBF29CE484222325 };

    for (const char c : url)
        hash = (hash ^ uint8_t(c)) * 0x100000001B3;

    char name[20];
    snprintf(name, sizeof(name), "%016llx", static_cast<unsigned long long>(hash));
    return AccountsDir() / (account + ".photos") / name;
}

std::vector<std::string> PhotoUrls(const RemoteCache &cache) noexcept
{
    std::vector<std::string> out;

    for (const auto &[href, r] : cache.resources)
    {
        // Only the ones that may have one are read whole
        if (!r.vcard || r.vcard->find("PHOTO") == std::string::npos)
            continue;

        for (const VCard &card : VCard::Parse(*r.vcard))
            if (const std::string url { Contact::Read(card).photo.url }; !url.empty())
                out.push_back(url);
    }

    return out;
}

/* ------------------------------------------ Syncing ------------------------------------------ */

fs::path SyncingDir() noexcept
{
    const char *runtime { getenv("XDG_RUNTIME_DIR") };
    return runtime && runtime[0] == '/' ? fs::path(runtime) / "cz-contacts" : fs::path();
}

void SetSyncing(const std::string &account, bool syncing) noexcept
{
    const fs::path dir { SyncingDir() };
    std::error_code ec;

    if (dir.empty())
        return;

    if (syncing)
        WriteFile(dir / (account + ".syncing"), "pid=" + std::to_string(getpid()) + "\n");
    else
        fs::remove(dir / (account + ".syncing"), ec);
}

std::vector<std::string> Syncing() noexcept
{
    std::vector<std::string> out;
    std::error_code ec;
    const fs::path dir { SyncingDir() };

    if (dir.empty())
        return out;

    for (fs::directory_iterator it { dir, ec }, end; !ec && it != end; it.increment(ec))
        if (it->path().extension() == ".syncing")
            ReadSections(it->path(), [](const std::string &){}, [&](const std::string &key, const std::string &value){
                const pid_t pid { pid_t(strtol(value.c_str(), nullptr, 10)) };

                if (key == "pid" && pid > 0 && (kill(pid, 0) == 0 || errno == EPERM))
                    out.push_back(it->path().stem().string());
            });

    std::sort(out.begin(), out.end());
    return out;
}

/* ------------------------------------------- Outbox ------------------------------------------- */

std::vector<RemoteChange> ReadOutbox(const std::string &account) noexcept
{
    std::vector<RemoteChange> out;

    ReadSections(AccountsDir() / (account + ".outbox"), [&](const std::string &){
        out.emplace_back();
    }, [&](const std::string &key, const std::string &value){
        if (out.empty())
            return;

        RemoteChange &c { out.back() };

        if (key == "id")          c.id = value;
        else if (key == "href")   c.href = value;
        else if (key == "book")   c.book = value;
        else if (key == "etag")   c.etag = value;
        else if (key == "remove") c.remove = value == "1";
        else if (key == "vcard")  c.vcard = value;
    });

    std::erase_if(out, [](const RemoteChange &c){ return c.id.empty() || c.href.empty(); });
    return out;
}

bool EditOutbox(const std::string &account, const std::function<void(std::vector<RemoteChange>&)> &edit) noexcept
{
    std::error_code ec;
    fs::create_directories(AccountsDir(), ec);

    const int lock { open((AccountsDir() / (account + ".lock")).c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600) };

    if (lock < 0)
        return false;

    flock(lock, LOCK_EX);

    std::vector<RemoteChange> changes { ReadOutbox(account) };
    edit(changes);

    const fs::path path { AccountsDir() / (account + ".outbox") };
    bool done { true };

    if (changes.empty())
        fs::remove(path, ec);
    else
    {
        std::string out { "# Cuarzo Contacts: changes to be sent to the account's server\n" };

        for (const RemoteChange &c : changes)
            out += "\n[change]\nid=" + EscapeLine(c.id) + "\nhref=" + EscapeLine(c.href) + "\nbook=" + EscapeLine(c.book) + "\netag=" + EscapeLine(c.etag) + "\n" +
                   (c.remove ? std::string("remove=1\n") : "vcard=" + EscapeLine(c.vcard) + "\n");

        done = WriteFile(path, out);
    }

    close(lock); // Unlocks it
    return done;
}

bool QueueChanges(const std::string &account, std::vector<RemoteChange> added) noexcept
{
    return EditOutbox(account, [&added](std::vector<RemoteChange> &changes){
        for (RemoteChange &change : added)
        {
            for (const RemoteChange &c : changes)
                if (c.href == change.href)
                    change.etag = c.etag; // Over the version the earlier one changed

            std::erase_if(changes, [&change](const RemoteChange &c){ return c.href == change.href; });
            changes.push_back(std::move(change));
        }
    });
}

bool QueueChanged(const Store &store, const std::map<std::string, std::optional<Resource>> &changed) noexcept
{
    std::map<std::string, std::vector<RemoteChange>> changes; // By account

    for (const auto &[id, was] : changed)
    {
        const auto it { store.resources.find(id) };
        const Resource *now { it == store.resources.end() ? nullptr : &it->second };

        if (const Resource *r { now ? now : was ? &*was : nullptr }; r && !r->account.empty())
            changes[r->account].push_back({ NewUid(), id, r->book, was ? was->etag : std::string(), now && now->vcard ? *now->vcard : std::string(), !now });
    }

    bool ok { true };

    for (auto &[account, list] : changes)
        ok = QueueChanges(account, std::move(list)) && ok;

    return ok;
}

/* -------------------------------------------- Store -------------------------------------------- */

void LoadRemote(Store &store) noexcept
{
    std::map<std::string, RemoteCache::Item> now;
    store.books.clear();

    for (const std::string &account : RemoteCache::Accounts())
    {
        RemoteCache cache;

        if (!cache.load(account))
            continue;

        for (const RemoteChange &c : ReadOutbox(account))
        {
            if (c.remove)
            {
                cache.resources.erase(c.href);
                continue;
            }

            RemoteCache::Item &item { cache.resources[c.href] };
            item.account = account;
            item.book = c.book;
            item.vcard = std::make_shared<const std::string>(c.vcard);
        }

        for (const RemoteCache::Entry &e : cache.books)
            store.books.push_back(e);

        for (auto &[href, item] : cache.resources)
            if (cache.book(item.book))
                now[href] = std::move(item);
    }

    // Gone
    std::set<std::string> gone;

    for (const auto &[id, r] : store.resources)
        if (!r.account.empty() && !now.contains(id))
            gone.insert(id);

    std::erase_if(store.contacts, [&gone](const Contact &c){ return gone.contains(c.id); });
    std::erase_if(store.lists, [&gone](const List &l){ return gone.contains(l.id); });
    std::erase_if(store.resources, [&gone](const auto &r){ return gone.contains(r.first); });

    // Only what changed is read again
    for (auto &[href, item] : now)
    {
        if (const auto it { store.resources.find(href) }; it != store.resources.end() && it->second.sameText(item))
        {
            it->second.etag = item.etag;
            it->second.book = item.book;
        }
        else
            store.set(href, std::move(static_cast<Resource&>(item)));
    }

    // Photos read by the task
    for (Contact &c : store.contacts)
        if (!c.photo && !c.photo.url.empty() && !c.account.empty())
        {
            std::error_code ec;

            if (const fs::path path { PhotoPath(c.account, c.photo.url) }; fs::exists(path, ec))
                if (std::string data { ReadFile(path) }; !data.empty())
                    c.photo.data = std::make_shared<const std::string>(std::move(data));
        }
}

}
