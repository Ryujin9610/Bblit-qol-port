
#include "stdafx.h"
#include "common.h"
#include "rogl.h"
#include "windowfix.h"


// GL function list entry
typedef struct GL_FUNC
{
    PROC *funcPtr; // where to write the found function pointer
    const char *name; // name of the function to find
} GL_FUNC;


// GL library name; defaults to "opengl32.dll"
#define glLibName (*(char (*)[32])0x4673f0)

// list of GL functions to grab from GL library
#define glFunctions (*(GL_FUNC (*)[360])0x468750)

// whether a GL pixel format is currently set; does not seem to be read
#define isPixelFormatSet (*(BOOL *)0x4b1ab4)

#define hDC (*(HDC *)0x4b1abc)

// GL function pointers
#define pwglSetPixelFormat \
    (*(BOOL (APIENTRY **)(HDC, int, const PIXELFORMATDESCRIPTOR *))0x7c637c)
#define pwglChoosePixelFormat \
    (*(int (APIENTRY **)(HDC, const PIXELFORMATDESCRIPTOR *))0x7c6584)

#define OPENGL_VERTEX_COLOR_SCALE 1.8f

typedef void (APIENTRY *GLCOLOR3FPROC)(GLfloat, GLfloat, GLfloat);
typedef void (APIENTRY *GLCOLOR4FPROC)(GLfloat, GLfloat, GLfloat, GLfloat);
typedef void (APIENTRY *GLENABLEPROC)(GLenum);
typedef void (APIENTRY *GLBINDTEXTUREPROC)(GLenum, GLuint);
typedef void (APIENTRY *GLBLENDFUNCPROC)(GLenum, GLenum);
typedef void (APIENTRY *GLALPHAFUNCPROC)(GLenum, GLclampf);
typedef void (APIENTRY *GLDEPTHFUNCPROC)(GLenum);
typedef void (APIENTRY *GLDEPTHMASKPROC)(GLboolean);
typedef void (APIENTRY *GLBEGINPROC)(GLenum);
typedef void (APIENTRY *GLENDPROC)(void);

static GLCOLOR3FPROC realGlColor3f;
static GLCOLOR4FPROC realGlColor4f;
static GLENABLEPROC realGlEnable;
static GLENABLEPROC realGlDisable;
static GLBINDTEXTUREPROC realGlBindTexture;
static GLBLENDFUNCPROC realGlBlendFunc;
static GLALPHAFUNCPROC realGlAlphaFunc;
static GLDEPTHFUNCPROC realGlDepthFunc;
static GLDEPTHMASKPROC realGlDepthMask;
static GLBEGINPROC realGlBegin;
static GLENDPROC realGlEnd;
typedef FARPROC (WINAPI *GETPROCADDRESSPROC)(HMODULE, LPCSTR);
static FARPROC realGetProcAddress;
static volatile LONG glColor3fLogged;
static volatile LONG glColor4fLogged;
// Keep a bounded record of state combinations to diagnose OpenGL transparency.
#define MAX_LOGGED_GL_RENDER_STATES 512
typedef struct GL_RENDER_STATE_LOG
{
    GLenum primitive;
    GLuint texture;
    GLenum blendSource;
    GLenum blendDestination;
    GLenum alphaFunction;
    GLenum depthFunction;
    GLfloat alphaReference;
    GLubyte vertexAlphaMinimum;
    GLubyte vertexAlphaMaximum;
    GLboolean textureEnabled;
    GLboolean blendEnabled;
    GLboolean alphaTestEnabled;
    GLboolean depthTestEnabled;
    GLboolean depthWriteEnabled;
} GL_RENDER_STATE_LOG;

static GL_RENDER_STATE_LOG loggedGLRenderStates[MAX_LOGGED_GL_RENDER_STATES];
static unsigned loggedGLRenderStateCount;
static BOOL glRenderStateLogCapped;
static GLuint diagnosticTexture;
static GLenum diagnosticBlendSource = GL_ONE;
static GLenum diagnosticBlendDestination = GL_ZERO;
static GLenum diagnosticAlphaFunction = GL_ALWAYS;
static GLenum diagnosticDepthFunction = GL_LESS;
static GLfloat diagnosticAlphaReference;
static GLfloat diagnosticCurrentAlpha = 1.0f;
static GLfloat diagnosticPrimitiveMinAlpha = 1.0f;
static GLfloat diagnosticPrimitiveMaxAlpha = 1.0f;
static GLboolean diagnosticTextureEnabled;
static GLboolean diagnosticBlendEnabled;
static GLboolean diagnosticAlphaTestEnabled;
static GLboolean diagnosticDepthTestEnabled;
static GLboolean diagnosticDepthWriteEnabled = GL_TRUE;
static GLboolean diagnosticInsidePrimitive;
static GLenum diagnosticPrimitive;
static BOOL rendererLogInitialized;
static char rendererLogPath[MAX_PATH];


static void initializeRendererLog(void)
{
    if (rendererLogInitialized)
        return;

    rendererLogInitialized = TRUE;
    HMODULE module = GetModuleHandleA("BugsDecomp.dll");
    if (!module)
        return;

    DWORD length = GetModuleFileNameA(module, rendererLogPath,
        ARRAYSIZE(rendererLogPath));
    if (!length || length >= ARRAYSIZE(rendererLogPath))
    {
        rendererLogPath[0] = '\0';
        return;
    }

    char *lastSeparator = strrchr(rendererLogPath, '\\');
    if (lastSeparator)
        lastSeparator[1] = '\0';
    else
        rendererLogPath[0] = '\0';

    if (strcat_s(rendererLogPath, ARRAYSIZE(rendererLogPath), "Renderer.log") != 0)
        rendererLogPath[0] = '\0';

    if (rendererLogPath[0])
    {
        FILE *file;
        if (fopen_s(&file, rendererLogPath, "w") == 0 && file)
            fclose(file);
    }
}


static void writeRendererLog(const char *format, ...)
{
    initializeRendererLog();
    if (!rendererLogPath[0])
        return;

    char message[1024];
    va_list args;
    va_start(args, format);
    vsprintf_s(message, sizeof(message), format, args);
    va_end(args);

    FILE *file;
    if (fopen_s(&file, rendererLogPath, "a") == 0 && file)
    {
        fprintf(file, "%s\n", message);
        fclose(file);
    }
}


static GLfloat correctVertexColor(GLfloat component)
{
    component *= OPENGL_VERTEX_COLOR_SCALE;
    if (component > 1.0f)
        component = 1.0f;
    else if (component < 0.0f)
        component = 0.0f;
    return component;
}


static GLubyte alphaToByte(GLfloat alpha)
{
    if (!(alpha > 0.0f))
        return 0;
    if (alpha >= 1.0f)
        return 255;
    return (GLubyte)(alpha * 255.0f + 0.5f);
}


static void trackPrimitiveAlpha(GLfloat alpha)
{
    diagnosticCurrentAlpha = alpha;
    if (diagnosticInsidePrimitive)
    {
        if (alpha < diagnosticPrimitiveMinAlpha)
            diagnosticPrimitiveMinAlpha = alpha;
        if (alpha > diagnosticPrimitiveMaxAlpha)
            diagnosticPrimitiveMaxAlpha = alpha;
    }
}


static void logGLRenderState(void)
{
    GL_RENDER_STATE_LOG state;
    ZeroMemory(&state, sizeof(state));
    state.primitive = diagnosticPrimitive;
    state.texture = diagnosticTexture;
    state.blendSource = diagnosticBlendSource;
    state.blendDestination = diagnosticBlendDestination;
    state.alphaFunction = diagnosticAlphaFunction;
    state.depthFunction = diagnosticDepthFunction;
    state.alphaReference = diagnosticAlphaReference;
    state.vertexAlphaMinimum = alphaToByte(diagnosticPrimitiveMinAlpha);
    state.vertexAlphaMaximum = alphaToByte(diagnosticPrimitiveMaxAlpha);
    state.textureEnabled = diagnosticTextureEnabled;
    state.blendEnabled = diagnosticBlendEnabled;
    state.alphaTestEnabled = diagnosticAlphaTestEnabled;
    state.depthTestEnabled = diagnosticDepthTestEnabled;
    state.depthWriteEnabled = diagnosticDepthWriteEnabled;

    for (unsigned i = 0; i < loggedGLRenderStateCount; i++)
    {
        if (memcmp(&loggedGLRenderStates[i], &state, sizeof(state)) == 0)
            return;
    }

    if (loggedGLRenderStateCount >= MAX_LOGGED_GL_RENDER_STATES)
    {
        if (!glRenderStateLogCapped)
        {
            glRenderStateLogCapped = TRUE;
            writeRendererLog("OpenGL draw-state log capped at %u unique states",
                MAX_LOGGED_GL_RENDER_STATES);
        }
        return;
    }

    loggedGLRenderStates[loggedGLRenderStateCount] = state;
    loggedGLRenderStateCount++;
    writeRendererLog("OpenGL draw state #%u: primitive=0x%04X texture2D=%u texture=%u blend=%u blendFunc=0x%04X/0x%04X alphaTest=%u alphaFunc=0x%04X ref=%.3f depthTest=%u depthFunc=0x%04X depthWrite=%u vertexAlpha=%u..%u",
        loggedGLRenderStateCount, state.primitive, state.textureEnabled,
        state.texture, state.blendEnabled, state.blendSource,
        state.blendDestination, state.alphaTestEnabled, state.alphaFunction,
        state.alphaReference, state.depthTestEnabled, state.depthFunction,
        state.depthWriteEnabled, state.vertexAlphaMinimum,
        state.vertexAlphaMaximum);
}


static void APIENTRY hookGlColor3f(GLfloat red, GLfloat green, GLfloat blue)
{
    trackPrimitiveAlpha(1.0f);
    if (realGlColor3f)
    {
        if (InterlockedCompareExchange(&glColor3fLogged, 1, 0) == 0)
            writeRendererLog("glColor3f color correction active (RGB scale %.1f)",
                OPENGL_VERTEX_COLOR_SCALE);
        realGlColor3f(correctVertexColor(red), correctVertexColor(green),
            correctVertexColor(blue));
    }
}


static void APIENTRY hookGlColor4f(GLfloat red, GLfloat green, GLfloat blue,
    GLfloat alpha)
{
    trackPrimitiveAlpha(alpha);
    if (realGlColor4f)
    {
        if (InterlockedCompareExchange(&glColor4fLogged, 1, 0) == 0)
            writeRendererLog("glColor4f color correction active (RGB scale %.1f; alpha unchanged)",
                OPENGL_VERTEX_COLOR_SCALE);
        realGlColor4f(correctVertexColor(red), correctVertexColor(green),
            correctVertexColor(blue), alpha);
    }
}


static void APIENTRY hookGlEnable(GLenum capability)
{
    if (capability == GL_TEXTURE_2D)
        diagnosticTextureEnabled = GL_TRUE;
    else if (capability == GL_BLEND)
        diagnosticBlendEnabled = GL_TRUE;
    else if (capability == GL_ALPHA_TEST)
        diagnosticAlphaTestEnabled = GL_TRUE;
    else if (capability == GL_DEPTH_TEST)
        diagnosticDepthTestEnabled = GL_TRUE;

    if (realGlEnable)
        realGlEnable(capability);
}


static void APIENTRY hookGlDisable(GLenum capability)
{
    if (capability == GL_TEXTURE_2D)
        diagnosticTextureEnabled = GL_FALSE;
    else if (capability == GL_BLEND)
        diagnosticBlendEnabled = GL_FALSE;
    else if (capability == GL_ALPHA_TEST)
        diagnosticAlphaTestEnabled = GL_FALSE;
    else if (capability == GL_DEPTH_TEST)
        diagnosticDepthTestEnabled = GL_FALSE;

    if (realGlDisable)
        realGlDisable(capability);
}


static void APIENTRY hookGlBindTexture(GLenum target, GLuint texture)
{
    if (target == GL_TEXTURE_2D)
        diagnosticTexture = texture;
    if (realGlBindTexture)
        realGlBindTexture(target, texture);
}


static void APIENTRY hookGlBlendFunc(GLenum source, GLenum destination)
{
    diagnosticBlendSource = source;
    diagnosticBlendDestination = destination;
    if (realGlBlendFunc)
        realGlBlendFunc(source, destination);
}


static void APIENTRY hookGlAlphaFunc(GLenum function, GLclampf reference)
{
    diagnosticAlphaFunction = function;
    diagnosticAlphaReference = reference;
    if (realGlAlphaFunc)
        realGlAlphaFunc(function, reference);
}


static void APIENTRY hookGlDepthFunc(GLenum function)
{
    diagnosticDepthFunction = function;
    if (realGlDepthFunc)
        realGlDepthFunc(function);
}


static void APIENTRY hookGlDepthMask(GLboolean enabled)
{
    diagnosticDepthWriteEnabled = enabled;
    if (realGlDepthMask)
        realGlDepthMask(enabled);
}


static void APIENTRY hookGlBegin(GLenum primitive)
{
    diagnosticPrimitive = primitive;
    diagnosticPrimitiveMinAlpha = diagnosticCurrentAlpha;
    diagnosticPrimitiveMaxAlpha = diagnosticCurrentAlpha;
    diagnosticInsidePrimitive = GL_TRUE;
    if (realGlBegin)
        realGlBegin(primitive);
}


static void APIENTRY hookGlEnd(void)
{
    if (diagnosticInsidePrimitive)
    {
        diagnosticInsidePrimitive = GL_FALSE;
        logGLRenderState();
    }
    if (realGlEnd)
        realGlEnd();
}


static FARPROC WINAPI hookGameGetProcAddress(HMODULE module, LPCSTR functionName)
{
    if (!realGetProcAddress)
        return NULL;

    GETPROCADDRESSPROC originalGetProcAddress =
        (GETPROCADDRESSPROC)realGetProcAddress;
    FARPROC address = originalGetProcAddress(module, functionName);
    if (!address || !functionName || (ULONG_PTR)functionName <= 0xffff)
        return address;

    if (lstrcmpA(functionName, "glColor3f") == 0)
    {
        realGlColor3f = (GLCOLOR3FPROC)address;
        writeRendererLog("Intercepted OpenGL glColor3f lookup");
        return (FARPROC)hookGlColor3f;
    }

    if (lstrcmpA(functionName, "glColor4f") == 0)
    {
        realGlColor4f = (GLCOLOR4FPROC)address;
        writeRendererLog("Intercepted OpenGL glColor4f lookup");
        return (FARPROC)hookGlColor4f;
    }

#define INTERCEPT_GL_FUNCTION(name, realFunction, functionType, hookFunction) \
    if (lstrcmpA(functionName, name) == 0) \
    { \
        realFunction = (functionType)address; \
        writeRendererLog("Intercepted OpenGL %s lookup", name); \
        return (FARPROC)hookFunction; \
    }

    INTERCEPT_GL_FUNCTION("glEnable", realGlEnable, GLENABLEPROC, hookGlEnable)
    INTERCEPT_GL_FUNCTION("glDisable", realGlDisable, GLENABLEPROC, hookGlDisable)
    INTERCEPT_GL_FUNCTION("glBindTexture", realGlBindTexture, GLBINDTEXTUREPROC, hookGlBindTexture)
    INTERCEPT_GL_FUNCTION("glBlendFunc", realGlBlendFunc, GLBLENDFUNCPROC, hookGlBlendFunc)
    INTERCEPT_GL_FUNCTION("glAlphaFunc", realGlAlphaFunc, GLALPHAFUNCPROC, hookGlAlphaFunc)
    INTERCEPT_GL_FUNCTION("glDepthFunc", realGlDepthFunc, GLDEPTHFUNCPROC, hookGlDepthFunc)
    INTERCEPT_GL_FUNCTION("glDepthMask", realGlDepthMask, GLDEPTHMASKPROC, hookGlDepthMask)
    INTERCEPT_GL_FUNCTION("glBegin", realGlBegin, GLBEGINPROC, hookGlBegin)
    INTERCEPT_GL_FUNCTION("glEnd", realGlEnd, GLENDPROC, hookGlEnd)

#undef INTERCEPT_GL_FUNCTION

    return address;
}


BOOL InstallGLColorHooks(void)
{
    BOOL hooked = PatchImport("KERNEL32.dll", "GetProcAddress",
        (FARPROC)hookGameGetProcAddress, &realGetProcAddress);
    writeRendererLog("Game GetProcAddress IAT hook=%s",
        hooked ? "on" : "off");
    return hooked;
}

// handle to loaded GL library
#define glLib (*(HMODULE *)0x9ca724)


/// <summary>
/// Loads the GL library.
///
/// This function does not directly exist in the game, but is inlined in other
/// functions.
/// </summary>
/// <returns>0 for success, or non-zero for error</returns>
static DWORD LoadGL(void)
{
    // unload library if it's already loaded
    UnloadGL();

    isPixelFormatSet = FALSE;

    // try to load the library
    glLib = LoadLibraryA(glLibName);
    if (!glLib)
    {
        DWORD error = GetLastError();
        writeRendererLog("Unable to load OpenGL library '%s': error %lu",
            glLibName, error);
        return error;
    }

    realGlColor3f = NULL;
    realGlColor4f = NULL;
    realGlEnable = NULL;
    realGlDisable = NULL;
    realGlBindTexture = NULL;
    realGlBlendFunc = NULL;
    realGlAlphaFunc = NULL;
    realGlDepthFunc = NULL;
    realGlDepthMask = NULL;
    realGlBegin = NULL;
    realGlEnd = NULL;

    // grab required function pointers
    for (const GL_FUNC *fn = &glFunctions[0];
        fn < &glFunctions[ARRAYSIZE(glFunctions)];
        fn++)
    {
        PROC address = GetProcAddress(glLib, fn->name);
        if (address && lstrcmpA(fn->name, "glColor3f") == 0)
        {
            realGlColor3f = (GLCOLOR3FPROC)address;
            *fn->funcPtr = (PROC)hookGlColor3f;
        }
        else if (address && lstrcmpA(fn->name, "glColor4f") == 0)
        {
            realGlColor4f = (GLCOLOR4FPROC)address;
            *fn->funcPtr = (PROC)hookGlColor4f;
        }
        else
        {
            *fn->funcPtr = address;
        }
    }

    writeRendererLog("Loaded OpenGL library '%s'; glColor3f hook=%s glColor4f hook=%s",
        glLibName, realGlColor3f ? "on" : "off",
        realGlColor4f ? "on" : "off");
    return 0;
}


static void initPixelFormatRequest(PIXELFORMATDESCRIPTOR *pfd,
    BYTE colorBits, BYTE depthBits)
{
    ZeroMemory(pfd, sizeof(*pfd));
    pfd->nSize = sizeof(*pfd);
    pfd->nVersion = 1;
    pfd->dwFlags = PFD_SUPPORT_OPENGL | PFD_DRAW_TO_WINDOW | PFD_DOUBLEBUFFER;
    pfd->iPixelType = PFD_TYPE_RGBA;
    pfd->cColorBits = colorBits;
    pfd->cDepthBits = depthBits;
    pfd->iLayerType = PFD_MAIN_PLANE;
}


static BOOL describeSupportedPixelFormat(int formatIndex,
    BYTE minimumColorBits, BYTE minimumDepthBits,
    PIXELFORMATDESCRIPTOR *actualFormat)
{
    if (!formatIndex || !hDC)
        return FALSE;

    PIXELFORMATDESCRIPTOR actual = { 0 };
    if (!DescribePixelFormat(hDC, formatIndex, sizeof(actual), &actual))
        return FALSE;

    if (!(actual.dwFlags & PFD_SUPPORT_OPENGL) ||
        !(actual.dwFlags & PFD_DRAW_TO_WINDOW) ||
        !(actual.dwFlags & PFD_DOUBLEBUFFER))
    {
        return FALSE;
    }

    if ((actual.dwFlags & PFD_GENERIC_FORMAT) &&
        !(actual.dwFlags & PFD_GENERIC_ACCELERATED))
    {
        return FALSE;
    }

    if (actual.iPixelType != PFD_TYPE_RGBA ||
        actual.cColorBits < minimumColorBits ||
        actual.cDepthBits < minimumDepthBits ||
        actual.iLayerType != PFD_MAIN_PLANE)
    {
        return FALSE;
    }

    *actualFormat = actual;
    return TRUE;
}


static BOOL trySetPixelFormat(const PIXELFORMATDESCRIPTOR *request,
    BYTE minimumColorBits, BYTE minimumDepthBits)
{
    int formats[2];
    formats[0] = ChoosePixelFormat(hDC, request);
    formats[1] = pwglChoosePixelFormat ?
        pwglChoosePixelFormat(hDC, request) : 0;

    for (int i = 0; i < ARRAYSIZE(formats); i++)
    {
        if (!formats[i] || (i > 0 && formats[i] == formats[0]))
            continue;

        PIXELFORMATDESCRIPTOR actualFormat;
        if (!describeSupportedPixelFormat(formats[i], minimumColorBits,
            minimumDepthBits, &actualFormat))
        {
            continue;
        }

        BOOL set = FALSE;
        if (i == 0)
            set = SetPixelFormat(hDC, formats[i], &actualFormat);
        else if (pwglSetPixelFormat)
            set = pwglSetPixelFormat(hDC, formats[i], &actualFormat);
        if (set)
        {
            isPixelFormatSet = TRUE;
            writeRendererLog("OpenGL pixel format %d via %s: color=%u depth=%u",
                formats[i], i == 0 ? "ChoosePixelFormat" : "wglChoosePixelFormat",
                actualFormat.cColorBits, actualFormat.cDepthBits);
            return TRUE;
        }
    }

    return FALSE;
}


BOOL SetGLPixelFormat(void)
{
    // Prefer a 24-bit RGB color buffer and 24-bit depth buffer. The original
    // game requested 16-bit color and left depth unspecified, which can select
    // a low-precision format without a usable z-buffer.
    PIXELFORMATDESCRIPTOR pfd;
    initPixelFormatRequest(&pfd, 24, 24);
    if (trySetPixelFormat(&pfd, 24, 24))
        return TRUE;

    // Keep a lower-resolution fallback for older drivers, while still requiring
    // a depth buffer so opaque geometry is sorted correctly.
    initPixelFormatRequest(&pfd, 16, 16);
    return trySetPixelFormat(&pfd, 16, 16);
}

BOOL TestGL(void)
{
    // NOTE: this function seems to only be called when setting config defaults,
    // which is done before the game window is created, which means hDC will
    // always be NULL (which means (wgl)ChoosePixelFormat will always fail)

    DWORD err = LoadGL();
    if (err)
        return FALSE;

    // TODO: can this be merged with SetGLPixelFormat?

    // look for a 16-bit RGB(A) pixel format that supports OpenGL
    PIXELFORMATDESCRIPTOR pfd = { 0 };
    pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.iLayerType = 0;
    pfd.nSize = sizeof pfd;
    pfd.nVersion = 1;
    pfd.dwFlags = PFD_SUPPORT_OPENGL | PFD_DRAW_TO_WINDOW | PFD_DOUBLEBUFFER;
    pfd.cColorBits = 16;
    int fmt = ChoosePixelFormat(hDC, &pfd);
    if (fmt)
    {
        if (!(pfd.dwFlags & PFD_SUPPORT_OPENGL))
            return FALSE;
        if (pfd.dwFlags & PFD_GENERIC_FORMAT)
        {
            if (!(pfd.dwFlags & PFD_GENERIC_ACCELERATED))
                return FALSE;
        }
        if (!(pfd.dwFlags & PFD_DOUBLEBUFFER))
            return FALSE;
        if (pfd.iPixelType != PFD_TYPE_RGBA)
            return FALSE;
        if (pfd.cColorBits != 16)
            return FALSE;
        if (pfd.iLayerType != 0)
            return FALSE;

        isPixelFormatSet = TRUE;
        return TRUE;
    }

    // try again with GL library's wglChoosePixelFormat
    fmt = pwglChoosePixelFormat(hDC, &pfd);
    if (fmt)
    {
        if (!(pfd.dwFlags & PFD_SUPPORT_OPENGL))
            return FALSE;
        if (pfd.dwFlags & PFD_GENERIC_FORMAT)
        {
            if (!(pfd.dwFlags & PFD_GENERIC_ACCELERATED))
                return FALSE;
        }
        if (!(pfd.dwFlags & PFD_DOUBLEBUFFER))
            return FALSE;
        if (pfd.iPixelType != PFD_TYPE_RGBA)
            return FALSE;
        if (pfd.cColorBits != 16)
            return FALSE;
        if (pfd.iLayerType != 0)
            return FALSE;

        isPixelFormatSet = TRUE;
        return TRUE;
    }

    return FALSE;
}

void UnloadGL(void)
{
    if (glLib)
    {
        // possible bug? none of the function pointers are cleared
        FreeLibrary(glLib);
        glLib = NULL;
    }
}
