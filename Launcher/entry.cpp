
#include "stdafx.h"
#include "Launcher.h"


static void startLauncherLog()
{
    char logPath[MAX_PATH];
    DWORD length = GetModuleFileNameA(nullptr, logPath, ARRAYSIZE(logPath));
    if (length == 0 || length >= ARRAYSIZE(logPath))
        return;

    char *lastSeparator = strrchr(logPath, '\\');
    if (lastSeparator)
        lastSeparator[1] = '\0';
    else
        logPath[0] = '\0';

    if (strcat_s(logPath, ARRAYSIZE(logPath), "Launcher.log") != 0)
        return;

    FILE *stream;
    if (freopen_s(&stream, logPath, "w", stdout) != 0)
        return;

    freopen_s(&stream, logPath, "a", stderr);
    fprintf(stdout, "BugsDecomp launcher started\n");
    fprintf(stdout, "Log file: %s\n", logPath);
}


int main(int argc, char **argv)
{
    startLauncherLog();

    // just create and run a `Launcher` instance
    Launcher launcher;
    int result = launcher.run(argc, argv);
    fprintf(stdout, "Launcher exited with code %d\n", result);
    fflush(stdout);
    fflush(stderr);
    return result;
}
