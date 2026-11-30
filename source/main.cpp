#include "app.hpp"
#include <switch.h>

int main(int argc, char* argv[]) {
    // Initialize Nintendo Switch native services
    romfsInit();
    socketInitializeDefault();
    plInitialize(PlServiceType_User);
    psmInitialize();
    nifmInitialize(NifmServiceType_User);

    {
        App app;
        if (argc > 0 && argv[0]) {
            app.setNroPath(argv[0]);
        }
        if (app.init()) {
            app.run();
        }
        app.shutdown();
    }

    nifmExit();
    psmExit();
    plExit();
    socketExit();
    romfsExit();
    return 0;
}
