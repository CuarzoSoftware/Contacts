#include <Task/Syncer.h>
#include <Model/Remote.h>
#include <CZ/Services/SVCardDAV.h>
#include <algorithm>
#include <set>

using namespace CZ;
using namespace CT;

using Result = SVAccountSync::Result;

/* ---------------------------------------- In the worker ---------------------------------------- */

static bool Contains(const std::vector<std::string> &list, const std::string &value) noexcept
{
    return std::find(list.begin(), list.end(), value) != list.end();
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
static bool Send(const std::string &account, SVCardDAV &dav, RemoteCache &cache, Result &result) noexcept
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

            if (change.remove && (r.ok() || r.gone()))
                cache.resources.erase(it);
            else if (r.ok())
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
            else if (r.temporary())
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
            return result.fail("Can't write the contacts' files");

        EditOutbox(account, [&change](std::vector<RemoteChange> &changes){
            // Changed again meanwhile: that one has another id
            std::erase_if(changes, [&change](const RemoteChange &c){ return c.id == change.id; });
        });
    }

    return true;
}

/// Reads what changed in the server.
static bool Receive(const std::string &account, SVCardDAV &dav, RemoteCache &cache, Result &result) noexcept
{
    SVDAV::Response failed;
    const std::vector<SVCardDAVAddressBook> books { dav.addressBooks(cache.home, failed) };

    if (failed.status || !failed.error.empty())
    {
        // Moved: found again the next time
        if (failed.gone())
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
        return result.fail("Can't write the contacts' files");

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
            return result.fail("Can't write the contacts' files");

        if (removed || read)
            result.log.push_back(entry.name + ": " + std::to_string(read) + " cards read, " + std::to_string(removed) + " removed");

        if (!all)
            return result.fail(failed, entry.name);
    }

    return true;
}

/// Reads the photos of cards that only tell where they are.
static void ReceivePhotos(const std::string &account, SVCardDAV &dav, const RemoteCache &cache, const std::atomic<bool> &quit, Result &result) noexcept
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

        if (r.ok() && !r.body.empty() && WriteFile(path, r.body))
            read++;
        else if (r.gone())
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

/// Syncs @p account (in a worker thread).
static void Sync(const SVAccount &account, const std::string &password, const std::atomic<bool> &cancel, Result &result) noexcept
{
    const std::string &id { account.id };
    SVCardDAV dav { account.username, password };
    dav.setCancelFlag(&cancel);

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

        if (cache.home.empty() && !cancel)
        {
            if (failed.status || !failed.error.empty())
                result.fail(failed);
            else
            {
                result.error = "Its server has no contacts";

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
        result.ok = Send(id, dav, cache, result) && Receive(id, dav, cache, result);

        if (result.ok)
            ReceivePhotos(id, dav, cache, cancel, result);
    }

    SetSyncing(id, false);
}

/* -------------------------------------- In the main thread -------------------------------------- */

static SVAccountSync::Client Client(TDTask &task) noexcept
{
    // Before anything looks for them
    std::error_code ec;
    std::filesystem::create_directories(AccountsDir(), ec);

    return {
        .appId = Syncer::AppId,
        .content = "Contacts",
        .service = SVAccount::Contacts,
        .stored = []{ return RemoteCache::Accounts(); },
        .remove = [](const std::string &id){ RemoteCache::Remove(id); },
        .pending = [](const std::string &id){ return !ReadOutbox(id).empty(); },
        .idle = [](const std::string &id){ SetSyncing(id, false); },
        .sync = Sync,
        .log = [&task](CZLogLevel level, const std::string &text){ task.log()(level, "{}", text); }
    };
}

Syncer::Syncer(TDTask &task) noexcept :
    m_sync(Client(task)), m_monitor(AccountsDir(), [this](TDFileMonitor*){ filesChanged(); })
{}

void Syncer::filesChanged() noexcept
{
    // Contacts asks for it, or it changed something
    std::error_code ec;
    m_sync.filesChanged(std::filesystem::remove(SyncRequestPath(), ec));
}
