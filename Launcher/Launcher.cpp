
#include "stdafx.h"
#include "Launcher.h"
#include "ProcessMemory.h"


/// <summary>
/// Checks an argument string for a prefix, and returns the suffix on match.
/// </summary>
/// <param name="arg">Argument string to check</param>
/// <param name="prefix">Prefix to check for</param>
/// <returns>
/// Pointer within the arg to the suffix, or `nullptr` for no match
/// </returns>
static const char *checkArgPrefix(const char *arg, const char *prefix)
{
    size_t n = strlen(prefix);
    if (!strncmp(arg, prefix, n))
        return arg + n;

    return nullptr;
}


/// <summary>
/// Reads the current resolution of the primary display.
/// </summary>
static bool getPrimaryResolution(int &width, int &height)
{
    DEVMODEA mode = { 0 };
    mode.dmSize = sizeof(mode);
    if (!EnumDisplaySettingsA(nullptr, ENUM_CURRENT_SETTINGS, &mode))
        return false;

    if (mode.dmPelsWidth < 320 || mode.dmPelsWidth > 7680 ||
        mode.dmPelsHeight < 240 || mode.dmPelsHeight > 4320)
    {
        return false;
    }

    width = static_cast<int>(mode.dmPelsWidth);
    height = static_cast<int>(mode.dmPelsHeight);
    return true;
}


/// <summary>
/// Parses a resolution in WIDTHxHEIGHT form, or "auto" for the primary display.
/// </summary>
static bool parseResolution(const char *value, int &width, int &height)
{
    if (!value || !*value)
        return false;

    if (_stricmp(value, "auto") == 0)
    {
        if (getPrimaryResolution(width, height))
            return true;

        width = 1024;
        height = 768;
        return true;
    }

    char *separator;
    long parsedWidth = strtol(value, &separator, 10);
    if (separator == value || (*separator != 'x' && *separator != 'X'))
        return false;

    const char *heightText = separator + 1;
    char *end;
    long parsedHeight = strtol(heightText, &end, 10);
    if (end == heightText || *end != '\0')
        return false;

    // Keep requests within dimensions the 32-bit game can reasonably use.
    if (parsedWidth < 320 || parsedWidth > 7680 ||
        parsedHeight < 240 || parsedHeight > 4320)
    {
        return false;
    }

    width = static_cast<int>(parsedWidth);
    height = static_cast<int>(parsedHeight);
    return true;
}


Launcher::Launcher() :
    cmdline(" /b00 /opengl"),
    resolutionWidth(1024),
    resolutionHeight(768),
    fullscreen(false),
    pause(false)
{
    getPrimaryResolution(resolutionWidth, resolutionHeight);
}


void Launcher::showUsage()
{
    puts("Launcher options:");
    puts("    /help               Show this help and exit");
    puts("    /exe:<exe path>     Set path to game to launch");
    puts("    /cwd:<work dir>     Set game working directory");
    puts("    /cmdline:<cmdline>  Specify command line for the game");
    puts("    /resolution:WxH|auto Set render resolution (auto uses primary display)");
    puts("    /fullscreen         Start the game fullscreen (default: windowed)");
    puts("    /windowed           Start the game in a window");
    puts("    /dll:<dll path>     Set path to the DLL to inject");
    puts("    /pause              Pause before DLL injection");
}

std::optional<int> Launcher::parseArgs(std::vector<const char *> &&args)
{
    for (auto arg : args)
    {
        // only allow non-empty args that start with forward slash
        if (arg[0] != '/')
        {
            fprintf(stderr, "Invalid argument '%s'\n", arg);
            return 1;
        }

        if (!strcmp(arg, "/help"))
        {
            showUsage();
            return 0;
        }

        if (const char *val = checkArgPrefix(arg, "/exe:"))
        {
            exePath = val;
            continue;
        }

        if (const char *val = checkArgPrefix(arg, "/cwd:"))
        {
            cwdPath = val;
            continue;
        }

        if (const char *val = checkArgPrefix(arg, "/cmdline:"))
        {
            cmdline = val;
            continue;
        }

        if (const char *val = checkArgPrefix(arg, "/resolution:"))
        {
            if (!parseResolution(val, resolutionWidth, resolutionHeight))
            {
                fprintf(stderr,
                    "Invalid resolution '%s' (use WIDTHxHEIGHT, from 320x240 to 7680x4320)\n",
                    val);
                return 1;
            }
            continue;
        }

        if (!strcmp(arg, "/fullscreen"))
        {
            fullscreen = true;
            continue;
        }

        if (!strcmp(arg, "/windowed"))
        {
            fullscreen = false;
            continue;
        }

        if (const char *val = checkArgPrefix(arg, "/dll:"))
        {
            dllPath = val;
            continue;
        }

        if (!strcmp(arg, "/pause"))
        {
            pause = true;
            continue;
        }

        fprintf(stderr, "Invalid argument '%s'\n", arg);
        return 1;
    }

    return std::nullopt;
}


bool Launcher::launchGame(PROCESS_INFORMATION &procInfo) const
{
    // The fullscreen launcher mode uses the game's windowed renderer path.
    // The injected DLL turns that window into a borderless primary-monitor
    // window, avoiding the game's fullscreen focus/minimize behavior.
    std::string gameCmdline = cmdline + " /win /x" +
        std::to_string(resolutionWidth) + " /y" +
        std::to_string(resolutionHeight);

    puts("About to create game process");
    printf("  path: %s\n", exePath.c_str());
    printf("   cwd: %s\n", cwdPath.c_str());
    printf("  args: %s\n", gameCmdline.c_str());

    STARTUPINFO startInfo = { 0 };
    startInfo.cb = sizeof startInfo;

    if (fullscreen && !SetEnvironmentVariableA("BBLIT_BORDERLESS", "1"))
    {
        fputs("Unable to set borderless fullscreen launch mode\n", stderr);
        return false;
    }

    // start the game!
    BOOL res = CreateProcessA(
        exePath.c_str(),
        const_cast<char *>(gameCmdline.c_str()),
        nullptr,
        nullptr,
        FALSE,
        CREATE_SUSPENDED,
        nullptr,
        cwdPath.c_str(),
        &startInfo,
        &procInfo
    );

    DWORD createError = res ? ERROR_SUCCESS : GetLastError();
    if (fullscreen)
        SetEnvironmentVariableA("BBLIT_BORDERLESS", nullptr);

    if (!res)
    {
        SetLastError(createError);
        return false;
    }

    printf("Success! PID: %u\n", procInfo.dwProcessId);

    return true;
}


std::string Launcher::getFullDllPath() const
{
    char path[MAX_PATH];

    DWORD res = GetFullPathNameA(dllPath.c_str(), sizeof path, path, nullptr);
    if (!res)
        return std::string();

    return path;
}

bool Launcher::injectDll(HANDLE hProcess) const
{
    DWORD threadId;

    // The DLL is loaded by a thread spawned in the game process, which means
    // relative paths depend on the game's working directory. Because the
    // launcher sets a potentially different working directory for the game, the
    // DLL path needs to be resolved to a full path now so the remote thread can
    // find it.
    std::string dllPath = getFullDllPath();

    printf("Injecting DLL: %s\n", dllPath.c_str());

    size_t size = dllPath.length() + 1;

    // allocate some space in the process for DLL path (with NUL terminator)
    auto mem = ProcessMemory::tryCreate(hProcess, size);
    if (!mem)
        return false;

    // write path + NUL terminator
    if (mem->write(0, dllPath.c_str(), size) != size)
        return false;

    // create a temporary thread in the process to load the DLL
    HANDLE hThread = CreateRemoteThread(
        hProcess,
        nullptr,
        0,
        reinterpret_cast<LPTHREAD_START_ROUTINE>(LoadLibraryA),
        mem->baseAddress(),
        0,
        &threadId
    );
    if (!hThread)
        return false;

    // wait for thread to exit, signalling the DLL has finished patching itself
    // into the game
    WaitForSingleObject(hThread, INFINITE);

    puts("Success!");

    CloseHandle(hThread);
    return true;
}


int Launcher::run(int argc, char **argv)
{
    PROCESS_INFORMATION procInfo;

    assert(argc > 0);
    assert(argv);
    // skip argv[0] (prog name); rest go to args
    std::vector<const char *> args(&argv[1], &argv[argc]);

    // parse args
    if (auto res = parseArgs(std::move(args)))
        return *res;

    // at this point, exe and cwd path must be set
    if (exePath.empty())
    {
        fputs("BBLiT exe path not specified\n", stderr);
        return 2;
    }
    if (cwdPath.empty())
    {
        fputs("BBLiT working directory not specified\n", stderr);
        return 2;
    }
    // DLL path must also be set
    if (dllPath.empty())
    {
        fputs("DLL path not specified\n", stderr);
        return 2;
    }

    // launch game process
    if (!launchGame(procInfo))
    {
        fputs("Unable to start game\n", stderr);
        return 3;
    }

    // pause if requested
    if (pause)
    {
        puts("Pausing before DLL injection");
        system("pause");
    }

    // inject the DLL into the process
    if (!injectDll(procInfo.hProcess))
    {
        // go ahead and kill the game process
        TerminateProcess(procInfo.hProcess, 1);
        CloseHandle(procInfo.hThread);
        CloseHandle(procInfo.hProcess);
        fputs("Unable to inject DLL\n", stderr);
        return 4;
    }

    // game's main thread is ready to run now
    ResumeThread(procInfo.hThread);

    CloseHandle(procInfo.hThread);
    CloseHandle(procInfo.hProcess);
    return 0;
}
