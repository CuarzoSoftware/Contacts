// What's kept, read and written: vCards, contacts, lists, the accounts' files.
#include <Model/Remote.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>

using namespace CT;

static int s_failed { 0 };

#define CHECK(x) do { if (!(x)) { s_failed++; printf("%s:%d: %s\n", __FILE__, __LINE__, #x); } } while (0)
#define SAME(a, b) do { const std::string va { a }, vb { b }; if (va != vb) { s_failed++; printf("%s:%d: %s\n  is   \"%s\"\n  not  \"%s\"\n", __FILE__, __LINE__, #a, va.c_str(), vb.c_str()); } } while (0)

static VCard Card(const std::string &text) { const auto cards { VCard::Parse(text) }; CHECK(cards.size() == 1); return cards.empty() ? VCard {} : cards.front(); }
static bool Has(const VCard &c, const std::string &line) { const std::string t { c.text() }; return t.find("\r\n" + line + "\r\n") != std::string::npos; }

static const char *Apple {
    "BEGIN:VCARD\r\nVERSION:3.0\r\nPRODID:-//Apple Inc.//iOS 16.0//EN\r\nN:Appleseed;John;Q;Dr.;Jr.\r\nFN:Dr. John Q Appleseed Jr.\r\n"
    "ORG:Apple\\, Inc.;Sales;West\r\nTITLE:Boss\r\nitem1.EMAIL;type=INTERNET;type=pref:john@apple.com\r\nitem1.X-ABLabel:_$!<School>!$_\r\n"
    "EMAIL;type=INTERNET;type=HOME:home@apple.com\r\nTEL;type=IPHONE;type=CELL;type=VOICE;type=pref:(408) 555-0126\r\n"
    "TEL;type=HOME;type=FAX:555-9999\r\nitem2.ADR;type=HOME;type=pref:;;1 Infinite Loop\\nBuilding 4;Cupertino;CA;95014;United States\r\n"
    "item2.X-ABADR:us\r\nitem3.X-ABRELATEDNAMES;type=pref:Jane\r\nitem3.X-ABLabel:_$!<Mother>!$_\r\nitem4.X-ABDATE;type=pref:2010-05-06\r\n"
    "item4.X-ABLabel:_$!<Anniversary>!$_\r\nBDAY;X-APPLE-OMIT-YEAR=1604:1604-02-29\r\nX-SOCIALPROFILE;type=twitter;x-user=john:http://twitter.com/john\r\n"
    "IMPP;X-SERVICE-TYPE=Jabber;type=HOME:xmpp:john@jabber.org\r\nitem5.URL;type=pref:http\\://apple.com\r\nitem5.X-ABLabel:_$!<HomePage>!$_\r\n"
    "NOTE:One\\nTwo\\; three\r\nX-CUSTOM;A=b:kept;as,is\r\nUID:AAA-1\r\nEND:VCARD\r\n" };

static void Vcards()
{
    const VCard card { Card(Apple) };
    SAME(Card(card.text()).text(), card.text());
    CHECK(Has(card, "X-CUSTOM;A=b:kept;as,is"));

    const Contact c { Contact::Read(card) };
    SAME(c.uid, "AAA-1");
    SAME(c[Field::First], "John");
    SAME(c[Field::Last], "Appleseed");
    SAME(c[Field::Suffix], "Jr.");
    SAME(c[Field::Company], "Apple, Inc.");
    SAME(c[Field::Department], "Sales");
    SAME(c[Field::Note], "One\nTwo; three");
    SAME(c[Field::Birthday], "--02-29");
    CHECK((c[Kind::Email] == std::vector<Value> { { "school", "john@apple.com" }, { "home", "home@apple.com" } }));
    CHECK((c[Kind::Phone] == std::vector<Value> { { "iPhone", "(408) 555-0126" }, { "home fax", "555-9999" } }));
    CHECK((c[Kind::Related] == std::vector<Value> { { "mother", "Jane" } }));
    CHECK((c[Kind::Date] == std::vector<Value> { { "anniversary", "2010-05-06" } }));
    CHECK((c[Kind::Social] == std::vector<Value> { { "Twitter", "john" } }));
    CHECK((c[Kind::Message] == std::vector<Value> { { "Jabber", "john@jabber.org" } }));
    CHECK((c[Kind::Url] == std::vector<Value> { { "homepage", "http://apple.com" } }));
    CHECK(c.addresses.size() == 1);
    SAME(c.addresses[0].text(), "1 Infinite Loop\nBuilding 4\nCupertino CA 95014\nUnited States");

    // Nothing changed: nothing is written
    VCard same { card };
    c.write(same);
    SAME(same.text(), card.text());

    // Only what did
    Contact d { c };
    d[Kind::Phone][0].value = "1";
    d[Kind::Email].erase(d[Kind::Email].begin());
    d[Field::Company] = "Pear";
    d.addresses[0].city = "Paris";
    VCard changed { card };
    d.write(changed);
    CHECK(Contact::Read(changed) == d);
    CHECK(Has(changed, "TEL;TYPE=IPHONE;TYPE=CELL;TYPE=VOICE;TYPE=pref:1"));
    CHECK(Has(changed, "ORG:Pear;Sales;West"));
    CHECK(Has(changed, "item2.X-ABADR:us"));
    CHECK(!Has(changed, "item1.X-ABLABEL:_$!<School>!$_"));
    CHECK(Has(changed, "X-CUSTOM;A=b:kept;as,is"));

    // Labels, both ways
    for (const std::string label : { "mobile", "iPhone", "home", "work", "main", "home fax", "work fax", "pager", "other", "Car, red" })
    {
        Contact e { d };
        e[Kind::Phone][0].label = label;
        e[Kind::Phone].push_back({ label, "77" });
        e[Kind::Url][0].label = "work";
        e[Kind::Date].push_back({ "First day", "--03-04" });
        VCard v { changed };
        e.write(v);
        CHECK(Contact::Read(Card(v.text())) == e);
    }

    // Each kind, from nothing, and back to nothing
    Contact n;
    n.uid = "B";
    n[Field::First] = "Ñandú";

    for (size_t k = 0; k < size_t(Kind::Count); k++)
        for (const std::string &label : KindLabels(Kind(k)))
            n.values[k].push_back({ label, Kind(k) == Kind::Date ? "1999-01-02" : "x;y,z" + label });

    n.addresses = { { "work", "A\nB", "C", "D", "E", "F" }, { "Beach", "", "Viña", "", "", "" } };
    n.photo.data = std::make_shared<const std::string>(std::string("\x89PNG\0\xFF\n", 7) + std::string(300, 'a'));
    n[Field::Birthday] = "1980-12-31";
    n.company = true;
    VCard v;
    n.write(v);
    const Contact back { Contact::Read(Card(v.text())) };
    CHECK(back == n);

    for (size_t k = 0; k < size_t(Kind::Count); k++)
        CHECK(back.values[k] == n.values[k]);

    const std::string text { v.text() };

    for (size_t i = 0, start = 0; i < text.size(); i++)
        if (text[i] == '\n')
        {
            CHECK(i - start <= 76);
            start = i + 1;
        }

    Contact none;
    none.uid = "B";
    none.write(v);
    CHECK(Contact::Read(v).values == none.values);
    CHECK(!v.find("X-ABLABEL") && !v.find("PHOTO") && !v.find("ADR"));

    // Reordered, with one removed
    Contact r { n };
    std::reverse(r[Kind::Related].begin(), r[Kind::Related].end());
    r[Kind::Related].erase(r[Kind::Related].begin() + 2);
    VCard w;
    n.write(w);
    r.write(w);
    CHECK(Contact::Read(Card(w.text())) == r);
}

static void Others()
{
    // 2.1, quoted-printable and Latin-1
    const Contact old { Contact::Read(Card("BEGIN:VCARD\nVERSION:2.1\nN;CHARSET=UTF-8;ENCODING=QUOTED-PRINTABLE:P=C3=A9rez;Jos=C3=A9;;;\n"
        "NOTE;ENCODING=QUOTED-PRINTABLE:a=0D=0Ab=\nc\nTEL;CELL:123\nTEL;WORK;FAX:9\nPHOTO;JPEG;ENCODING=BASE64:\n /9j/\n\nORG:Caf\xE9\nEND:VCARD\n")) };
    SAME(old[Field::Last], "Pérez");
    SAME(old[Field::First], "José");
    SAME(old[Field::Note], "a\nbc");
    SAME(old[Field::Company], "Café");
    CHECK((old[Kind::Phone] == std::vector<Value> { { "mobile", "123" }, { "work fax", "9" } }));
    CHECK(old.photo && *old.photo.data == "\xFF\xD8\xFF");

    // 4.0
    const VCard v4 { Card("BEGIN:VCARD\r\nVERSION:4.0\r\nUID:urn:uuid:ABC\r\nFN:Ana\r\nTEL;VALUE=uri;TYPE=\"voice,home\":tel:+1-555\r\nBDAY:--0203\r\nPHOTO:data:image/jpeg;base64,/9j/\r\nEND:VCARD\r\n") };
    Contact c { Contact::Read(v4) };
    SAME(c.uid, "ABC");
    SAME(c[Field::First], "Ana");
    SAME(c[Field::Birthday], "--02-03");
    CHECK((c[Kind::Phone] == std::vector<Value> { { "home", "+1-555" } }));
    CHECK(bool(c.photo));
    c[Field::Birthday] = "--05-06";
    VCard w { v4 };
    c.write(w);
    CHECK(Has(w, "BDAY:--0506"));
    CHECK(Contact::Read(w) == c);

    // Photos with an address: left as they are once read
    const VCard p { Card("BEGIN:VCARD\nVERSION:3.0\nN:A;B;;;\nFN:B A\nPHOTO;VALUE=uri:https://gateway.icloud.com/x\nEND:VCARD\n") };
    Contact q { Contact::Read(p) };
    SAME(q.photo.url, "https://gateway.icloud.com/x");
    q.photo.data = std::make_shared<const std::string>("jpg");
    VCard s { p };
    q.write(s);
    SAME(s.text(), p.text());
    q.photo = {};
    q.write(s);
    CHECK(!s.find("PHOTO"));

    CHECK(VCard::Parse("").empty());
    CHECK(VCard::Parse("hello\nEND:VCARD").empty());
    CHECK(VCard::Parse("BEGIN:VCARD\nN:A\nBEGIN:VCARD\nN:B").size() == 2);
    SAME(Base64Decode(Base64Encode("abcde")), "abcde");
    CHECK(SplitValue("a\\;b;;c\\").size() == 3);

    // Lists
    VCard g { Card("BEGIN:VCARD\nVERSION:3.0\nN:Friends\nFN:Friends\nX-ADDRESSBOOKSERVER-KIND:group\nX-ADDRESSBOOKSERVER-MEMBER:urn:uuid:A\nX-ADDRESSBOOKSERVER-MEMBER:urn:uuid:B\nUID:G\nEND:VCARD\n") };
    CHECK(List::Is(g) && !List::Is(v4));
    List l { List::Read(g) };
    CHECK(l.has("A") && l.has("B") && !l.has("C"));
    l.members = { "B", "C" };
    l.name = "Amigos";
    l.write(g);
    CHECK(List::Read(g) == l);
}

static void Names()
{
    Contact c;
    c[Field::First] = "Ángela";
    c[Field::Last] = "Ørsted";
    SAME(Fold("ÁÉÍÓÚÜÑçŁßŸž Œ"), "aeiouuncl" "syz o");
    SAME(SortKey(c), "orsted angela");
    SAME(Initial(SortKey(c)), "O");
    SAME(Initial(SortKey(c, false)), "A");
    SAME(Initial("5"), "#");
    SAME(Initial("жук"), "ж");
    SAME(NameOf(c).bold, "Ørsted");
    SAME(NameOf(c).text(), "Ángela Ørsted");
    SAME(NameOf(c, true).text(), "Ørsted Ángela");
    SAME(NameOf(c, true, true).bold, "Ørsted");
    SAME(NameOf(c, true, false).bold, "Ángela");
    SAME(NameOf(c, false, false).bold, "Ángela");
    c[Field::Company] = "ACME";
    SAME(FullName(c), "Ángela Ørsted");
    c.company = true;
    SAME(FullName(c), "ACME");
    SAME(FullName(Contact {}), "No Name");

    c[Kind::Phone] = { { "mobile", "+56 (9) 1234-5678" } };
    CHECK(Matches(c, "912345"));
    CHECK(Matches(c, "angela orst"));
    CHECK(Matches(c, "acme"));
    CHECK(!Matches(c, "angela bob"));

    SAME(Date::FromUser("3/1/1990")->text(), "1990-03-01");
    SAME(Date::FromUser("25/12/1990")->text(), "1990-12-25");
    SAME(Date::FromUser("march 1, 1990")->text(), "1990-03-01");
    SAME(Date::FromUser("1 Mar")->text(), "--03-01");
    SAME(Date::FromUser("2/29")->text(), "--02-29");
    CHECK(!Date::FromUser("2/30") && !Date::FromUser("2/29/1999") && !Date::FromUser("hello") && !Date::FromUser(""));
    SAME(Date::Parse("19900301")->shown(), "March 1, 1990");
    SAME(Date::Parse("1990-03-01T00:00:00Z")->text(), "1990-03-01");

    Contact a, b;
    a[Field::First] = b[Field::First] = "Bob";
    b[Field::Note] = "note";
    a[Kind::Phone] = { { "home", "555 1234" } };
    b[Kind::Phone] = { { "work", "555-1234" }, { "work", "777" } };
    const Contact m { Merge({ a, b }) };
    CHECK(m[Kind::Phone].size() == 2);
    SAME(m[Field::Note], "note");

    Contact edited { a }, now { a };
    edited[Field::Last] = "Jones";
    now[Kind::Phone].clear();
    const Contact both { ApplyChanges(a, edited, now) };
    CHECK(both[Field::Last] == "Jones" && both[Kind::Phone].empty());
}

static void Stores()
{
    Store s;
    s.load();
    CHECK(s.contacts.empty());

    Store before { s };
    Contact c;
    c[Field::First] = "Ann";
    c[Kind::Email] = { { "home", "ann@x.org" } };
    const std::string id { s.add("", c).id };
    List &l { s.addList("", "Pals") };
    const std::string listId { l.id };
    l.members.push_back(s.contact(id)->uid);
    s.settings.smart = { { "smart", "Mine", true, { { Rule::What::Email, Rule::Is::EndsWith, "X.ORG" }, { Rule::What::List, Rule::Is::Is, "pals" } } } };
    s.settings.account = "";
    CHECK(s.write(before).size() == 2);
    CHECK(s.saveLocal() && s.saveSettings());
    CHECK(s.matches(*s.contact(id), s.settings.smart[0]));

    Store again;
    again.load();
    CHECK(again.contacts.size() == 1 && again.lists.size() == 1);
    CHECK(again.settings == s.settings);
    CHECK(again.contact(id) && *again.contact(id) == *s.contact(id));
    CHECK(again.listsWith(*again.contact(id)).size() == 1);

    before = again;
    again.remove(id);
    CHECK(again.list(listId)->members.empty());
    CHECK(again.write(before).size() == 2);

    // An account
    RemoteCache cache;
    const std::string url { "https://x/book/" };
    cache.home = "https://x/";
    cache.books.push_back({ { "acc", url, "Card", false }, "1" });
    RemoteCache::Item item;
    item.account = "acc";
    item.book = url;
    item.etag = "\"1\"";
    item.vcard = std::make_shared<const std::string>(Apple);
    cache.resources[url + "a.vcf"] = item;
    CHECK(cache.save("acc"));

    Store r;
    r.load();
    LoadRemote(r);
    const std::string a { url + "a.vcf" };
    CHECK(r.contact(a) && r.editable(a) && r.writable("acc") && !r.writable("other"));
    SAME(*r.resources[a].vcard, Apple);

    // Changed twice before it's sent: one change, over the server's version
    for (const std::string name : { "Zed", "Zoe" })
    {
        before = r;
        (*r.contact(a))[Field::First] = name;
        CHECK(QueueChanged(r, r.write(before)));
    }

    auto out { ReadOutbox("acc") };
    CHECK(out.size() == 1 && out[0].etag == "\"1\"" && !out[0].remove);
    CHECK(out[0].vcard == *r.resources[a].vcard);

    Store seen;
    LoadRemote(seen);
    SAME((*seen.contact(a))[Field::First], "Zoe");

    before = r;
    r.remove(a);
    Contact fresh;
    fresh[Field::First] = "New";
    const std::string n { r.add("acc", fresh).id };
    CHECK(n.starts_with(url));
    CHECK(QueueChanged(r, r.write(before)));
    out = ReadOutbox("acc");
    CHECK(out.size() == 2);
    LoadRemote(seen);
    CHECK(!seen.contact(a) && seen.contact(n));

    RemoteCache::Remove("acc");
    LoadRemote(seen);
    CHECK(seen.contacts.empty() && seen.books.empty());
}

int main()
{
    char dir[] { "/tmp/cz-contacts-test-XXXXXX" };

    if (!mkdtemp(dir))
        return 1;

    setenv("CZ_CONTACTS_DIR", dir, 1);
    Vcards();
    Others();
    Names();
    Stores();
    std::filesystem::remove_all(dir);
    puts(s_failed ? "Some checks failed" : "All model checks passed");
    return s_failed ? 1 : 0;
}
