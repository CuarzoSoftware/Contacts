#include <App/ContactList.h>
#include <CZ/AK/AKApp.h>
#include <CZ/AK/AKScene.h>
#include <CZ/AK/AKTheme.h>
#include <CZ/Core/CZCore.h>
#include <CZ/Core/CZKeymap.h>
#include <CZ/Core/CZMouseSettings.h>
#include <CZ/Core/CZTime.h>
#include <CZ/Core/Events/CZColorSchemeEvent.h>
#include <CZ/Core/Events/CZPointerButtonEvent.h>
#include <CZ/Core/Events/CZPointerMoveEvent.h>
#include <CZ/Core/Events/CZWindowStateEvent.h>
#include <linux/input-event-codes.h>
#include <xkbcommon/xkbcommon-names.h>
#include <xkbcommon/xkbcommon.h>
#include <algorithm>

using namespace CZ;

namespace CT
{

static const SkFontStyle Bold { SkFontStyle::kBold_Weight, SkFontStyle::kNormal_Width, SkFontStyle::kUpright_Slant };

/* ----------------------------------------- ContactRow ----------------------------------------- */

ContactRow::ContactRow() noexcept : AKContainer(YGFlexDirectionRow)
{
    layout().setHeight(Height);

    m_fill.setPassive();
    m_fill.layout().setFlex(1.f);
    m_fill.layout().setFlexDirection(YGFlexDirectionRow);
    m_fill.layout().setAlignItems(YGAlignCenter);
    m_fill.layout().setPadding(YGEdgeHorizontal, 6.f);
    m_fill.layout().setGap(YGGutterColumn, 3.f);

    for (AKText *text : { &m_before, &m_bold, &m_after })
    {
        text->setFontSize(13.f);
        text->setTruncates(true);
        text->layout().setFlexShrink(text == &m_bold ? 1.f : 2.f);
    }

    m_bold.setFontStyle(Bold);
    m_spacer.setPassive();
    m_spacer.layout().setFlexGrow(1.f);
    m_me.setPassive();

    // The letter, and the line below it
    m_letter.setFontSize(11.f);
    m_letter.setFontStyle(Bold);
    m_letter.setTextColor(AKTheme::SecondaryLabel);
    m_letter.layout().setPositionType(YGPositionTypeAbsolute);
    m_letter.layout().setPosition(YGEdgeLeft, 6.f);
    m_letter.layout().setPosition(YGEdgeBottom, 5.f);
    m_line.setPassive();
    m_line.setColor(AKTheme::Separator);
    m_line.layout().setPositionType(YGPositionTypeAbsolute);
    m_line.layout().setPosition(YGEdgeHorizontal, 6.f);
    m_line.layout().setPosition(YGEdgeBottom, 1.f);
    m_line.layout().setHeight(1.f);
}

void ContactRow::showLetter(const std::string &letter) noexcept
{
    m_fill.setVisible(false);
    m_letter.setText(letter);
    m_letter.setVisible(true);
    m_line.setVisible(true);
}

void ContactRow::showName(const ShownName &name, bool me, bool selected, bool active) noexcept
{
    m_letter.setVisible(false);
    m_line.setVisible(false);
    m_fill.setVisible(true);

    for (const auto &[node, text] : { std::pair { &m_before, &name.before }, { &m_bold, &name.bold }, { &m_after, &name.after } })
    {
        node->setText(*text);
        node->setVisible(!text->empty());
        node->setTextColor(selected && active ? AKTheme::White : AKTheme::Label);
    }

    m_me.setVisible(me);
    m_me.setColor(selected && active ? AKTheme::White : AKTheme::SecondaryLabel);
    m_fill.setBackgroundColor(!selected ? CZAdaptiveColor(SK_ColorTRANSPARENT) :
        active ? AKTheme::ControlAccent : AKTheme::UnemphasizedSelectedContentBackground);
}

/* ----------------------------------------- ContactList ----------------------------------------- */

ContactList::ContactList(AKNode *parent) noexcept : AKListView(parent)
{
    setKeyboardScrolling(false); // They move the selection
    setRowHeight(ContactRow::Height);
    setContentPadding(10.f);
    setRowBackground(AKTheme::WindowBackground);
    verticalBar().setRailVisible(false);

    makeCell = []{ return std::make_unique<ContactRow>(); };
    bindCell = [this](AKNode &cell, size_t index){
        auto &row { static_cast<ContactRow&>(cell) };

        if (index >= m_items.size())
            return;

        const Item &item { m_items[index] };

        if (item.letter.empty())
            row.showName(item.name, item.me, m_selected.contains(item.id), activated());
        else
            row.showLetter(item.letter);
    };
}

void ContactList::setItems(std::vector<Item> items) noexcept
{
    m_items = std::move(items);
    setItemCount(m_items.size());
    reloadItems();

    const auto before { m_selected };
    std::erase_if(m_selected, [this](const std::string &id){ return indexOf(id) == None; });

    if (before != m_selected)
        onSelectionChanged.notify();
}

size_t ContactList::indexOf(const std::string &id) const noexcept
{
    if (!id.empty())
        for (size_t i = 0; i < m_items.size(); i++)
            if (m_items[i].id == id)
                return i;

    return None;
}

std::vector<std::string> ContactList::selection() const noexcept
{
    std::vector<std::string> out;

    for (const Item &item : m_items)
        if (!item.id.empty() && m_selected.contains(item.id))
            out.push_back(item.id);

    return out;
}

void ContactList::changed(const std::set<std::string> &before) noexcept
{
    if (before == m_selected)
        return;

    for (size_t i = 0; i < m_items.size(); i++)
        if (!m_items[i].id.empty() && before.contains(m_items[i].id) != m_selected.contains(m_items[i].id))
            reloadItem(i);

    onSelectionChanged.notify();
}

void ContactList::select(const std::vector<std::string> &ids, bool reveal) noexcept
{
    const auto before { m_selected };
    m_selected.clear();

    for (const std::string &id : ids)
        if (indexOf(id) != None)
            m_selected.insert(id);

    if (!ids.empty())
    {
        m_anchor = m_cursor = ids.front();

        if (const size_t index { indexOf(ids.front()) }; reveal && index != None)
            scrollToItem(index);
    }

    changed(before);
}

void ContactList::selectAll() noexcept
{
    const auto before { m_selected };

    for (const Item &item : m_items)
        if (!item.id.empty())
            m_selected.insert(item.id);

    changed(before);
}

void ContactList::move(int by, bool extend) noexcept
{
    std::vector<size_t> rows; // Without the letters

    for (size_t i = 0; i < m_items.size(); i++)
        if (!m_items[i].id.empty())
            rows.push_back(i);

    if (rows.empty())
        return;

    const auto at { std::find(rows.begin(), rows.end(), indexOf(m_cursor)) };
    const int64_t from { at == rows.end() || m_selected.empty() ? (by > 0 ? -1 : int64_t(rows.size())) : at - rows.begin() };
    const size_t to { size_t(std::clamp<int64_t>(from + by, 0, int64_t(rows.size()) - 1)) };
    const auto before { m_selected };
    m_cursor = m_items[rows[to]].id;

    if (!extend || m_anchor.empty())
        m_anchor = m_cursor;

    m_selected.clear();
    const auto [first, last] { std::minmax({ std::min(indexOf(m_anchor), m_items.size() - 1), rows[to] }) };

    for (size_t i = first; i <= last; i++)
        if (!m_items[i].id.empty())
            m_selected.insert(m_items[i].id);

    // With its letter, if it's the first one
    scrollToItem(rows[to] > 0 && by < 0 && !m_items[rows[to] - 1].letter.empty() ? rows[to] - 1 : rows[to]);
    changed(before);
}

void ContactList::jumpTo(const std::string &typed) noexcept
{
    const std::string key { Fold(typed) };

    for (const Item &item : m_items)
        if (!item.id.empty() && Fold(item.name.bold).starts_with(key))
            return select({ item.id });
}

size_t ContactList::underPointer() const noexcept
{
    const auto index { indexAt(AKApp::Get()->pointer().pos()) };
    return index && *index < m_items.size() && !m_items[*index].id.empty() ? *index : None;
}

void ContactList::pointerButtonEvent(const CZPointerButtonEvent &e)
{
    AKListView::pointerButtonEvent(e);

    if (e.button == BTN_RIGHT && e.pressed)
    {
        const size_t index { underPointer() };

        if (index != None && !m_selected.contains(m_items[index].id))
            select({ m_items[index].id }, false);

        if (onContextMenu)
            onContextMenu(index == None ? std::string() : m_items[index].id, e);
        return;
    }

    if (e.button != BTN_LEFT)
        return;

    if (!e.pressed)
    {
        const std::string pressed { std::exchange(m_pressed, {}) };
        m_canDrag = false;

        if (std::exchange(m_dragging, false))
        {
            if (scene() && scene()->pointerGrab() == this)
                scene()->setPointerGrab(nullptr);

            if (onDragEnd)
                onDragEnd(true);
        }
        else if (!pressed.empty())
            select({ pressed }, false);

        return;
    }

    const size_t index { underPointer() };

    if (index == None)
    {
        m_lastClick.clear();
        return;
    }

    auto keymap { CZCore::Get()->keymap() };
    const auto held { [&keymap](const char *mod){
        return keymap && xkb_state_mod_name_is_active(keymap->state(), mod, XKB_STATE_MODS_DEPRESSED) > 0; } };
    const std::string id { m_items[index].id };
    const auto before { m_selected };
    m_pressed.clear();

    if (held(XKB_MOD_NAME_CTRL))
    {
        if (!m_selected.erase(id))
            m_selected.insert(id);

        m_anchor = m_cursor = id;
        return changed(before);
    }

    if (held(XKB_MOD_NAME_SHIFT) && indexOf(m_anchor) != None)
    {
        const auto [first, last] { std::minmax({ indexOf(m_anchor), index }) };
        m_selected.clear();

        for (size_t i = first; i <= last; i++)
            if (!m_items[i].id.empty())
                m_selected.insert(m_items[i].id);

        m_cursor = id;
        return changed(before);
    }

    m_canDrag = true;
    m_pressPos = AKApp::Get()->pointer().pos();

    const UInt64 now { CZTime::Ms() };
    const bool twice { m_lastClick == id && now - m_lastClickMs < CZMouseSettings::DoubleClickMs() };
    m_lastClick = twice ? std::string() : id;
    m_lastClickMs = now;

    if (m_selected.contains(id) && m_selected.size() > 1)
        m_pressed = id;
    else
        select({ id }, false);

    if (twice && onOpen)
    {
        m_canDrag = false;
        onOpen(id);
    }
}

void ContactList::pointerMoveEvent(const CZPointerMoveEvent &e)
{
    AKListView::pointerMoveEvent(e);

    if (!m_canDrag)
        return;

    const SkPoint pos { AKApp::Get()->pointer().pos() };

    if (!m_dragging && SkPoint::Distance(pos, m_pressPos) < 6.f)
        return;

    // Moves keep coming outside of the list
    if (!std::exchange(m_dragging, true) && scene())
        scene()->setPointerGrab(this);

    if (onDrag)
        onDrag(pos);
}

void ContactList::cancelDrag() noexcept
{
    m_canDrag = false;
    m_pressed.clear();

    if (!std::exchange(m_dragging, false))
        return;

    if (scene() && scene()->pointerGrab() == this)
        scene()->setPointerGrab(nullptr);

    if (onDragEnd)
        onDragEnd(false);
}

void ContactList::colorSchemeEvent(const CZColorSchemeEvent &e)
{
    AKListView::colorSchemeEvent(e);
    reloadItems();
}

void ContactList::windowStateEvent(const CZWindowStateEvent &e)
{
    AKListView::windowStateEvent(e);
    reloadItems();
}

}
