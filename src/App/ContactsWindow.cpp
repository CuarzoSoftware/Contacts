#include <App/ContactsWindow.h>
#include <App/App.h>
#include <App/SmartListDialog.h>
#include <CZ/AK/AKApp.h>
#include <CZ/AK/AKClipboard.h>
#include <CZ/AK/AKTheme.h>
#include <CZ/AK/Nodes/AKCoreTextEditor.h>
#include <CZ/AK/Nodes/AKFormRow.h>
#include <CZ/AK/Nodes/AKFormSection.h>
#include <CZ/Heaven/Client/HNAction.h>
#include <CZ/Heaven/Client/HNClient.h>
#include <CZ/Heaven/Client/HNDivider.h>
#include <CZ/Heaven/Client/HNMenu.h>
#include <CZ/Heaven/Client/HNToggle.h>
#include <CZ/Heaven/Client/HNTopbar.h>
#include <CZ/Marco/Nodes/MMenuAction.h>
#include <CZ/Marco/Nodes/MPopUpButton.h>
#include <CZ/Core/CZCore.h>
#include <CZ/Core/CZKeymap.h>
#include <CZ/Core/CZTime.h>
#include <CZ/Core/Events/CZKeyboardKeyEvent.h>
#include <CZ/Core/Events/CZPointerButtonEvent.h>
#include <CZ/Core/Utils/CZProcess.h>
#include <linux/input-event-codes.h>
#include <xkbcommon/xkbcommon-names.h>
#include <xkbcommon/xkbcommon.h>
#include <algorithm>
#include <set>

using namespace CZ;
using namespace CZ::HNClientAPI;

namespace CT
{

static constexpr float HeaderHeight { 36.f };

// Of the three columns. With less room than they have, the list and then the sidebar shrink
static constexpr float SidebarWidth { 190.f }, SidebarMin { 130.f }, SidebarMax { 320.f };
static constexpr float ColumnWidth { 235.f }, ColumnMin { 150.f }, ColumnMax { 420.f };
static constexpr float CardMin { 380.f };
static constexpr const char *AppIcon { "contacts" };

// What a shortcut's last part is ("N", "1", "←"...)
static uint32_t KeyOf(const std::string &key) noexcept
{
    static const uint32_t letters[] { KEY_A, KEY_B, KEY_C, KEY_D, KEY_E, KEY_F, KEY_G, KEY_H, KEY_I, KEY_J, KEY_K, KEY_L, KEY_M,
                                      KEY_N, KEY_O, KEY_P, KEY_Q, KEY_R, KEY_S, KEY_T, KEY_U, KEY_V, KEY_W, KEY_X, KEY_Y, KEY_Z };

    if (key.size() == 1)
    {
        const char c { key[0] };

        if (c >= 'A' && c <= 'Z')
            return letters[c - 'A'];

        if (c >= '1' && c <= '9')
            return KEY_1 + uint32_t(c - '1');

        if (c == '0')
            return KEY_0;
    }

    static const std::pair<const char*, uint32_t> named[] {
        { "⌫", KEY_BACKSPACE }, { "[", KEY_LEFTBRACE }, { "]", KEY_RIGHTBRACE }, { "\\", KEY_BACKSLASH }, { ",", KEY_COMMA }, { "←", KEY_LEFT }, { "→", KEY_RIGHT }, { "↑", KEY_UP }, { "↓", KEY_DOWN }, { "Esc", KEY_ESC } };

    for (const auto &[name, code] : named)
        if (key == name)
            return code;

    return 0;
}

static std::string NameOf(const std::string &id) noexcept
{
    const Contact *c { App::Data().contact(id) };
    return c ? CT::NameOf(*c, App::Data().settings.lastFirst).text() : std::string();
}

/// "“Jane Doe”" or "3 cards"
static std::string These(const std::vector<std::string> &ids) noexcept
{
    return ids.size() == 1 ? "“" + NameOf(ids.front()) + "”" : Count(ids.size(), "card", "cards");
}

/* ------------------------------------------- Window ------------------------------------------- */

ContactsWindow::ContactsWindow() noexcept
{
    setTitle("Contacts");
    setColor(CZAdaptiveColor(0)); // Transparent: the sidebar shows the background blur
    layout().setFlexDirection(YGFlexDirectionRow);
    layout().setWidth(890.f);
    layout().setHeight(520.f);
    setMinSize(SkISize::Make(int(SidebarMin + ColumnMin + CardMin) + 1, 360));
    setKeyboardFocusable(true);

    m_laterTimer.setCallback([this](CZTimer*){
        for (auto &fn : std::exchange(m_later, {}))
            fn();
    });

    buildLayout();

    App::OnChanged().subscribe(this, [this]{ reload(); });
    App::OnSyncingChanged().subscribe(this, [this]{
        for (auto &[account, spinner] : m_spinners)
        {
            const bool syncing { App::Syncing(account) };
            spinner->setVisible(syncing);
            syncing ? spinner->start() : spinner->stop();
        }
    });
    App::OnProblem().subscribe(this, [this](const std::string &account, const std::string &text){
        later([=, this]{ tell("“" + account + "” couldn’t be updated.", text); });
    });

    // The menu bar's: shown while it's the active window
    onStatesChanged.subscribe(this, [this](const auto &){
        if (states().has(CZWinActivated) && m_topbar)
            if (auto heaven { App::Heaven() })
            {
                updateMenuBar();
                heaven->setActiveTopbar(m_topbar.get());
                heaven->commit();
            }
    });

    onMappedChanged.subscribe(this, [this]{
        if (mapped() && !scene().keyboardFocus())
            setKeyboardFocus(true);
    });

    addCommands();
    buildMenuBar();
    reload();

    // The user's own card, else the first one
    if (App::Data().contact(App::Data().settings.me))
        m_list.select({ App::Data().settings.me });
    else
        m_list.move(1, false);

    setKeyboardFocus(true);
}

ContactsWindow::~ContactsWindow() noexcept
{
    m_windows.clear();
    m_dialog.reset();
    m_spinners.clear();

    if (m_card.editing())
        m_card.finish();

    m_card.onFinished = {};
}

void ContactsWindow::buildLayout() noexcept
{
    sidebar.setWidthRange(SidebarMin, SidebarMax);
    sidebar.setWidth(SidebarWidth);
    sidebar.layout().setFlexShrink(1.f);
    sidebar.header.layout().setHeight(HeaderHeight);
    sidebar.header.layout().setPadding(YGEdgeLeft, 12.f);
    sidebar.content.layout().setFlex(1.f);
    m_lists.setKeyboardScrolling(false); // The arrow keys move the contacts' selection
    m_lists.layout().setFlex(1.f);
    m_lists.onSelectionChanged.subscribe(this, [this](AKSidebarItem *item){
        if (item && !m_reloading)
            later([this, key { item->id }]{
                setKeyboardFocus(true);
                go(Place::From(key));
            });
    });

    m_rename.layout().setPositionType(YGPositionTypeAbsolute);
    m_rename.setVisible(false);
    m_rename.onSubmit.subscribe(this, [this](const std::string &){ later([this]{ finishRename(true); }); });
    m_rename.onCancel.subscribe(this, [this]{ later([this]{ finishRename(false); }); });
    m_rename.editor.onEditingFinished.subscribe(this, [this]{ later([this]{ finishRename(true); }); });

    m_main.layout().setFlex(1.f);
    m_main.layout().setMinWidth(ColumnMin + 1.f + CardMin);
    m_main.layout().setHeightPercent(100.f);
    m_main.layout().setFlexDirection(YGFlexDirectionRow);
    m_main.setColor(AKTheme::WindowBackground);
    m_main.enableChildrenClipping(false); // The sidebar's shadow is drawn just outside its left edge
    m_sidebarShadow.enableDiminishOpacityOnInactive(true);

    m_column.layout().setWidth(ColumnWidth);
    m_column.layout().setMinWidth(ColumnMin);
    m_column.layout().setFlexShrink(1.f);
    m_column.layout().setHeightPercent(100.f);
    m_header.layout().setHeight(HeaderHeight);
    m_header.layout().setFlexShrink(0.f);
    m_header.layout().setAlignItems(YGAlignCenter);
    m_header.layout().setPadding(YGEdgeLeft, 12.f);
    m_header.userCaps.add(UCWindowMove);
    m_buttonsBox.setVisible(false);
    m_search.layout().setMargin(YGEdgeHorizontal, 10.f);
    m_search.layout().setMargin(YGEdgeBottom, 8.f);
    m_search.layout().setFlexShrink(0.f);
    m_search.onTextChanged.subscribe(this, [this](const std::string &){
        reloadList();

        if (m_list.selection().empty())
            m_list.move(1, false);
    });

    m_list.layout().setFlex(1.f);
    m_list.onSelectionChanged.subscribe(this, [this]{ later([this]{ updateCard(); }); });
    m_list.onOpen = [this](const std::string &id){ later([this, id]{ openSeparately(id); }); };
    m_list.onContextMenu = [this](const std::string &id, const CZPointerButtonEvent &e){ showContactMenu(id, e); };

    m_line.setColor(AKTheme::Separator);
    m_line.layout().setWidth(1.f);
    m_line.layout().setFlexShrink(0.f);
    m_line.layout().setHeightPercent(100.f);

    m_card.layout().setFlex(1.f);
    m_card.layout().setMinWidth(CardMin);
    m_columnHandle.setRange(ColumnMin, ColumnMax);
    m_columnHandle.onResized.subscribe(this, [this](SkScalar width){ m_column.layout().setWidth(width); });
    m_card.layout().setHeightPercent(100.f);
    m_card.onFinished = [this](const std::string &id){
        // Another one is being shown instead
        if (m_finishing)
            return;

        later([this, id]{
            setKeyboardFocus(true);
            id.empty() ? updateCard() : show({ id });
        });
    };
    m_card.onAdd = [this](const CZPointerButtonEvent &e){
        std::shared_ptr<CZInputEvent> press { std::static_pointer_cast<CZInputEvent>(e.copy()) };
        later([this, press, pos { AKApp::Get()->pointer().pos() }]{
            m_menu.clear();
            m_menu.addAction("New Contact", [this]{ command("new-card"); });
            m_menu.addAction("New List", [this]{ command("new-list"); });
            m_menu.addDivider();
            m_card.fillAddMenu(m_menu);
            popUp(*this, pos, *press);
        });
    };
    m_card.onShare = [this](const CZPointerButtonEvent &e){ showShareMenu(*this, m_card.shown(), e); };

    /* Dragging contacts to a list */

    m_drag.setPassive();
    m_drag.layout().setPositionType(YGPositionTypeAbsolute);
    m_drag.layout().setHeight(18.f);
    m_drag.layout().setPadding(YGEdgeHorizontal, 8.f);
    m_drag.layout().setAlignItems(YGAlignCenter);
    m_drag.setBackgroundColor(AKTheme::ControlAccent);
    m_drag.setVisible(false);
    m_dragText.setFontSize(11.f);
    m_dragText.setTextColor(AKTheme::White);

    m_list.onDrag = [this](SkPoint pos){
        if (!m_drag.visible())
        {
            const auto ids { m_list.selection() };
            m_dragText.setText(ids.size() == 1 ? NameOf(ids.front()) : Count(ids.size(), "card", "cards"));
            m_drag.setVisible(true);
        }

        m_drag.layout().setPosition(YGEdgeLeft, pos.x() - float(worldRect().x()) + 12.f);
        m_drag.layout().setPosition(YGEdgeTop, pos.y() - float(worldRect().y()) + 8.f);
        m_dropKey.clear();

        for (AKSidebarItem *item : m_lists.items())
        {
            const Place place { Place::From(item->id) };
            bool over { m_sidebarShown && item->worldRect().contains(int(pos.x()), int(pos.y())) };
            over = over && ((place.type == Place::List && App::Data().editable(place.id)) || (place.type == Place::Account && App::Data().writable(place.id)));
            item->setDropTarget(over);

            if (over)
                m_dropKey = item->id;
        }
    };
    m_list.onDragEnd = [this](bool done){
        m_drag.setVisible(false);

        for (AKSidebarItem *item : m_lists.items())
            item->setDropTarget(false);

        if (const std::string key { std::exchange(m_dropKey, {}) }; done && !key.empty())
            later([this, key, ids { m_list.selection() }]{ dropOn(key, ids); });
    };
}

void ContactsWindow::present(const std::vector<std::filesystem::path> &files) noexcept
{
    if (!mapped())
        setMapped(true);

    activate();

    if (!files.empty())
        importFiles(files);
}

/* ---------------------------------------- What's shown ---------------------------------------- */

void ContactsWindow::setSidebarShown(bool shown) noexcept
{
    m_sidebarShown = shown;
    sidebar.setVisible(shown);
    m_sidebarShadow.setVisible(shown);
    m_buttonsBox.setVisible(!shown);
}

std::vector<const Contact*> ContactsWindow::contactsOf(const Place &place) const noexcept
{
    const Store &store { App::Data() };
    const List *list { place.type == Place::List ? store.list(place.id) : nullptr };
    const SmartList *smart { place.type == Place::Smart ? store.smartList(place.id) : nullptr };
    std::set<std::string_view> members;

    if (list)
        members.insert(list->members.begin(), list->members.end());

    std::vector<const Contact*> out;

    for (const Contact &c : store.contacts)
        if (place.type == Place::All || (place.type == Place::Account && c.account == place.id) ||
            (list && c.account == list->account && members.contains(c.uid)) || (smart && store.matches(c, *smart)))
            out.push_back(&c);

    return out;
}

std::string ContactsWindow::accountOf(const Place &place) const noexcept
{
    const List *list { place.type == Place::List ? App::Data().list(place.id) : nullptr };

    if (list && App::Data().writable(list->account))
        return list->account;

    return place.type == Place::Account && App::Data().writable(place.id) ? place.id : App::DefaultPlace();
}

void ContactsWindow::reload() noexcept
{
    const bool wasEmpty { m_list.items().empty() };
    reloadSidebar();
    reloadList();

    // The first ones came
    if (wasEmpty && !m_card.editing() && m_search.text().empty())
        m_list.move(1, false);

    if (!m_card.editing())
    {
        updateCard();
        m_card.reload();
    }

    for (auto &[id, window] : m_windows)
        if (!window->reload())
            later([this, id]{ m_windows.erase(id); });

    updateMenuBar();
}

void ContactsWindow::reloadSidebar() noexcept
{
    const Store &store { App::Data() };
    struct Row { Place place; std::string name; };
    struct Section { std::string title, account; std::vector<Row> rows; };

    // This computer, only if something is there
    auto places { App::Places() };

    if (places.size() > 1 && std::none_of(store.contacts.begin(), store.contacts.end(), [](const Contact &c){ return c.account.empty(); }) &&
        std::none_of(store.lists.begin(), store.lists.end(), [](const List &l){ return l.account.empty(); }))
        std::erase_if(places, [](const auto &p){ return p.first.empty(); });

    std::vector<Section> sections;

    if (places.size() > 1)
        sections.push_back({ "", "", { { {}, "All Contacts" } } });

    for (const auto &[account, name] : places)
    {
        Section s { name, account, {} };
        s.rows.push_back(places.size() > 1 ? Row { { Place::Account, account }, "All " + (account.empty() ? "on This Computer" : name) } : Row { {}, "All Contacts" });
        std::vector<Row> lists;

        for (const List &l : store.lists)
            if (l.account == account)
                lists.push_back({ { Place::List, l.id }, l.name });

        std::stable_sort(lists.begin(), lists.end(), [](const Row &a, const Row &b){ return Fold(a.name) < Fold(b.name); });
        s.rows.insert(s.rows.end(), lists.begin(), lists.end());
        sections.push_back(std::move(s));
    }

    if (!store.settings.smart.empty())
    {
        Section s { "Smart Lists", "-", {} };

        for (const SmartList &l : store.settings.smart)
            s.rows.push_back({ { Place::Smart, l.id }, l.name });

        sections.push_back(std::move(s));
    }

    m_reloading = true;

    // Made again only if it changed
    std::string now;
    bool there { false };

    for (const Section &s : sections)
    {
        now += s.title + '\1' + s.account + '\2';

        for (const Row &r : s.rows)
        {
            now += r.place.key() + '\1' + r.name + '\2';
            there |= r.place == m_place;
        }
    }

    if (!there)
        m_place = {};

    if (now != m_sidebarWas)
    {
        m_sidebarWas = now;
        m_spinners.clear();
        m_lists.clear();

        for (const Section &s : sections)
        {
            AKSidebarSection &section { m_lists.addSection(s.title) };

            for (const Row &r : s.rows)
            {
                AKSidebarItem &item { section.addItem(r.name, "", CZAdaptiveColor(0), r.place.key()) };
                item.layout().setHeight(24.f);
                item.setEmphasizesSelection(false);
                item.onContextMenu.subscribe(this, [this, key { r.place.key() }](const CZPointerButtonEvent &e){ showListMenu(key, e); });

                if (r.place.type == Place::List)
                    item.onDoubleClicked.subscribe(this, [this, key { r.place.key() }]{ later([this, key]{ renameList(key); }); });
                else if (r.place.type == Place::Smart)
                    item.onDoubleClicked.subscribe(this, [this]{ later([this]{ command("edit-smart-list"); }); });
            }

            if (!s.account.empty() && s.account != "-")
            {
                auto &spinner { m_spinners[s.account] = std::make_unique<AKActivityIndicator>(12, &section) };
                spinner->layout().setPositionType(YGPositionTypeAbsolute);
                spinner->layout().setPosition(YGEdgeRight, 6.f);
                spinner->layout().setPosition(YGEdgeTop, 7.f);
                spinner->setVisible(App::Syncing(s.account));

                if (App::Syncing(s.account))
                    spinner->start();
            }
        }
    }

    if (AKSidebarItem *item { m_lists.item(m_place.key()) }; item != m_lists.selectedItem())
        m_lists.setSelectedItem(item);

    m_reloading = false;
}

void ContactsWindow::reloadList() noexcept
{
    const Store &store { App::Data() };
    const std::string query { Fold(m_search.text()) };
    std::vector<std::pair<std::string, const Contact*>> sorted;

    for (const Contact *c : contactsOf(m_place))
        if (Trim(query).empty() || Matches(*c, query))
            sorted.emplace_back(SortKey(*c, store.settings.byLast), c);

    std::sort(sorted.begin(), sorted.end(), [](const auto &a, const auto &b){
        const bool x { Initial(a.first) == "#" }, y { Initial(b.first) == "#" }; // After the letters
        return x != y ? y : a.first != b.first ? a.first < b.first : a.second->id < b.second->id; });

    std::vector<ContactList::Item> items;
    std::string letter;

    for (const auto &[key, c] : sorted)
    {
        if (const std::string initial { Initial(key) }; initial != letter)
            items.push_back({ letter = initial, {}, {}, false });

        items.push_back({ {}, c->id, CT::NameOf(*c, store.settings.lastFirst, store.settings.byLast), c->id == store.settings.me });
    }

    m_list.setItems(std::move(items));
}

void ContactsWindow::updateCard() noexcept
{
    const auto ids { m_list.selection() };

    // A card being made: nothing is selected meanwhile
    if (m_card.editing() && ids.empty())
        return;

    const bool was { std::exchange(m_finishing, true) }; // It may be inside of another one
    m_card.show(ids.size() == 1 ? ids.front() : std::string(), ids.empty() ? "No Card Selected" : Count(ids.size(), "Card", "Cards") + " Selected");
    m_finishing = was;
    updateMenuBar();
}

void ContactsWindow::go(const Place &place) noexcept
{
    if (place == m_place)
        return;

    if (m_card.editing())
    {
        const bool was { std::exchange(m_finishing, true) }; // It may be inside of another one
        m_card.finish();
        m_finishing = was;
    }

    m_place = place;
    const auto selected { m_list.selection() };
    reloadSidebar();
    reloadList();

    if (m_list.selection().empty())
        m_list.move(1, false);
    else
        m_list.select(m_list.selection()); // In view

    if (selected == m_list.selection())
        updateCard();
}

void ContactsWindow::show(const std::vector<std::string> &ids) noexcept
{
    const auto there { [&]{ return std::all_of(ids.begin(), ids.end(), [this](const std::string &id){ return m_list.has(id); }); } };

    if (!there() && !m_search.text().empty())
    {
        m_search.clear();
        reloadList();
    }

    if (!there())
    {
        m_place = {};
        reloadSidebar();
        reloadList();
    }

    m_list.select(ids);
    updateCard();
}

std::vector<std::string> ContactsWindow::editableSelection() const noexcept
{
    auto ids { m_list.selection() };
    std::erase_if(ids, [](const std::string &id){ return !App::Data().editable(id); });
    return ids;
}

/* ------------------------------------------ Contacts ------------------------------------------ */

void ContactsWindow::newCard() noexcept
{
    if (m_card.editing())
    {
        const bool was { std::exchange(m_finishing, true) }; // It may be inside of another one
        m_card.finish();
        m_finishing = was;
    }

    m_card.editNew(accountOf(m_place), m_place.type == Place::List ? m_place.id : std::string());
    m_list.select({});
}

void ContactsWindow::removeContacts(const std::vector<std::string> &ids) noexcept
{
    // The one after them is selected
    std::string next;
    bool passed { false };

    for (const auto &item : m_list.items())
        if (std::find(ids.begin(), ids.end(), item.id) != ids.end())
            passed = true;
        else if (!item.id.empty() && (next.empty() || passed))
        {
            next = item.id;

            if (passed)
                break;
        }

    if (m_card.editing())
        m_card.finish(false);

    App::Edit(ids.size() == 1 ? "Delete Card" : "Delete Cards", [&ids](Store &store){
        for (const std::string &id : ids)
            store.remove(id);
    });

    if (!next.empty() && m_list.selection().empty())
        m_list.select({ next });
}

void ContactsWindow::deleteContacts() noexcept
{
    const auto ids { editableSelection() };
    const List *list { m_place.type == Place::List ? App::Data().list(m_place.id) : nullptr };

    if (ids.empty())
        return;

    const auto remove { [this, ids]{ removeContacts(ids); } };

    if (list && App::Data().editable(list->id))
        return ask("Do you want to delete " + These(ids) + ", or remove " + (ids.size() == 1 ? "it" : "them") + " from the list “" + list->name + "”?", "",
            { "Cancel", "Delete", "Remove from List" }, [this, remove](size_t button){
                if (button == 1)
                    remove();
                else if (button == 2)
                    command("remove-from-list");
            });

    std::string message;

    if (const Contact *c { App::Data().contact(ids.front()) }; c && !c->account.empty())
        message = "It’s also deleted from “" + App::PlaceName(c->account) + "” and your other devices.";

    ask("Are you sure you want to delete " + These(ids) + "?", message, { "Cancel", "Delete" }, [remove](size_t button){
        if (button == 1)
            remove();
    });
}

void ContactsWindow::bring(const std::vector<std::string> &ids, const std::string &account, const std::string &list, bool move) noexcept
{
    std::vector<std::string> now;
    App::Edit(move ? "Move Cards" : "Copy Cards", [&](Store &store){
        for (const std::string &id : ids)
        {
            const VCard card { App::Card(id) };

            if (card.properties.empty())
                continue;

            const Contact &c { store.addCard(account, card) };
            const std::string newId { c.id }, uid { c.uid };
            now.push_back(newId);

            if (List *l { store.list(list) })
                l->members.push_back(uid);

            if (move && store.editable(id))
            {
                if (store.settings.me == id)
                    store.settings.me = newId;

                store.remove(id);
            }
        }
    });

    if (move)
        show(now);
}

void ContactsWindow::dropOn(const std::string &key, const std::vector<std::string> &ids) noexcept
{
    const Place place { Place::From(key) };
    const List *list { place.type == Place::List ? App::Data().list(place.id) : nullptr };

    if ((place.type == Place::List && !list) || ids.empty())
        return;

    const std::string account { list ? list->account : place.id };
    std::vector<std::string> here, others;

    for (const std::string &id : ids)
        if (const Contact *c { App::Data().contact(id) })
            (c->account == account ? here : others).push_back(id);

    if (list && !here.empty())
        App::Edit("Add to List", [&](Store &store){
            List *l { store.list(place.id) };

            for (const std::string &id : here)
                if (const Contact *c { store.contact(id) }; l && c && !l->has(c->uid))
                    l->members.push_back(c->uid);
        });

    if (others.empty())
        return;

    ask("Do you want to move " + These(others) + " to “" + App::PlaceName(account) + "”, or copy " + (others.size() == 1 ? "it" : "them") + "?",
        "Moved cards are deleted from where they are now.", { "Cancel", "Copy", "Move" },
        [this, others, account, id { list ? place.id : std::string() }](size_t button){
            if (button != 0)
                bring(others, account, id, button == 2);
        });
}

void ContactsWindow::mergeContacts(const std::vector<std::vector<std::string>> &groups, const std::string &name) noexcept
{
    std::vector<std::string> kept;
    App::Edit(name, [&](Store &store){
        for (const auto &ids : groups)
        {
            std::vector<Contact> all;

            for (const std::string &id : ids)
                if (const Contact *c { store.contact(id) })
                    all.push_back(*c);

            if (all.size() < 2)
                continue;

            Contact merged { Merge(all) };
            const Contact &first { all.front() };
            merged.id = first.id;
            merged.uid = first.uid;
            merged.account = first.account;
            *store.contact(first.id) = merged;
            kept.push_back(first.id);

            for (size_t i = 1; i < all.size(); i++)
            {
                // It's in the lists the others were in
                for (List &l : store.lists)
                    if (l.account == first.account && all[i].account == first.account && l.has(all[i].uid) && !l.has(first.uid) && store.editable(l.id))
                        l.members.push_back(first.uid);

                if (store.settings.me == all[i].id)
                    store.settings.me = first.id;

                store.remove(all[i].id);
            }
        }
    });

    if (!kept.empty())
        show(kept);
}

void ContactsWindow::findDuplicates() noexcept
{
    // The same name in the same account
    std::map<std::string, std::vector<std::string>> byName;

    for (const Contact &c : App::Data().contacts)
        if (const std::string name { Fold(FullName(c)) }; !Trim(name).empty() && CT::NameOf(c).text() != "No Name" && App::Data().editable(c.id))
            byName[c.account + '\1' + name].push_back(c.id);

    std::vector<std::vector<std::string>> groups;
    size_t count { 0 };

    for (auto &[name, ids] : byName)
        if (ids.size() > 1)
        {
            count += ids.size() - 1;
            groups.push_back(std::move(ids));
        }

    if (groups.empty())
        return tell("No duplicate cards were found.", "");

    ask(Count(count, "duplicate card was found.", "duplicate cards were found."), "Merging puts the information of the cards with the same name together in one.",
        { "Cancel", "Merge" }, [this, groups](size_t button){
            if (button == 1)
                mergeContacts(groups, "Merge Duplicates");
        });
}

void ContactsWindow::openSeparately(const std::string &id) noexcept
{
    if (!App::Data().contact(id))
        return;

    // Not edited in two places at once
    if (m_card.editing())
        m_card.finish();

    auto &window { m_windows[id] };

    if (window)
    {
        window->activate();
        return;
    }

    window = std::make_unique<CardWindow>(id);
    window->card.onShare = [this, id, w { window.get() }](const CZPointerButtonEvent &e){ showShareMenu(*w, id, e); };
    window->onKey = [this, id](const CZKeyboardKeyEvent &e, CardView &card){
        auto keymap { CZCore::Get()->keymap() };
        const bool ctrl { keymap && xkb_state_mod_name_is_active(keymap->state(), XKB_MOD_NAME_CTRL, XKB_STATE_MODS_DEPRESSED) > 0 };
        const bool shift { keymap && xkb_state_mod_name_is_active(keymap->state(), XKB_MOD_NAME_SHIFT, XKB_STATE_MODS_DEPRESSED) > 0 };

        if (e.code == KEY_TAB)
            return card.focusNext(shift);

        if (!ctrl)
            return false;

        if (e.code == KEY_W)
            later([this, id]{ m_windows.erase(id); });
        else if (e.code == KEY_L)
            later([this, id]{
                if (const auto it { m_windows.find(id) }; it != m_windows.end())
                    it->second->card.editing() ? it->second->card.finish() : it->second->card.edit();
            });
        else if (e.code == KEY_S)
            later([this, id]{
                if (const auto it { m_windows.find(id) }; it != m_windows.end())
                    it->second->card.finish();
            });
        else
            return false;

        return true;
    };
    window->onMappedChanged.subscribe(this, [this, id, w { window.get() }]{
        if (!w->mapped())
            later([this, id]{ m_windows.erase(id); });
    });
    window->setMapped(true);
}

/* -------------------------------------------- Lists -------------------------------------------- */

void ContactsWindow::newList(const std::vector<std::string> &ids) noexcept
{
    const Contact *first { ids.empty() ? nullptr : App::Data().contact(ids.front()) };
    const std::string account { first && App::Data().writable(first->account) ? first->account : accountOf(m_place) };
    std::string id;

    App::Edit("New List", [&](Store &store){
        // "untitled list", "untitled list 2"...
        std::string name { "untitled list" };

        for (int n = 2; std::any_of(store.lists.begin(), store.lists.end(), [&](const List &l){ return l.account == account && l.name == name; }); n++)
            name = "untitled list " + std::to_string(n);

        List &l { store.addList(account, name) };
        id = l.id;

        for (const std::string &contact : ids)
            if (const Contact *c { store.contact(contact) }; c && c->account == l.account)
                l.members.push_back(c->uid);
    });

    setSidebarShown(true);
    const Place place { Place::List, id };
    go(place);

    // Once its row is placed
    later([this, key { place.key() }]{ later([this, key]{ renameList(key); }); });
}

void ContactsWindow::renameList(const std::string &key) noexcept
{
    const Place place { Place::From(key) };
    AKSidebarItem *item { m_lists.item(key) };
    const List *list { place.type == Place::List ? App::Data().list(place.id) : nullptr };
    const SmartList *smart { place.type == Place::Smart ? App::Data().smartList(place.id) : nullptr };

    if (!item || (!list && !smart) || (list && !App::Data().editable(place.id)))
        return;

    m_renaming = key;
    const SkIRect row { item->worldRect() }, content { sidebar.content.worldRect() };
    m_rename.layout().setPosition(YGEdgeLeft, float(row.x() - content.x()));
    m_rename.layout().setPosition(YGEdgeTop, float(row.y() - content.y()));
    m_rename.layout().setWidth(float(row.width()));
    m_rename.setText(list ? list->name : smart->name);
    m_rename.setVisible(true);
    m_rename.focus();
    m_rename.editor.selectAll();
}

void ContactsWindow::finishRename(bool keep) noexcept
{
    if (m_renaming.empty())
        return;

    const Place place { Place::From(std::exchange(m_renaming, {})) };
    const std::string name { Trim(m_rename.text()) };
    const bool typing { m_rename.editor.editing() };
    m_rename.setVisible(false);

    if (typing)
        setKeyboardFocus(true);

    if (!keep || name.empty())
        return;

    const List *list { place.type == Place::List ? App::Data().list(place.id) : nullptr };
    const SmartList *smart { place.type == Place::Smart ? App::Data().smartList(place.id) : nullptr };

    if ((list && list->name != name) || (smart && smart->name != name))
        App::Edit("Rename List", [&](Store &store){
            if (List *l { list ? store.list(place.id) : nullptr })
                l->name = name;

            for (SmartList &s : store.settings.smart)
                if (smart && s.id == place.id)
                    s.name = name;
        });
}

void ContactsWindow::editSmartList(const SmartList &list) noexcept
{
    auto d { std::make_unique<SmartListDialog>(list, [this](const SmartList &done){
        later([this, done]{
            SmartList l { done };
            const bool isNew { l.id.empty() };

            if (isNew)
                l.id = NewUid();

            App::Edit(isNew ? "New Smart List" : "Edit Smart List", [&](Store &store){
                if (isNew)
                    store.settings.smart.push_back(l);

                for (SmartList &s : store.settings.smart)
                    if (s.id == l.id)
                        s = l;
            });
            setSidebarShown(true);
            m_search.clear();
            go({ Place::Smart, l.id });
        });
    }) };
    SmartListDialog *shown { d.get() };
    dialog(std::move(d));
    shown->name.focus();
    shown->name.editor.selectAll();
}

void ContactsWindow::deleteList(const std::string &key) noexcept
{
    const Place place { Place::From(key) };
    const List *list { place.type == Place::List ? App::Data().list(place.id) : nullptr };
    const SmartList *smart { place.type == Place::Smart ? App::Data().smartList(place.id) : nullptr };

    if ((!list && !smart) || (list && !App::Data().editable(place.id)))
        return;

    ask("Are you sure you want to delete the list “" + (list ? list->name : smart->name) + "”?", "The contacts in this list won’t be deleted.",
        { "Cancel", "Delete" }, [place](size_t button){
            if (button != 1)
                return;

            App::Edit("Delete List", [&place](Store &store){
                if (place.type == Place::List)
                    store.remove(place.id);
                else
                    std::erase_if(store.settings.smart, [&](const SmartList &s){ return s.id == place.id; });
            });
        });
}

/* ------------------------------------------- vCards ------------------------------------------- */

void ContactsWindow::importFiles(const std::vector<std::filesystem::path> &files) noexcept
{
    std::string text;

    for (const auto &file : files)
        text += ReadFile(file) + "\r\n";

    importText(text);
}

void ContactsWindow::importText(const std::string &text) noexcept
{
    const auto cards { VCard::Parse(text) };
    const auto same { [](Contact a, const Contact &b){
        a.id = b.id;
        a.account = b.account;
        a.uid = b.uid;
        return a == b;
    } };

    std::vector<VCard> fresh, lists;
    size_t known { 0 };

    for (const VCard &card : cards)
        if (List::Is(card))
            lists.push_back(card);
        else if (const Contact c { Contact::Read(card) }; c.empty())
            continue;
        else if (std::any_of(App::Data().contacts.begin(), App::Data().contacts.end(), [&](const Contact &o){ return same(c, o); }))
            known++;
        else
            fresh.push_back(card);

    if (fresh.empty())
        return known != 0 ? tell(known == 1 ? "This card is already in Contacts." : "These cards are already in Contacts.", "")
                          : tell("No cards were found.", "Contacts can import vCards (files ending in .vcf).");

    const std::string account { accountOf(m_place) };
    ask("Do you want to add " + Count(fresh.size(), "card", "cards") + " to “" + App::PlaceName(account) + "”?",
        known != 0 ? Count(known, "other one is", "other ones are") + " already in Contacts." : "", { "Cancel", "Add" },
        [this, fresh, lists, account](size_t button){
            if (button != 1)
                return;

            std::vector<std::string> ids;
            App::Edit("Import Cards", [&](Store &store){
                std::map<std::string, std::string> uids; // In the file, and now

                for (const VCard &card : fresh)
                {
                    const std::string was { card.value("UID") };
                    const Contact &c { store.addCard(account, card) };
                    ids.push_back(c.id);

                    if (!was.empty())
                        uids[was] = c.uid;
                }

                for (const VCard &card : lists)
                {
                    const List was { List::Read(card) };
                    List &l { store.addList(account, was.name) };

                    for (const std::string &uid : was.members)
                        if (const auto it { uids.find(uid) }; it != uids.end())
                            l.members.push_back(it->second);
                }

                store.settings.lastImport = ids;
            });
            show(ids);
        });
}

void ContactsWindow::exportCards(const std::vector<std::string> &ids) noexcept
{
    const std::string text { App::VCards(ids) };

    if (text.empty())
        return;

    std::string name { ids.size() == 1 ? NameOf(ids.front()) : Count(ids.size(), "card", "cards") };
    std::replace(name.begin(), name.end(), '/', '-');

    MFileChooser::Options options;
    options.title = "Export vCard";
    options.acceptLabel = "Export";
    options.name = name + ".vcf";
    options.filters = { { "vCard", { "*.vcf" }, {} } };
    m_chooser.save(this, options, [this, text](const std::vector<std::filesystem::path> &files, size_t){
        if (!files.empty() && !WriteFile(files.front(), text))
            tell("The cards couldn’t be exported.", "“" + files.front().string() + "” can’t be written.");
    });
}

/* ------------------------------------------ Settings ------------------------------------------ */

void ContactsWindow::openSettings() noexcept
{
    auto dialog { std::make_unique<MDialog>("Settings") };
    MDialog *d { dialog.get() };
    d->content.layout().setMinWidth(400.f);
    const Settings &settings { App::Data().settings };
    auto &section { d->own(std::make_unique<AKFormSection>("", &d->content)) };

    const auto row { [&](const std::string &title, const std::vector<std::string> &items, size_t selected, std::function<void(size_t)> chosen){
        auto &r { d->own(std::make_unique<AKFormRow>(title, &section.card)) };
        auto &button { d->own(std::make_unique<MPopUpButton>(items, &r.trailing)) };
        button.setSelectedIndex(selected);
        button.onSelected.subscribe(d, [this, chosen](size_t index){ later([chosen, index]{ chosen(index); }); });
    } };

    row("Show First Name", { "Before last name", "Following last name" }, settings.lastFirst, [](size_t i){
        App::EditSettings([i](Settings &s){ s.lastFirst = i == 1; }); });
    row("Sort By", { "Last Name", "First Name" }, !settings.byLast, [](size_t i){
        App::EditSettings([i](Settings &s){ s.byLast = i == 0; }); });

    // Where cards can be added
    auto places { App::Places() };
    std::erase_if(places, [](const auto &p){ return !App::Data().writable(p.first); });
    std::vector<std::string> names;
    size_t chosen { 0 };

    for (size_t i = 0; i < places.size(); i++)
    {
        names.push_back(places[i].second);

        if (places[i].first == App::DefaultPlace())
            chosen = i;
    }

    row("Default Account", names, chosen, [places](size_t i){
        App::EditSettings([&](Settings &s){ s.account = places[i].first; }); });
    section.updateSeparators();

    d->addButton("Internet Accounts…", MDialog::Role::Normal, []{
        CZProcess::SpawnDetached({ "cz-settings", "accounts" });
        return true;
    });
    d->addButton("Done", MDialog::Role::Default);
    this->dialog(std::move(dialog));
}

/* -------------------------------------------- Menus -------------------------------------------- */

void ContactsWindow::popUp(MToplevel &parent, SkPoint p, const CZInputEvent &press) noexcept
{
    m_menu.setMapped(false);
    m_menu.setParent(&parent);
    m_menu.layout().setWidthAuto();
    m_menu.layout().setHeightAuto();
    m_menu.setAnchorRect(SkIRect::MakeXYWH(int(p.x()) - parent.worldRect().x(), int(p.y()) - parent.worldRect().y(), 1, 1));
    m_menu.setAnchor(MPopup::Anchor::BottomRight);
    m_menu.setGravity(MPopup::Gravity::BottomRight);
    m_menu.setConstraintAdjustment(MPopup::SlideX | MPopup::SlideY | MPopup::FlipX | MPopup::FlipY | MPopup::ResizeY);
    m_menu.setOffset(0, 0);
    m_menu.setGrab(&press);
    m_menu.setMapped(true);
}

void ContactsWindow::showListMenu(const std::string &key, const CZPointerButtonEvent &e) noexcept
{
    // After the press reached the window (it unmaps its popups on press)
    std::shared_ptr<CZInputEvent> press { std::static_pointer_cast<CZInputEvent>(e.copy()) };
    later([this, key, press, pos { AKApp::Get()->pointer().pos() }]{
        const Place place { Place::From(key) };
        const bool can { place.type == Place::Smart || (place.type == Place::List && App::Data().editable(place.id)) };
        m_menu.clear();

        if (place.type == Place::All || place.type == Place::Account)
        {
            m_menu.addAction("New List", [this, key]{ later([this, key]{ go(Place::From(key)); newList({}); }); });
            m_menu.addAction("New Smart List…", [this]{ command("new-smart-list"); });
            m_menu.addDivider();
            m_menu.addAction("Refresh", []{ App::Refresh(); }, App::Places().size() > 1);
        }
        else
        {
            if (place.type == Place::Smart)
                m_menu.addAction("Edit Smart List…", [this, id { place.id }]{ later([this, id]{
                    if (const SmartList *l { App::Data().smartList(id) })
                        editSmartList(*l); }); });

            m_menu.addAction("Rename List", [this, key]{ later([this, key]{ renameList(key); }); }, can);
            m_menu.addAction("Delete List", [this, key]{ later([this, key]{ deleteList(key); }); }, can);
            m_menu.addDivider();
        }

        m_menu.addAction("Export vCard…", [this, place]{ later([this, place]{
            std::vector<std::string> ids;

            for (const Contact *c : contactsOf(place))
                ids.push_back(c->id);

            exportCards(ids);
        }); }, !contactsOf(place).empty());
        popUp(*this, pos, *press);
    });
}

void ContactsWindow::showContactMenu(const std::string &id, const CZPointerButtonEvent &e) noexcept
{
    std::shared_ptr<CZInputEvent> press { std::static_pointer_cast<CZInputEvent>(e.copy()) };
    later([this, id, press, pos { AKApp::Get()->pointer().pos() }]{
        m_menu.clear();
        const auto item { [this](const std::string &command, const std::string &title = {}){
            const Command &c { m_commands[command] };
            m_menu.addAction(title.empty() ? c.title : title, [this, command]{ later([this, command]{ this->command(command); }); }, !c.enabled || c.enabled());
        } };

        if (id.empty())
        {
            item("new-card");
            item("paste");
            return popUp(*this, pos, *press);
        }

        item("edit-card");
        item("separate");
        item("make-me");
        m_menu.addDivider();

        // The lists they can be put in
        const Contact *c { App::Data().contact(id) };
        MMenu &lists { m_menu.addMenu("Add to List") };

        for (const List &l : App::Data().lists)
            if (c && l.account == c->account && App::Data().editable(l.id))
                lists.addAction(l.name, [this, key { Place { Place::List, l.id }.key() }]{ later([this, key]{ dropOn(key, m_list.selection()); }); }).setChecked(l.has(c->uid));

        lists.addAction("New List", [this]{ command("new-list-selection"); });
        m_menu.addDivider();
        item("copy");
        item("export");
        m_menu.addDivider();

        if (m_place.type == Place::List)
            item("remove-from-list");

        item("merge");
        item("delete", m_list.selection().size() > 1 ? "Delete Cards…" : "Delete Card…");
        popUp(*this, pos, *press);
    });
}

void ContactsWindow::showShareMenu(MToplevel &parent, const std::string &id, const CZPointerButtonEvent &e) noexcept
{
    std::shared_ptr<CZInputEvent> press { std::static_pointer_cast<CZInputEvent>(e.copy()) };
    later([this, &parent, id, press, pos { AKApp::Get()->pointer().pos() }]{
        m_menu.clear();
        m_menu.addAction("Copy vCard", [id]{ App::Copy(App::VCards({ id })); });
        m_menu.addAction("Export vCard…", [this, id]{ later([this, id]{ exportCards({ id }); }); });
        popUp(parent, pos, *press);
    });
}

void ContactsWindow::tell(const std::string &title, const std::string &message) noexcept
{
    auto d { std::make_unique<MDialog>(title, message) };
    d->setIcon(AppIcon, AKTheme::SystemBrown);
    d->addButton("OK", MDialog::Role::Default);
    dialog(std::move(d));
}

void ContactsWindow::ask(const std::string &title, const std::string &message, const std::vector<std::string> &buttons,
                         std::function<void(size_t)> then) noexcept
{
    auto d { std::make_unique<MDialog>(title, message) };
    d->setIcon(AppIcon, AKTheme::SystemBrown);

    for (size_t i = 0; i < buttons.size(); i++)
    {
        const MDialog::Role role { i == 0 ? MDialog::Role::Cancel : i + 1 == buttons.size() ? MDialog::Role::Default : MDialog::Role::Normal };
        d->addButton(buttons[i], role, [this, then, i]{
            later([then, i]{ then(i); });
            return true;
        });
    }

    dialog(std::move(d));
}

void ContactsWindow::dialog(std::unique_ptr<MDialog> d) noexcept
{
    if (m_dialog)
        m_dialog->setMapped(false);

    m_dialog = std::move(d);
    m_dialog->open(*this);
}

void ContactsWindow::later(std::function<void()> fn) noexcept
{
    m_later.emplace_back(std::move(fn));
    m_laterTimer.start(0); // Also from one of them (the timer is running then)
}

/* ------------------------------------------ Commands ------------------------------------------ */

void ContactsWindow::addCommands() noexcept
{
    const auto one { [this]{ return m_list.selection().size() == 1; } };
    const auto some { [this]{ return !m_list.selection().empty(); } };
    const auto isList { [this]{ return (m_place.type == Place::List && App::Data().editable(m_place.id)) || m_place.type == Place::Smart; } };

    add("new-card", "New Card", "⌃N", [this]{ later([this]{ newCard(); }); });
    add("new-list", "New List", "⌃⇧N", [this]{ later([this]{ newList({}); }); });
    add("new-list-selection", "New List From Selection", "", [this]{ later([this]{ newList(m_list.selection()); }); }, some);
    add("new-smart-list", "New Smart List…", "⌃⌥N", [this]{ later([this]{ editSmartList({ {}, "Smart List", true, { Rule {} } }); }); });
    add("smart-from-search", "New Smart List from Current Search", "", [this]{ later([this]{
        editSmartList({ {}, m_search.text(), true, { { Rule::What::Card, Rule::Is::Contains, m_search.text() } } }); }); },
        [this]{ return !m_search.text().empty(); });
    add("close", "Close", "⌃W", [this]{ setMapped(false); });
    add("save", "Save", "⌃S", [this]{ later([this]{ m_card.finish(); }); }, [this]{ return m_card.editing(); });
    add("import", "Import…", "⌃O", [this]{
        MFileChooser::Options options;
        options.title = "Import Cards";
        options.acceptLabel = "Open";
        options.multiple = true;
        options.filters = { { "vCards", { "*.vcf", "*.vcard" }, { "text/vcard", "text/x-vcard" } } };
        m_chooser.open(this, options, [this](const std::vector<std::filesystem::path> &files, size_t){
            if (!files.empty())
                importFiles(files);
        });
    });
    add("export", "Export vCard…", "", [this]{ exportCards(m_list.selection()); }, some);

    add("undo", "Undo", "⌃Z", [this]{ later([]{ App::Undo(); }); }, []{ return App::CanUndo(); });
    add("redo", "Redo", "⌃⇧Z", [this]{ later([]{ App::Redo(); }); }, []{ return App::CanRedo(); });
    add("copy", "Copy", "⌃C", [this]{ App::Copy(App::VCards(m_list.selection())); }, some);
    add("paste", "Paste", "⌃V", [this]{
        if (auto clipboard { AKApp::Get()->clipboard() })
            clipboard->requestText([this](std::optional<std::string> text){
                if (text && text->find("BEGIN:VCARD") != std::string::npos)
                    later([this, text { *text }]{ importText(text); });
            });
    });
    add("delete", "Delete Card…", "⌫", [this]{ later([this]{ deleteContacts(); }); }, [this]{ return !editableSelection().empty(); });
    add("remove-from-list", "Remove From List", "", [this]{ later([this]{
        App::Edit("Remove From List", [ids { m_list.selection() }, list { m_place.id }](Store &store){
            if (List *l { store.list(list) })
                for (const std::string &id : ids)
                    if (const Contact *c { store.contact(id) })
                        std::erase(l->members, c->uid);
        }); }); }, [=, this]{ return some() && m_place.type == Place::List && App::Data().editable(m_place.id); });
    add("delete-list", "Delete List…", "", [this]{ later([this]{ deleteList(m_place.key()); }); }, isList);
    add("rename-list", "Rename List", "", [this]{ later([this]{ setSidebarShown(true); renameList(m_place.key()); }); }, isList);
    add("edit-smart-list", "Edit Smart List…", "", [this]{ later([this]{
        if (const SmartList *l { App::Data().smartList(m_place.id) })
            editSmartList(*l); }); }, [this]{ return m_place.type == Place::Smart; });
    add("select-all", "Select All", "⌃A", [this]{ m_list.selectAll(); });
    add("find", "Find", "⌃F", [this]{ m_search.editor.setKeyboardFocus(true); m_search.editor.selectAll(); });
    add("edit-card", "Edit Card", "⌃L", [this]{ later([this]{ m_card.editing() ? m_card.finish() : m_card.edit(); }); },
        [=, this]{ return m_card.editing() || (one() && App::Data().editable(m_list.selection().front())); });
    // Not in the menus: the bar has its own, in the menu with the app's name (see App::Heaven())
    add("settings", "Settings…", "⌃,", [this]{ later([this]{ openSettings(); }); });
    add("about", "About Contacts…", "", [this]{ later([]{ App::About(); }); });

    add("lists", "Show Lists", "⌃1", [this]{ setSidebarShown(!m_sidebarShown); }, {}, [this]{ return m_sidebarShown; });
    add("refresh", "Refresh", "⌃R", []{ App::Refresh(); });

    add("next", "Go to Next Card", "⌃]", [this]{ m_list.move(1, false); });
    add("previous", "Go to Previous Card", "⌃[", [this]{ m_list.move(-1, false); });
    add("me", "Go to My Card", "⌃⇧M", [this]{ later([this]{ show({ App::Data().settings.me }); }); },
        []{ return App::Data().contact(App::Data().settings.me) != nullptr; });
    add("make-me", "Make This My Card", "", [this]{ later([id { m_list.selection().front() }]{
        App::EditSettings([&id](Settings &s){ s.me = id; }); }); }, [=, this]{ return one() && m_list.selection().front() != App::Data().settings.me; });
    add("company", "Mark as a Company", "⌃\\", [this]{ later([id { m_list.selection().front() }]{
        App::Edit("Mark as a Company", [&id](Store &store){
            if (Contact *c { store.contact(id) })
                c->company = !c->company;
        }); }); }, [=, this]{ return one() && !m_card.editing() && App::Data().editable(m_list.selection().front()); },
        [=, this]{
            const Contact *c { one() ? App::Data().contact(m_list.selection().front()) : nullptr };
            return c && c->company;
        });
    add("photo", "Choose Custom Image…", "⌃⌥I", [this]{ m_card.choosePhoto(); },
        [this]{ return m_card.editing() || (!m_card.shown().empty() && App::Data().editable(m_card.shown())); });
    add("merge", "Merge Selected Cards", "⌃⇧L", [this]{ later([this]{ mergeContacts({ editableSelection() }, "Merge Cards"); }); },
        [this]{ return editableSelection().size() > 1; });
    add("duplicates", "Look for Duplicates…", "", [this]{ later([this]{ findDuplicates(); }); });
    add("separate", "Open in Separate Window", "⌃I", [this]{ later([this]{ openSeparately(m_list.selection().front()); }); }, one);
    add("last-import", "Show Last Import", "⌃⌥L", [this]{ later([this]{
        auto ids { App::Data().settings.lastImport };
        std::erase_if(ids, [](const std::string &id){ return !App::Data().contact(id); });

        if (!ids.empty())
            show(ids);
        }); }, []{ return !App::Data().settings.lastImport.empty(); });

    add("minimize", "Minimize", "⌃M", [this]{ setMinimized(); });
    add("zoom-window", "Zoom", "", [this]{ setMaximized(!maximized()); });
    add("help", "Contacts Help", "", [this]{ later([this]{
        tell("Contacts", "Add, edit and group your contacts. The Internet accounts with Contacts turned on in System Settings are shown here and kept up to date."); }); });
}

void ContactsWindow::add(const std::string &id, const std::string &title, const std::string &shortcut, std::function<void()> run,
                         std::function<bool()> enabled, std::function<bool()> checked) noexcept
{
    Command c;
    c.title = title;
    c.shortcut = shortcut;
    c.run = std::move(run);
    c.enabled = std::move(enabled);
    c.checked = std::move(checked);

    // "⌃⇧Z": modifiers, then the key
    std::string rest { shortcut };
    const auto strip { [&rest](const std::string &prefix){
        if (rest.starts_with(prefix) && rest.size() > prefix.size())
        {
            rest.erase(0, prefix.size());
            return true;
        }
        return false;
    } };

    for (bool any { true }; any; )
    {
        any = false;
        if (strip("⌃")) { c.ctrl = true; any = true; }
        if (strip("⇧")) { c.shift = true; any = true; }
        if (strip("⌥")) { c.alt = true; any = true; }
    }

    c.key = shortcut.empty() ? 0 : KeyOf(rest);
    m_commands[id] = std::move(c);
    m_commandOrder.push_back(id);
}

void ContactsWindow::command(const std::string &id) noexcept
{
    const auto it { m_commands.find(id) };

    if (it == m_commands.end() || (it->second.enabled && !it->second.enabled()))
        return;

    it->second.run();
    updateMenuBar();
}

void ContactsWindow::buildMenuBar() noexcept
{
    auto heaven { App::Heaven() };

    if (!heaven)
        return;

    m_topbar = HNTopbar::Make();

    if (!m_topbar)
        return;

    const std::vector<std::pair<std::string, std::vector<std::string>>> menus {
        { "File", { "new-card", "new-list", "new-list-selection", "new-smart-list", "smart-from-search", "-", "close", "save", "-", "import", "export" } },
        { "Edit", { "undo", "redo", "-", "copy", "paste", "delete", "-", "remove-from-list", "delete-list", "rename-list", "edit-smart-list", "-", "select-all", "find", "-", "edit-card" } },
        { "View", { "lists", "-", "refresh" } },
        { "Card", { "next", "previous", "-", "me", "make-me", "-", "company", "photo", "-", "merge", "duplicates", "-", "separate", "last-import" } },
        { "Window", { "minimize", "zoom-window" } },
        { "Help", { "help" } } };

    for (const auto &[menuTitle, ids] : menus)
    {
        auto menu { HNMenu::Make(menuTitle, "", true, m_topbar.get()) };

        if (!menu)
            continue;

        m_menuObjects.emplace_back(menu);
        menu->onAboutToShow.subscribe(this, [this](HNMenu*){ updateMenuBar(); });

        for (const auto &id : ids)
        {
            if (id == "-")
            {
                m_menuObjects.emplace_back(HNDivider::Make("", menu.get()));
                continue;
            }

            const Command &c { m_commands[id] };

            if (c.checked)
            {
                if (auto toggle { HNToggle::Make(c.title, "", c.shortcut, c.checked(), true, menu.get()) })
                {
                    toggle->onClicked.subscribe(this, [this, id](HNObject*){ command(id); });
                    m_menuToggles.emplace_back(id, toggle);
                }
                continue;
            }

            if (auto action { HNAction::Make(c.title, "", c.shortcut, true, menu.get()) })
            {
                action->onClicked.subscribe(this, [this, id](HNObject*){ command(id); });
                m_menuActions.emplace_back(id, action);
            }
        }
    }
}

void ContactsWindow::updateMenuBar() noexcept
{
    auto heaven { App::Heaven() };

    if (!heaven || !m_topbar)
        return;

    for (auto &[id, action] : m_menuActions)
    {
        const Command &c { m_commands[id] };
        action->setEnabled(!c.enabled || c.enabled());

        if (id == "undo")
            action->setTitle(App::UndoName());
        else if (id == "redo")
            action->setTitle(App::RedoName());
    }

    for (auto &[id, toggle] : m_menuToggles)
        toggle->setChecked(m_commands[id].checked());

    heaven->commit();
}

bool ContactsWindow::shortcut(const CZKeyboardKeyEvent &e) noexcept
{
    const uint32_t code { e.code == KEY_DELETE ? uint32_t(KEY_BACKSPACE) : e.code };
    const bool typing { dynamic_cast<AKCoreTextEditor*>(scene().keyboardFocus()) != nullptr };
    auto keymap { CZCore::Get()->keymap() };
    const auto held { [&keymap](const char *mod){
        return keymap && xkb_state_mod_name_is_active(keymap->state(), mod, XKB_STATE_MODS_DEPRESSED) > 0;
    }};
    const bool ctrl { held(XKB_MOD_NAME_CTRL) }, shift { held(XKB_MOD_NAME_SHIFT) }, alt { held(XKB_MOD_NAME_ALT) };

    if (code == KEY_TAB && !ctrl && !alt)
        return m_card.focusNext(shift);

    // Typing in a field: those keys are its own
    if (typing && (!ctrl || code == KEY_A || code == KEY_C || code == KEY_X || code == KEY_V || code == KEY_Z || code == KEY_BACKSPACE))
        return false;

    for (const auto &id : m_commandOrder)
        if (const Command &c { m_commands[id] }; c.key != 0 && c.key == code && c.ctrl == ctrl && c.shift == shift && c.alt == alt)
        {
            command(id);
            return true;
        }

    if (ctrl || alt || typing)
        return false;

    if (code == KEY_UP || code == KEY_DOWN)
    {
        m_list.move(code == KEY_UP ? -1 : 1, shift);
        return true;
    }

    // The contact with the name typed
    char text[16] {};

    if (!keymap || xkb_state_key_get_utf8(keymap->state(), e.code + 8, text, sizeof(text)) <= 0 || uint8_t(text[0]) < 32 || text[0] == 127)
        return false;

    if (CZTime::Ms() - m_typedMs > 1000)
        m_typed.clear();

    m_typedMs = CZTime::Ms();
    m_typed += text;
    m_list.jumpTo(m_typed);
    return true;
}

void ContactsWindow::pointerButtonEvent(const CZPointerButtonEvent &e)
{
    MToplevel::pointerButtonEvent(e);

    // A click out of a field leaves the keyboard to no one: then the shortcuts wouldn't come
    if (e.pressed && !scene().keyboardFocus())
        setKeyboardFocus(true);
}

void ContactsWindow::keyboardKeyEvent(const CZKeyboardKeyEvent &e)
{
    MToplevel::keyboardKeyEvent(e);

    if (e.isPressed)
        shortcut(e);
}

}
