#include <Task/Syncer.h>
#include <Model/Remote.h>
#include <CZ/Services/SVCardDAV.h>
#include <algorithm>
#include <set>

using namespace CZ;
using namespace CT;

static constexpr UInt32 PeriodMs { 5 * 60 * 1000 };
static constexpr UInt32 RetryMs { 60 * 1000 }; // With changes to send

struct Syncer::Result
{
    bool ok { false };
    bool unauthorized { false };
    std::string error;
    std::vector<std::string> log; // Things to tell

    /// @p r isn't what was expected. Returns false.
    bool fail(const SVDAV::Response &r, const std::string &where = "") noexcept
    {
        unauthorized = r.status == 401;
        error = (where.empty() ? "" : where + ": ") + (r.error.empty() ? "The server answered " + std::to_string(r.status) : r.error);
        return false;
    }
};

/* ---------------------------------------- In the worker ---------------------------------------- */

static bool Contains(const std::vector<std::string> &list, const std::string &value) noexcept
{
    return std::find(list.begin(), list.end(), value) != list.end();
}

/// Something that may work later (else the server refused it for good).
static bool Temporary(const SVDAV::Response &r) noexcept
{
    return r.status == 0 || r.status == 401 || r.status == 407 || r.status == 408 || r.status == 429 || r.status >= 500;
}

static bool Done(const SVDAV::Response &r) noexcept
{
    return r.status >= 200 && r.status < 300;
}

/// Has the address book @p url read again.
static void Forget(RemoteCache &cache, const std::string &url) noexcept
{
    for (auto &entry : cache.books)
        if (entry.url == url)
            entry.ctag.clear();
}

/// The name of the card @p vcard, for the user.
static std::string NameIn(const std::string &vcard) noexcept
{
    const auto cards { VCard::Parse(vcard) };

    if (cards.empty())
        return "a card";

    return "“" + (List::Is(cards.front()) ? List::Read(cards.front()).name : FullName(Contact::Read(cards.front()))) + "”";
}

/// Sends the changes made here. False: the server can't be used now.
static bool Send(const std::string &account, SVCardDAV &dav, RemoteCache &cache, Syncer::Result &result) noexcept
{
    for (const RemoteChange &change : ReadOutbox(account))
    {
        const auto it { cache.resources.find(change.href) };
        const bool exists { it != cache.resources.end() };

        // Over the version it's known to have here, or one only changes sent from here replaced
        const bool current { exists ? it->second.etag == change.etag || Contains(it->second.replaced, change.etag) : change.etag.empty() };
        std::string dropped;
        bool refused { false };

        if (change.remove && !exists)
        {
            // Never sent, or already gone
        }
        else if (!current)
            dropped = "it changed in the server too";
        else
        {
            const auto r { change.remove ? dav.deleteCard(change.href, it->second.etag)
                                         : dav.putCard(change.href, change.vcard, exists ? it->second.etag : "") };

            if (change.remove && (Done(r) || r.status == 404 || r.status == 410))
                cache.resources.erase(it);
            else if (Done(r))
            {
                RemoteCache::Item &item { cache.resources[change.href] };

                for (const std::string &etag : { change.etag, item.etag })
                    if (!Contains(item.replaced, etag))
                        item.replaced.push_back(etag);

                item.account = account;
                item.book = change.book;
                item.vcard = std::make_shared<const std::string>(change.vcard);
                item.etag = r.etag;

                // Servers that change what they're given don't tell its ETag
                if (item.etag.empty())
                {
                    SVDAV::Response failed;

                    for (auto &card : dav.fetchCards(change.book, { change.href }, failed))
                        if (card.href == change.href)
                        {
                            item.etag = card.etag;
                            item.vcard = std::make_shared<const std::string>(std::move(card.data));
                        }

                    if (item.etag.empty())
                        Forget(cache, change.book);
                }
            }
            else if (Temporary(r))
                return result.fail(r);
            else if (r.status == 412)
                dropped = "it changed in the server too";
            else
            {
                dropped = "the server answered " + std::to_string(r.status);
                refused = true;
            }
        }

        if (!dropped.empty())
        {
            result.log.push_back("A change of " + change.href + " was dropped: " + dropped);
            const std::string name { NameIn(exists && it->second.vcard ? *it->second.vcard : change.vcard) };
            SetProblem(account, refused ? "The server didn't let " + name + " be changed."
                                        : "The change of " + name + " wasn't kept: it was changed in another device too.");

            // As the server has it
            if (exists)
                it->second.etag.clear();

            Forget(cache, change.book);
        }

        // Kept in the cache first: in between, what Contacts shows is the same
        if (!cache.save(account))
        {
            result.error = "Can't write the contacts' files";
            return false;
        }

        EditOutbox(account, [&change](std::vector<RemoteChange> &changes){
            // Changed again meanwhile: that one has another id
            std::erase_if(changes, [&change](const RemoteChange &c){ return c.id == change.id; });
        });
    }

    return true;
}

/// Reads what changed in the server.
static bool Receive(const std::string &account, SVCardDAV &dav, RemoteCache &cache, Syncer::Result &result) noexcept
{
    SVDAV::Response failed;
    const std::vector<SVCardDAVAddressBook> books { dav.addressBooks(cache.home, failed) };

    if (failed.status || !failed.error.empty())
    {
        // Moved: found again the next time
        if (failed.status == 404 || failed.status == 410)
        {
            cache.home.clear();
            cache.save(account);
        }

        return result.fail(failed);
    }

    std::vector<RemoteCache::Entry> entries;
    std::vector<std::string> tags;

    for (const SVCardDAVAddressBook &b : books)
    {
        RemoteCache::Entry entry;
        entry.account = account;
        entry.url = b.url.ends_with('/') ? b.url : b.url + "/";
        entry.name = b.name;
        entry.readOnly = b.readOnly;

        if (const auto *old { cache.book(entry.url) })
            entry.ctag = old->ctag;

        entries.push_back(std::move(entry));
        tags.push_back(b.ctag);
    }

    const bool same { std::equal(entries.begin(), entries.end(), cache.books.begin(), cache.books.end(), [](const auto &a, const auto &b){
        return a.url == b.url && a.name == b.name && a.readOnly == b.readOnly; }) };

    cache.books = std::move(entries);
    const bool gone { std::erase_if(cache.resources, [&cache](const auto &r){ return !cache.book(r.second.book); }) > 0 };

    if ((!same || gone) && !cache.save(account))
    {
        result.error = "Can't write the contacts' files";
        return false;
    }

    // Their cards, of the ones where something changed
    for (size_t i = 0; i < cache.books.size(); i++)
    {
        RemoteCache::Entry &entry { cache.books[i] };

        if (!tags[i].empty() && entry.ctag == tags[i])
            continue;

        const std::vector<SVDAVResource> there { dav.cardTags(entry.url, failed) };

        if (failed.status || !failed.error.empty())
            return result.fail(failed, entry.name);

        std::set<std::string> hrefs;
        std::vector<std::string> wanted;

        for (const SVDAVResource &r : there)
        {
            hrefs.insert(r.href);
            const auto it { cache.resources.find(r.href) };

            if (it == cache.resources.end() || it->second.etag != r.etag)
                wanted.push_back(r.href);
        }

        const size_t removed { std::erase_if(cache.resources, [&](const auto &r){ return r.second.book == entry.url && !hrefs.contains(r.first); }) };
        size_t read { 0 };

        for (SVDAVResource &r : dav.fetchCards(entry.url, wanted, failed))
        {
            cache.resources[r.href] = { { account, entry.url, std::move(r.etag), std::make_shared<const std::string>(std::move(r.data)) }, {} };
            read++;
        }

        // What came is kept, the rest is asked for again
        const bool all { !failed.status && failed.error.empty() };

        if (all)
            entry.ctag = tags[i];

        if ((removed || read || !tags[i].empty()) && !cache.save(account))
        {
            result.error = "Can't write the contacts' files";
            return false;
        }

        if (removed || read)
            result.log.push_back(entry.name + ": " + std::to_string(read) + " cards read, " + std::to_string(removed) + " removed");

        if (!all)
            return result.fail(failed, entry.name);
    }

    return true;
}

/// Reads the photos of cards that only tell where they are.
static void ReceivePhotos(const std::string &account, SVCardDAV &dav, const RemoteCache &cache, const std::atomic<bool> &quit, Syncer::Result &result) noexcept
{
    std::error_code ec;
    std::set<std::string> kept;
    size_t read { 0 };

    for (const std::string &url : PhotoUrls(cache))
    {
        const auto path { PhotoPath(account, url) };
        kept.insert(path.filename().string());

        if (quit || std::filesystem::exists(path, ec))
            continue;

        const auto r { dav.photo(url, cache.home) };

        if (Done(r) && !r.body.empty() && WriteFile(path, r.body))
            read++;
        else if (r.status == 404 || r.status == 410)
            WriteFile(path, ""); // Not asked for again
    }

    // Of cards gone, or with another one
    for (std::filesystem::directory_iterator it { AccountsDir() / (account + ".photos"), ec }, end; !ec && it != end; it.increment(ec))
        if (!kept.contains(it->path().filename().string()))
        {
            std::error_code ignored;
            std::filesystem::remove(it->path(), ignored);
        }

    if (read)
    {
        result.log.push_back(std::to_string(read) + " photos read");
        cache.save(account); // So Contacts shows them
    }
}

/* -------------------------------------- In the main thread -------------------------------------- */

Syncer::Syncer(TDTask &task) noexcept : m_task(task), m_worker(std::make_unique<CZBusWorker>(CZBusWorker::User))
{
    std::error_code ec;
    std::filesystem::create_directories(AccountsDir(), ec);

    // Left by one that crashed
    for (const SVAccount &account : m_accounts->accounts())
        SetSyncing(account.id, false);

    m_monitor = std::make_unique<TDFileMonitor>(AccountsDir(), [this](TDFileMonitor*){ filesChanged(); });
    m_timer.setCallback([this](CZTimer*){ sync(false); });

    m_accounts->onChanged.subscribe(this, [this]{
        m_passwords.clear();
        sync(true);
    });

    sync(true);
}

Syncer::~Syncer() noexcept
{
    m_quit = true; // Requests stop
    m_worker.reset();
}

bool Syncer::used(const SVAccount &account) const noexcept
{
    return m_accounts->access(AppId) == SVAccounts::Access::Allowed && account.type == SVAccount::Type::CalDAV && account.uses(SVAccount::Contacts);
}

void Syncer::filesChanged() noexcept
{
    std::error_code ec;

    // Contacts asks for it, or it changed something
    if (std::filesystem::remove(SyncRequestPath(), ec))
        sync(true);
    else
        for (const SVAccount &account : m_accounts->accounts())
            if (!m_busy.contains(account.id) && !ReadOutbox(account.id).empty())
            {
                sync(false);
                break;
            }
}

void Syncer::sync(bool now) noexcept
{
    m_timer.start(PeriodMs);

    if (now)
        m_stopped.clear();

    // Accounts removed, or that Contacts can't use any more
    for (const std::string &id : RemoteCache::Accounts())
        if (const SVAccount *account { m_accounts->find(id) }; (!account || !used(*account)) && !m_busy.contains(id))
        {
            m_task.log()(CZInfo, "Contacts of the account {} removed", id);
            RemoteCache::Remove(id);
        }

    // A copy: an answer given right away may change them
    for (const SVAccount &account : std::vector<SVAccount>(m_accounts->accounts()))
    {
        if (!used(account) || m_stopped.contains(account.id))
            continue;

        if (const auto it { m_busy.find(account.id) }; it != m_busy.end())
        {
            it->second = true;
            continue;
        }

        m_busy[account.id] = false;

        if (const auto it { m_passwords.find(account.id) }; it != m_passwords.end())
        {
            syncAccount(account, it->second);
            continue;
        }

        std::weak_ptr<int> alive { m_alive };
        m_accounts->password(account.id, AppId, [this, alive, id { account.id }](std::optional<std::string> password){
            if (alive.expired())
                return;

            const SVAccount *account { m_accounts->find(id) };

            if (!password || !account)
            {
                m_busy.erase(id);
                m_stopped[id] = true; // Not again until something changes: the keyring may ask each time
                m_task.log()(CZWarning, "The password of the account {} couldn't be read", id);
                return;
            }

            m_passwords[id] = *password;
            syncAccount(*account, *password);
        });
    }
}

void Syncer::syncAccount(const SVAccount &account, const std::string &password) noexcept
{
    m_worker->run([this, account, password](sd_bus*) -> std::function<void()> {
        auto result { std::make_shared<Result>() };
        const std::string &id { account.id };
        SVCardDAV dav { account.username, password };
        dav.setCancelFlag(&m_quit);

        RemoteCache cache;
        cache.load(id);
        SetSyncing(id, true);

        // Where they are (accounts added before contacts were don't tell)
        if (cache.home.empty())
            cache.home = account.addressBookHome;

        if (cache.home.empty())
        {
            SVDAV::Response failed;
            cache.home = dav.findHome(account.server, account.principal, failed);

            if (cache.home.empty() && !m_quit)
            {
                if (failed.status || !failed.error.empty())
                    result->fail(failed);
                else
                {
                    result->error = "Its server has no contacts";

                    // Told once: it's remembered by there being a file
                    if (std::error_code ec; !std::filesystem::exists(AccountsDir() / (id + ".conf"), ec))
                        SetProblem(id, "Its server doesn’t have contacts. You can turn Contacts off for it in System Settings › Internet Accounts.");

                    cache.save(id);
                }
            }
            else
                cache.save(id);
        }

        if (!cache.home.empty())
        {
            result->ok = Send(id, dav, cache, *result) && Receive(id, dav, cache, *result);

            if (result->ok)
                ReceivePhotos(id, dav, cache, m_quit, *result);
        }

        SetSyncing(id, false);
        return [this, id, result]{ done(id, *result); };
    });
}

void Syncer::done(const std::string &id, const Result &result) noexcept
{
    const bool again { m_busy[id] };
    m_busy.erase(id);

    for (const std::string &line : result.log)
        m_task.log()(CZInfo, "{}", line);

    if (result.unauthorized)
    {
        m_task.log()(CZWarning, "The server rejected the password of the account {}", id);
        m_passwords.erase(id);
        m_stopped[id] = true;
        return;
    }

    if (!result.ok)
        m_task.log()(CZWarning, "The account {} couldn't be synced: {}", id, result.error);

    // Removed or turned off meanwhile
    const SVAccount *account { m_accounts->find(id) };

    if (!account || !used(*account) || (again && result.ok))
        sync(false);
    else if (!ReadOutbox(id).empty())
        result.ok ? sync(false) : m_timer.start(RetryMs); // Changed while it was syncing, or not sent
}
