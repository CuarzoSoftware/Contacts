#include <App/App.h>
#include <App/ContactsWindow.h>
#include <Model/Remote.h>
#include <CZ/Services/SVAccounts.h>
#include <CZ/AK/AKApp.h>
#include <CZ/Core/CZBusWorker.h>
#include <CZ/Core/CZBus.h>
#include <CZ/Core/CZEventSource.h>
#include <CZ/Core/CZTimer.h>
#include <CZ/Core/Utils/CZProcess.h>
#include <CZ/Marco/MApp.h>
#include <CZ/Marco/Roles/MAboutWindow.h>
#include <CZ/Heaven/Client/HNClient.h>
#include <systemd/sd-bus.h>
#include <algorithm>
#include <cstdio>
#include <deque>
#include <map>
#include <optional>
#include <sys/epoll.h>
#include <sys/inotify.h>
#include <unistd.h>

using namespace CZ;

namespace CT::App
{

static constexpr const char *BusName { "org.cuarzo.Contacts" };
static constexpr const char *BusPath { "/org/cuarzo/Contacts" };
static constexpr const char *AppId { "org.cuarzo.Contacts" };   // For the Internet accounts
static constexpr size_t MaxUndo { 100 };

/// A change that can be undone: the cards it changed, before and after (none: there wasn't one).
struct Step
{
    struct Card { std::optional<Resource> before, after; };

    std::string name;
    std::map<std::string, Card> cards;
    std::vector<SmartList> smartBefore, smartAfter;
};

static Store s_store;
static std::deque<Step> s_undo, s_redo;
static std::unique_ptr<ContactsWindow> s_window;
static std::unique_ptr<MAboutWindow> s_about;
static std::shared_ptr<CZBus> s_bus;
static sd_bus_slot *s_object { nullptr };
static std::shared_ptr<SVAccounts> s_accounts;
static std::shared_ptr<CZEventSource> s_watch;
static std::unique_ptr<CZTimer> s_reload, s_syncingCheck;
static std::unique_ptr<CZBusWorker> s_worker;
static std::vector<std::string> s_syncing;
static std::map<std::string, bool> s_handlers; // Schemes some app opens

Store &Data() noexcept
{
    return s_store;
}

CZSignal<> &OnChanged() noexcept
{
    static CZSignal<> signal;
    return signal;
}

CZSignal<> &OnSyncingChanged() noexcept
{
    static CZSignal<> signal;
    return signal;
}

CZSignal<const std::string &, const std::string &> &OnProblem() noexcept
{
    static CZSignal<const std::string &, const std::string &> signal;
    return signal;
}

/* -------------------------------------- Internet accounts -------------------------------------- */

static void ReadSyncing() noexcept
{
    auto now { CT::Syncing() };

    // In case the task is gone without telling
    if (!now.empty())
        s_syncingCheck->start(5000);

    if (now == s_syncing)
        return;

    s_syncing = std::move(now);
    OnSyncingChanged().notify();
}

/// The Internet accounts' cards changed (the task wrote them): reads them again.
static void WatchRemote() noexcept
{
    std::error_code ec;
    std::filesystem::create_directories(AccountsDir(), ec);

    s_reload = std::make_unique<CZTimer>([](CZTimer*){
        LoadRemote(s_store);
        OnChanged().notify();
        CheckProblems();
    });

    s_syncingCheck = std::make_unique<CZTimer>([](CZTimer*){ ReadSyncing(); });
    const int fd { inotify_init1(IN_NONBLOCK | IN_CLOEXEC) };

    if (fd < 0)
        return;

    inotify_add_watch(fd, AccountsDir().c_str(), IN_MOVED_TO | IN_DELETE);

    if (const auto dir { SyncingDir() }; !dir.empty())
    {
        std::filesystem::create_directories(dir, ec);
        inotify_add_watch(fd, dir.c_str(), IN_MOVED_TO | IN_DELETE);
    }

    s_watch = CZEventSource::Make(fd, EPOLLIN, CZOwn::Own, [](int fd, UInt32, CZEventSource*){
        alignas(inotify_event) char buffer[4096];
        bool changed { false }, syncing { false };

        for (ssize_t n; (n = read(fd, buffer, sizeof(buffer))) > 0; )
            for (ssize_t i = 0; i < n; )
            {
                const auto *event { reinterpret_cast<const inotify_event*>(buffer + i) };
                const std::string_view name { event->len ? event->name : "" };
                syncing |= name.ends_with(".syncing");
                changed |= name.ends_with(".conf") || name.ends_with(".problem"); // Not the changes to send: those are from here
                i += ssize_t(sizeof(inotify_event) + event->len);
            }

        if (changed)
            s_reload->start(100);

        if (syncing)
            ReadSyncing();
    });

    ReadSyncing();
}

void Load() noexcept
{
    s_store.load();
    s_accounts = SVAccounts::GetOrMake();
    s_accounts->onChanged.subscribe(s_accounts.get(), []{
        AskForAccounts();
        OnChanged().notify(); // Their names
    });

    WatchRemote();
    LoadRemote(s_store);
    Refresh();

    // What its buttons can do
    s_worker = std::make_unique<CZBusWorker>(CZBusWorker::User);
    s_worker->run([](sd_bus*) -> std::function<void()> {
        std::map<std::string, bool> found;

        for (const std::string scheme : { "mailto", "tel", "sms" })
            if (FILE *out { popen(("xdg-mime query default x-scheme-handler/" + scheme + " 2>/dev/null").c_str(), "r") })
            {
                char line[256] {};
                found[scheme] = fgets(line, sizeof(line), out) && line[0] != '\n';
                pclose(out);
            }

        return [found]{
            s_handlers = found;
            OnChanged().notify();
        };
    });
}

void Unload() noexcept
{
    s_about.reset();
    s_window.reset(); // Saves what's being edited
    s_worker.reset();
    s_watch.reset();
    s_reload.reset();
    s_syncingCheck.reset();
    s_accounts.reset();
}

void AskForAccounts() noexcept
{
    static bool asked { false };

    if (asked || !s_accounts || s_accounts->access(AppId) != SVAccounts::Access::Undecided)
        return;

    const auto &accounts { s_accounts->accounts() };

    if (std::none_of(accounts.begin(), accounts.end(), [](const SVAccount &a){ return a.uses(SVAccount::Contacts); }))
        return;

    asked = true;
    s_accounts->requestAccess(AppId, {}); // The task syncs them once allowed
}

std::string PlaceName(const std::string &account) noexcept
{
    if (account.empty())
        return "On This Computer";

    const SVAccount *a { s_accounts ? s_accounts->find(account) : nullptr };
    return !a ? "Internet Account" : a->description.empty() ? a->username : a->description;
}

std::vector<std::pair<std::string, std::string>> Places() noexcept
{
    std::vector<std::pair<std::string, std::string>> out;

    // In the order System Settings has them
    if (s_accounts)
        for (const SVAccount &a : s_accounts->accounts())
            if (std::any_of(s_store.books.begin(), s_store.books.end(), [&a](const Book &b){ return b.account == a.id; }))
                out.emplace_back(a.id, PlaceName(a.id));

    out.emplace_back("", PlaceName(""));
    return out;
}

std::string DefaultPlace() noexcept
{
    const auto &chosen { s_store.settings.account };

    if (chosen && s_store.writable(*chosen))
        return *chosen;

    for (const auto &[id, name] : Places())
        if (s_store.writable(id))
            return id;

    return {};
}

bool Syncing(const std::string &account) noexcept
{
    return std::find(s_syncing.begin(), s_syncing.end(), account) != s_syncing.end();
}

void CheckProblems() noexcept
{
    if (!s_accounts)
        return;

    for (const SVAccount &a : s_accounts->accounts())
        if (const std::string text { TakeProblem(a.id) }; !text.empty())
            OnProblem().notify(PlaceName(a.id), text);
}

void Refresh() noexcept
{
    if (s_accounts && !s_accounts->accounts().empty())
        WriteFile(SyncRequestPath(), "");
}

/* ------------------------------------------- Changes ------------------------------------------- */

/// Saves the cards changed (how they were), here or to be sent.
static void Save(const std::map<std::string, std::optional<Resource>> &changed) noexcept
{
    if (!QueueChanged(s_store, changed))
        fprintf(stderr, "cz-contacts: can't save a change in %s\n", AccountsDir().c_str());

    const bool local { std::any_of(changed.begin(), changed.end(), [](const auto &c){ return c.first.starts_with("local:"); }) };

    if (local && !s_store.saveLocal())
        fprintf(stderr, "cz-contacts: can't save %s\n", (Store::Dir() / "contacts.vcf").c_str());
}

static std::optional<Resource> Now(const std::string &id) noexcept
{
    const auto it { s_store.resources.find(id) };
    return it == s_store.resources.end() ? std::nullopt : std::optional(it->second);
}

void Edit(const std::string &name, const std::function<void(Store&)> &change) noexcept
{
    const Store before { s_store };
    change(s_store);
    const auto changed { s_store.write(before) };
    Save(changed);

    if (!(before.settings == s_store.settings))
        s_store.saveSettings();

    Step step;
    step.name = name;
    step.smartBefore = before.settings.smart;
    step.smartAfter = s_store.settings.smart;

    for (const auto &[id, was] : changed)
        step.cards[id] = { was, Now(id) };

    if (!step.cards.empty() || step.smartBefore != step.smartAfter)
    {
        s_undo.push_back(std::move(step));

        if (s_undo.size() > MaxUndo)
            s_undo.pop_front();

        s_redo.clear();
    }

    OnChanged().notify();
}

void EditSettings(const std::function<void(Settings&)> &change) noexcept
{
    change(s_store.settings);

    if (!s_store.saveSettings())
        fprintf(stderr, "cz-contacts: can't save %s\n", (Store::Dir() / "settings.conf").c_str());

    OnChanged().notify();
}

/// Does @p step again, or (@p back) undoes it.
static void Apply(const Step &step, bool back) noexcept
{
    std::map<std::string, std::optional<Resource>> changed;

    for (const auto &[id, card] : step.cards)
    {
        const auto was { Now(id) };
        std::optional<Resource> target { back ? card.before : card.after };

        // Over the version there is now
        if (target)
            target->etag = was ? was->etag : std::string();

        changed[id] = was;
        s_store.set(id, target.value_or(Resource {}));
    }

    Save(changed);

    if (step.smartBefore != step.smartAfter)
    {
        s_store.settings.smart = back ? step.smartBefore : step.smartAfter;
        s_store.saveSettings();
    }

    LoadRemote(s_store); // Photos kept aside
    OnChanged().notify();
}

bool CanUndo() noexcept { return !s_undo.empty(); }
bool CanRedo() noexcept { return !s_redo.empty(); }
std::string UndoName() noexcept { return s_undo.empty() ? "Undo" : "Undo " + s_undo.back().name; }
std::string RedoName() noexcept { return s_redo.empty() ? "Redo" : "Redo " + s_redo.back().name; }

void Undo() noexcept
{
    if (!CanUndo())
        return;

    s_redo.push_back(std::move(s_undo.back()));
    s_undo.pop_back();
    Apply(s_redo.back(), true);
}

void Redo() noexcept
{
    if (!CanRedo())
        return;

    s_undo.push_back(std::move(s_redo.back()));
    s_redo.pop_back();
    Apply(s_undo.back(), false);
}

/* ------------------------------------------- Others ------------------------------------------- */

VCard Card(const std::string &id) noexcept
{
    const Contact *c { s_store.contact(id) };
    const auto it { s_store.resources.find(id) };
    auto cards { c && it != s_store.resources.end() && it->second.vcard ? VCard::Parse(*it->second.vcard) : std::vector<VCard>() };

    if (cards.empty())
        return {};

    // The photo itself, not where it is: it can't be read by others
    if (!c->photo.url.empty())
    {
        Contact whole { *c };
        whole.photo.url.clear();
        whole.write(cards.front());
    }

    return cards.front();
}

std::string VCards(const std::vector<std::string> &ids) noexcept
{
    std::string out;

    for (const std::string &id : ids)
        if (const VCard card { Card(id) }; !card.properties.empty())
            out += card.text();

    return out;
}

bool CanOpen(const std::string &scheme) noexcept
{
    const auto it { s_handlers.find(scheme) };
    return it != s_handlers.end() && it->second;
}

void Open(const std::string &uri) noexcept
{
    CZProcess::SpawnDetached({ "xdg-open", uri });
}

void Copy(const std::string &text) noexcept
{
    auto app { AKApp::Get() };

    if (!app || !app->clipboard())
        return;

    // The click or the key that asked for it
    const CZInputEvent &button { app->pointer().history().button };
    const CZInputEvent &key { app->keyboard().history().key };
    app->clipboard()->setText(text, key.serial > button.serial ? key : button);
}

ContactsWindow &Window() noexcept
{
    if (!s_window)
    {
        s_window = std::make_unique<ContactsWindow>();
        s_window->onMappedChanged.subscribe(s_window.get(), []{
            // Closed: quits (the accounts are still synced, by cz-taskd)
            if (!s_window->mapped())
                CZTimer::OneShot(0, [](CZTimer*){ MApp::Get()->exit(); });
        });
    }

    return *s_window;
}

void About(const std::string &activationToken) noexcept
{
    if (!s_about)
    {
        s_about = std::make_unique<MAboutWindow>(MAboutWindow::Info {
            .name = "Contacts",
            .version = APP_VERSION,
            .description = "The people you know, with their phones, addresses, emails and birthdays, in lists and in sync with your Internet accounts.",
            .details = {
                { "Developer", "Eduardo Hopperdietzel" },
                { "Contact", "ehopperdietzel@gmail.com", "mailto:ehopperdietzel@gmail.com" },
                { "Source Code", "github.com/CuarzoSoftware/Contacts", "https://github.com/CuarzoSoftware/Contacts" },
                { "Report a Bug", "Issues on GitHub", "https://github.com/CuarzoSoftware/Contacts/issues" },
                { "License", "GNU LGPL 2.1", "https://github.com/CuarzoSoftware/Contacts/blob/main/LICENSE" },
                { "Part of", "Cuarzo Desktop", "https://github.com/CuarzoSoftware/Cuarzo" } },
            .copyright = "Copyright © 2026 Eduardo Hopperdietzel",
            .icon = "contacts" });
    }

    s_about->open(activationToken);
}

std::shared_ptr<HNClientAPI::HNClient> Heaven() noexcept
{
    static std::shared_ptr<HNClientAPI::HNClient> client;
    static bool tried { false };

    if (!tried)
    {
        tried = true;
        client = HNClientAPI::HNClient::GetOrMake();

        if (client)
        {
            client->setName("Contacts");

            // How the bar knows which windows are Contacts'
            auto app { MApp::Get() };
            client->setPrivateHandle(app->privateHandle());
            app->onPrivateHandleChanged.subscribe(app.get(), []{
                if (auto heaven { Heaven() })
                {
                    heaven->setPrivateHandle(MApp::Get()->privateHandle());
                    heaven->commit();
                }
            });

            // The bar's own "About" and "Settings…" items, in the menu with the app's name
            client->onAbout.subscribe(app.get(), []{ About(Heaven()->activationToken()); });
            client->onSettings.subscribe(app.get(), []{
                Window().activate(Heaven()->activationToken());
                Window().command("settings");
            });
            client->onQuit.subscribe(app.get(), []{ MApp::Get()->exit(); });
            client->commit();
        }
    }

    return client;
}

/* ---------------------------------------- Single instance ---------------------------------------- */

static int ShowMethod(sd_bus_message *m, void *, sd_bus_error *)
{
    std::vector<std::filesystem::path> files;
    const char *file { nullptr };

    if (sd_bus_message_enter_container(m, 'a', "s") >= 0)
        while (sd_bus_message_read(m, "s", &file) > 0)
            files.emplace_back(file);

    // From the event loop (not inside the bus callback)
    CZTimer::OneShot(0, [files](CZTimer*){ Window().present(files); });
    return sd_bus_reply_method_return(m, "");
}

static const sd_bus_vtable ContactsVTable[] {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("Show", "as", "", ShowMethod, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_VTABLE_END
};

void InitBus() noexcept
{
    s_bus = CZBus::GetOrMakeUser();

    if (!s_bus)
        return;

    if (sd_bus_add_object_vtable(s_bus->bus(), &s_object, BusPath, BusName, ContactsVTable, nullptr) >= 0)
        sd_bus_request_name(s_bus->bus(), BusName, 0);
}

bool ShowInRunning(const std::vector<std::string> &files) noexcept
{
    sd_bus *bus { nullptr };

    if (sd_bus_open_user(&bus) < 0)
        return false;

    sd_bus_message *call { nullptr };
    sd_bus_error error SD_BUS_ERROR_NULL;
    bool done { sd_bus_message_new_method_call(bus, &call, BusName, BusPath, BusName, "Show") >= 0 &&
                sd_bus_message_set_auto_start(call, false) >= 0 &&
                sd_bus_message_open_container(call, 'a', "s") >= 0 };

    for (const std::string &file : files)
        done = done && sd_bus_message_append(call, "s", file.c_str()) >= 0;

    done = done && sd_bus_message_close_container(call) >= 0 && sd_bus_call(bus, call, 2000000, &error, nullptr) >= 0;

    sd_bus_error_free(&error);
    sd_bus_message_unref(call);
    sd_bus_flush_close_unref(bus);
    return done;
}

}
