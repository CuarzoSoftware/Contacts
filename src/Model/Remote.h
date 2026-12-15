#ifndef CT_REMOTE_H
#define CT_REMOTE_H

#include <Model/Store.h>

/**
 * The contacts of Internet accounts (CardDAV), kept on this computer so they're there offline.
 *
 * In `accounts/`, each account (SVAccount::id) has:
 *
 * - `<id>.conf`: its cards as the server last had them. Only the task writes it (Task/Syncer.h, in
 *   cz-taskd, so it's up to date even while Contacts isn't running).
 * - `<id>.outbox`: the changes made in Contacts not in the server yet. The app adds them, the task
 *   sends them and takes them out.
 * - `<id>.photos/`: the photos of cards that only have their address (iCloud's).
 *
 * What Contacts shows is the first with the second applied over it (LoadRemote()). A card changed
 * in both places: the server's wins (the change made here is dropped).
 */
namespace CT
{

/// Where they're kept.
std::filesystem::path AccountsDir() noexcept;

/// An account's cards, as its server has them.
struct RemoteCache
{
    struct Entry : Book
    {
        std::string ctag;                   ///< Changes whenever something in it does
    };

    struct Item : Resource
    {
        std::vector<std::string> replaced;  ///< ETags it had before changes sent from here ("": none, it was new)
    };

    std::string home;                       ///< Where its address books are
    std::vector<Entry> books;
    std::map<std::string, Item> resources;  ///< By URL

    bool load(const std::string &account) noexcept;
    bool save(const std::string &account) const noexcept;
    static void Remove(const std::string &account) noexcept;

    /// The accounts with one.
    static std::vector<std::string> Accounts() noexcept;

    const Entry *book(const std::string &url) const noexcept;
};

/// A change made here, to be sent.
struct RemoteChange
{
    std::string id;                         ///< Unique
    std::string href;
    std::string book;                       ///< Book::url
    std::string etag;                       ///< The version it changes, empty: it's new
    std::string vcard;                      ///< What it becomes
    bool remove { false };                  ///< Deletes it
};

/// Something the server refused, to be told once (the app takes it). Empty: nothing.
void SetProblem(const std::string &account, const std::string &text) noexcept;
std::string TakeProblem(const std::string &account) noexcept;

/// The changes of @p account to be sent, oldest first.
std::vector<RemoteChange> ReadOutbox(const std::string &account) noexcept;

/// Changes them: @p edit runs on them while no one else (the app, the task) can.
bool EditOutbox(const std::string &account, const std::function<void(std::vector<RemoteChange> &changes)> &edit) noexcept;

/// Adds @p changes to them (instead of earlier ones of the same cards, if they're still there).
bool QueueChanges(const std::string &account, std::vector<RemoteChange> changes) noexcept;

/// Puts the accounts' cards in @p store (instead of the ones it has).
void LoadRemote(Store &store) noexcept;

/// Adds to be sent what changed in @p store of the cards @p changed (how they were: see Store::write()).
bool QueueChanged(const Store &store, const std::map<std::string, std::optional<Resource>> &changed) noexcept;

/// Where the photo at @p url is kept once read.
std::filesystem::path PhotoPath(const std::string &account, const std::string &url) noexcept;

/// The photos cards of @p cache tell the address of.
std::vector<std::string> PhotoUrls(const RemoteCache &cache) noexcept;

/**
 * The accounts being synced right now, told by the task in a file for each in SyncingDir() (in
 * `$XDG_RUNTIME_DIR`: it doesn't outlive the session). None if the task is gone.
 */
std::filesystem::path SyncingDir() noexcept;
void SetSyncing(const std::string &account, bool syncing) noexcept;
std::vector<std::string> Syncing() noexcept;

/// The file the app touches to ask the task to sync now.
std::filesystem::path SyncRequestPath() noexcept;

}

#endif // CT_REMOTE_H
