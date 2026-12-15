#ifndef CT_CONTACTSWINDOW_H
#define CT_CONTACTSWINDOW_H

#include <App/CardView.h>
#include <App/CardWindow.h>
#include <App/ContactList.h>
#include <CZ/AK/Effects/AKEdgeShadow.h>
#include <CZ/AK/Nodes/AKActivityIndicator.h>
#include <CZ/AK/Nodes/AKResizeHandle.h>
#include <CZ/AK/Nodes/AKSearchField.h>
#include <CZ/AK/Nodes/AKSidebarList.h>
#include <CZ/AK/Nodes/AKWindowButtonGroup.h>
#include <CZ/Marco/MFileChooser.h>
#include <CZ/Marco/Nodes/MSidebar.h>
#include <CZ/Marco/Roles/MDialog.h>
#include <CZ/Marco/Roles/MMenu.h>
#include <CZ/Marco/Roles/MToplevel.h>
#include <CZ/Core/CZTimer.h>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace CZ::HNClientAPI { class HNTopbar; class HNObject; class HNAction; class HNToggle; }

namespace CT
{

/**
 * @brief Contacts' window, like macOS Ventura's: the lists (by account), the contacts of the one
 *        selected, and the card of the contact selected.
 *
 * Its commands are in the menu bar (Heaven) with Contacts' shortcuts (⌘ as ⌃).
 */
class ContactsWindow final : public CZ::MToplevel
{
public:
    ContactsWindow() noexcept;
    ~ContactsWindow() noexcept;

    /// Brought forward (another launch): asks to import @p files if there are.
    void present(const std::vector<std::filesystem::path> &files) noexcept;

    /// Runs a command by its id (menus, shortcuts; tests: CONTACTS_COMMANDS).
    void command(const std::string &id) noexcept;

protected:
    void keyboardKeyEvent(const CZ::CZKeyboardKeyEvent &e) override;
    void pointerButtonEvent(const CZ::CZPointerButtonEvent &e) override;

private:
    struct Command
    {
        std::string title, shortcut;
        uint32_t key { 0 };
        bool ctrl {}, shift {}, alt {};
        std::function<void()> run;
        std::function<bool()> enabled;
        std::function<bool()> checked;
    };

    /// What's selected in the sidebar: everything, what's in an account, a list or a smart one.
    struct Place
    {
        enum Type { All, Account, List, Smart } type { All };
        std::string id;

        std::string key() const noexcept { return std::to_string(int(type)) + id; }
        static Place From(const std::string &key) noexcept { return { Type(key.empty() ? 0 : key[0] - '0'), key.empty() ? "" : key.substr(1) }; }
        bool operator==(const Place &) const noexcept = default;
    };

    /* What's shown */

    void buildLayout() noexcept;
    void reload() noexcept;
    void reloadSidebar() noexcept;
    void reloadList() noexcept;
    void updateCard() noexcept;
    void go(const Place &place) noexcept;
    void show(const std::vector<std::string> &ids) noexcept;        // Selects them, wherever they are
    void setSidebarShown(bool shown) noexcept;
    std::vector<const Contact*> contactsOf(const Place &place) const noexcept;
    std::string accountOf(const Place &place) const noexcept;       // Where a new card or list goes
    std::vector<std::string> editableSelection() const noexcept;

    /* Commands */

    void addCommands() noexcept;
    void add(const std::string &id, const std::string &title, const std::string &shortcut, std::function<void()> run,
             std::function<bool()> enabled = {}, std::function<bool()> checked = {}) noexcept;
    void buildMenuBar() noexcept;
    void updateMenuBar() noexcept;
    bool shortcut(const CZ::CZKeyboardKeyEvent &e) noexcept;

    void newCard() noexcept;
    void newList(const std::vector<std::string> &contacts) noexcept;
    void editSmartList(const SmartList &list) noexcept;
    void renameList(const std::string &key) noexcept;
    void finishRename(bool keep) noexcept;
    void deleteList(const std::string &key) noexcept;
    void deleteContacts() noexcept;
    void removeContacts(const std::vector<std::string> &ids) noexcept;
    void dropOn(const std::string &key, const std::vector<std::string> &ids) noexcept;
    void bring(const std::vector<std::string> &ids, const std::string &account, const std::string &list, bool move) noexcept;
    void mergeContacts(const std::vector<std::vector<std::string>> &groups, const std::string &name) noexcept;
    void findDuplicates() noexcept;
    void openSeparately(const std::string &id) noexcept;
    void importFiles(const std::vector<std::filesystem::path> &files) noexcept;
    void importText(const std::string &text) noexcept;
    void exportCards(const std::vector<std::string> &ids) noexcept;
    void openSettings() noexcept;

    /* Surfaces */

    void showListMenu(const std::string &key, const CZ::CZPointerButtonEvent &e) noexcept;
    void showContactMenu(const std::string &id, const CZ::CZPointerButtonEvent &e) noexcept;
    void showShareMenu(CZ::MToplevel &parent, const std::string &id, const CZ::CZPointerButtonEvent &e) noexcept;
    void popUp(CZ::MToplevel &parent, SkPoint pos, const CZ::CZInputEvent &press) noexcept;
    void ask(const std::string &title, const std::string &message, const std::vector<std::string> &buttons,
             std::function<void(size_t button)> then) noexcept;
    void dialog(std::unique_ptr<CZ::MDialog> dialog) noexcept;
    void tell(const std::string &title, const std::string &message) noexcept;
    void later(std::function<void()> fn) noexcept;

    Place m_place;
    std::string m_sidebarWas;       // What it was made from
    std::string m_renaming;         // The key of a list
    bool m_sidebarShown { true }, m_finishing { false };
    bool m_reloading { false };     // The sidebar's selection isn't the user's
    std::string m_typed;            // To find a contact by its name
    CZ::UInt64 m_typedMs { 0 };
    std::string m_dropKey;          // The sidebar's row under what's dragged

    /* Layout */

    CZ::MSidebar sidebar { this };
    CZ::AKSidebarList m_lists { &sidebar.content };
    CZ::AKTextInput m_rename { "Name", &sidebar.content }; // Over a list's row, while renaming it
    std::map<std::string, std::unique_ptr<CZ::AKActivityIndicator>> m_spinners; // By account

    CZ::AKSolidColor m_main { 0xFFFFFFFF, this };
    CZ::AKEdgeShadow m_sidebarShadow { CZ::CZEdgeLeft, &m_main };
    CZ::AKContainer m_column { YGFlexDirectionColumn, false, &m_main };
    CZ::AKContainer m_header { YGFlexDirectionRow, false, &m_column };
    CZ::AKContainer m_buttonsBox { YGFlexDirectionRow, false, &m_header }; // With the sidebar hidden
    CZ::AKWindowButtonGroup m_buttons { &m_buttonsBox };
    CZ::AKSearchField m_search { "Search", &m_column };
    ContactList m_list { &m_column };
    CZ::AKSolidColor m_line { 0, &m_main };
    CardView m_card { &m_main };
    CZ::AKResizeHandle m_columnHandle { m_column, &m_card }; // Beside the list, not over its scroll bar

    CZ::AKRoundSolidColor m_drag { 0, CZ::CZBorderRadius::Make(9), this }; // What's dragged, beside the pointer
    CZ::AKText m_dragText { "", &m_drag };

    /* Commands and menus */

    std::map<std::string, Command> m_commands;
    std::vector<std::string> m_commandOrder;
    std::shared_ptr<CZ::HNClientAPI::HNTopbar> m_topbar;
    std::vector<std::shared_ptr<CZ::HNClientAPI::HNObject>> m_menuObjects;
    std::vector<std::pair<std::string, std::shared_ptr<CZ::HNClientAPI::HNAction>>> m_menuActions;
    std::vector<std::pair<std::string, std::shared_ptr<CZ::HNClientAPI::HNToggle>>> m_menuToggles;

    CZ::MMenu m_menu;
    CZ::MFileChooser m_chooser;
    std::unique_ptr<CZ::MDialog> m_dialog;
    std::map<std::string, std::unique_ptr<CardWindow>> m_windows; // By Contact::id

    CZ::CZTimer m_laterTimer;
    std::vector<std::function<void()>> m_later;
};

}

#endif // CT_CONTACTSWINDOW_H
