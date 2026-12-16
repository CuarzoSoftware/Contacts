#ifndef CT_APP_H
#define CT_APP_H

#include <Model/Store.h>
#include <CZ/Core/CZSignal.h>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace CZ { class RImage; }
namespace CZ::HNClientAPI { class HNClient; }

namespace CT
{

class ContactsWindow;

/// The app: its contacts (saved on each change, with undo), and its window.
namespace App
{
    /// The contacts and lists.
    Store &Data() noexcept;

    /// Reads them, and follows the Internet accounts' ones.
    void Load() noexcept;

    /// Frees the window and what follows the files, before the app (MApp) is.
    void Unload() noexcept;

    /* Internet accounts */

    /// Asks the user to let Contacts use them, if there's any with Contacts on (once: see SVAccounts).
    void AskForAccounts() noexcept;

    /// Where contacts can be: each account with them (its id and name, as System Settings shows it), and this computer (an empty id).
    std::vector<std::pair<std::string, std::string>> Places() noexcept;
    std::string PlaceName(const std::string &account) noexcept;

    /// Where new cards go, if nothing else says it.
    std::string DefaultPlace() noexcept;

    /// The account is being synced (by the task).
    bool Syncing(const std::string &account) noexcept;
    CZ::CZSignal<> &OnSyncingChanged() noexcept;

    /// Something didn't get to an account's server (its name): told to the user.
    CZ::CZSignal<const std::string &, const std::string &> &OnProblem() noexcept;
    void CheckProblems() noexcept;

    /// Asks for them to be synced now (by the task, in cz-taskd).
    void Refresh() noexcept;

    /* Changes */

    /**
     * @brief Changes the contacts: @p change runs on the data, then it's saved and the views
     *        follow (OnChanged()). Undoable as @p name ("Undo Delete Card"). Changes of the Internet
     *        accounts' cards are left to be sent to their servers (see Model/Remote.h).
     */
    void Edit(const std::string &name, const std::function<void(Store &store)> &change) noexcept;

    /// A change of the settings: saved, not undoable.
    void EditSettings(const std::function<void(Settings &settings)> &change) noexcept;

    bool CanUndo() noexcept;
    bool CanRedo() noexcept;
    std::string UndoName() noexcept;
    std::string RedoName() noexcept;
    void Undo() noexcept;
    void Redo() noexcept;

    /// The data changed (edited, undone, synced): views show it again.
    CZ::CZSignal<> &OnChanged() noexcept;

    /* Others */

    /// The card of @p id whole, to be put elsewhere (with its photo, not where it is).
    VCard Card(const std::string &id) noexcept;

    /// The text of these cards (without lists), e.g. to export them.
    std::string VCards(const std::vector<std::string> &ids) noexcept;

    /// The photo of a contact, to be shown (nullptr: none).
    std::shared_ptr<CZ::RImage> PhotoImage(const Contact &c) noexcept;

    /// The picture in @p path as a contact's photo: a square not too big. Empty if it isn't one.
    std::string MakePhoto(const std::filesystem::path &path) noexcept;

    /// Some app opens @p scheme ("mailto", "tel", "sms").
    bool CanOpen(const std::string &scheme) noexcept;
    void Open(const std::string &uri) noexcept;
    void Copy(const std::string &text) noexcept;

    /// The window (made on first use).
    ContactsWindow &Window() noexcept;

    /// The menu bar's connection (Heaven), nullptr: no menu bar.
    std::shared_ptr<CZ::HNClientAPI::HNClient> Heaven() noexcept;

    /// Shows what the app is (the bar's "About" item).
    void About(const std::string &activationToken = {}) noexcept;

    /// Owns `org.cuarzo.Contacts` on the session bus, so launching it again shows this one (see main()).
    void InitBus() noexcept;

    /// Asks the instance already running to come forward and import @p files. False: none runs.
    bool ShowInRunning(const std::vector<std::string> &files) noexcept;
}

}

#endif // CT_APP_H
