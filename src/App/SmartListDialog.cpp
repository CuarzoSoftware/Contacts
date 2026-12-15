#include <App/SmartListDialog.h>
#include <App/App.h>
#include <CZ/AK/AKTheme.h>
#include <algorithm>

using namespace CZ;

namespace CT
{

static constexpr float DialogWidth { 540.f };

SmartListDialog::Row::Row(SmartListDialog &dialog, const Rule &rule) noexcept : box(YGFlexDirectionRow, false, &dialog.m_box)
{
    box.layout().setAlignItems(YGAlignCenter);
    box.layout().setGap(YGGutterColumn, 6.f);
    what.layout().setWidth(110.f);
    is.layout().setWidth(150.f);
    list.layout().setFlex(1.f);
    value.layout().setFlex(1.f);
    space.layout().setFlex(1.f);

    std::vector<std::string> names, lists;

    for (size_t i = 0; i < size_t(Rule::What::Count); i++)
        names.emplace_back(Rule::Name(Rule::What(i)));

    for (const List &l : App::Data().lists)
        if (std::find(lists.begin(), lists.end(), l.name) == lists.end())
            lists.push_back(l.name);

    // One that isn't there anymore
    if (rule.what == Rule::What::List && !rule.value.empty() && std::find(lists.begin(), lists.end(), rule.value) == lists.end())
        lists.push_back(rule.value);

    what.setItems(names, size_t(rule.what));
    list.setItems(lists, size_t(std::find(lists.begin(), lists.end(), rule.value) - lists.begin()) % std::max<size_t>(1, lists.size()));
    value.setText(rule.value);
    update(rule.is);

    what.onSelected.subscribe(&dialog, [this](size_t){ update(Rule::Is::Count); });
    is.onSelected.subscribe(&dialog, [this](size_t){ update(this->rule().is); });
}

void SmartListDialog::Row::update(Rule::Is chosen) noexcept
{
    const auto choices { Rule::Choices(Rule::What(what.selectedIndex())) };
    const auto it { std::find(choices.begin(), choices.end(), chosen) };
    std::vector<std::string> names;

    for (const Rule::Is c : choices)
        names.emplace_back(Rule::Name(c));

    is.setItems(names, it == choices.end() ? 0 : size_t(it - choices.begin()));
    const Rule now { rule() };
    const bool isList { now.what == Rule::What::List && now.is != Rule::Is::Contains };
    list.setVisible(isList);
    value.setVisible(!isList && Rule::NeedsValue(now.is));
    space.setVisible(!isList && !Rule::NeedsValue(now.is));
}

Rule SmartListDialog::Row::rule() const noexcept
{
    Rule r;
    r.what = Rule::What(what.selectedIndex());
    const auto choices { Rule::Choices(r.what) };
    r.is = choices[std::min(is.selectedIndex(), choices.size() - 1)];

    if (Rule::NeedsValue(r.is))
        r.value = r.what == Rule::What::List && r.is != Rule::Is::Contains ? list.selectedText() : value.text();

    return r;
}

SmartListDialog::SmartListDialog(const SmartList &list, std::function<void(const SmartList&)> done) noexcept :
    MDialog(list.id.empty() ? "New Smart List" : "Edit Smart List"), m_list(list), m_done(std::move(done))
{
    m_timer.setCallback([this](CZTimer*){
        for (auto &fn : std::exchange(m_later, {}))
            fn();
    });

    // As wide as the rows need
    content.layout().setMinWidth(DialogWidth - 2.f * Padding);
    content.layout().setGap(YGGutterRow, 10.f);
    name.setText(list.name);
    m_match.layout().setAlignItems(YGAlignCenter);
    m_match.layout().setGap(YGGutterColumn, 6.f);

    for (AKText *text : { &m_before, &m_after })
        text->setTextColor(AKTheme::Label);

    m_all.setSelectedIndex(list.all ? 0 : 1);
    m_box.layout().setGap(YGGutterRow, 6.f);

    for (const Rule &rule : list.rules)
        addRow(rule, nullptr);

    if (m_rows.empty())
        addRow({}, nullptr);

    addButton("Cancel", Role::Cancel);
    m_ok = &addButton("OK", Role::Default, [this]{
        m_list.name = Trim(name.text());

        if (m_list.name.empty())
            return false;

        m_list.all = m_all.selectedIndex() == 0;
        m_list.rules.clear();

        for (const auto &row : m_rows)
            m_list.rules.push_back(row->rule());

        m_done(m_list);
        return true;
    });
    m_ok->setEnabled(!Trim(list.name).empty());
    name.onTextChanged.subscribe(this, [this](const std::string &text){ m_ok->setEnabled(!Trim(text).empty()); });
    name.onSubmit.subscribe(this, [this](const std::string &){ later([this]{ accept(); }); });
    name.onCancel.subscribe(this, [this]{ later([this]{ reject(); }); });
}

void SmartListDialog::later(std::function<void()> fn) noexcept
{
    m_later.emplace_back(std::move(fn));
    m_timer.start(0);
}

void SmartListDialog::addRow(const Rule &rule, const Row *after) noexcept
{
    auto at { m_rows.end() };

    if (after)
        at = std::find_if(m_rows.begin(), m_rows.end(), [after](const auto &r){ return r.get() == after; }) + 1;

    Row *row { m_rows.insert(at, std::make_unique<Row>(*this, rule))->get() };

    if (after)
        row->box.insertAfter(const_cast<AKContainer*>(&after->box));

    row->add.onClick.subscribe(this, [this, row](const auto &){ later([this, row]{ addRow({}, row); resize(); }); });
    row->remove.onClick.subscribe(this, [this, row](const auto &){
        later([this, row]{
            if (m_rows.size() < 2)
                return;

            std::erase_if(m_rows, [row](const auto &r){ return r.get() == row; });
            m_rows.front()->remove.setEnabled(m_rows.size() > 1);
            resize();
        });
    });
    row->value.onSubmit.subscribe(this, [this](const std::string &){ later([this]{ accept(); }); });
    row->value.onCancel.subscribe(this, [this]{ later([this]{ reject(); }); });

    for (const auto &r : m_rows)
        r->remove.setEnabled(m_rows.size() > 1);
}

void SmartListDialog::resize() noexcept
{
    if (mapped())
        layout().setHeight(minContentSize().height());
}

}
