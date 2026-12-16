#ifndef CT_CONTACTLIST_H
#define CT_CONTACTLIST_H

#include <Model/Store.h>
#include <CZ/AK/Nodes/AKFontIcon.h>
#include <CZ/AK/Nodes/AKSelectableList.h>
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
class ContactList final : public CZ::AKSelectableList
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

    bool has(const std::string &id) const noexcept { return model().indexOf(id) != CZ::AKSelection::None; }

    /// Selects the first one after the name @p typed.
    void jumpTo(const std::string &typed) noexcept;

private:
    std::vector<Item> m_items;
};

}

#endif // CT_CONTACTLIST_H
