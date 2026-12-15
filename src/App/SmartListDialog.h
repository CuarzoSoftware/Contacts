#ifndef CT_SMARTLISTDIALOG_H
#define CT_SMARTLISTDIALOG_H

#include <Model/Store.h>
#include <CZ/AK/Nodes/AKIconButton.h>
#include <CZ/AK/Nodes/AKText.h>
#include <CZ/AK/Nodes/AKTextInput.h>
#include <CZ/Core/CZTimer.h>
#include <CZ/Marco/Nodes/MPopUpButton.h>
#include <CZ/Marco/Roles/MDialog.h>
#include <functional>
#include <memory>
#include <vector>

namespace CT
{

/// The name and rules of a smart list: "Contains cards which match all of the following conditions".
class SmartListDialog final : public CZ::MDialog
{
public:
    /// @param done Called with it once OK is pressed.
    SmartListDialog(const SmartList &list, std::function<void(const SmartList &list)> done) noexcept;

    CZ::AKTextInput name { "Name", &content };

private:
    struct Row
    {
        Row(SmartListDialog &dialog, const Rule &rule) noexcept;
        void update(Rule::Is is) noexcept;      // What can be asked about what's chosen
        Rule rule() const noexcept;

        CZ::AKContainer box;
        CZ::MPopUpButton what { {}, &box }, is { {}, &box }, list { {}, &box };
        CZ::AKTextInput value { "", &box };
        CZ::AKContainer space { YGFlexDirectionRow, false, &box };
        CZ::AKIconButton remove { "remove", 18, &box }, add { "add", 18, &box };
    };

    void addRow(const Rule &rule, const Row *after) noexcept;
    void resize() noexcept;
    void later(std::function<void()> fn) noexcept;

    SmartList m_list;
    std::function<void(const SmartList &)> m_done;
    CZ::AKContainer m_match { YGFlexDirectionRow, false, &content };
    CZ::AKText m_before { "Contains cards which match", &m_match };
    CZ::MPopUpButton m_all { { "all", "any" }, &m_match };
    CZ::AKText m_after { "of the following conditions:", &m_match };
    CZ::AKContainer m_box { YGFlexDirectionColumn, false, &content };
    std::vector<std::unique_ptr<Row>> m_rows;
    CZ::AKButton *m_ok { nullptr };
    CZ::CZTimer m_timer;
    std::vector<std::function<void()>> m_later;
};

}

#endif // CT_SMARTLISTDIALOG_H
