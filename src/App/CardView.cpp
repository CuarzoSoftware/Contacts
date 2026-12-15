#include <App/CardView.h>
#include <App/App.h>
#include <CZ/AK/AKApp.h>
#include <CZ/AK/AKScene.h>
#include <CZ/AK/AKTheme.h>
#include <CZ/AK/Nodes/AKFontIcon.h>
#include <CZ/Marco/Nodes/MMenuAction.h>
#include <CZ/Marco/Roles/MHelpTag.h>
#include <CZ/Marco/Roles/MToplevel.h>
#include <CZ/Core/Events/CZColorSchemeEvent.h>
#include <CZ/Core/Events/CZLayoutEvent.h>
#include <CZ/Core/Events/CZPointerButtonEvent.h>
#include <linux/input-event-codes.h>
#include <algorithm>
#include <cmath>

using namespace CZ;

namespace CT
{

static constexpr float FontSize { 13.f };
static constexpr float PhotoSize { 64.f };
static constexpr float BarHeight { 62.f };

/// "Birthday" as a label: "birthday".
static std::string LabelName(Field field) noexcept
{
    return Lower(FieldName(field));
}

/// Dates are kept as "1990-03-01", and shown as "March 1, 1990".
static std::string ShownDate(const std::string &text) noexcept
{
    const auto date { Date::Parse(text) };
    return date ? date->shown() : text;
}

static std::string UrlEncode(const std::string &s) noexcept
{
    static constexpr char Hex[] { "0123456789ABCDEF" };
    std::string out;

    for (const char ch : s)
    {
        const uint8_t c { uint8_t(ch) };

        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '.' || c == '_' || c == '@' || c == '+')
            out += ch;
        else
            ((out += '%') += Hex[c >> 4]) += Hex[c & 15];
    }

    return out;
}

static std::string PhoneUri(const std::string &scheme, const std::string &number) noexcept
{
    std::string digits;

    for (const char c : number)
        if ((c >= '0' && c <= '9') || c == '+' || c == '*' || c == '#')
            digits += c;

    return scheme + ":" + UrlEncode(digits);
}

/* --------------------------------------------- Row --------------------------------------------- */

class CardView::Row final : public AKInfoRow
{
public:
    Row(const std::string &title, const std::string &text, AKNode *parent) noexcept : AKInfoRow(title, text, parent)
    {
        setFontSize(CT::FontSize);
        setLabelWidth(LabelWidth);
        layout().setGap(YGGutterColumn, ValueX - Margin - LabelWidth);
        layout().setPadding(YGEdgeVertical, 3.f);
        labelColumn.setInputRegion(nullptr);
        label.setInputRegion(nullptr);
    }

    /// Its label was clicked: shows what can be done with it.
    std::function<void(const CZPointerButtonEvent &e)> onLabel;

protected:
    void pointerButtonEvent(const CZPointerButtonEvent &e) override
    {
        AKInfoRow::pointerButtonEvent(e);

        if (onLabel && !e.pressed && e.button == BTN_LEFT && label.worldRect().contains(int(AKApp::Get()->pointer().pos().x()), int(AKApp::Get()->pointer().pos().y())))
            onLabel(e);
    }

    void colorSchemeEvent(const CZColorSchemeEvent &e) override
    {
        AKInfoRow::colorSchemeEvent(e);
        label.setTextColor(AKTheme::SecondaryLabel);
    }
};

/* ----------------------------------------- ActionButton ----------------------------------------- */

class CardView::ActionButton final : public AKContainer
{
public:
    ActionButton(const std::string &icon, const std::string &text, bool enabled, AKNode *parent) noexcept :
        AKContainer(YGFlexDirectionColumn, false, parent), m_icon(icon, 16, &m_circle), m_enabled(enabled)
    {
        const SkRegion empty;
        layout().setWidth(68.f);
        layout().setAlignItems(YGAlignCenter);
        layout().setGap(YGGutterRow, 5.f);

        m_circle.layout().setWidth(28.f);
        m_circle.layout().setHeight(28.f);
        m_circle.layout().setAlignItems(YGAlignCenter);
        m_circle.layout().setJustifyContent(YGJustifyCenter);
        m_icon.setInputRegion(&empty);
        m_text.setText(text);
        m_text.setFontSize(11.f);
        updateColors();
    }

    std::function<void()> onClick;

protected:
    void pointerButtonEvent(const CZPointerButtonEvent &e) override
    {
        AKContainer::pointerButtonEvent(e);

        if (!m_enabled || e.button != BTN_LEFT)
            return;

        const bool click { m_pressed && !e.pressed && isPointerOver() };
        m_pressed = e.pressed;
        updateColors();

        if (click && onClick)
            onClick();
    }

    void colorSchemeEvent(const CZColorSchemeEvent &e) override
    {
        AKContainer::colorSchemeEvent(e);
        updateColors();
    }

private:
    void updateColors() noexcept
    {
        const auto scheme { colorScheme() };
        m_circle.setBackgroundColor(m_enabled ? AKTheme::ControlAccent.resolve(scheme) : AKTheme::ControlColor.resolve(scheme));
        m_circle.setStrokeWidth(m_enabled ? 0 : 1);
        m_circle.setStrokeColor(AKTheme::Separator.resolve(scheme));
        m_circle.setOpacity(m_pressed ? 0.7f : 1.f);
        m_icon.setColor(m_enabled ? SK_ColorWHITE : AKTheme::TertiaryLabel.resolve(scheme));
        m_text.setTextColor(m_enabled ? AKTheme::ControlAccent : AKTheme::TertiaryLabel);
    }

    AKRoundSolidColor m_circle { 0, CZBorderRadius::Make(14), this };
    AKFontIcon m_icon;
    AKText m_text { "", this };
    bool m_enabled, m_pressed { false };
};

/* ------------------------------------------- EditRow ------------------------------------------- */

/// "⊖ mobile ⌄ | Phone"
struct CardView::EditRow
{
    EditRow(Kind kind, const Value &value, AKNode *parent) noexcept : kind(kind), row(YGFlexDirectionRow, false, parent)
    {
        row.layout().setAlignItems(YGAlignCenter);
        row.layout().setFlexShrink(0.f);
        left.layout().setWidth(LabelWidth);
        left.layout().setFlexShrink(0.f);
        left.layout().setAlignItems(YGAlignCenter);
        left.layout().setJustifyContent(YGJustifyFlexEnd);
        left.layout().setGap(YGGutterColumn, 2.f);
        remove.icon.setSize(16);
        remove.setIconColor(AKTheme::SystemRed);
        label.setLabelColor(AKTheme::SecondaryLabel);
        label.label.setTruncates(true);
        label.label.layout().setFlexShrink(1.f);
        label.layout().setFlexShrink(1.f);
        label.layout().setPadding(YGEdgeRight, 0.f);
        setLabel(value.label.empty() ? KindLabels(kind).front() : value.label);

        input.setPlain(true);
        input.layout().setFlexGrow(1.f);
        input.layout().setFlexShrink(1.f);
        input.layout().setMargin(YGEdgeLeft, 2.f);
        input.setPlaceholder(KindName(kind));
        input.setText(kind == Kind::Date ? ShownDate(value.value) : value.value);
    }

    void setLabel(const std::string &text) noexcept
    {
        std::vector<std::string> items { KindLabels(kind) };

        if (std::find(items.begin(), items.end(), text) == items.end())
            items.push_back(text);

        const size_t index { size_t(std::find(items.begin(), items.end(), text) - items.begin()) };
        chosen = text;
        items.push_back("Custom…");
        label.setItems(items, index);
    }

    Value value() const noexcept
    {
        std::string text { input.text() };

        if (kind == Kind::Date)
            if (const auto date { Date::FromUser(text) })
                text = date->text();

        return { chosen, text };
    }

    Kind kind;
    std::string chosen;
    AKContainer row;
    AKContainer left { YGFlexDirectionRow, false, &row };
    AKIconButton remove { "remove_circle", 18, &left };
    MPopUpButton label { {}, &left };
    AKTextInput input { "", &row };
};

struct CardView::EditAddress
{
    EditAddress(const Address &a, AKNode *parent) noexcept : head(Kind::Email, { a.label.empty() ? "home" : a.label, "" }, parent), lines(YGFlexDirectionColumn, false, &head.row)
    {
        head.row.layout().setAlignItems(YGAlignFlexStart);
        head.left.layout().setHeight(AKTextInput::Height);
        head.input.setVisible(false);
        lines.layout().setFlexGrow(1.f);
        lines.layout().setFlexShrink(1.f);
        lines.layout().setMargin(YGEdgeLeft, 2.f);

        // The street may have several lines
        for (size_t start = 0; start <= a.street.size(); )
        {
            const size_t end { std::min(a.street.find('\n', start), a.street.size()) };
            add("Street", a.street.substr(start, end - start));
            start = end + 1;
        }

        if (!a.street.empty())
            add("Street", "");

        streets = inputs.size();
        add("City", a.city);
        add("State", a.state);
        add("ZIP", a.zip);
        add("Country", a.country);
    }

    void add(const std::string &name, const std::string &text) noexcept
    {
        auto &input { inputs.emplace_back(std::make_unique<AKTextInput>(name, &lines)) };
        input->setPlain(true);
        input->setText(text);
    }

    Address value() const noexcept
    {
        Address a;
        a.label = head.chosen;

        for (size_t i = 0; i < streets; i++)
            if (const std::string line { Trim(inputs[i]->text()) }; !line.empty())
                a.street += (a.street.empty() ? "" : "\n") + line;

        a.city = inputs[streets]->text();
        a.state = inputs[streets + 1]->text();
        a.zip = inputs[streets + 2]->text();
        a.country = inputs[streets + 3]->text();
        return a;
    }

    EditRow head;
    AKContainer lines;
    std::vector<std::unique_ptr<AKTextInput>> inputs;
    size_t streets { 0 };
};

/* ------------------------------------------- CardView ------------------------------------------- */

CardView::CardView(AKNode *parent) noexcept : AKContainer(YGFlexDirectionColumn, false, parent)
{
    m_laterTimer.setCallback([this](CZTimer*){
        for (auto &fn : std::exchange(m_later, {}))
            fn();
    });

    // The window is dragged by the empty space at the top (there's no title bar)
    for (AKNode *node : std::initializer_list<AKNode*>{ this, &m_scroll, m_scroll.slot(), &m_page })
        node->userCaps.add(UCWindowMove);

    m_scroll.layout().setFlex(1.f);
    m_scroll.verticalBar().setRailVisible(false);
    m_page.layout().setWidthPercent(100.f);
    m_page.layout().setPadding(YGEdgeHorizontal, Margin);
    m_page.layout().setPadding(YGEdgeTop, 20.f);
    m_page.layout().setPadding(YGEdgeBottom, 10.f);
    m_page.layout().setFlexShrink(0.f);

    m_bar.layout().setHeight(BarHeight);
    m_bar.layout().setFlexShrink(0.f);
    m_bar.layout().setAlignItems(YGAlignCenter);
    m_bar.layout().setPadding(YGEdgeHorizontal, Margin);
    m_bar.layout().setGap(YGGutterColumn, 8.f);
    m_space.layout().setFlexGrow(1.f);

    for (AKButton *button : { &addButton, &editButton, &shareButton })
    {
        // Plain ones, with an edge
        button->setParent(&m_bar);
        button->setBackgroundColor(AKTheme::ControlColor);
        button->setContentColor(AKTheme::ControlText);
        button->setStrokeWidth(1);
        button->setStrokeColor(AKTheme::Separator.resolve(colorScheme()));
        button->layout().setHeight(22.f);
        button->layout().setWidth(button == &editButton ? 71.f : 39.f);
    }

    addButton.textNode().setVisible(false);
    shareButton.textNode().setVisible(false);
    m_space.insertAfter(&addButton);

    addButton.onClick.subscribe(this, [this](const CZPointerButtonEvent &e){ if (onAdd) onAdd(e); });
    shareButton.onClick.subscribe(this, [this](const CZPointerButtonEvent &e){ if (onShare) onShare(e); });
    editButton.onClick.subscribe(this, [this](const auto &){ later([this]{ m_editing ? finish() : edit(); }); });
    MHelpTag::Set(&addButton, "Add a Card, a List or a Field");
    MHelpTag::Set(&shareButton, "Share");

    m_message.layout().setPositionType(YGPositionTypeAbsolute);
    m_message.setFontSize(17.f);
    m_message.setFontStyle(SkFontStyle(SkFontStyle::kSemiBold_Weight, SkFontStyle::kNormal_Width, SkFontStyle::kUpright_Slant));
    m_message.setTextColor(AKTheme::TertiaryLabel);

    show({});
}

CardView::~CardView() noexcept
{
    if (m_editing)
        finish();

    m_dialog.reset();
    clearPage();
}

template <class T, class ...Args>
T &CardView::make(Args &&...args) noexcept
{
    auto node { std::make_unique<T>(std::forward<Args>(args)...) };
    T &ref { *node };
    m_nodes.emplace_back(std::move(node));
    return ref;
}

void CardView::later(std::function<void()> fn) noexcept
{
    m_later.emplace_back(std::move(fn));
    m_laterTimer.start(0); // Also from one of them (the timer is running then)
}

MToplevel *CardView::window() const noexcept
{
    return scene() ? dynamic_cast<MToplevel*>(scene()->window()) : nullptr;
}

void CardView::popUp(MMenu &menu, const CZPointerButtonEvent &e) noexcept
{
    MToplevel *parent { window() };

    if (!parent)
        return;

    const SkPoint p { AKApp::Get()->pointer().pos() };
    menu.setMapped(false);
    menu.setParent(parent);
    menu.layout().setWidthAuto();
    menu.layout().setHeightAuto();
    menu.setAnchorRect(SkIRect::MakeXYWH(int(p.x()) - parent->worldRect().x(), int(p.y()) - parent->worldRect().y(), 1, 1));
    menu.setAnchor(MPopup::Anchor::BottomRight);
    menu.setGravity(MPopup::Gravity::BottomRight);
    menu.setConstraintAdjustment(MPopup::SlideX | MPopup::SlideY | MPopup::FlipX | MPopup::FlipY | MPopup::ResizeY);
    menu.setOffset(0, 0);
    menu.setGrab(&e);
    menu.setMapped(true);
}

void CardView::setEditButton() noexcept
{
    const bool some { m_editing || App::Data().contact(m_id) };
    editButton.textNode().setText(m_editing ? "Done" : "Edit");
    editButton.setEnabled(m_editing || App::Data().editable(m_id));
    editButton.setVisible(some);
    shareButton.setVisible(some);
    shareButton.setEnabled(!m_isNew);
    m_message.setText(m_text);
    m_message.setVisible(!some);
}

void CardView::show(const std::string &id, const std::string &text) noexcept
{
    if (m_editing)
    {
        if (id == m_id && !m_isNew)
            return;

        finish();
    }

    const bool same { id == m_id };
    m_id = id;
    m_text = text;
    build();

    if (!same)
        m_scroll.setOffsetY(0);
}

void CardView::reload() noexcept
{
    // What's being written isn't touched
    if (m_editing || (m_note && m_note->editing()))
        return;

    build();
}

void CardView::clearPage() noexcept
{
    m_rows.clear();
    m_addresses.clear();
    m_values.clear();
    m_fieldInputs.clear();
    m_note = nullptr;
    m_company = nullptr;
    m_avatar = nullptr;
    m_nameText = nullptr;

    // Children before their parents
    while (!m_nodes.empty())
        m_nodes.pop_back();
}

void CardView::build() noexcept
{
    clearPage();
    setEditButton();

    if (m_editing)
        buildEdit();
    else if (const Contact *c { App::Data().contact(m_id) })
        buildView(*c);

    updateWidths();
}

void CardView::addLine() noexcept
{
    auto &line { make<AKSolidColor>(0, &m_page) };
    line.setColor(AKTheme::Separator);
    line.layout().setHeight(1.f);
    line.layout().setFlexShrink(0.f);
    line.layout().setMargin(YGEdgeVertical, 1.f);
}

CardView::Row &CardView::addRow(const std::string &label, const std::string &value) noexcept
{
    auto &row { make<Row>(label, value, &m_page) };
    m_values.push_back(&row.value);
    return row;
}

/* ------------------------------------------- Viewing ------------------------------------------- */

void CardView::buildView(const Contact &c) noexcept
{
    auto &head { make<AKContainer>(YGFlexDirectionRow, false, &m_page) };
    head.layout().setPadding(YGEdgeLeft, LabelWidth - PhotoSize);
    head.layout().setAlignItems(YGAlignCenter);
    head.layout().setFlexShrink(0.f);
    head.layout().setGap(YGGutterColumn, 10.f);
    head.userCaps.add(UCWindowMove);

    auto &avatar { make<AKAvatar>(int(PhotoSize), &head) };
    avatar.userCaps.add(UCWindowMove);
    avatar.setPicture(App::PhotoImage(c));

    if (c.company && !c.photo)
        avatar.icon.setIconFromName("business");

    auto &names { make<AKContainer>(YGFlexDirectionColumn, false, &head) };
    names.layout().setFlexShrink(1.f);
    names.layout().setGap(YGGutterRow, 2.f);
    names.userCaps.add(UCWindowMove);

    auto &name { make<AKCoreTextEditor>(FullName(c, App::Data().settings.lastFirst), &names) };
    name.setFontSize(15.f);
    name.setTextColor(AKTheme::Label);
    name.setSelectionColor(AKTheme::SelectedTextBackground);
    m_values.push_back(&name);

    // What else is known of who they are
    std::vector<std::string> lines;
    const auto join { [](std::initializer_list<std::string> parts, const char *with){
        std::string out;

        for (const std::string &part : parts)
            if (!part.empty())
                out += (out.empty() ? "" : with) + part;

        return out;
    } };

    if (!c.company || c[Field::Company].empty())
    {
        lines.push_back(join({ c[Field::PhoneticFirst], c[Field::PhoneticLast] }, " "));
        lines.push_back(c[Field::Nickname].empty() ? "" : "“" + c[Field::Nickname] + "”");
        lines.push_back(c[Field::Maiden].empty() ? "" : "(" + c[Field::Maiden] + ")");
        lines.push_back(join({ c[Field::JobTitle], c[Field::Department] }, " — "));

        if (FullName(c) != c[Field::Company])
            lines.push_back(c[Field::Company]);
    }
    else
        lines.push_back(join({ c[Field::First], c[Field::Last] }, " "));

    for (const std::string &line : lines)
        if (!line.empty())
        {
            auto &text { make<AKCoreTextEditor>(line, &names) };
            text.setFontSize(11.f);
            text.setTextColor(AKTheme::SecondaryLabel);
            text.setSelectionColor(AKTheme::SelectedTextBackground);
            m_values.push_back(&text);
        }

    // The buttons
    auto &actions { make<AKContainer>(YGFlexDirectionRow, false, &m_page) };
    actions.layout().setPadding(YGEdgeLeft, LabelWidth - 48.f);
    actions.layout().setMargin(YGEdgeTop, 20.f);
    actions.layout().setMargin(YGEdgeBottom, 22.f);
    actions.layout().setFlexShrink(0.f);

    const std::string phone { c[Kind::Phone].empty() ? "" : c[Kind::Phone].front().value };
    const std::string phoneLabel { phone.empty() ? "call" : c[Kind::Phone].front().label };
    const std::string email { c[Kind::Email].empty() ? "" : c[Kind::Email].front().value };

    make<ActionButton>("chat_bubble", "message", !phone.empty() && App::CanOpen("sms"), &actions).onClick = [phone]{ App::Open(PhoneUri("sms", phone)); };
    make<ActionButton>("call", phoneLabel, !phone.empty() && App::CanOpen("tel"), &actions).onClick = [phone]{ App::Open(PhoneUri("tel", phone)); };
    make<ActionButton>("videocam", "video", false, &actions);
    make<ActionButton>("mail", "mail", !email.empty() && App::CanOpen("mailto"), &actions).onClick = [email]{ App::Open("mailto:" + UrlEncode(email)); };

    // What's known
    using Action = std::pair<std::string, std::function<void()>>;
    bool first { true };
    const auto group { [&]{ if (!std::exchange(first, false)) addLine(); } };
    const auto row { [&](const std::string &label, const std::string &value, std::vector<Action> actions){
        actions.emplace_back("Copy", [value]{ App::Copy(value); });
        Row &r { addRow(label, value) };
        r.onLabel = [this, actions](const CZPointerButtonEvent &e){
            m_menu.clear();

            for (const auto &[title, run] : actions)
                m_menu.addAction(title, run);

            popUp(m_menu, e);
        };
        r.label.setCursor(CZCursorShape::Pointer);
    } };

    for (const Kind kind : { Kind::Phone, Kind::Email, Kind::Url, Kind::Date, Kind::Related, Kind::Social, Kind::Message })
    {
        if (kind == Kind::Date && !c[Field::Birthday].empty())
        {
            group();
            row(LabelName(Field::Birthday), ShownDate(c[Field::Birthday]), {});
        }

        if (c[kind].empty())
            continue;

        group();

        for (const Value &v : c[kind])
        {
            std::vector<Action> actions;
            const std::string value { v.value };

            if (kind == Kind::Phone && App::CanOpen("tel"))
                actions.emplace_back("Call", [value]{ App::Open(PhoneUri("tel", value)); });

            if (kind == Kind::Phone && App::CanOpen("sms"))
                actions.emplace_back("Send Message", [value]{ App::Open(PhoneUri("sms", value)); });

            if (kind == Kind::Email && App::CanOpen("mailto"))
                actions.emplace_back("Send Email", [value]{ App::Open("mailto:" + UrlEncode(value)); });

            // Only web pages: a card could have any other thing in it
            if (kind == Kind::Url)
                if (const std::string low { Lower(value) }; low.starts_with("http://") || low.starts_with("https://") || low.find(':') == std::string::npos)
                    actions.emplace_back("Open URL", [value, low]{ App::Open(low.starts_with("http") ? value : "https://" + value); });

            row(v.label, kind == Kind::Date ? ShownDate(value) : value, std::move(actions));
        }
    }

    for (const Address &a : c.addresses)
    {
        group();
        std::string query { a.text() };
        std::replace(query.begin(), query.end(), '\n', ' ');
        row(a.label, a.text(), { { "Open in Maps", [query]{ App::Open("https://www.openstreetmap.org/search?query=" + UrlEncode(query)); } } });
    }

    // Written right here, without editing the card
    group();
    Row &note { addRow("note", c[Field::Note]) };
    m_note = &note.value;

    if (App::Data().editable(c.id))
    {
        note.value.setEditable(true);
        note.value.setMultiline(true);
        note.value.setCursor(CZCursorShape::Text);
        note.value.onEditingFinished.subscribe(this, [this]{
            later([this, id { m_id }, text { m_note ? m_note->text() : std::string() }]{
                if (id == m_id && m_note)
                    saveNote(text);
            });
        });
    }
}

void CardView::saveNote(const std::string &text) noexcept
{
    const Contact *c { App::Data().contact(m_id) };

    if (!c || (*c)[Field::Note] == Trim(text))
        return;

    App::Edit("Edit Note", [id { m_id }, text](Store &store){
        if (Contact *c { store.contact(id) })
            (*c)[Field::Note] = Trim(text);
    });
}

/* ------------------------------------------- Editing ------------------------------------------- */

void CardView::edit() noexcept
{
    const Contact *c { App::Data().contact(m_id) };

    if (m_editing || !c || !App::Data().editable(m_id))
        return;

    if (m_note)
        saveNote(m_note->text());

    m_editing = true;
    m_isNew = false;
    m_original = m_edited = *App::Data().contact(m_id);
    m_extraFields.clear();
    m_extraKinds.clear();
    m_extraAddress = false;
    m_focusField = m_original.company ? Field::Company : Field::First;
    build();
}

void CardView::editNew(const std::string &account, const std::string &list) noexcept
{
    if (m_editing)
        finish();

    m_id.clear();
    m_editing = m_isNew = true;
    m_newAccount = account;
    m_newList = list;
    m_original = m_edited = {};
    m_extraFields.clear();
    m_extraKinds.clear();
    m_extraAddress = false;
    m_focusField = Field::First;
    build();
    m_scroll.setOffsetY(0);
}

void CardView::finish(bool keep) noexcept
{
    if (!m_editing)
        return;

    if (keep)
        gather();

    m_edited.clean();
    m_editing = false;
    std::string done { m_id };

    if (keep && m_isNew)
    {
        done.clear();

        if (!m_edited.empty())
            App::Edit("New Card", [&](Store &store){
                const Contact &c { store.add(m_newAccount, m_edited) };
                done = c.id;

                if (List *l { store.list(m_newList) }; l && l->account == c.account && store.editable(l->id))
                    l->members.push_back(c.uid);
            });
    }
    else if (keep && !(m_edited == m_original))
    {
        // It may have changed meanwhile, or be gone
        const std::string account { m_original.account };
        App::Edit("Edit Card", [&](Store &store){
            if (Contact *now { store.contact(m_id) })
                *now = ApplyChanges(m_original, m_edited, *now);
            else
                done = store.add(account, m_edited).id;
        });
    }

    m_isNew = false;
    m_id = done;
    build();

    if (onFinished)
        onFinished(done);
}

void CardView::gather() noexcept
{
    const auto &fields { m_fieldInputs };

    for (const auto &[field, input] : fields)
    {
        std::string text { input->text() };

        if (field == Field::Birthday)
        {
            // Something that isn't a date: as it was
            const auto date { Date::FromUser(text) };
            text = date ? date->text() : Trim(text).empty() ? std::string() : m_original[field];
        }

        m_edited[field] = text;
    }

    if (m_note)
        m_edited[Field::Note] = m_note->text();

    if (m_company)
        m_edited.company = m_company->checked();

    for (auto &list : m_edited.values)
        list.clear();

    for (const auto &row : m_rows)
        if (Value v { row->value() }; !Trim(v.value).empty())
            m_edited[row->kind].push_back(std::move(v));

    m_edited.addresses.clear();

    for (const auto &a : m_addresses)
        if (Address value { a->value() }; !value.empty())
            m_edited.addresses.push_back(std::move(value));
}

AKTextInput &CardView::addTextRow(Field field, const std::string &label, const std::string &value) noexcept
{
    auto &row { make<AKContainer>(YGFlexDirectionRow, false, &m_page) };
    row.layout().setAlignItems(YGAlignCenter);
    row.layout().setFlexShrink(0.f);
    auto &left { make<AKContainer>(YGFlexDirectionRow, false, &row) };
    left.layout().setWidth(LabelWidth);
    left.layout().setFlexShrink(0.f);
    left.layout().setJustifyContent(YGJustifyFlexEnd);
    auto &text { make<AKText>(label, &left) };
    text.setFontSize(CT::FontSize);
    text.setTextColor(AKTheme::SecondaryLabel);
    auto &input { make<AKTextInput>(FieldName(field), &row) };
    input.setPlain(true);
    input.layout().setFlexGrow(1.f);
    input.layout().setFlexShrink(1.f);
    input.layout().setMargin(YGEdgeLeft, 2.f);
    input.setText(value);
    m_fieldInputs.emplace_back(field, &input);
    return input;
}

CardView::EditRow &CardView::addEditRow(Kind kind, const Value &value, EditRow *after) noexcept
{
    auto at { m_rows.end() };

    if (after)
        at = std::find_if(m_rows.begin(), m_rows.end(), [after](const auto &r){ return r.get() == after; }) + 1;

    EditRow *row { m_rows.insert(at, std::make_unique<EditRow>(kind, value, &m_page))->get() };

    if (after)
        row->row.insertAfter(&after->row);

    row->remove.setVisible(!value.value.empty());
    row->remove.onClick.subscribe(this, [this, row](const auto &){
        later([this, row]{
            const auto it { std::find_if(m_rows.begin(), m_rows.end(), [row](const auto &r){ return r.get() == row; }) };

            if (it != m_rows.end() && !row->input.text().empty())
                m_rows.erase(it);
        });
    });

    row->input.onTextChanged.subscribe(this, [this, row](const std::string &text){
        row->remove.setVisible(!text.empty());

        // Written in the last one of its kind: another one below it
        if (text.empty())
            return;

        for (const auto &r : m_rows)
            if (r->kind == row->kind && r->input.text().empty())
                return;

        EditRow *last { row };
        size_t count { 0 };

        for (const auto &r : m_rows)
            if (r->kind == row->kind)
            {
                last = r.get();
                count++;
            }

        // With the next label ("mobile", then "home"...)
        const auto &labels { KindLabels(row->kind) };
        const size_t next { row->kind == Kind::Phone && count == 1 ? 2 : count };
        addEditRow(row->kind, { labels[std::min(next, labels.size() - 1)], "" }, last);
    });

    row->label.onSelected.subscribe(this, [this, row](size_t index){
        if (index + 1 < row->label.items().size())
            row->chosen = row->label.items()[index];
        else
            later([this, row]{ customLabel(row); });
    });

    row->input.onSubmit.subscribe(this, [this](const std::string &){ focusNext(false); });

    if (kind == Kind::Date)
        row->input.editor.onEditingFinished.subscribe(this, [row]{
            if (const auto date { Date::FromUser(row->input.text()) }; date && date->shown() != row->input.text())
                row->input.setText(date->shown());
        });

    return *row;
}

void CardView::customLabel(EditRow *row) noexcept
{
    const auto there { [this, row]{
        return std::any_of(m_rows.begin(), m_rows.end(), [row](const auto &r){ return r.get() == row; }) ||
               std::any_of(m_addresses.begin(), m_addresses.end(), [row](const auto &a){ return &a->head == row; }); } };
    MToplevel *parent { window() };

    if (!there() || !parent)
        return;

    m_dialog = std::make_unique<MDialog>("Add a custom label");
    MDialog &d { *m_dialog };
    auto &name { d.own(std::make_unique<AKTextInput>("Label", &d.content)) };

    d.addButton("Cancel", MDialog::Role::Cancel, [this, row, there]{
        if (there())
            row->setLabel(row->chosen); // As it was
        return true;
    });
    d.addButton("OK", MDialog::Role::Default, [this, row, there, &name]{
        if (there())
            row->setLabel(Trim(name.text()).empty() ? row->chosen : Trim(name.text()));
        return true;
    });
    name.onSubmit.subscribe(&d, [this](const std::string &){ later([this]{ if (m_dialog && m_dialog->mapped()) m_dialog->accept(); }); });
    name.onCancel.subscribe(&d, [this]{ later([this]{ if (m_dialog && m_dialog->mapped()) m_dialog->reject(); }); });
    d.open(*parent);
    name.focus();
}

CardView::EditAddress &CardView::addAddressRow(const Address &a) noexcept
{
    EditAddress *e { m_addresses.emplace_back(std::make_unique<EditAddress>(a, &m_page)).get() };
    e->head.remove.setVisible(!a.empty());
    e->head.remove.onClick.subscribe(this, [this, e](const auto &){
        later([this, e]{ std::erase_if(m_addresses, [e](const auto &x){ return x.get() == e && !x->value().empty(); }); });
    });

    e->head.label.onSelected.subscribe(this, [this, e](size_t index){
        if (index + 1 < e->head.label.items().size())
            e->head.chosen = e->head.label.items()[index];
        else
            later([this, e]{ customLabel(&e->head); });
    });

    for (auto &input : e->inputs)
    {
        input->onTextChanged.subscribe(this, [e](const std::string &){ e->head.remove.setVisible(!e->value().empty()); });
        input->onSubmit.subscribe(this, [this](const std::string &){ focusNext(false); });
    }

    return *e;
}

void CardView::buildEdit() noexcept
{
    const Contact &c { m_edited };
    const auto extra { [this](Field f){ return std::find(m_extraFields.begin(), m_extraFields.end(), f) != m_extraFields.end(); } };

    auto &head { make<AKContainer>(YGFlexDirectionRow, false, &m_page) };
    head.layout().setPadding(YGEdgeLeft, LabelWidth - PhotoSize);
    head.layout().setFlexShrink(0.f);
    head.layout().setMargin(YGEdgeBottom, 14.f);
    head.userCaps.add(UCWindowMove);

    auto &photo { make<AKContainer>(YGFlexDirectionColumn, false, &head) };
    photo.layout().setAlignItems(YGAlignCenter);
    photo.layout().setFlexShrink(0.f);
    photo.layout().setGap(YGGutterRow, 4.f);
    auto &avatar { make<AKAvatar>(int(PhotoSize), &photo) };
    avatar.setPicture(App::PhotoImage(c));
    m_avatar = &avatar;

    auto &change { make<AKButton>("edit", &photo) };
    change.setBackgroundColor(CZAdaptiveColor(SK_ColorTRANSPARENT));
    change.setAutoContentColor(false);
    change.setContentColor(AKTheme::ControlAccent);
    change.textNode().setFontSize(11.f);
    change.layout().setHeight(18.f);
    change.onClick.subscribe(this, [this](const CZPointerButtonEvent &e){
        m_menu.clear();
        m_menu.addAction("Choose Photo…", [this]{ later([this]{ choosePhoto(); }); });
        m_menu.addAction("Remove Photo", [this]{ later([this]{
            if (m_editing && m_avatar)
            {
                m_edited.photo = {};
                m_avatar->setPicture(nullptr);
            }
        }); }, m_edited.photo || !m_edited.photo.url.empty());
        popUp(m_menu, e);
    });

    auto &names { make<AKContainer>(YGFlexDirectionColumn, false, &head) };
    names.layout().setFlexGrow(1.f);
    names.layout().setFlexShrink(1.f);
    names.layout().setMargin(YGEdgeLeft, 2.f);

    for (const Field field : { Field::Prefix, Field::First, Field::PhoneticFirst, Field::Middle, Field::PhoneticLast, Field::Last, Field::Maiden,
                               Field::Suffix, Field::Nickname, Field::JobTitle, Field::Department, Field::Company })
    {
        if (field != Field::First && field != Field::Last && field != Field::Company && c[field].empty() && !extra(field))
            continue;

        auto &input { make<AKTextInput>(FieldName(field), &names) };
        input.setPlain(true);
        input.setText(c[field]);
        input.onSubmit.subscribe(this, [this](const std::string &){ focusNext(false); });
        m_fieldInputs.emplace_back(field, &input);
    }

    auto &company { make<AKCheckBox>("Company", c.company, &names) };
    company.layout().setMargin(YGEdgeLeft, 6.f);
    company.layout().setMargin(YGEdgeTop, 4.f);
    m_company = &company;

    for (const Kind kind : { Kind::Phone, Kind::Email, Kind::Url, Kind::Date, Kind::Related, Kind::Social, Kind::Message })
    {
        if (kind == Kind::Date)
        {
            auto &birthday { addTextRow(Field::Birthday, LabelName(Field::Birthday), ShownDate(c[Field::Birthday])) };
            birthday.setPlaceholder("Birthday");
            birthday.onSubmit.subscribe(this, [this](const std::string &){ focusNext(false); });
            birthday.editor.onEditingFinished.subscribe(this, [input { &birthday }]{
                if (const auto date { Date::FromUser(input->text()) }; date && date->shown() != input->text())
                    input->setText(date->shown());
            });
            addLine();
        }

        const bool usual { kind == Kind::Phone || kind == Kind::Email || kind == Kind::Url };

        if (!usual && c[kind].empty() && std::find(m_extraKinds.begin(), m_extraKinds.end(), kind) == m_extraKinds.end())
            continue;

        for (const Value &v : c[kind])
            addEditRow(kind, v);

        const auto &labels { KindLabels(kind) };
        const size_t next { kind == Kind::Phone && c[kind].size() == 1 ? 2 : c[kind].size() };
        addEditRow(kind, { labels[std::min(next, labels.size() - 1)], "" });
        addLine();
    }

    for (const Address &a : c.addresses)
        addAddressRow(a);

    if (c.addresses.empty() || m_extraAddress)
        addAddressRow({ c.addresses.empty() ? "home" : "work", "", "", "", "", "" });

    addLine();
    Row &note { addRow("note", c[Field::Note]) };
    note.value.setEditable(true);
    note.value.setMultiline(true);
    note.value.setCursor(CZCursorShape::Text);
    m_note = &note.value;

    // Where to write first
    for (const auto &[field, input] : m_fieldInputs)
        if (m_focusField == field)
            focusLater(input);

    if (m_focusKind)
        for (const auto &row : m_rows)
            if (row->kind == *m_focusKind && row->input.text().empty())
                focusLater(&row->input);

    if (m_focusAddress)
        focusLater(m_addresses.back()->inputs.front().get());

    m_focusField.reset();
    m_focusKind.reset();
    m_focusAddress = false;
}

void CardView::focusLater(AKTextInput *input) noexcept
{
    later([this, ref { CZWeak<AKTextInput>(input) }]{
        if (!m_editing || !ref)
            return;

        ref->focus();
        ref->editor.selectAll();
    });
}

bool CardView::focusNext(bool back) noexcept
{
    if (!m_editing)
        return false;

    // As they're seen, top to bottom
    std::vector<AKCoreTextEditor*> all;
    AKNode::FindNodesWithType(&m_page, &all);
    std::erase_if(all, [](AKCoreTextEditor *e){ return !e->editable() || e->worldRect().isEmpty(); });
    std::stable_sort(all.begin(), all.end(), [](const auto *a, const auto *b){ return a->worldRect().y() < b->worldRect().y(); });
    const auto it { std::find_if(all.begin(), all.end(), [](const AKCoreTextEditor *e){ return e->editing(); }) };

    if (it == all.end())
        return false;

    const size_t next { (size_t(it - all.begin()) + (back ? all.size() - 1 : 1)) % all.size() };
    AKCoreTextEditor *to { all[next] };
    (*it)->setSelection((*it)->text().size(), (*it)->text().size()); // Else it stays, gray
    to->setKeyboardFocus(true);
    to->selectAll();

    // In view
    const SkIRect view { m_scroll.worldRect() }, rect { to->worldRect() };

    if (rect.fBottom > view.fBottom - 10 || rect.fTop < view.fTop + 10)
        m_scroll.setOffsetY(int(m_scroll.offsetY()) - ((rect.fTop + rect.fBottom) - (view.fTop + view.fBottom)) / 2);

    return true;
}

void CardView::addField(Field field) noexcept
{
    if (!m_editing)
        edit();

    if (!m_editing)
        return;

    gather();
    m_extraFields.push_back(field);
    m_focusField = field;
    build();
}

void CardView::addField(Kind kind) noexcept
{
    if (!m_editing)
        edit();

    if (!m_editing)
        return;

    gather();
    m_extraKinds.push_back(kind);
    m_focusKind = kind;
    build();
}

void CardView::addAddress() noexcept
{
    if (!m_editing)
        edit();

    if (!m_editing)
        return;

    gather();
    m_extraAddress = true;
    m_focusAddress = true;
    build();
}

void CardView::fillAddMenu(MMenu &menu) noexcept
{
    const bool can { m_editing || (App::Data().contact(m_id) && App::Data().editable(m_id)) };
    const auto field { [&](const std::string &title, Field f){ menu.addAction(title, [this, f]{ later([this, f]{ addField(f); }); }, can); } };
    const auto kind { [&](const std::string &title, Kind k){ menu.addAction(title, [this, k]{ later([this, k]{ addField(k); }); }, can); } };

    kind("Phone", Kind::Phone);
    kind("Email", Kind::Email);
    kind("URL", Kind::Url);
    menu.addAction("Address", [this]{ later([this]{ addAddress(); }); }, can);
    field("Birthday", Field::Birthday);
    kind("Date", Kind::Date);
    kind("Related Name", Kind::Related);
    kind("Social Profile", Kind::Social);
    kind("Instant Message", Kind::Message);

    MMenu &more { menu.addMenu("More Fields", can) };

    for (const Field f : { Field::Nickname, Field::JobTitle, Field::Department, Field::Prefix, Field::Middle, Field::Suffix,
                           Field::PhoneticFirst, Field::PhoneticLast, Field::Maiden })
        more.addAction(std::string(FieldName(f)) + (f == Field::JobTitle || f == Field::Department || f == Field::Prefix || f == Field::Suffix || f == Field::Nickname ? "" : " Name"),
                       [this, f]{ later([this, f]{ addField(f); }); }, can);
}

void CardView::choosePhoto() noexcept
{
    if (!m_editing && !App::Data().editable(m_id))
        return;

    MFileChooser::Options options;
    options.title = "Choose a Photo";
    options.acceptLabel = "Choose";
    options.filters = { { "Pictures", {}, { "image/jpeg", "image/png", "image/webp", "image/gif", "image/bmp" } } };

    m_chooser.open(window(), options, [this, id { m_id }, editing { m_editing }](const std::vector<std::filesystem::path> &files, size_t){
        if (files.empty() || id != m_id || editing != m_editing)
            return;

        const std::string data { App::MakePhoto(files.front()) };

        if (data.empty())
        {
            if (MToplevel *parent { window() })
            {
                m_dialog = std::make_unique<MDialog>("This picture can’t be used.", "“" + files.front().filename().string() + "” isn’t a picture Contacts can read.");
                m_dialog->addButton("OK", MDialog::Role::Default);
                m_dialog->open(*parent);
            }
            return;
        }

        Photo photo { std::make_shared<const std::string>(data), {} };

        if (m_editing)
        {
            m_edited.photo = photo;
            m_avatar->setPicture(App::PhotoImage(m_edited));
            return;
        }

        App::Edit("Change Photo", [id, photo](Store &store){
            if (Contact *c { store.contact(id) })
                c->photo = photo;
        });
    });
}

/* -------------------------------------------- Layout -------------------------------------------- */

void CardView::updateWidths() noexcept
{
    const float width { layout().calculatedWidth() };

    if (!(width > 0.f))
        return;

    const float wrap { std::max(80.f, width - ValueX - Margin) };

    for (AKCoreTextEditor *value : m_values)
        value->setWrapWidth(wrap);
}

void CardView::layoutEvent(const CZLayoutEvent &e)
{
    AKContainer::layoutEvent(e);
    updateWidths();
    m_message.layout().setPosition(YGEdgeLeft, std::round((layout().calculatedWidth() - m_message.layout().calculatedWidth()) / 2.f));
    m_message.layout().setPosition(YGEdgeTop, std::round((layout().calculatedHeight() - m_message.layout().calculatedHeight()) / 2.f));
}

void CardView::colorSchemeEvent(const CZColorSchemeEvent &e)
{
    AKContainer::colorSchemeEvent(e);

    for (AKButton *button : { &addButton, &editButton, &shareButton })
        button->setStrokeColor(AKTheme::Separator.resolve(colorScheme()));
}

}
