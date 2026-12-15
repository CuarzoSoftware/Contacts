/*
 * cz-contacts-sync: the contacts of the Internet accounts, kept up to date even while Contacts
 * isn't running.
 *
 * A task of cz-taskd (installed in its tasks directory): see Syncer.
 */

#include <Task/Syncer.h>

using namespace CZ;

static bool Load(TDTask &task)
{
    task.setData(std::make_shared<Syncer>(task));
    return true;
}

static void Unload(TDTask &)
{
    // Syncer stops its requests when destroyed (right after this)
}

CZ_TASKD_TASK("org.cuarzo.Contacts", "Syncs the contacts of the Internet accounts", Load, Unload);
