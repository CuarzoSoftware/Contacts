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

ContactList::ContactList(AKNode *parent) noexcept : AKSelectableList(parent)
{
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
            row.showName(item.name, item.me, selected(item.id), activated());
        else
            row.showLetter(item.letter);
    };
}

void ContactList::setItems(std::vector<Item> items) noexcept
{
    m_items = std::move(items);
    std::vector<std::string> ids;

    for (const Item &item : m_items)
        ids.push_back(item.id); // Empty: a letter

    setRows(std::move(ids));
}

void ContactList::jumpTo(const std::string &typed) noexcept
{
    const std::string key { Fold(typed) };

    for (const Item &item : m_items)
        if (!item.id.empty() && Fold(item.name.bold).starts_with(key))
            return select({ item.id });
}

}
