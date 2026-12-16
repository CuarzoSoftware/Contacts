#include <App/App.h>
#include <App/ContactsWindow.h>
#include <CZ/Marco/MApp.h>
#include <CZ/Marco/MTheme.h>
#include <CZ/Core/CZTimer.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

using namespace CZ;
using namespace CT;

int main(int argc, char **argv)
{
    MAppRequest request;

    for (int i = 1; i < argc; i++)
    {
        if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-h"))
        {
            printf("Usage: cz-contacts [FILE...]\n\n"
                   "Your contacts (%s), and the ones of the Internet accounts (System Settings),\n"
                   "kept up to date by cz-taskd (the cz-contacts-sync task) even while Contacts isn't\n"
                   "running. Running it again brings the open window forward.\n\n"
                   "  FILE  vCards (.vcf) to import\n",
                   Store::Dir().c_str());
            return 0;
        }

        request.files.emplace_back(argv[i]);
    }

    // Already running: that one comes forward (and imports them)
    if (request.send("org.cuarzo.Contacts"))
        return 0;

    auto app { MApp::Make() };

    if (!app)
        return 1;

    app->setAppId("org.cuarzo.Contacts");
    MTheme::CSDMoveOutset = 100; // The window is also dragged by the top of the card (its photo and name)
    App::Load();
    app->setRequestHandler(App::Handle);
    App::InitMenuBar();

    App::Window().setMapped(true);
    App::AskForAccounts();
    App::CheckProblems();

    if (!request.files.empty())
        App::Handle(request);

    // For scripts and tests: commands run a second apart ("new-card,save")
    std::vector<std::string> commands;

    if (const char *list { getenv("CONTACTS_COMMANDS") })
        for (std::string rest { list }; !rest.empty(); )
        {
            const size_t comma { std::min(rest.find(','), rest.size()) };
            commands.emplace_back(rest.substr(0, comma));
            rest.erase(0, std::min(comma + 1, rest.size()));
        }

    CZTimer commandTimer;
    size_t next { 0 };
    commandTimer.setCallback([&](CZTimer *timer){
        if (next >= commands.size())
            return;

        App::Window().command(commands[next]);

        if (++next < commands.size())
            timer->start(1000);
    });

    if (!commands.empty())
        commandTimer.start(1500);

    const int code { app->run() };
    App::Unload();
    return code;
}
