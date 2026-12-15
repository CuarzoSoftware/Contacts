#ifndef CT_CONTACTLIST_H
#define CT_CONTACTLIST_H

#include <Model/Store.h>
#include <CZ/AK/Nodes/AKFontIcon.h>
#include <CZ/AK/Nodes/AKListView.h>
#include <CZ/AK/Nodes/AKRoundSolidColor.h>
#include <CZ/AK/Nodes/AKSolidColor.h>
#include <CZ/AK/Nodes/AKText.h>
#include <CZ/Core/CZSignal.h>
#include <functional>
#include <set>
#include <string>
#include <vector>

namespace CT
{

/// A row of ContactList: a letter, or a contact's name.
class ContactRow final : public CZ::AKContainer
{
public:
    ContactRow() noexcept;

    static constexpr float Height { 32.f };

    void showLetter(const std::string &letter) noexcept;
    void showName(const ShownName &name, bool me, bool selected, bool active) noexcept;

private:
    CZ::AKRoundSolidColor m_fill { 0, CZ::CZBorderRadius::Make(6), this };
    CZ::AKText m_before { "", &m_fill }, m_bold { "", &m_fill }, m_after { "", &m_fill };
    CZ::AKContainer m_spacer { YGFlexDirectionRow, false, &m_fill };
    CZ::AKFontIcon m_me { "account_circle", 18, &m_fill };
    CZ::AKText m_letter { "", this };
    CZ::AKSolidColor m_line { 0, this };
};

/**
 * The contacts of what's selected in the sidebar, by the letter of the name they're sorted by.
 *
 * Several can be selected (Ctrl, Shift), and dragged to a list in the sidebar.
 */
class ContactList final : public CZ::AKListView
{
public:
    ContactList(CZ::AKNode *parent = nullptr) noexcept;

    struct Item
    {
        std::string letter;     ///< Not empty: it's the header of one
        std::string id;
        ShownName name;
        bool me { false };
    };

    /// Shows @p items (the ones selected that are still there stay so).
    void setItems(std::vector<Item> items) noexcept;
    const std::vector<Item> &items() const noexcept { return m_items; }

    /// In the order they're shown.
    std::vector<std::string> selection() const noexcept;
    void select(const std::vector<std::string> &ids, bool reveal = true) noexcept;
    void selectAll() noexcept;
    bool has(const std::string &id) const noexcept { return indexOf(id) != None; }

    /// Moves the selection (@p extend: adds to it). @p by: how many contacts.
    void move(int by, bool extend) noexcept;

    /// Selects the first one after the name @p typed.
    void jumpTo(const std::string &typed) noexcept;

    CZ::CZSignal<> onSelectionChanged;

    std::function<void(const std::string &id)> onOpen;                                          ///< Double-clicked
    std::function<void(const std::string &id, const CZ::CZPointerButtonEvent &e)> onContextMenu;   ///< Empty: none under the pointer
    std::function<void(SkPoint pos)> onDrag;        ///< Of the selected ones, while it moves (surface coordinates)
    std::function<void(bool done)> onDragEnd;

    void cancelDrag() noexcept;

protected:
    void pointerButtonEvent(const CZ::CZPointerButtonEvent &e) override;
    void pointerMoveEvent(const CZ::CZPointerMoveEvent &e) override;
    void colorSchemeEvent(const CZ::CZColorSchemeEvent &e) override;
    void windowStateEvent(const CZ::CZWindowStateEvent &e) override;

private:
    static constexpr size_t None { SIZE_MAX };
    size_t indexOf(const std::string &id) const noexcept;
    size_t underPointer() const noexcept;
    void changed(const std::set<std::string> &before) noexcept;

    std::vector<Item> m_items;
    std::set<std::string> m_selected;
    std::string m_anchor, m_cursor;     // Where a selection of several starts, and ends
    std::string m_pressed;              // Selected already: only it once released (it may be dragged)
    SkPoint m_pressPos {};
    bool m_canDrag { false }, m_dragging { false };
    std::string m_lastClick;
    CZ::UInt64 m_lastClickMs { 0 };
};

}

#endif // CT_CONTACTLIST_H
