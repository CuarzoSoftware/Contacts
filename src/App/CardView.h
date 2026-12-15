#ifndef CT_CARDVIEW_H
#define CT_CARDVIEW_H

#include <Model/Store.h>
#include <CZ/AK/Nodes/AKAvatar.h>
#include <CZ/AK/Nodes/AKButton.h>
#include <CZ/AK/Nodes/AKCheckBox.h>
#include <CZ/AK/Nodes/AKContainer.h>
#include <CZ/AK/Nodes/AKIconButton.h>
#include <CZ/AK/Nodes/AKInfoRow.h>
#include <CZ/AK/Nodes/AKScroll.h>
#include <CZ/AK/Nodes/AKSolidColor.h>
#include <CZ/AK/Nodes/AKText.h>
#include <CZ/AK/Nodes/AKTextInput.h>
#include <CZ/Marco/MFileChooser.h>
#include <CZ/Marco/Nodes/MPopUpButton.h>
#include <CZ/Marco/Roles/MDialog.h>
#include <CZ/Marco/Roles/MMenu.h>
#include <CZ/Core/CZTimer.h>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace CT
{

/**
 * A contact's card, like macOS Ventura's: their photo and name, the buttons to reach them, and what's
 * known about them in rows with their labels at the left. Edit turns the rows into fields, in the
 * same place.
 *
 * Used by the main window and by the ones of a single card.
 */
class CardView final : public CZ::AKContainer
{
public:
    CardView(CZ::AKNode *parent = nullptr) noexcept;
    ~CardView() noexcept;

    static constexpr float Margin { 20.f };
    static constexpr float LabelWidth { 129.f };
    static constexpr float ValueX { Margin + LabelWidth + 8.f };

    /// Shows a contact (what's being edited is saved first). Empty: @p text instead ("No Card Selected").
    void show(const std::string &id, const std::string &text = "No Card Selected") noexcept;
    const std::string &shown() const noexcept { return m_id; }

    /// Shows again what it shows (the data changed). Not while it's being edited.
    void reload() noexcept;

    /* Editing */

    bool editing() const noexcept { return m_editing; }
    void edit() noexcept;

    /// Edits a card that doesn't exist yet: it's made in @p account (and put in the list @p list) once done.
    void editNew(const std::string &account, const std::string &list) noexcept;

    /// Ends editing: saves what changed (@p keep), or forgets it.
    void finish(bool keep = true) noexcept;

    /// Adds a field to edit (editing it if it wasn't): Field, Kind or an address.
    void addField(Field field) noexcept;
    void addField(Kind kind) noexcept;
    void addAddress() noexcept;

    void choosePhoto() noexcept;

    /// Moves the keyboard to the next field (or the previous one). False: it isn't in one.
    bool focusNext(bool back) noexcept;

    /// Fills @p menu with the fields that can be added.
    void fillAddMenu(CZ::MMenu &menu) noexcept;

    std::function<void(const std::string &id)> onFinished;              ///< Done editing (empty: a new one that was left out)
    std::function<void(const CZ::CZPointerButtonEvent &e)> onAdd;       ///< The + button
    std::function<void(const CZ::CZPointerButtonEvent &e)> onShare;

    CZ::AKButton addButton { "", "add", nullptr }, editButton { "Edit", nullptr }, shareButton { "", "ios_share", nullptr };

protected:
    void layoutEvent(const CZ::CZLayoutEvent &e) override;
    void colorSchemeEvent(const CZ::CZColorSchemeEvent &e) override;

private:
    class Row;          // What's known, with its label
    class ActionButton; // A round one (message, call...)
    struct EditRow;     // A field with its label
    struct EditAddress;

    template <class T, class ...Args> T &make(Args &&...args) noexcept;
    void build() noexcept;
    void buildView(const Contact &c) noexcept;
    void buildEdit() noexcept;
    void clearPage() noexcept;
    void addLine() noexcept;
    Row &addRow(const std::string &label, const std::string &value) noexcept;
    void gather() noexcept;                     // From the fields to m_edited
    void setEditButton() noexcept;
    void updateWidths() noexcept;
    void later(std::function<void()> fn) noexcept;
    void focusLater(CZ::AKTextInput *input) noexcept;
    void saveNote(const std::string &text) noexcept;
    void customLabel(EditRow *row) noexcept;
    EditRow &addEditRow(Kind kind, const Value &value, EditRow *after = nullptr) noexcept;
    CZ::AKTextInput &addTextRow(Field field, const std::string &label, const std::string &value) noexcept;
    EditAddress &addAddressRow(const Address &a) noexcept;
    CZ::MToplevel *window() const noexcept;
    void popUp(CZ::MMenu &menu, const CZ::CZPointerButtonEvent &e) noexcept;

    std::string m_id, m_text;
    bool m_editing { false }, m_isNew { false };
    std::string m_newAccount, m_newList;
    Contact m_original, m_edited;
    std::vector<Field> m_extraFields;           // Shown though they're empty
    std::vector<Kind> m_extraKinds;
    bool m_extraAddress { false };
    std::optional<Field> m_focusField;
    std::optional<Kind> m_focusKind;
    bool m_focusAddress { false };

    CZ::AKScroll m_scroll { this };
    CZ::AKContainer m_page { YGFlexDirectionColumn, false, &m_scroll };
    CZ::AKContainer m_bar { YGFlexDirectionRow, false, this };
    CZ::AKContainer m_space { YGFlexDirectionRow, false, &m_bar };
    CZ::AKText m_message { "", this };

    // What's in the page (its nodes, made again each time)
    std::vector<std::unique_ptr<CZ::AKNode>> m_nodes;
    std::vector<CZ::AKCoreTextEditor*> m_values;
    CZ::AKText *m_nameText { nullptr };
    std::vector<std::pair<Field, CZ::AKTextInput*>> m_fieldInputs;
    CZ::AKCoreTextEditor *m_note { nullptr };
    CZ::AKCheckBox *m_company { nullptr };
    CZ::AKAvatar *m_avatar { nullptr };
    std::vector<std::unique_ptr<EditRow>> m_rows;
    std::vector<std::unique_ptr<EditAddress>> m_addresses;

    CZ::MMenu m_menu;
    CZ::MFileChooser m_chooser;
    std::unique_ptr<CZ::MDialog> m_dialog;
    CZ::CZTimer m_laterTimer;
    std::vector<std::function<void()>> m_later;
};

}

#endif // CT_CARDVIEW_H
