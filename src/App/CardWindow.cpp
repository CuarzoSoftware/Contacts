#include <App/CardWindow.h>
#include <App/App.h>
#include <CZ/AK/AKTheme.h>
#include <CZ/Core/Events/CZKeyboardKeyEvent.h>
#include <CZ/Core/Events/CZPointerButtonEvent.h>

using namespace CZ;

namespace CT
{

CardWindow::CardWindow(const std::string &id) noexcept
{
    layout().setFlexDirection(YGFlexDirectionRow);
    layout().setWidth(475.f);
    layout().setHeight(471.f);
    setMinSize(SkISize::Make(400, 300));
    setKeyboardFocusable(true);

    m_body.layout().setFlex(1.f);
    m_body.layout().setHeightPercent(100.f);
    m_body.layout().setFlexDirection(YGFlexDirectionColumn);
    m_body.setColor(AKTheme::WindowBackground);

    m_header.layout().setHeight(36.f);
    m_header.layout().setFlexShrink(0.f);
    m_header.layout().setAlignItems(YGAlignCenter);
    m_header.layout().setPadding(YGEdgeLeft, 12.f);
    m_header.userCaps.add(UCWindowMove);

    card.layout().setFlex(1.f);
    card.addButton.setVisible(false);
    card.show(id);
    reload();
    setKeyboardFocus(true);
}

CardWindow::~CardWindow() noexcept {}

bool CardWindow::reload() noexcept
{
    const Contact *c { App::Data().contact(card.shown()) };

    if (c)
        setTitle(NameOf(*c, App::Data().settings.lastFirst).text());

    card.reload();
    return c || card.editing();
}

void CardWindow::pointerButtonEvent(const CZPointerButtonEvent &e)
{
    MToplevel::pointerButtonEvent(e);

    // A click out of a field leaves the keyboard to no one: then the shortcuts wouldn't come
    if (e.pressed && !scene().keyboardFocus())
        setKeyboardFocus(true);
}

void CardWindow::keyboardKeyEvent(const CZKeyboardKeyEvent &e)
{
    MToplevel::keyboardKeyEvent(e);

    if (e.isPressed && onKey)
        onKey(e, card);
}

}
