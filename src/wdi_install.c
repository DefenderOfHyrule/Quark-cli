#ifdef _WIN32
#include "wdi_install.h"

#include <windows.h>
#include <shellapi.h>
#include <setupapi.h>
#include <stdio.h>
#include <string.h>

#include "libwdi.h"

#define QUARK_VID         0x057E
#define QUARK_PID         0x3000
#define QUARK_DESC        "Quark USB"
#define INF_NAME          "quark_cli.inf"
#define INSTALLFLAG_FORCE 0x00000001

#ifndef QUARK_WDI_USE_WINUSB
#if defined(__aarch64__) || defined(_M_ARM64)
#define QUARK_WDI_USE_WINUSB 1
#else
#define QUARK_WDI_USE_WINUSB 0
#endif
#endif

#if QUARK_WDI_USE_WINUSB
#define QUARK_WDI_DRIVER_TYPE WDI_WINUSB
#else
#define QUARK_WDI_DRIVER_TYPE WDI_LIBUSBK
#endif

typedef BOOL (WINAPI *PFN_UpdateDriver)(HWND, LPCSTR, LPCSTR, DWORD, PBOOL);
typedef BOOL (WINAPI *PFN_SetupCopyOEMInf)(PCSTR, PCSTR, DWORD, DWORD, PSTR, DWORD, PDWORD, PSTR*);

static int g_last_code = WDI_INSTALL_SUCCESS;
static int last_code_set(int code) { g_last_code = code; return code; }

int wdi_install_last_code(void) { return g_last_code; }

const char *wdi_install_error_string(int code)
{
    switch (code) {
    case WDI_INSTALL_SUCCESS:
        return "installed successfully";
    case WDI_INSTALL_NOT_FOUND:
        return "no Quark USB device found, plug in the Switch and try again";
    case WDI_INSTALL_NEEDS_ADMIN:
        return "driver install was denied even though this ran elevated";
    case WDI_INSTALL_RELAUNCH_DECLINED:
        return "the UAC prompt was declined";
    case WDI_INSTALL_RELAUNCH_FAILED:
        return "could not show the UAC prompt";
    case WDI_INSTALL_OTHER:
        return "unexpected driver install error";
    default:
        return "unknown error";
    }
}

static bool driver_name_matches(const char *driver)
{
    if (!driver) return false;
#if QUARK_WDI_USE_WINUSB
    return strstr(driver, "WinUSB") != NULL || strstr(driver, "winusb") != NULL;
#else
    return strstr(driver, "libusbK") != NULL || strstr(driver, "libusbk") != NULL;
#endif
}

static void enable_load_driver_privilege(void)
{
    HANDLE hToken = NULL;
    if (!OpenProcessToken(GetCurrentProcess(),
                          TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &hToken))
        return;
    TOKEN_PRIVILEGES tp;
    LookupPrivilegeValueA(NULL, "SeLoadDriverPrivilege", &tp.Privileges[0].Luid);
    tp.PrivilegeCount = 1;
    tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
    AdjustTokenPrivileges(hToken, FALSE, &tp, 0, NULL, NULL);
    CloseHandle(hToken);
}

static void remove_dir(const char *path)
{
    char pattern[MAX_PATH];
    _snprintf_s(pattern, MAX_PATH, _TRUNCATE, "%s\\*", path);

    WIN32_FIND_DATAA ffd;
    HANDLE h = FindFirstFileA(pattern, &ffd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (!strcmp(ffd.cFileName, ".") || !strcmp(ffd.cFileName, ".."))
            continue;
        char child[MAX_PATH];
        _snprintf_s(child, MAX_PATH, _TRUNCATE, "%s\\%s", path, ffd.cFileName);
        if (ffd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
            remove_dir(child);
        else
            DeleteFileA(child);
    } while (FindNextFileA(h, &ffd));
    FindClose(h);
    RemoveDirectoryA(path);
}

wdi_device_state_t wdi_install_device_state(void)
{
    struct wdi_device_info *list = NULL;
    struct wdi_options_create_list ocl = {
        .list_all = TRUE, .list_hubs = FALSE, .trim_whitespaces = TRUE,
    };

    wdi_device_state_t state = WDI_DEVICE_ABSENT;
    if (wdi_create_list(&list, &ocl) == WDI_SUCCESS) {
        for (struct wdi_device_info *d = list; d != NULL; d = d->next) {
            if (d->vid == QUARK_VID && d->pid == QUARK_PID) {
                state = driver_name_matches(d->driver)
                        ? WDI_DEVICE_DRIVER_OK : WDI_DEVICE_DRIVER_WRONG;
                break;
            }
        }
        wdi_destroy_list(list);
    }
    return state;
}

bool wdi_install_is_driver_installed(void)
{
    return wdi_install_device_state() != WDI_DEVICE_DRIVER_WRONG;
}

int wdi_install_run(void)
{
    HMODULE hNewdev = LoadLibraryA("newdev.dll");
    if (!hNewdev) return last_code_set(WDI_INSTALL_NOT_FOUND);

    PFN_UpdateDriver pfnUpdateDriver =
        (PFN_UpdateDriver)GetProcAddress(hNewdev, "UpdateDriverForPlugAndPlayDevicesA");
    if (!pfnUpdateDriver) {
        FreeLibrary(hNewdev);
        return last_code_set(WDI_INSTALL_NOT_FOUND);
    }

    HMODULE hSetupapi = LoadLibraryA("setupapi.dll");
    PFN_SetupCopyOEMInf pfnCopyInf = hSetupapi
        ? (PFN_SetupCopyOEMInf)GetProcAddress(hSetupapi, "SetupCopyOEMInfA")
        : NULL;

    struct wdi_options_create_list ocl = {
        .list_all = TRUE, .list_hubs = FALSE, .trim_whitespaces = TRUE,
    };
    struct wdi_device_info *list = NULL;
    struct wdi_device_info *found = NULL;

    if (wdi_create_list(&list, &ocl) == WDI_SUCCESS) {
        for (struct wdi_device_info *d = list; d != NULL; d = d->next) {
            if (d->vid == QUARK_VID && d->pid == QUARK_PID) {
                found = d;
                break;
            }
        }
    }

    struct wdi_device_info static_dev = {
        .vid = QUARK_VID, .pid = QUARK_PID, .desc = QUARK_DESC,
    };
    struct wdi_device_info *dev = found ? found : &static_dev;

    struct wdi_options_prepare_driver opd = {
        .driver_type     = QUARK_WDI_DRIVER_TYPE,
        .disable_cat     = FALSE,
        .disable_signing = FALSE,
    };

    char drv_dir[MAX_PATH];
    strncpy_s(drv_dir, MAX_PATH, "C:\\quark_cli_drv", _TRUNCATE);

    int r = wdi_prepare_driver(dev, drv_dir, INF_NAME, &opd);
    if (r != WDI_SUCCESS) {
        if (list) wdi_destroy_list(list);
        FreeLibrary(hNewdev);
        if (hSetupapi) FreeLibrary(hSetupapi);
        return last_code_set(
            (r == WDI_ERROR_ACCESS || r == WDI_ERROR_NEEDS_ADMIN || r == WDI_ERROR_UNSIGNED)
               ? WDI_INSTALL_NEEDS_ADMIN : WDI_INSTALL_OTHER);
    }

    char inf_path[MAX_PATH];
    _snprintf_s(inf_path, MAX_PATH, _TRUNCATE, "%s\\%s", drv_dir, INF_NAME);

    if (GetFileAttributesA(inf_path) == INVALID_FILE_ATTRIBUTES) {
        if (list) wdi_destroy_list(list);
        FreeLibrary(hNewdev);
        if (hSetupapi) FreeLibrary(hSetupapi);
        return last_code_set(WDI_INSTALL_NOT_FOUND);
    }

#if !QUARK_WDI_USE_WINUSB
    struct wdi_options_install_cert oic = { .hWnd = NULL, .disable_warning = TRUE };
    wdi_install_trusted_certificate("libusbK.cat", &oic);
#endif

    enable_load_driver_privilege();

    const char *hw_id = (dev->hardware_id && dev->hardware_id[0])
        ? dev->hardware_id
        : "USB\\VID_057E&PID_3000";

    BOOL reboot = FALSE;
    BOOL ok = pfnUpdateDriver(NULL, hw_id, inf_path, INSTALLFLAG_FORCE, &reboot);
    DWORD err = GetLastError();

    int ret;
    if (ok) {
        if (pfnCopyInf) {
            char dest[MAX_PATH];
            pfnCopyInf(inf_path, NULL, 4, 0, dest, MAX_PATH, NULL, NULL);
        }
        ret = WDI_INSTALL_SUCCESS;
    } else {
        switch (err) {
            case ERROR_ACCESS_DENIED:  ret = WDI_INSTALL_NEEDS_ADMIN; break;
            case ERROR_NO_MORE_ITEMS:  ret = WDI_INSTALL_NOT_FOUND;   break;
            case ERROR_FILE_NOT_FOUND: ret = WDI_INSTALL_NOT_FOUND;   break;
            default:                   ret = WDI_INSTALL_OTHER;      break;
        }
    }

    remove_dir(drv_dir);

    if (list) wdi_destroy_list(list);
    FreeLibrary(hNewdev);
    if (hSetupapi) FreeLibrary(hSetupapi);
    return last_code_set(ret);
}

bool wdi_install_is_elevated(void)
{
    HANDLE token = NULL;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return false;

    TOKEN_ELEVATION elevation;
    DWORD size = sizeof(elevation);
    bool result = false;
    if (GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation), &size))
        result = elevation.TokenIsElevated != 0;
    CloseHandle(token);
    return result;
}

int wdi_install_relaunch_elevated_and_wait(void)
{
    char exe_path[MAX_PATH];
    DWORD n = GetModuleFileNameA(NULL, exe_path, MAX_PATH);
    if (n == 0 || n == MAX_PATH) return last_code_set(WDI_INSTALL_RELAUNCH_FAILED);

    SHELLEXECUTEINFOA sei;
    memset(&sei, 0, sizeof(sei));
    sei.cbSize       = sizeof(sei);
    sei.fMask        = SEE_MASK_NOCLOSEPROCESS;
    sei.lpVerb       = "runas";
    sei.lpFile       = exe_path;
    sei.lpParameters = "--install-driver-elevated";
    sei.nShow        = SW_HIDE;

    if (!ShellExecuteExA(&sei)) {
        return last_code_set((GetLastError() == ERROR_CANCELLED)
               ? WDI_INSTALL_RELAUNCH_DECLINED
               : WDI_INSTALL_RELAUNCH_FAILED);
    }
    if (!sei.hProcess) return last_code_set(WDI_INSTALL_RELAUNCH_FAILED);

    WaitForSingleObject(sei.hProcess, INFINITE);
    DWORD code = (DWORD)WDI_INSTALL_OTHER;
    GetExitCodeProcess(sei.hProcess, &code);
    CloseHandle(sei.hProcess);
    return last_code_set((int)code);
}

#endif
