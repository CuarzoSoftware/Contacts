# Contacts

Contacts for the [Cuarzo](https://github.com/CuarzoSoftware/Cuarzo) desktop, modeled after macOS
Ventura's Contacts. Made with Kay and Marco. The contacts of Internet accounts are kept in sync,
even while it's closed, by a [Taskd](https://github.com/CuarzoSoftware/Taskd) task.

## What it does

- **Cards**: photo, names, company, phones, emails, web pages, birthday and other dates, related
  names, social profiles, instant messages, addresses and a note. Each value has a label (or your
  own). Edit turns the card into fields; the + button adds the less usual ones. The note can be
  written without editing the card.
- **Buttons** to send a message, call or write an email, with the apps that do it (gray if there's
  none). Clicking a label shows what else can be done with it.
- **Lists**: drag contacts to them. Deleting a list doesn't delete its contacts. **Smart lists**
  hold the cards that match some rules (only on this computer).
- **Internet accounts** (CardDAV: iCloud, Fastmail, Nextcloud...), added in System Settings ›
  Internet Accounts: their contacts and lists are shown under each account, and kept in sync both
  ways. Dragging a contact to another account moves or copies it, after asking.
- **Search** (Ctrl + F) in the whole card, finding **duplicates** and merging cards, importing and
  exporting vCards (also copying and pasting them), and each card in its own window (double-click).
- Everything can be undone (Ctrl + Z).

Its menus (File, Edit, View, Card, Window, Help) are in the global menu bar (Heaven), with Contacts'
shortcuts (⌘ is Ctrl): Ctrl + N for a new card, Ctrl + Shift + N for a new list, Ctrl + L to edit,
Ctrl + [ and ] for the previous and next card, Ctrl + , for the settings.

## Files

In `$XDG_DATA_HOME/cz-contacts/` (`CZ_CONTACTS_DIR` names another directory):

- `contacts.vcf`: the contacts and lists on this computer, as vCards.
- `settings.conf`: the smart lists, your own card and how names are shown.
- `accounts/`: the Internet accounts' ones.

## Internet accounts

The first time there's an account with Contacts on, Contacts asks to use the accounts (System
Settings shows the question, and can change the answer later). Once allowed, the task
`cz-contacts-sync.so`, run by `cz-taskd`, syncs them every five minutes, right after something
changes in Contacts, and when asked (View > Refresh, Ctrl + R).

Contacts itself never uses the network: it reads what the task keeps in `accounts/`, and leaves its
changes there to be sent. So everything can be seen and changed offline. Things to know:

- If a card was also changed in the server meanwhile, the server's version is kept, and Contacts
  tells it.
- What Contacts has no fields for stays as it was in the card.
- Lists are cards too (as in iCloud). Servers that group contacts in another way don't show theirs.
- If an account has several address books, all are shown together, and new cards go to the first one
  that can be written.
- Photos kept apart from their cards (iCloud's) are only asked to the account's own servers.

The code: `src/Model/VCard.h` (vCards), `src/Model/Contact.h` (what they say), `src/Model/Remote.h`
(what's kept here, and the changes to send) and `src/Task/Syncer.h` (the sync).

## Building

Contacts is built with the Cuarzo tree (`subprojects/cz-contacts`, option `with_contacts`, which also
builds Taskd). The app can be left out (option `app`: the task alone).

```bash
$ cz-contacts
$ cz-contacts people.vcf    # Imports them, after asking
```

Only one instance runs: launching it again shows the window of the one running.

For tests, `CONTACTS_COMMANDS="new-card,save"` runs commands (by id, see
`ContactsWindow::addCommands()`) a second apart, and `meson test` checks the vCards, the changes and
the smart lists (`tests/model-tests.cpp`).
