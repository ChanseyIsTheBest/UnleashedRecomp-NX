// No precompiled header here (UnleashedRecomp/CMakeLists.txt): libnx's names clash with the port's.
#include <switch.h>

#include <cstdio>

#include <os/switch_message.h>

void os::switch_message::Show(const char* title, const char* text)
{
    // libnx's text console: its own small font, drawn by the processor. 80 columns, 45 rows.
    consoleInit(nullptr);
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    PadState pad;
    padInitializeAny(&pad);

    printf("\x1b[4;4H\x1b[1m%s\x1b[0m\n\n", title);
    int column = 0;
    for (const char* at = text; *at != '\0'; at++)
    {
        if (column == 0 && *at != '\n')
            column = printf("    ");
        putchar(*at);
        column = *at == '\n' ? 0 : column + 1;
    }
    printf("\n\n    Press + to close.\n");

    while (appletMainLoop())
    {
        padUpdate(&pad);
        if (padGetButtonsDown(&pad) & HidNpadButton_Plus)
            break;
        consoleUpdate(nullptr);
    }
    consoleExit(nullptr);
}
