#include <Model/Contact.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <set>

namespace CT
{

const char *FieldName(Field f) noexcept
{
    switch (f)
    {
    case Field::Prefix:        return "Prefix";
    case Field::First:         return "First";
    case Field::PhoneticFirst: return "Phonetic First";
    case Field::Middle:        return "Middle";
    case Field::PhoneticLast:  return "Phonetic Last";
    case Field::Last:          return "Last";
    case Field::Maiden:        return "Maiden";
    case Field::Suffix:        return "Suffix";
    case Field::Nickname:      return "Nickname";
    case Field::JobTitle:      return "Job Title";
    case Field::Department:    return "Department";
    case Field::Company:       return "Company";
    case Field::Birthday:      return "Birthday";
    case Field::Note:          return "Note";
    default:                   return "";
    }
}

const char *KindName(Kind k) noexcept
{
    switch (k)
    {
    case Kind::Phone:   return "Phone";
    case Kind::Email:   return "Email";
    case Kind::Url:     return "URL";
    case Kind::Date:    return "Date";
    case Kind::Related: return "Name";
    case Kind::Social:  return "User Name";
    case Kind::Message: return "User Name";
    default:            return "";
    }
}

const std::vector<std::string> &KindLabels(Kind k) noexcept
{
    static const std::vector<std::string> labels[] {
        { "mobile", "iPhone", "home", "work", "main", "home fax", "work fax", "pager", "other" },
        { "home", "work", "school", "iCloud", "other" },
        { "homepage", "home", "work", "other" },
        { "anniversary", "other" },
        { "mother", "father", "parent", "brother", "sister", "child", "friend", "spouse", "partner", "assistant", "manager", "other" },
        { "Twitter", "Facebook", "LinkedIn", "Instagram", "Flickr", "Myspace", "Mastodon" },
        { "Jabber", "Matrix", "Skype", "Telegram", "WhatsApp", "ICQ", "AIM", "Yahoo!", "Google Talk" } };

    return labels[size_t(k)];
}

std::string Address::text() const noexcept
{
    std::string line { city };

    for (const std::string &part : { state, zip })
        if (!part.empty())
            line += (line.empty() ? "" : " ") + part;

    std::string out { street };

    for (const std::string &part : { line, country })
        if (!part.empty())
            out += (out.empty() ? "" : "\n") + part;

    return out;
}

bool Photo::operator==(const Photo &o) const noexcept
{
    if (data == o.data)
        return data || url == o.url;

    return data && o.data && *data == *o.data;
}

/* ------------------------------------------- Labels ------------------------------------------- */

/// What its TYPEs say: "mobile", "home fax"...
static std::string TypeLabel(Kind kind, const VCard::Property &p) noexcept
{
    const auto type { [&p](const char *t){ return p.has("TYPE", t); } };

    if (kind == Kind::Phone)
    {
        if (type("iphone"))  return "iPhone";
        if (type("pager"))   return "pager";
        if (type("fax"))     return type("work") ? "work fax" : type("home") ? "home fax" : "other fax";
        if (type("cell"))    return "mobile";
        if (type("main"))    return "main";
    }

    if (type("home"))  return "home";
    if (type("work"))  return "work";
    if (type("other")) return "other";
    return {};
}

static const std::vector<std::string> &LabelTypes() noexcept
{
    static const std::vector<std::string> types { "home", "work", "cell", "iphone", "main", "fax", "pager", "other", "voice" };
    return types;
}

/// The TYPEs of @p label, none if it has to be written as an X-ABLabel.
static std::vector<std::string> TypesOf(Kind kind, const std::string &label) noexcept
{
    if (label == "home")  return { "HOME" };
    if (label == "work")  return { "WORK" };

    if (kind == Kind::Phone)
    {
        if (label == "mobile")    return { "CELL", "VOICE" };
        if (label == "iPhone")    return { "IPHONE", "CELL", "VOICE" };
        if (label == "main")      return { "MAIN" };
        if (label == "home fax")  return { "HOME", "FAX" };
        if (label == "work fax")  return { "WORK", "FAX" };
        if (label == "other fax") return { "OTHER", "FAX" };
        if (label == "pager")     return { "PAGER" };
        if (label == "other")     return { "OTHER" };
    }

    return {};
}

/// The X-ABLabel of @p label: Apple's own ones are told in a way each device translates.
static std::string AppleLabel(const std::string &label) noexcept
{
    static const std::set<std::string> known { "homepage", "anniversary", "other", "mother", "father", "parent", "brother", "sister",
                                               "child", "friend", "spouse", "partner", "assistant", "manager", "school" };

    if (!known.contains(label))
        return Escape(label);

    std::string name { label == "homepage" ? "HomePage" : label };
    name[0] = char(name[0] >= 'a' && name[0] <= 'z' ? name[0] - 32 : name[0]);
    return "_$!<" + name + ">!$_";
}

static std::string LabelOf(const VCard &card, Kind kind, const VCard::Property &p) noexcept
{
    if (std::string label { card.label(p.group) }; !label.empty())
        return label;

    if (std::string label { TypeLabel(kind, p) }; !label.empty())
        return label;

    return kind == Kind::Url ? "homepage" : "other";
}

static void SetLabel(VCard &card, size_t index, Kind kind, const std::string &label) noexcept
{
    if (LabelOf(card, kind, card.properties[index]) == label)
        return;

    const std::vector<std::string> types { TypesOf(kind, label) };

    std::erase_if(card.properties[index].params, [](const auto &p){
        return p.first == "TYPE" && std::find(LabelTypes().begin(), LabelTypes().end(), Lower(p.second)) != LabelTypes().end(); });

    for (const std::string &type : types)
        card.properties[index].params.emplace_back("TYPE", type);

    std::string group { card.properties[index].group };

    if (types.empty() && !label.empty())
    {
        if (group.empty())
            group = card.properties[index].group = card.newGroup();

        for (VCard::Property &p : card.properties)
            if (p.name == "X-ABLABEL" && p.group == group)
            {
                p.value = AppleLabel(label);
                return;
            }

        // Right after it
        card.properties.insert(card.properties.begin() + ptrdiff_t(index) + 1, { group, "X-ABLABEL", {}, AppleLabel(label) });
        return;
    }

    if (group.empty())
        return;

    // Emptied now and removed after: the indices stay as they are
    for (VCard::Property &p : card.properties)
        if (p.name == "X-ABLABEL" && p.group == group)
            p.value.clear();
}

/* ------------------------------------------- Values ------------------------------------------- */

static const char *PropertyOf(Kind kind) noexcept
{
    switch (kind)
    {
    case Kind::Phone:   return "TEL";
    case Kind::Email:   return "EMAIL";
    case Kind::Url:     return "URL";
    case Kind::Date:    return "X-ABDATE";
    case Kind::Related: return "X-ABRELATEDNAMES";
    case Kind::Social:  return "X-SOCIALPROFILE";
    default:            return "IMPP";
    }
}

static std::string After(const std::string &s, std::string_view what) noexcept
{
    const auto i { s.rfind(what) };
    return i == std::string::npos ? s : s.substr(i + what.size());
}

/// The label of @p kind that's @p name in any case (else @p name).
static std::string KnownLabel(Kind kind, const std::string &name) noexcept
{
    for (const std::string &label : KindLabels(kind))
        if (Lower(label) == Lower(name))
            return label;

    return name;
}

static Value ReadValue(const VCard &card, Kind kind, const VCard::Property &p) noexcept
{
    std::string value { Unescape(p.value) };

    switch (kind)
    {
    case Kind::Phone:
        // "tel:+1-555..." (4.0)
        if (value.starts_with("tel:"))
            value.erase(0, 4);
        break;
    case Kind::Date:
        if (const auto date { Date::Parse(value) })
        {
            Date d { *date };

            if (!p.param("X-APPLE-OMIT-YEAR").empty() && std::to_string(d.year) == p.param("X-APPLE-OMIT-YEAR"))
                d.year = 0;

            value = d.text();
        }
        break;
    case Kind::Social:
    {
        std::string service, user { p.param("X-USER") };

        for (const auto &[name, v] : p.params)
            if (name == "TYPE" && Lower(v) != "pref")
                service = KnownLabel(kind, v);

        if (service.empty())
            service = card.label(p.group);

        if (user.empty())
        {
            std::string url { value };

            while (url.ends_with('/'))
                url.pop_back();

            user = value.starts_with("x-apple:") ? value.substr(8) : After(url, "/");
        }

        return { service.empty() ? "other" : service, user };
    }
    case Kind::Message:
    {
        std::string service { KnownLabel(kind, p.param("X-SERVICE-TYPE")) };
        const auto colon { value.find(':') };

        if (service.empty() && colon != std::string::npos)
            service = KnownLabel(kind, value.substr(0, colon) == "xmpp" ? "Jabber" : value.substr(0, colon));

        return { service.empty() ? "other" : service, colon == std::string::npos ? value : value.substr(colon + 1) };
    }
    default:
        break;
    }

    return { LabelOf(card, kind, p), value };
}

static void WriteDate(VCard::Property &p, const std::string &value, bool v4) noexcept
{
    const auto date { Date::Parse(value) };
    std::erase_if(p.params, [](const auto &param){ return param.first == "X-APPLE-OMIT-YEAR" || param.first == "VALUE"; });

    if (!date)
    {
        p.value = Escape(value);
        return;
    }

    char text[24];

    if (v4 && date->year == 0)
        snprintf(text, sizeof(text), "--%02d%02d", date->month, date->day);
    else if (v4)
        snprintf(text, sizeof(text), "%04d%02d%02d", date->year, date->month, date->day);
    else if (date->year == 0)
    {
        // How Apple writes dates without one in 3.0, which needs it
        p.params.emplace_back("X-APPLE-OMIT-YEAR", "1604");
        p.params.emplace_back("VALUE", "date");
        snprintf(text, sizeof(text), "1604-%02d-%02d", date->month, date->day);
    }
    else
    {
        p.params.emplace_back("VALUE", "date");
        snprintf(text, sizeof(text), "%04d-%02d-%02d", date->year, date->month, date->day);
    }

    p.value = text;
}

static void WriteValue(VCard &card, size_t index, Kind kind, const Value &v) noexcept
{
    VCard::Property &p { card.properties[index] };
    const bool v4 { card.value("VERSION") == "4.0" };

    switch (kind)
    {
    case Kind::Phone:
        std::erase_if(p.params, [](const auto &param){ return param.first == "VALUE"; });
        p.value = Escape(v.value);
        break;
    case Kind::Date:
        WriteDate(p, v.value, v4);
        break;
    case Kind::Social:
    {
        static const std::pair<const char*, const char*> sites[] {
            { "twitter", "https://twitter.com/" }, { "facebook", "https://www.facebook.com/" }, { "linkedin", "https://www.linkedin.com/in/" },
            { "instagram", "https://www.instagram.com/" }, { "flickr", "https://www.flickr.com/photos/" }, { "myspace", "https://www.myspace.com/" } };
        const std::string service { Lower(v.label) };
        std::string url { "x-apple:" + v.value };

        for (const auto &[name, site] : sites)
            if (service == name)
                url = site + v.value;

        std::erase_if(p.params, [](const auto &param){ return (param.first == "TYPE" && Lower(param.second) != "pref") || param.first == "X-USER"; });
        p.params.emplace_back("TYPE", service);
        p.params.emplace_back("X-USER", v.value);
        p.value = url;
        return;
    }
    case Kind::Message:
    {
        static const std::pair<const char*, const char*> schemes[] {
            { "jabber", "xmpp" }, { "google talk", "xmpp" }, { "matrix", "matrix" }, { "skype", "skype" }, { "telegram", "tg" }, { "aim", "aim" }, { "yahoo!", "ymsgr" } };
        std::string scheme { "x-apple" };

        for (const auto &[name, s] : schemes)
            if (Lower(v.label) == name)
                scheme = s;

        std::erase_if(p.params, [](const auto &param){ return param.first == "X-SERVICE-TYPE"; });
        p.params.emplace_back("X-SERVICE-TYPE", v.label);
        p.value = scheme + ":" + v.value;
        return;
    }
    default:
        p.value = Escape(v.value);
        break;
    }

    SetLabel(card, index, kind, v.label);
}

/// Makes the properties @p name of @p card say @p after instead of @p before (what they say now), each one kept if it's still there.
template <class T>
static void WriteList(VCard &card, const std::string &name, const std::vector<T> &before, const std::vector<T> &after,
                      const std::function<void(size_t index, const T &value)> &write) noexcept
{
    std::vector<size_t> at; // Of each one of before

    for (size_t i = 0; i < card.properties.size(); i++)
        if (card.properties[i].name == name)
            at.push_back(i);

    if (at.size() != before.size())
        return;

    constexpr size_t New { SIZE_MAX };
    std::vector<size_t> from(after.size(), New); // The one of before each one of after was
    std::vector<bool> used(before.size(), false);

    // As they were, then with only another label or value (or where they were)
    for (const int pass : { 0, 1, 2 })
        for (size_t i = 0; i < after.size(); i++)
            for (size_t k = 0; k < before.size() && from[i] == New; k++)
            {
                bool same { after[i] == before[k] };

                if (!same && pass == 1)
                {
                    T relabeled { before[k] };
                    relabeled.label = after[i].label;
                    same = relabeled == after[i];
                }

                if (!used[k] && (same || (pass == 2 && i == k)))
                {
                    from[i] = k;
                    used[k] = true;
                }
            }

    // In the new order: each in the place of an old one, then new ones at the end
    std::vector<VCard::Property> old;

    for (const size_t i : at)
        old.push_back(card.properties[i]);

    std::vector<std::string> gone;

    for (size_t i = after.size(); i < at.size(); i++)
        card.properties[at[i]].name.clear(); // Removed below

    for (size_t i = 0; i < after.size(); i++)
    {
        size_t index;

        if (i < at.size())
            index = at[i];
        else
        {
            index = card.properties.size();
            card.properties.emplace_back();
        }

        card.properties[index] = from[i] == New ? VCard::Property { {}, name, {}, {} } : old[from[i]];
        const size_t count { card.properties.size() };

        if (from[i] == New || !(after[i] == before[from[i]]))
            write(index, after[i]);

        // A label was put after it
        for (size_t &k : at)
            if (k > index)
                k += card.properties.size() - count;
    }

    std::erase_if(card.properties, [](const VCard::Property &p){ return p.name.empty() || (p.name == "X-ABLABEL" && p.value.empty()); });
    card.cleanGroups();
}

static Address ReadAddress(const VCard &card, const VCard::Property &p) noexcept
{
    auto parts { SplitValue(p.value) };
    parts.resize(7);

    // A PO box and an "extended address", both rare, with the street
    Address a;
    a.label = LabelOf(card, Kind::Email, p);
    a.street = parts[2];

    for (const std::string &part : { parts[1], parts[0] })
        if (!part.empty())
            a.street += (a.street.empty() ? "" : "\n") + part;

    a.city = parts[3];
    a.state = parts[4];
    a.zip = parts[5];
    a.country = parts[6];
    return a;
}

static std::string Photoless(const std::string &value) noexcept
{
    // "data:image/jpeg;base64,..."
    const auto comma { value.find(',') };
    return comma == std::string::npos ? std::string() : value.substr(comma + 1);
}

/* ------------------------------------------- Contact ------------------------------------------- */

static std::string WithoutScheme(const std::string &uid) noexcept
{
    return Lower(uid.substr(0, 9)) == "urn:uuid:" ? uid.substr(9) : uid;
}

Contact Contact::Read(const VCard &card) noexcept
{
    Contact c;
    c.uid = WithoutScheme(card.value("UID"));

    if (const auto *n { card.find("N") })
    {
        auto parts { SplitValue(n->value) };
        parts.resize(5);
        c[Field::Last] = parts[0];
        c[Field::First] = parts[1];
        c[Field::Middle] = parts[2];
        c[Field::Prefix] = parts[3];
        c[Field::Suffix] = parts[4];
    }

    if (const auto *org { card.find("ORG") })
    {
        auto parts { SplitValue(org->value) };
        parts.resize(std::max<size_t>(parts.size(), 2));
        c[Field::Company] = parts[0];
        c[Field::Department] = parts[1];
    }

    c.company = Upper(card.value("X-ABSHOWAS")) == "COMPANY" || Lower(card.value("KIND")) == "org";
    c[Field::Nickname] = card.value("NICKNAME");
    c[Field::JobTitle] = card.value("TITLE");
    c[Field::Maiden] = card.value("X-MAIDENNAME");
    c[Field::PhoneticFirst] = card.value("X-PHONETIC-FIRST-NAME");
    c[Field::PhoneticLast] = card.value("X-PHONETIC-LAST-NAME");
    c[Field::Note] = card.value("NOTE");

    if (const auto *b { card.find("BDAY") })
    {
        if (auto date { Date::Parse(Unescape(b->value)) })
        {
            if (!b->param("X-APPLE-OMIT-YEAR").empty() && std::to_string(date->year) == b->param("X-APPLE-OMIT-YEAR"))
                date->year = 0;

            c[Field::Birthday] = date->text();
        }
        else
            c[Field::Birthday] = Unescape(b->value);
    }

    // Only "FN": what some programs write
    if (c[Field::First].empty() && c[Field::Last].empty() && c[Field::Middle].empty() && c[Field::Company].empty())
        c[Field::First] = card.value("FN");

    for (const VCard::Property &p : card.properties)
    {
        for (size_t k = 0; k < size_t(Kind::Count); k++)
            if (p.name == PropertyOf(Kind(k)))
                c.values[k].push_back(ReadValue(card, Kind(k), p));

        if (p.name == "ADR")
            c.addresses.push_back(ReadAddress(card, p));
        else if (p.name == "PHOTO" && !c.photo && c.photo.url.empty())
        {
            if (p.value.starts_with("data:"))
                c.photo.data = std::make_shared<const std::string>(Base64Decode(Photoless(p.value)));
            else if (p.has("VALUE", "uri") || p.value.starts_with("http"))
                c.photo.url = Unescape(p.value);
            else
                c.photo.data = std::make_shared<const std::string>(Base64Decode(p.value));
        }
    }

    return c;
}

void Contact::write(VCard &card) const noexcept
{
    const Contact was { Read(card) };
    const auto changed { [&](std::initializer_list<Field> fields){
        return std::any_of(fields.begin(), fields.end(), [&](Field f){ return (*this)[f] != was[f]; }); } };

    if (!card.find("VERSION"))
        card.properties.insert(card.properties.begin(), { {}, "VERSION", {}, "3.0" });

    const bool v4 { card.value("VERSION") == "4.0" };

    if (uid != was.uid)
        card.set("UID", v4 ? "urn:uuid:" + uid : Escape(uid));

    const bool renamed { changed({ Field::First, Field::Last, Field::Middle, Field::Prefix, Field::Suffix }) };

    if (renamed || !card.find("N"))
        card.set("N", Escape((*this)[Field::Last]) + ";" + Escape((*this)[Field::First]) + ";" + Escape((*this)[Field::Middle]) + ";" +
                      Escape((*this)[Field::Prefix]) + ";" + Escape((*this)[Field::Suffix]));

    if (changed({ Field::Company, Field::Department }))
    {
        // Units below the department stay
        auto parts { card.find("ORG") ? SplitValue(card.find("ORG")->value) : std::vector<std::string>() };
        parts.resize(std::max<size_t>(parts.size(), 2));
        parts[0] = (*this)[Field::Company];
        parts[1] = (*this)[Field::Department];

        while (!parts.empty() && parts.back().empty())
            parts.pop_back();

        std::string org;

        for (size_t i = 0; i < parts.size(); i++)
            org += (i ? ";" : "") + Escape(parts[i]);

        card.set("ORG", org);
    }

    if (company != was.company)
    {
        if (v4)
            card.set("KIND", company ? "org" : "");

        card.set("X-ABSHOWAS", company ? "COMPANY" : "");
    }

    for (const auto &[field, name] : { std::pair { Field::Nickname, "NICKNAME" }, { Field::JobTitle, "TITLE" }, { Field::Maiden, "X-MAIDENNAME" },
                                       { Field::PhoneticFirst, "X-PHONETIC-FIRST-NAME" }, { Field::PhoneticLast, "X-PHONETIC-LAST-NAME" },
                                       { Field::Note, "NOTE" } })
        if (changed({ field }))
            card.set(name, Escape((*this)[field]));

    if (changed({ Field::Birthday }))
    {
        card.remove("BDAY");

        if (!(*this)[Field::Birthday].empty())
        {
            VCard::Property p { {}, "BDAY", {}, {} };
            WriteDate(p, (*this)[Field::Birthday], v4);
            card.properties.push_back(p);
        }
    }

    for (size_t k = 0; k < size_t(Kind::Count); k++)
        if (values[k] != was.values[k])
            WriteList<Value>(card, PropertyOf(Kind(k)), was.values[k], values[k], [&card, k](size_t index, const Value &v){ WriteValue(card, index, Kind(k), v); });

    if (addresses != was.addresses)
        WriteList<Address>(card, "ADR", was.addresses, addresses, [&card](size_t index, const Address &a){
            card.properties[index].value = ";;" + Escape(a.street) + ";" + Escape(a.city) + ";" + Escape(a.state) + ";" + Escape(a.zip) + ";" + Escape(a.country);
            SetLabel(card, index, Kind::Email, a.label);
        });

    // One read from its address isn't a new one
    if (photo.url.empty() ? !(photo == was.photo) : photo.url != was.photo.url)
    {
        card.remove("PHOTO");

        if (photo)
        {
            const bool png { photo.data->starts_with("\x89PNG") };

            if (v4)
                card.properties.push_back({ {}, "PHOTO", {}, std::string("data:image/") + (png ? "png" : "jpeg") + ";base64," + Base64Encode(*photo.data) });
            else
                card.properties.push_back({ {}, "PHOTO", { { "ENCODING", "b" }, { "TYPE", png ? "PNG" : "JPEG" } }, Base64Encode(*photo.data) });
        }
    }

    // What programs without all these show
    if (renamed || changed({ Field::Company }) || company != was.company || !card.find("FN"))
        card.set("FN", Escape(FullName(*this)));
}

bool Contact::empty() const noexcept
{
    Contact c;
    c.id = id;
    c.account = account;
    c.uid = uid;
    c.company = company;
    return *this == c;
}

void Contact::clean() noexcept
{
    for (std::string &s : text)
        s = Trim(s);

    for (auto &list : values)
    {
        for (Value &v : list)
            v.value = Trim(v.value);

        std::erase_if(list, [](const Value &v){ return v.value.empty(); });
    }

    for (Address &a : addresses)
        for (std::string *s : { &a.street, &a.city, &a.state, &a.zip, &a.country })
            *s = Trim(*s);

    std::erase_if(addresses, [](const Address &a){ return a.empty(); });
}

/* -------------------------------------------- List -------------------------------------------- */

bool List::has(const std::string &member) const noexcept
{
    return !member.empty() && std::find(members.begin(), members.end(), member) != members.end();
}

bool List::Is(const VCard &card) noexcept
{
    return Lower(card.value("X-ADDRESSBOOKSERVER-KIND")) == "group" || Lower(card.value("KIND")) == "group";
}

List List::Read(const VCard &card) noexcept
{
    List l;
    l.uid = WithoutScheme(card.value("UID"));
    l.name = card.value("FN");

    if (l.name.empty())
        if (const auto *n { card.find("N") })
            l.name = SplitValue(n->value).front();

    for (const VCard::Property &p : card.properties)
        if (p.name == "X-ADDRESSBOOKSERVER-MEMBER" || p.name == "MEMBER")
            l.members.push_back(WithoutScheme(Unescape(p.value)));

    return l;
}

void List::write(VCard &card) const noexcept
{
    const List was { Read(card) };
    const bool v4 { card.value("VERSION") == "4.0" };

    if (!card.find("VERSION"))
        card.properties.insert(card.properties.begin(), { {}, "VERSION", {}, "3.0" });

    if (!Is(card))
        card.set("X-ADDRESSBOOKSERVER-KIND", "group");

    if (uid != was.uid)
        card.set("UID", v4 ? "urn:uuid:" + uid : Escape(uid));

    if (name != was.name || !card.find("FN"))
    {
        card.set("FN", Escape(name));
        card.set("N", Escape(name) + ";;;;");
    }

    const std::string property { card.find("KIND") && !card.find("X-ADDRESSBOOKSERVER-KIND") ? "MEMBER" : "X-ADDRESSBOOKSERVER-MEMBER" };

    std::erase_if(card.properties, [this](const VCard::Property &p){
        return (p.name == "X-ADDRESSBOOKSERVER-MEMBER" || p.name == "MEMBER") && !has(WithoutScheme(Unescape(p.value))); });

    for (const std::string &member : members)
        if (!was.has(member))
            card.properties.push_back({ {}, property, {}, "urn:uuid:" + Escape(member) });
}

/* ------------------------------------------- Names ------------------------------------------- */

static std::string Join(std::initializer_list<std::string> parts) noexcept
{
    std::string out;

    for (const std::string &part : parts)
        if (!part.empty())
            out += (out.empty() ? "" : " ") + part;

    return out;
}

std::string ShownName::text() const noexcept
{
    return Join({ before, bold, after });
}

/// What a card without a name is called.
static std::string Nameless(const Contact &c) noexcept
{
    for (const std::string &s : { c[Field::Company], Join({ c[Field::First], c[Field::Last] }), c[Field::Nickname] })
        if (!s.empty())
            return s;

    for (const Kind kind : { Kind::Email, Kind::Phone })
        if (!c[kind].empty())
            return c[kind].front().value;

    return "No Name";
}

ShownName NameOf(const Contact &c, bool lastFirst, bool byLast) noexcept
{
    const std::string &first { c[Field::First] }, &last { c[Field::Last] };

    if ((c.company && !c[Field::Company].empty()) || (first.empty() && last.empty()))
        return { {}, Nameless(c), {} };

    if (first.empty() || last.empty())
        return { {}, first + last, {} };

    const std::string &one { lastFirst ? last : first }, &two { lastFirst ? first : last };
    return byLast == lastFirst ? ShownName { {}, one, two } : ShownName { one, two, {} };
}

std::string FullName(const Contact &c, bool lastFirst) noexcept
{
    if (c.company && !c[Field::Company].empty())
        return c[Field::Company];

    const std::string name { lastFirst ?
        Join({ c[Field::Prefix], c[Field::Last], c[Field::First], c[Field::Middle], c[Field::Suffix] }) :
        Join({ c[Field::Prefix], c[Field::First], c[Field::Middle], c[Field::Last], c[Field::Suffix] }) };

    return name.empty() ? Nameless(c) : name;
}

std::string SortKey(const Contact &c, bool byLast) noexcept
{
    const std::string &first { c[Field::PhoneticFirst].empty() ? c[Field::First] : c[Field::PhoneticFirst] };
    const std::string &last { c[Field::PhoneticLast].empty() ? c[Field::Last] : c[Field::PhoneticLast] };

    if ((c.company && !c[Field::Company].empty()) || (first.empty() && last.empty()))
        return Fold(Nameless(c));

    return Fold(byLast ? Join({ last, first }) : Join({ first, last }));
}

std::string Initial(const std::string &key) noexcept
{
    if (key.empty())
        return "#";

    const unsigned char c { static_cast<unsigned char>(key[0]) };

    if (c >= 'a' && c <= 'z')
        return std::string(1, char(c - 32));

    if (c < 0x80)
        return "#";

    // Another script's letter
    size_t n { 1 };

    while (n < key.size() && (uint8_t(key[n]) & 0xC0) == 0x80)
        n++;

    return key.substr(0, n);
}

std::string Fold(std::string_view s) noexcept
{
    // U+00C0 to U+017F, without their accents
    static constexpr std::string_view plain {
        "aaaaaaaceeeeiiiidnooooo*ouuuuytsaaaaaaaceeeeiiiidnooooo/ouuuuyty"
        "aaaaaaccccccccddddeeeeeeeeeegggggggghhhhiiiiiiiiiiiijjkkklllllll"
        "lllnnnnnnnnnoooooooorrrrrrssssssssttttttuuuuuuuuuuuuwwyyyzzzzzzs" };
    static_assert(plain.size() == 0x180 - 0xC0);

    std::string out;
    out.reserve(s.size());

    for (size_t i = 0; i < s.size(); i++)
    {
        const uint8_t c { uint8_t(s[i]) };

        if (c < 0x80)
            out += char(c >= 'A' && c <= 'Z' ? c + 32 : c);
        else if (c >= 0xC3 && c <= 0xC5 && i + 1 < s.size())
        {
            const uint32_t code { uint32_t(c & 0x1F) << 6 | (uint8_t(s[++i]) & 0x3F) };
            out += plain[code - 0xC0];
        }
        else if ((c == 0xCC || (c == 0xCD && i + 1 < s.size() && uint8_t(s[i + 1]) < 0xB0)) && i + 1 < s.size())
            i++; // An accent on its own (U+0300 to U+036F), after its letter
        else
            out += char(c);
    }

    return out;
}

bool Matches(const Contact &c, const std::string &query) noexcept
{
    std::string all;

    for (const std::string &t : c.text)
        all += Fold(t) + "\n";

    for (const auto &list : c.values)
        for (const Value &v : list)
            all += Fold(v.value) + "\n";

    for (const Address &a : c.addresses)
        all += Fold(a.text()) + "\n";

    const auto digits { [](std::string_view s){
        std::string out;
        std::copy_if(s.begin(), s.end(), std::back_inserter(out), [](char ch){ return ch >= '0' && ch <= '9'; });
        return out;
    } };

    // Phones however they're written
    const std::string folded { Fold(query) };

    if (const std::string number { digits(folded) }; number.size() >= 3 && folded.find_first_not_of("0123456789 +-().") == std::string::npos)
        for (const Value &v : c[Kind::Phone])
            if (digits(v.value).find(number) != std::string::npos)
                return true;

    for (size_t i = 0; i < folded.size(); )
    {
        const size_t end { std::min(folded.find(' ', i), folded.size()) };

        if (end > i && all.find(folded.substr(i, end - i)) == std::string::npos)
            return false;

        i = end + 1;
    }

    return true;
}

/* ------------------------------------------- Dates ------------------------------------------- */

static const char *const Months[] { "January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December" };

static std::optional<Date> Valid(int y, int m, int d) noexcept
{
    static constexpr int days[] { 31, 29, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };

    if (m < 1 || m > 12 || d < 1 || d > days[m - 1] || y < 0 || y > 9999)
        return std::nullopt;

    if (m == 2 && d == 29 && y != 0 && (y % 4 != 0 || (y % 100 == 0 && y % 400 != 0)))
        return std::nullopt;

    return Date { y, m, d };
}

std::optional<Date> Date::Parse(std::string_view text) noexcept
{
    const std::string s { text.substr(0, 10) };
    int y, m, d, n { 0 };

    if (sscanf(s.c_str(), "%4d-%2d-%2d", &y, &m, &d) == 3 && s[0] != '-')
        return Valid(y, m, d);

    if ((sscanf(s.c_str(), "--%2d-%2d%n", &m, &d, &n) == 2 || sscanf(s.c_str(), "--%2d%2d%n", &m, &d, &n) == 2) && n >= 5)
        return Valid(0, m, d);

    if (sscanf(s.c_str(), "%4d%2d%2d%n", &y, &m, &d, &n) == 3 && n == 8)
        return Valid(y, m, d);

    return std::nullopt;
}

std::optional<Date> Date::FromUser(std::string_view text) noexcept
{
    if (const auto date { Parse(Trim(text)) })
        return date;

    // Its numbers, and the month if it's a name
    std::vector<int> numbers;
    int named { 0 };
    const std::string s { Lower(text) };

    for (size_t i = 0; i < s.size(); )
        if (s[i] >= '0' && s[i] <= '9')
        {
            int n { 0 };

            for (; i < s.size() && s[i] >= '0' && s[i] <= '9'; i++)
                n = std::min(n * 10 + s[i] - '0', 100000);

            numbers.push_back(n);
        }
        else if (s[i] >= 'a' && s[i] <= 'z')
        {
            const size_t start { i };

            while (i < s.size() && s[i] >= 'a' && s[i] <= 'z')
                i++;

            for (int m = 0; i - start >= 3 && m < 12; m++)
                if (Lower(Months[m]).starts_with(s.substr(start, i - start)))
                    named = m + 1;
        }
        else
            i++;

    if (named)
        numbers.insert(numbers.begin(), named);

    if (numbers.size() < 2 || numbers.size() > 3)
        return std::nullopt;

    // "3/1/1990", and "25/12/1990" as there's no month 25
    if (numbers[0] > 12)
        std::swap(numbers[0], numbers[1]);

    int year { numbers.size() == 3 ? numbers[2] : 0 };

    if (numbers.size() == 3 && year < 100)
    {
        const time_t now { time(nullptr) };
        tm local {};
        localtime_r(&now, &local);
        year += year > local.tm_year % 100 ? 1900 : 2000;
    }

    return Valid(year, numbers[0], numbers[1]);
}

std::string Date::text() const noexcept
{
    char out[40];

    if (year == 0)
        snprintf(out, sizeof(out), "--%02d-%02d", month, day);
    else
        snprintf(out, sizeof(out), "%04d-%02d-%02d", year, month, day);

    return out;
}

std::string Date::shown() const noexcept
{
    return std::string(Months[std::clamp(month, 1, 12) - 1]) + " " + std::to_string(day) + (year ? ", " + std::to_string(year) : "");
}

/* ------------------------------------------- Changes ------------------------------------------- */

Contact ApplyChanges(const Contact &before, const Contact &after, const Contact &now) noexcept
{
    Contact out { now };

    for (size_t i = 0; i < out.text.size(); i++)
        if (after.text[i] != before.text[i])
            out.text[i] = after.text[i];

    for (size_t i = 0; i < out.values.size(); i++)
        if (after.values[i] != before.values[i])
            out.values[i] = after.values[i];

    if (after.addresses != before.addresses)
        out.addresses = after.addresses;

    if (after.company != before.company)
        out.company = after.company;

    if (!(after.photo == before.photo))
        out.photo = after.photo;

    return out;
}

Contact Merge(const std::vector<Contact> &contacts) noexcept
{
    Contact out { contacts.front() };

    for (size_t i = 1; i < contacts.size(); i++)
    {
        const Contact &c { contacts[i] };

        for (size_t f = 0; f < out.text.size(); f++)
            if (out.text[f].empty())
                out.text[f] = c.text[f];
            else if (Field(f) == Field::Note && !c.text[f].empty() && out.text[f].find(c.text[f]) == std::string::npos)
                out.text[f] += "\n" + c.text[f];

        for (size_t k = 0; k < out.values.size(); k++)
            for (const Value &v : c.values[k])
            {
                // The same one written another way ("555 1234", "555-1234")
                const auto plain { [k](const std::string &s){
                    std::string p { Fold(s) };

                    if (Kind(k) == Kind::Phone)
                        std::erase_if(p, [](char ch){ return (ch < '0' || ch > '9') && ch != '+'; });

                    return p;
                } };

                if (std::none_of(out.values[k].begin(), out.values[k].end(), [&](const Value &o){ return plain(o.value) == plain(v.value); }))
                    out.values[k].push_back(v);
            }

        for (const Address &a : c.addresses)
            if (std::none_of(out.addresses.begin(), out.addresses.end(), [&a](const Address &o){ return Fold(o.text()) == Fold(a.text()); }))
                out.addresses.push_back(a);

        if (!out.photo && c.photo)
            out.photo = c.photo;
    }

    return out;
}

}
