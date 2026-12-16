#ifndef CT_SYNCER_H
#define CT_SYNCER_H

#include <CZ/Services/SVAccountSync.h>
#include <CZ/Taskd/TDFileMonitor.h>
#include <CZ/Taskd/TDTask.h>

/**
 * Keeps the contacts of the Internet accounts (CardDAV) up to date, both ways (see
 * Model/Remote.h): sends the changes made in Contacts, then reads what changed in the servers.
 *
 * It syncs every few minutes, when Contacts changes something or asks for it, and when the
 * accounts change. Only with accounts that have Contacts on, and only if the user lets Contacts
 * use them (Contacts asks: it never does).
 *
 * When to sync each account is decided by CZ::SVAccountSync: here is how.
 */
class Syncer final
{
public:
    explicit Syncer(CZ::TDTask &task) noexcept;

    /// The app accounts are used as (SVAccounts::access()).
    static constexpr const char *AppId { "org.cuarzo.Contacts" };

private:
    void filesChanged() noexcept;

    CZ::SVAccountSync m_sync;
    CZ::TDFileMonitor m_monitor;
};

#endif // CT_SYNCER_H
