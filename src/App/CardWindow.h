#ifndef CT_CARDWINDOW_H
#define CT_CARDWINDOW_H

#include <App/CardView.h>
#include <CZ/AK/Nodes/AKWindowButtonGroup.h>
#include <CZ/Marco/Roles/MToplevel.h>
#include <functional>
#include <string>

namespace CT
{

/// A card on its own (Card > Open in Separate Window, or double-clicking it).
class CardWindow final : public CZ::MToplevel
{
private:
    CZ::AKSolidColor m_body { 0, this };
    CZ::AKContainer m_header { YGFlexDirectionRow, false, &m_body };
    CZ::AKWindowButtonGroup m_buttons { &m_header };

public:
    CardWindow(const std::string &id) noexcept;
    ~CardWindow() noexcept;

    /// The data changed. False: its contact is gone.
    bool reload() noexcept;

    CardView card { &m_body };

    std::function<bool(const CZ::CZKeyboardKeyEvent &e, CardView &card)> onKey; ///< The main window's shortcuts

protected:
    void keyboardKeyEvent(const CZ::CZKeyboardKeyEvent &e) override;
    void pointerButtonEvent(const CZ::CZPointerButtonEvent &e) override;
};

}

#endif // CT_CARDWINDOW_H
