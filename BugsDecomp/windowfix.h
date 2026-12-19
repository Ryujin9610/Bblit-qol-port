// Keeps fullscreen game windows on the primary display.

#pragma once

#ifdef __cplusplus
extern "C" {
#endif

void WindowFixInit(HMODULE module);
BOOL PatchImport(const char *dllName, const char *functionName,
    FARPROC hookFunction, FARPROC *originalFunction);

#ifdef __cplusplus
}
#endif
