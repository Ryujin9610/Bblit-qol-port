#include "stdafx.h"
#include "windowfix.h"


static HWND (WINAPI *realCreateWindowExA)(DWORD, LPCSTR, LPCSTR, DWORD,
    int, int, int, int, HWND, HMENU, HINSTANCE, LPVOID);
static BOOL (WINAPI *realSetWindowPos)(HWND, HWND, int, int, int, int, UINT);
static BOOL (WINAPI *realShowWindow)(HWND, int);
static BOOL fullscreenFixEnabled;
static volatile LONG gameHasHadFocus;
static char windowLogPath[MAX_PATH];


static void writeWindowLog(const char *fmt, ...)
{
    char message[1024];
    va_list args;
    va_start(args, fmt);
    vsprintf_s(message, sizeof(message), fmt, args);
    va_end(args);

    OutputDebugStringA(message);

    if (windowLogPath[0])
    {
        FILE *file;
        if (fopen_s(&file, windowLogPath, "a") == 0 && file)
        {
            fprintf(file, "%s\n", message);
            fclose(file);
        }
    }
}


static void initializeWindowLog(HMODULE module)
{
    DWORD length = GetModuleFileNameA(module, windowLogPath, ARRAYSIZE(windowLogPath));
    if (length == 0 || length >= ARRAYSIZE(windowLogPath))
    {
        windowLogPath[0] = '\0';
        return;
    }

    char *lastSeparator = strrchr(windowLogPath, '\\');
    if (lastSeparator)
        lastSeparator[1] = '\0';
    else
        windowLogPath[0] = '\0';

    if (strcat_s(windowLogPath, ARRAYSIZE(windowLogPath), "WindowFix.log") != 0)
        windowLogPath[0] = '\0';
}


static BOOL wantsFullscreen(void)
{
    char commandLine[2048];
    char borderlessEnvironment[8];
    lstrcpynA(commandLine, GetCommandLineA(), ARRAYSIZE(commandLine));

    DWORD borderlessLength = GetEnvironmentVariableA("BBLIT_BORDERLESS",
        borderlessEnvironment, ARRAYSIZE(borderlessEnvironment));
    BOOL borderlessRequested = borderlessLength == 1 &&
        borderlessEnvironment[0] == '1';

    BOOL fullscreen = FALSE;
    char *context = NULL;
    char *token = strtok_s(commandLine, " \t", &context);
    while (token)
    {
        if (_stricmp(token, "/full") == 0)
            fullscreen = TRUE;
        else if (_stricmp(token, "/win") == 0)
            fullscreen = FALSE;
        token = strtok_s(NULL, " \t", &context);
    }

    return fullscreen || borderlessRequested;
}


static BOOL isGameWindowClassName(LPCSTR className)
{
    return (ULONG_PTR)className > 0xffff &&
        lstrcmpiA(className, "BBLiT Game") == 0;
}


static BOOL isGameWindowHandle(HWND hwnd)
{
    char className[128];
    return hwnd && GetClassNameA(hwnd, className, ARRAYSIZE(className)) > 0 &&
        isGameWindowClassName(className);
}


static BOOL anotherApplicationHasFocus(void)
{
    HWND foreground = GetForegroundWindow();
    DWORD foregroundProcessId = 0;
    if (foreground)
        GetWindowThreadProcessId(foreground, &foregroundProcessId);

    if (foregroundProcessId == GetCurrentProcessId())
    {
        InterlockedExchange(&gameHasHadFocus, 1);
        return FALSE;
    }

    return InterlockedCompareExchange(&gameHasHadFocus, 0, 0) != 0;
}


BOOL PatchImport(const char *dllName, const char *functionName,
    FARPROC hookFunction, FARPROC *originalFunction)
{
    BYTE *base = (BYTE *)GetModuleHandleA(NULL);
    if (!base)
        return FALSE;

    IMAGE_DOS_HEADER *dosHeader = (IMAGE_DOS_HEADER *)base;
    if (dosHeader->e_magic != IMAGE_DOS_SIGNATURE)
        return FALSE;

    IMAGE_NT_HEADERS32 *ntHeaders = (IMAGE_NT_HEADERS32 *)(base + dosHeader->e_lfanew);
    if (ntHeaders->Signature != IMAGE_NT_SIGNATURE ||
        ntHeaders->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR32_MAGIC)
    {
        return FALSE;
    }

    IMAGE_DATA_DIRECTORY *imports =
        &ntHeaders->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!imports->VirtualAddress)
        return FALSE;

    IMAGE_IMPORT_DESCRIPTOR *descriptor =
        (IMAGE_IMPORT_DESCRIPTOR *)(base + imports->VirtualAddress);
    for (; descriptor->Name; descriptor++)
    {
        const char *importDll = (const char *)(base + descriptor->Name);
        if (_stricmp(importDll, dllName) != 0)
            continue;

        if (!descriptor->OriginalFirstThunk)
            return FALSE;

        IMAGE_THUNK_DATA32 *names =
            (IMAGE_THUNK_DATA32 *)(base + descriptor->OriginalFirstThunk);
        IMAGE_THUNK_DATA32 *slots =
            (IMAGE_THUNK_DATA32 *)(base + descriptor->FirstThunk);

        for (; names->u1.AddressOfData; names++, slots++)
        {
            if (IMAGE_SNAP_BY_ORDINAL32(names->u1.Ordinal))
                continue;

            IMAGE_IMPORT_BY_NAME *importName =
                (IMAGE_IMPORT_BY_NAME *)(base + names->u1.AddressOfData);
            if (lstrcmpA((const char *)importName->Name, functionName) != 0)
                continue;

            DWORD oldProtection;
            if (!VirtualProtect(&slots->u1.Function, sizeof(DWORD),
                PAGE_READWRITE, &oldProtection))
            {
                return FALSE;
            }

            *originalFunction = (FARPROC)(ULONG_PTR)slots->u1.Function;
            slots->u1.Function = (DWORD)(ULONG_PTR)hookFunction;

            DWORD ignored;
            VirtualProtect(&slots->u1.Function, sizeof(DWORD), oldProtection, &ignored);
            FlushInstructionCache(GetCurrentProcess(), &slots->u1.Function, sizeof(DWORD));
            return TRUE;
        }
    }

    return FALSE;
}


static HWND WINAPI hookCreateWindowExA(DWORD exStyle, LPCSTR className,
    LPCSTR windowName, DWORD style, int x, int y, int width, int height,
    HWND parent, HMENU menu, HINSTANCE instance, LPVOID parameter)
{
    BOOL isGameWindow = isGameWindowClassName(className);

    if (isGameWindow && fullscreenFixEnabled)
    {
        POINT origin = { 0, 0 };
        HMONITOR monitor = MonitorFromPoint(origin, MONITOR_DEFAULTTOPRIMARY);
        MONITORINFO monitorInfo;
        ZeroMemory(&monitorInfo, sizeof(monitorInfo));
        monitorInfo.cbSize = sizeof(monitorInfo);

        if (monitor && GetMonitorInfoA(monitor, &monitorInfo))
        {
            int monitorWidth = monitorInfo.rcMonitor.right - monitorInfo.rcMonitor.left;
            int monitorHeight = monitorInfo.rcMonitor.bottom - monitorInfo.rcMonitor.top;
            writeWindowLog("Game window: primary monitor (%ld,%ld) %dx%d; requested %d,%d %dx%d",
                monitorInfo.rcMonitor.left, monitorInfo.rcMonitor.top,
                monitorWidth, monitorHeight, x, y, width, height);

            exStyle &= ~(DWORD)(WS_EX_WINDOWEDGE | WS_EX_CLIENTEDGE | WS_EX_DLGMODALFRAME);
            style = WS_POPUP | WS_VISIBLE | (style & (WS_CLIPSIBLINGS | WS_CLIPCHILDREN));
            x = monitorInfo.rcMonitor.left;
            y = monitorInfo.rcMonitor.top;
            width = monitorWidth;
            height = monitorHeight;
        }
        else
        {
            writeWindowLog("Unable to read primary monitor bounds; leaving game window unchanged");
        }
    }

    if (!realCreateWindowExA)
        return NULL;

    HWND hwnd = realCreateWindowExA(exStyle, className, windowName, style,
        x, y, width, height, parent, menu, instance, parameter);

    if (isGameWindow)
    {
        writeWindowLog("Game window created: hwnd=%p", hwnd);
    }

    return hwnd;
}


static BOOL WINAPI hookSetWindowPos(HWND hwnd, HWND insertAfter,
    int x, int y, int width, int height, UINT flags)
{
    if (fullscreenFixEnabled && isGameWindowHandle(hwnd))
    {
        BOOL background = anotherApplicationHasFocus();
        BOOL geometryWasRequested =
            (flags & (SWP_NOMOVE | SWP_NOSIZE)) != (SWP_NOMOVE | SWP_NOSIZE);
        flags |= SWP_NOMOVE | SWP_NOSIZE;

        if (background)
        {
            flags |= SWP_NOACTIVATE;

            if ((flags & SWP_HIDEWINDOW) && IsWindowVisible(hwnd))
            {
                flags &= ~SWP_HIDEWINDOW;
                writeWindowLog("Prevented background game window hide: hwnd=%p flags=0x%08lX",
                    hwnd, (unsigned long)flags);
            }

            LONG_PTR extendedStyle = GetWindowLongPtrA(hwnd, GWL_EXSTYLE);
            if ((extendedStyle & WS_EX_TOPMOST) || !(flags & SWP_NOZORDER))
            {
                insertAfter = HWND_BOTTOM;
                flags &= ~SWP_NOZORDER;
                writeWindowLog("Kept background game window behind other apps: hwnd=%p",
                    hwnd);
            }
        }

        if (geometryWasRequested)
        {
            writeWindowLog("Blocked game window move/resize: hwnd=%p requested %d,%d %dx%d",
                hwnd, x, y, width, height);
        }
    }

    if (!realSetWindowPos)
        return FALSE;

    return realSetWindowPos(hwnd, insertAfter, x, y, width, height, flags);
}


static BOOL isMinimizeShowCommand(int showCommand)
{
    return showCommand == SW_MINIMIZE ||
        showCommand == SW_SHOWMINIMIZED ||
        showCommand == SW_SHOWMINNOACTIVE ||
        showCommand == SW_FORCEMINIMIZE;
}


static BOOL WINAPI hookShowWindow(HWND hwnd, int showCommand)
{
    if (!realShowWindow)
        return FALSE;

    if (fullscreenFixEnabled && isGameWindowHandle(hwnd) &&
        anotherApplicationHasFocus() &&
        (showCommand != SW_HIDE || IsWindowVisible(hwnd)))
    {
        if (isMinimizeShowCommand(showCommand) || showCommand == SW_HIDE)
        {
            writeWindowLog("Prevented background game window hide/minimize: hwnd=%p command=%d",
                hwnd, showCommand);
        }
        else if (showCommand != SW_SHOWNOACTIVATE && showCommand != SW_SHOWNA)
        {
            writeWindowLog("Kept background game window from activating: hwnd=%p command=%d",
                hwnd, showCommand);
        }

        BOOL wasVisible = realShowWindow(hwnd, SW_SHOWNOACTIVATE);
        if (realSetWindowPos)
        {
            realSetWindowPos(hwnd, HWND_BOTTOM, 0, 0, 0, 0,
                SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        }
        return wasVisible;
    }

    return realShowWindow(hwnd, showCommand);
}


static void setPerMonitorDpiAwareness(void)
{
    HMODULE user32 = GetModuleHandleA("user32.dll");
    typedef BOOL (WINAPI *SetProcessDpiAwarenessContextFn)(HANDLE);
    SetProcessDpiAwarenessContextFn setContext = user32 ?
        (SetProcessDpiAwarenessContextFn)GetProcAddress(user32,
            "SetProcessDpiAwarenessContext") : NULL;

    if (setContext)
        setContext((HANDLE)(LONG_PTR)-4); // PER_MONITOR_AWARE_V2
    else
        SetProcessDPIAware();
}


void WindowFixInit(HMODULE module)
{
    initializeWindowLog(module);
    if (windowLogPath[0])
    {
        FILE *file;
        if (fopen_s(&file, windowLogPath, "w") == 0 && file)
            fclose(file);
    }

    fullscreenFixEnabled = wantsFullscreen();
    if (!fullscreenFixEnabled)
    {
        writeWindowLog("Borderless fullscreen not requested by game command line or launcher");
        return;
    }

    writeWindowLog("Borderless fullscreen window fix enabled");

    setPerMonitorDpiAwareness();

    BOOL createHooked = PatchImport("USER32.dll", "CreateWindowExA",
        (FARPROC)hookCreateWindowExA, (FARPROC *)&realCreateWindowExA);
    BOOL positionHooked = PatchImport("USER32.dll", "SetWindowPos",
        (FARPROC)hookSetWindowPos, (FARPROC *)&realSetWindowPos);
    BOOL showHooked = PatchImport("USER32.dll", "ShowWindow",
        (FARPROC)hookShowWindow, (FARPROC *)&realShowWindow);

    writeWindowLog("Primary-monitor window hooks: CreateWindowExA=%s SetWindowPos=%s ShowWindow=%s",
        createHooked ? "on" : "off", positionHooked ? "on" : "off",
        showHooked ? "on" : "off");
}
