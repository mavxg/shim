/*
 * pym.c — single-file Windows launcher for a layered Python runtime.
 *
 * One source, two executables (see docs/plans/launcher/README.md, D1-D12):
 *   pym.exe  (console)  cl /O2 /W4 /MT pym.c /Fe:pym.exe
 *                          /link /SUBSYSTEM:CONSOLE python3XX.lib delayimp.lib /DELAYLOAD:python3XX.dll
 *   pymw.exe (GUI)      cl /O2 /W4 /MT /DPYMW pym.c /Fe:pymw.exe
 *                          /link /SUBSYSTEM:WINDOWS python3XX.lib delayimp.lib /DELAYLOAD:python3XX.dll
 * user32.lib / shell32.lib for the GUI build are pulled in via #pragma below.
 *
 * The exe's basename selects the module: a hard link myapp.exe -> pym.exe
 * runs "python -m myapp". Expected layout, relative to the exe:
 *   runtime\   junction to the shared runtime (python3XX.dll, stdlib zip, Lib\site-packages)
 *   app\       the application layer (app.pth / app.zip / packages)
 * sys.path is exactly: runtime, runtime\python3XX.zip, runtime\Lib,
 * runtime\Lib\site-packages, app — site/sitecustomize then add the layered
 * zips on top (D4/D10; sitecustomize.py belongs to the runtime build).
 *
 * If the last argument is --multiprocessing-fork the launcher instead
 * emulates python.exe for multiprocessing spawn re-entry (D3/D6), so the
 * runtime ships no python.exe.
 *
 * Constraint worth knowing before editing: python3XX.dll is delay-loaded,
 * and delay-loading cannot import DATA symbols — only call PyAPI_FUNC
 * functions here, never touch PyAPI_DATA (Py_None, PyExc_*, ...) or the
 * link fails with LNK1194.
 */

#include <Python.h>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <delayimp.h>
#ifdef PYMW
#include <shellapi.h>
#endif

#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>

#ifdef PYMW
#pragma comment(lib, "user32.lib")   /* MessageBoxW */
#pragma comment(lib, "shell32.lib")  /* CommandLineToArgvW */
#endif

/* "python3XX" names derived from the headers we compile against (D1). */
#define PYM_STR_(x)  #x
#define PYM_STR(x)   PYM_STR_(x)
#define PYM_WIDE_(s) L##s
#define PYM_WIDE(s)  PYM_WIDE_(s)
#define PYM_VER_W  PYM_WIDE(PYM_STR(PY_MAJOR_VERSION)) PYM_WIDE(PYM_STR(PY_MINOR_VERSION))
#define PYM_DLL_A  "python" PYM_STR(PY_MAJOR_VERSION) PYM_STR(PY_MINOR_VERSION) ".dll"
#define PYM_DLL_W  L"python" PYM_VER_W L".dll"
#define PYM_ZIP_W  L"python" PYM_VER_W L".zip"

#define PYM_PATH_CAP   32768  /* wchars; covers \\?\-style long paths */
#define PYM_MODULE_CAP 512

static wchar_t g_exe_path[PYM_PATH_CAP];    /* this exe, hard-link side (GetModuleFileNameW) */
static wchar_t g_exe_dir[PYM_PATH_CAP];
static wchar_t g_runtime_dir[PYM_PATH_CAP]; /* <exedir>\runtime */
static wchar_t g_runtime_dll[PYM_PATH_CAP]; /* <exedir>\runtime\python3XX.dll */
static wchar_t g_path_zip[PYM_PATH_CAP];    /* <exedir>\runtime\python3XX.zip */
static wchar_t g_path_lib[PYM_PATH_CAP];    /* <exedir>\runtime\Lib */
static wchar_t g_path_site[PYM_PATH_CAP];   /* <exedir>\runtime\Lib\site-packages */
static wchar_t g_app_dir[PYM_PATH_CAP];     /* <exedir>\app */
static wchar_t g_module[PYM_MODULE_CAP];    /* exe basename minus .exe */

/* Launcher-level errors: stderr for pym, MessageBox for pymw (D9). */
static void pym_error(const wchar_t *fmt, ...)
{
    static wchar_t msg[4096];
    va_list ap;

    va_start(ap, fmt);
    _vsnwprintf_s(msg, _countof(msg), _TRUNCATE, fmt, ap);
    va_end(ap);
#ifdef PYMW
    MessageBoxW(NULL, msg, L"pymw launcher", MB_OK | MB_ICONERROR);
#else
    fputws(msg, stderr);
    fputwc(L'\n', stderr);
#endif
}

static const wchar_t PYM_USAGE[] =
    L"This launcher runs \"python -m <module>\", taking <module> from its own\n"
    L"file name: deploy it as a hard link (or copy) named <module>.exe beside\n"
    L"a 'runtime' junction and an 'app' folder — e.g. myapp.exe runs\n"
    L"\"python -m myapp\". It is not a general-purpose Python interpreter and\n"
    L"does nothing under its stock name.";

/*
 * Delay-load hook: python3XX.dll lives in runtime\, where the normal loader
 * would never look (D2). LOAD_WITH_ALTERED_SEARCH_PATH anchors the DLL's own
 * dependencies (vcruntime140.dll ships beside it) to the runtime dir instead
 * of the exe dir; everything else keeps stock process search semantics.
 * On failure return NULL so the default search still runs — a launcher
 * sitting *inside* the runtime folder finds the DLL beside itself.
 */
static FARPROC WINAPI pym_delay_hook(unsigned dliNotify, PDelayLoadInfo pdli)
{
    if (dliNotify == dliNotePreLoadLibrary &&
        _stricmp(pdli->szDll, PYM_DLL_A) == 0 &&
        g_runtime_dll[0] != L'\0') {
        HMODULE h = LoadLibraryExW(g_runtime_dll, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
        if (h != NULL) {
            return (FARPROC)(INT_PTR)h;
        }
    }
    return NULL;
}
const PfnDliHook __pfnDliNotifyHook2 = pym_delay_hook;

/*
 * Reached only if both the hook and the default search failed, or an export
 * is missing (runtime/launcher version drift within a minor). Report per D9
 * and die instead of raising an unhandled delay-load exception.
 */
static FARPROC WINAPI pym_delay_failure_hook(unsigned dliNotify, PDelayLoadInfo pdli)
{
    if (dliNotify == dliFailGetProc) {
        pym_error(L"%S is missing a function this launcher needs.\n"
                  L"The runtime does not match the launcher build.", pdli->szDll);
    }
    else {
        pym_error(L"Failed to load %S (Windows error %lu).",
                  pdli->szDll, pdli->dwLastError);
    }
    ExitProcess(3);
}
const PfnDliHook __pfnDliFailureHook2 = pym_delay_failure_hook;

static int pym_join(wchar_t *dst, const wchar_t *dir, const wchar_t *rel)
{
    size_t dlen = wcslen(dir);
    size_t rlen = wcslen(rel);

    if (dlen + 1 + rlen + 1 > PYM_PATH_CAP) {
        pym_error(L"Path too long:\n%ls\\%ls", dir, rel);
        return -1;
    }
    wcscpy_s(dst, PYM_PATH_CAP, dir);
    dst[dlen] = L'\\';
    wcscpy_s(dst + dlen + 1, PYM_PATH_CAP - dlen - 1, rel);
    return 0;
}

static int pym_compute_paths(void)
{
    DWORD n = GetModuleFileNameW(NULL, g_exe_path, PYM_PATH_CAP);
    wchar_t *slash;
    wchar_t *fwd;

    if (n == 0 || n >= PYM_PATH_CAP - 1) {
        pym_error(L"Cannot determine the launcher's own path (error %lu).",
                  GetLastError());
        return -1;
    }
    wcscpy_s(g_exe_dir, PYM_PATH_CAP, g_exe_path);
    slash = wcsrchr(g_exe_dir, L'\\');
    fwd = wcsrchr(g_exe_dir, L'/');
    if (fwd != NULL && (slash == NULL || fwd > slash)) {
        slash = fwd;
    }
    if (slash == NULL) {
        pym_error(L"Launcher path has no directory component:\n%ls", g_exe_path);
        return -1;
    }
    *slash = L'\0';

    if (pym_join(g_runtime_dir, g_exe_dir, L"runtime") != 0 ||
        pym_join(g_runtime_dll, g_runtime_dir, PYM_DLL_W) != 0 ||
        pym_join(g_path_zip, g_runtime_dir, PYM_ZIP_W) != 0 ||
        pym_join(g_path_lib, g_runtime_dir, L"Lib") != 0 ||
        pym_join(g_path_site, g_path_lib, L"site-packages") != 0 ||
        pym_join(g_app_dir, g_exe_dir, L"app") != 0) {
        return -1;
    }
    return 0;
}

/* Basename -> module name: strip .exe, require an ASCII identifier, reject
 * the stock names (D7). */
static int pym_module_from_exe(void)
{
    const wchar_t *base = g_exe_path + wcslen(g_exe_dir) + 1;
    size_t len = wcslen(base);
    size_t i;

    if (len > 4 && _wcsicmp(base + len - 4, L".exe") == 0) {
        len -= 4;
    }
    if (len == 0 || len >= PYM_MODULE_CAP) {
        pym_error(L"'%ls' cannot be mapped to a Python module name.\n\n%ls",
                  base, PYM_USAGE);
        return -1;
    }
    wcsncpy_s(g_module, PYM_MODULE_CAP, base, len);

    if (_wcsicmp(g_module, L"pym") == 0 || _wcsicmp(g_module, L"pymw") == 0) {
        pym_error(L"%ls", PYM_USAGE);
        return -1;
    }
    for (i = 0; i < len; i++) {
        wchar_t c = g_module[i];
        int ok = (c >= L'A' && c <= L'Z') || (c >= L'a' && c <= L'z') ||
                 c == L'_' || (i > 0 && c >= L'0' && c <= L'9');
        if (!ok) {
            pym_error(L"'%ls' is not a valid Python module name.\n\n%ls",
                      g_module, PYM_USAGE);
            return -1;
        }
    }
    return 0;
}

/*
 * Load python3XX.dll before the first delay-loaded call so a broken
 * deployment (missing runtime junction) produces a clear D9 error instead
 * of an unhandled delay-load exception. The handle is deliberately kept;
 * the hook's later LoadLibrary just bumps this module's refcount.
 */
static int pym_preflight_dll(void)
{
    HMODULE h = LoadLibraryExW(g_runtime_dll, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);

    if (h == NULL) {
        DWORD err = GetLastError();
        h = LoadLibraryW(PYM_DLL_W);  /* same fallback as the delay hook */
        if (h == NULL) {
            if (GetFileAttributesW(g_runtime_dir) == INVALID_FILE_ATTRIBUTES) {
                pym_error(L"Runtime folder not found:\n%ls\n\n"
                          L"The 'runtime' junction beside the launcher is missing or broken.",
                          g_runtime_dir);
            }
            else {
                pym_error(L"Failed to load:\n%ls\n(Windows error %lu)",
                          g_runtime_dll, err);
            }
            return -1;
        }
    }
    return 0;
}

static int pym_fail_status(PyStatus status)
{
    wchar_t why[1024];

    if (PyStatus_IsExit(status)) {
        return status.exitcode;
    }
    wcscpy_s(why, _countof(why), L"(no details)");
    if (status.err_msg != NULL &&
        MultiByteToWideChar(CP_UTF8, 0, status.err_msg, -1,
                            why, _countof(why)) == 0) {
        wcscpy_s(why, _countof(why), L"(unprintable error)");
    }
    pym_error(L"Python initialisation failed: %ls", why);
    return 1;
}

#ifdef PYMW
/*
 * pymw has no stderr, so "No module named X" would die silently; D9 promises
 * a MessageBox for this launcher-level failure. Anything other than a
 * definitive "spec is None" is left for Py_RunMain to handle.
 */
static int pymw_module_missing(void)
{
    int missing = 0;
    PyObject *util = PyImport_ImportModule("importlib.util");

    if (util != NULL) {
        PyObject *name = PyUnicode_FromWideChar(g_module, -1);
        if (name != NULL) {
            PyObject *spec = PyObject_CallMethod(util, "find_spec", "O", name);
            if (spec != NULL) {
                /* None is falsy, a ModuleSpec is always truthy — comparing
                 * against Py_None would be a forbidden data import here. */
                missing = (PyObject_IsTrue(spec) == 0);
                Py_DECREF(spec);
            }
            Py_DECREF(name);
        }
        Py_DECREF(util);
    }
    PyErr_Clear();
    if (missing) {
        pym_error(L"No module named '%ls'.\n\n"
                  L"Searched the runtime layers and:\n%ls", g_module, g_app_dir);
    }
    return missing;
}
#endif

static int pym_main(int argc, wchar_t **argv)
{
    PyStatus status;
    PyPreConfig pre;
    PyConfig config;
    int spawn_mode;

    if (pym_compute_paths() != 0) {
        return 1;
    }

    /* D6: iff the last argument is --multiprocessing-fork this is a
     * multiprocessing spawn child; emulate python.exe under any exe name. */
    spawn_mode = (argc >= 2 &&
                  wcscmp(argv[argc - 1], L"--multiprocessing-fork") == 0);

    if (!spawn_mode && pym_module_from_exe() != 0) {
        return 2;
    }
    if (pym_preflight_dll() != 0) {
        return 1;
    }

    /* Explicit preinit: utf8_mode lives in PyPreConfig, and PyConfig_SetString
     * below would otherwise preinitialise implicitly with utf8_mode=0 (D8). */
    PyPreConfig_InitIsolatedConfig(&pre);
    pre.utf8_mode = 1;
    status = Py_PreInitialize(&pre);
    if (PyStatus_Exception(status)) {
        return pym_fail_status(status);
    }

    PyConfig_InitIsolatedConfig(&config);

#define PYM_CHECK(expr) \
    do { status = (expr); if (PyStatus_Exception(status)) goto fail; } while (0)

    /* D8 — isolated defaults, restated where the plan names them.
     * install_signal_handlers stays at the isolated default. */
    config.use_environment     = 0;
    config.user_site_directory = 0;
    config.pathconfig_warnings = 0;
    config.safe_path           = 1;  /* nothing auto-prepended to sys.path */
    config.site_import         = 1;  /* D4: site + sitecustomize drive layering */
    config.write_bytecode      = 0;
#ifdef PYMW
    /* pymw has no stderr, and faulthandler=1 makes Py_InitializeFromConfig
     * enable it eagerly: faulthandler.enable() defaults to file=sys.stderr,
     * which is None here, so init fails with "failed to enable faulthandler"
     * (3.13 Modules/faulthandler.c:116-117,1328,1362-1365 reached from
     * Python/pylifecycle.c:1223). D8 assumed it would be inert under pymw; it
     * is fatal, and the resulting D9 MessageBox hangs headless runs forever.
     * Matching stock pythonw, which does not enable faulthandler either. */
    config.faulthandler        = 0;
#else
    config.faulthandler        = 1;
#endif

    /* D5: home MUST be non-empty or a stray python3XX._pth would override
     * everything below. D11: junction paths kept as-is, never resolved. */
    PYM_CHECK(PyConfig_SetString(&config, &config.home,             g_runtime_dir));
    PYM_CHECK(PyConfig_SetString(&config, &config.prefix,           g_runtime_dir));
    PYM_CHECK(PyConfig_SetString(&config, &config.exec_prefix,      g_runtime_dir));
    PYM_CHECK(PyConfig_SetString(&config, &config.base_prefix,      g_runtime_dir));
    PYM_CHECK(PyConfig_SetString(&config, &config.base_exec_prefix, g_runtime_dir));

    /* D3: executable == base_executable == this exe, or multiprocessing's
     * WINENV logic swaps in a python.exe that doesn't exist. */
    PYM_CHECK(PyConfig_SetString(&config, &config.executable,      g_exe_path));
    PYM_CHECK(PyConfig_SetString(&config, &config.base_executable, g_exe_path));

    config.module_search_paths_set = 1;
    PYM_CHECK(PyWideStringList_Append(&config.module_search_paths, g_runtime_dir));
    PYM_CHECK(PyWideStringList_Append(&config.module_search_paths, g_path_zip));
    PYM_CHECK(PyWideStringList_Append(&config.module_search_paths, g_path_lib));
    PYM_CHECK(PyWideStringList_Append(&config.module_search_paths, g_path_site));
    PYM_CHECK(PyWideStringList_Append(&config.module_search_paths, g_app_dir));

    argv[0] = g_exe_path;
    if (spawn_mode) {
        /* Full python command-line semantics for the child's
         * <flags> -c "..." --multiprocessing-fork invocation. */
        config.parse_argv = 1;
    }
    else {
        config.parse_argv = 0;  /* app args pass through untouched */
        PYM_CHECK(PyConfig_SetString(&config, &config.run_module, g_module));
    }
    PYM_CHECK(PyConfig_SetArgv(&config, argc, argv));

    PYM_CHECK(Py_InitializeFromConfig(&config));
#undef PYM_CHECK
    PyConfig_Clear(&config);

#ifdef PYMW
    if (!spawn_mode && pymw_module_missing()) {
        (void)Py_FinalizeEx();
        return 1;
    }
#endif

    return Py_RunMain();

fail:
    PyConfig_Clear(&config);
    return pym_fail_status(status);
}

#ifdef PYMW
int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance,
                    PWSTR pCmdLine, int nCmdShow)
{
    int argc = 0;
    wchar_t **argv;
    int rc;

    (void)hInstance; (void)hPrevInstance; (void)pCmdLine; (void)nCmdShow;

    argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv == NULL || argc < 1) {
        pym_error(L"CommandLineToArgvW failed (error %lu).", GetLastError());
        return 1;
    }
    rc = pym_main(argc, argv);
    LocalFree(argv);
    return rc;
}
#else
int wmain(int argc, wchar_t **argv)
{
    return pym_main(argc, argv);
}
#endif
