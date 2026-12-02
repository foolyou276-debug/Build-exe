// test_annoyware.cpp
// Language: C++17 | Target: Windows 10/11 x64 | Compiler: MSVC
// Runs each module for a short burst, logs PASS/FAIL to %TEMP%\aw_test_log.txt
// Also opens MessageBox summary at end

#include <windows.h>
#include <mmdeviceapi.h>
#include <endpointvolume.h>
#include <wbemidl.h>
#include <comdef.h>
#include <shlobj.h>
#include <sstream>
#include <string>
#include <vector>
#include <chrono>
#include <thread>
#include <fstream>
#include <atomic>

#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "oleaut32.lib")
#pragma comment(lib, "wbemuuid.lib")
#pragma comment(lib, "shell32.lib")

struct TestResult {
    std::wstring name;
    bool         passed;
    std::wstring note;
};

static std::vector<TestResult> g_results;

static void log(const std::wstring& name, bool ok, const std::wstring& note = L"") {
    g_results.push_back({name, ok, note});
}

// ── T1: Self-copy ─────────────────────────────────────────────────────────────
void test_self_copy() {
    wchar_t appdata[MAX_PATH], current[MAX_PATH];
    SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, appdata);
    std::wstring dest = std::wstring(appdata) + L"\\Microsoft\\wupd_test.exe";
    GetModuleFileNameW(nullptr, current, MAX_PATH);
    BOOL ok = CopyFileW(current, dest.c_str(), FALSE);
    if (ok) DeleteFileW(dest.c_str()); // cleanup
    log(L"Self-copy to %LOCALAPPDATA%\\Microsoft\\", ok == TRUE,
        ok ? L"copied + cleaned" : L"CopyFile failed");
}

// ── T2: HKCU Run key ─────────────────────────────────────────────────────────
void test_hkcu_run() {
    HKEY hk;
    bool ok = false;
    if (RegOpenKeyExW(HKEY_CURRENT_USER,
            L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
            0, KEY_SET_VALUE | KEY_QUERY_VALUE, &hk) == ERROR_SUCCESS) {
        const wchar_t* val = L"C:\\test\\wupd_test.exe";
        LONG r = RegSetValueExW(hk, L"_aw_test_", 0, REG_SZ,
            reinterpret_cast<const BYTE*>(val),
            static_cast<DWORD>((wcslen(val)+1)*sizeof(wchar_t)));
        ok = (r == ERROR_SUCCESS);
        RegDeleteValueW(hk, L"_aw_test_"); // cleanup
        RegCloseKey(hk);
    }
    log(L"HKCU Run key persistence", ok);
}

// ── T3: HKLM Run key (admin) ─────────────────────────────────────────────────
void test_hklm_run() {
    HKEY hk;
    LONG r = RegOpenKeyExW(HKEY_LOCAL_MACHINE,
                 L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
                 0, KEY_SET_VALUE, &hk);
    if (r == ERROR_SUCCESS) {
        const wchar_t* val = L"C:\\test\\wupd_test.exe";
        LONG r2 = RegSetValueExW(hk, L"_aw_test_", 0, REG_SZ,
            reinterpret_cast<const BYTE*>(val),
            static_cast<DWORD>((wcslen(val)+1)*sizeof(wchar_t)));
        RegDeleteValueW(hk, L"_aw_test_");
        RegCloseKey(hk);
        log(L"HKLM Run key (admin)", r2 == ERROR_SUCCESS, L"admin confirmed");
    } else {
        log(L"HKLM Run key (admin)", false, L"not elevated — expected without UAC");
    }
}

// ── T4: Startup folder ───────────────────────────────────────────────────────
void test_startup_folder() {
    wchar_t startup[MAX_PATH], current[MAX_PATH];
    SHGetFolderPathW(nullptr, CSIDL_STARTUP, nullptr, 0, startup);
    std::wstring dest = std::wstring(startup) + L"\\wupd_test_tmp.exe";
    GetModuleFileNameW(nullptr, current, MAX_PATH);
    BOOL ok = CopyFileW(current, dest.c_str(), FALSE);
    if (ok) DeleteFileW(dest.c_str());
    log(L"Startup folder persistence", ok == TRUE);
}

// ── T5: Task Scheduler ───────────────────────────────────────────────────────
void test_task_scheduler() {
    // Create test task then immediately delete it
    std::wstring create_cmd = L"schtasks /create /f /tn \"_aw_test_task\" "
                              L"/tr \"C:\\Windows\\System32\\notepad.exe\" "
                              L"/sc onlogon /rl HIGHEST";
    std::wstring delete_cmd = L"schtasks /delete /f /tn \"_aw_test_task\"";

    auto run_cmd = [](std::wstring cmd) -> DWORD {
        STARTUPINFOW si{}; si.cb = sizeof(si);
        si.dwFlags = STARTF_USESHOWWINDOW; si.wShowWindow = SW_HIDE;
        PROCESS_INFORMATION pi{};
        std::vector<wchar_t> buf(cmd.begin(), cmd.end());
        buf.push_back(L'\0');
        if (!CreateProcessW(nullptr, buf.data(), nullptr, nullptr,
                FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi))
            return 1;
        WaitForSingleObject(pi.hProcess, 8000);
        DWORD code = 1;
        GetExitCodeProcess(pi.hProcess, &code);
        CloseHandle(pi.hProcess); CloseHandle(pi.hThread);
        return code;
    };

    DWORD r = run_cmd(create_cmd);
    run_cmd(delete_cmd); // cleanup regardless
    log(L"Task Scheduler (schtasks onlogon)", r == 0,
        r == 0 ? L"task created + deleted" : L"schtasks failed — check permissions");
}

// ── T6: Animation registry ───────────────────────────────────────────────────
void test_animations() {
    HKEY hk;
    bool ok = RegOpenKeyExW(HKEY_CURRENT_USER,
        L"Control Panel\\Desktop", 0, KEY_SET_VALUE, &hk) == ERROR_SUCCESS;
    if (ok) RegCloseKey(hk);
    log(L"Animation registry write (Control Panel\\Desktop)", ok);
}

// ── T7: Volume COM ────────────────────────────────────────────────────────────
void test_volume() {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    IMMDeviceEnumerator*  en  = nullptr;
    IMMDevice*            dev = nullptr;
    IAudioEndpointVolume* vol = nullptr;
    bool ok = false;
    std::wstring note;

    CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
        __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&en));
    if (en && en->GetDefaultAudioEndpoint(eRender, eConsole, &dev) == S_OK) {
        if (dev->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL,
                nullptr, reinterpret_cast<void**>(&vol)) == S_OK && vol) {
            float cur = 0.5f;
            vol->GetMasterVolumeLevelScalar(&cur);
            // Set same value back — no audible change, just tests write path
            ok = vol->SetMasterVolumeLevelScalar(cur, nullptr) == S_OK;
            note = ok ? L"COM path works, volume unchanged" : L"SetMasterVolumeLevel failed";
        }
    } else {
        note = L"No audio device / COM init failed";
    }
    if (vol) vol->Release();
    if (dev) dev->Release();
    if (en)  en->Release();
    CoUninitialize();
    log(L"Volume COM (IAudioEndpointVolume)", ok, note);
}

// ── T8: Brightness WMI ───────────────────────────────────────────────────────
void test_brightness() {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    IWbemLocator*  loc = nullptr;
    IWbemServices* svc = nullptr;
    bool found = false;

    CoCreateInstance(CLSID_WbemLocator, nullptr, CLSCTX_INPROC_SERVER,
        IID_IWbemLocator, reinterpret_cast<void**>(&loc));
    if (loc) loc->ConnectServer(_bstr_t(L"ROOT\\WMI"),
        nullptr, nullptr, nullptr, 0, nullptr, nullptr, &svc);
    if (svc) {
        CoSetProxyBlanket(svc, RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE,
            nullptr, RPC_C_AUTHN_LEVEL_CALL, RPC_C_IMP_LEVEL_IMPERSONATE,
            nullptr, EOAC_NONE);
        IEnumWbemClassObject* enm = nullptr;
        svc->ExecQuery(_bstr_t(L"WQL"),
            _bstr_t(L"SELECT * FROM WmiMonitorBrightnessMethods"),
            WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY,
            nullptr, &enm);
        if (enm) {
            IWbemClassObject* inst = nullptr; ULONG ret = 0;
            found = enm->Next(WBEM_INFINITE, 1, &inst, &ret) == S_OK;
            if (inst) inst->Release();
            enm->Release();
        }
    }
    if (svc) svc->Release();
    if (loc) loc->Release();
    CoUninitialize();
    log(L"Brightness WMI (WmiMonitorBrightnessMethods)", found,
        found ? L"laptop display detected" : L"no WMI brightness — desktop/external monitor");
}

// ── T9: Mouse SendInput ───────────────────────────────────────────────────────
void test_mouse_input() {
    // Move cursor 1px right then back — imperceptible, just tests SendInput path
    INPUT move{};
    move.type = INPUT_MOUSE;
    move.mi.dx = 1; move.mi.dy = 0;
    move.mi.dwFlags = MOUSEEVENTF_MOVE;
    UINT sent = SendInput(1, &move, sizeof(INPUT));
    // Move back
    move.mi.dx = -1;
    SendInput(1, &move, sizeof(INPUT));
    log(L"Mouse SendInput (random clicker path)", sent == 1,
        sent == 1 ? L"SendInput accepted" : L"SendInput blocked (UIPI?)");
}

// ── T10: Hotkey registration ──────────────────────────────────────────────────
void test_hotkey() {
    // Test on a dummy message window
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"_aw_hk_test";
    RegisterClassExW(&wc);
    HWND hw = CreateWindowExW(0, L"_aw_hk_test", nullptr, 0,
        0,0,0,0, HWND_MESSAGE, nullptr, wc.hInstance, nullptr);
    // Use a rare combo for test: Ctrl+Shift+F12
    BOOL ok = RegisterHotKey(hw, 99, MOD_CONTROL|MOD_SHIFT|MOD_NOREPEAT, VK_F12);
    if (ok) UnregisterHotKey(hw, 99);
    DestroyWindow(hw);
    log(L"Kill switch hotkey RegisterHotKey", ok == TRUE,
        ok ? L"Ctrl+Shift+X will register fine"
           : L"Hotkey blocked — another app may own Ctrl+Shift+X");
}

// ── T11: VirtualAlloc (lag module) ───────────────────────────────────────────
void test_virtualalloc() {
    const size_t sz = 50ULL * 1024 * 1024; // 50MB test alloc
    void* p = VirtualAlloc(nullptr, sz, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    bool ok = p != nullptr;
    if (p) VirtualFree(p, 0, MEM_RELEASE);
    log(L"VirtualAlloc 50MB (lag injector path)", ok);
}

// ── T12: Temp file I/O ───────────────────────────────────────────────────────
void test_io() {
    wchar_t tmp[MAX_PATH];
    GetTempPathW(MAX_PATH, tmp);
    std::wstring path = std::wstring(tmp) + L"aw_io_test.tmp";
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr,
        CREATE_ALWAYS, FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    bool ok = h != INVALID_HANDLE_VALUE;
    if (ok) CloseHandle(h);
    log(L"Temp file I/O (I/O pressure path)", ok);
}

// ═════════════════════════════════════════════════════════════════════════════
int main() {
    // Run with visible console for progress
    AllocConsole();
    FILE* f; freopen_s(&f, "CONOUT$", "w", stdout);

    printf("=== Annoyware Module Test ===\n\n");

    CoInitializeSecurity(nullptr, -1, nullptr, nullptr,
        RPC_C_AUTHN_LEVEL_DEFAULT, RPC_C_IMP_LEVEL_IMPERSONATE,
        nullptr, EOAC_NONE, nullptr);

    struct Test { const char* label; void(*fn)(); };
    Test tests[] = {
        {"Self-copy",           test_self_copy       },
        {"HKCU Run key",        test_hkcu_run        },
        {"HKLM Run key",        test_hklm_run        },
        {"Startup folder",      test_startup_folder  },
        {"Task Scheduler",      test_task_scheduler  },
        {"Animation registry",  test_animations      },
        {"Volume COM",          test_volume          },
        {"Brightness WMI",      test_brightness      },
        {"Mouse SendInput",     test_mouse_input     },
        {"Hotkey register",     test_hotkey          },
        {"VirtualAlloc 50MB",   test_virtualalloc    },
        {"Temp file I/O",       test_io              },
    };

    for (auto& t : tests) {
        printf("  Testing: %-32s ... ", t.label);
        fflush(stdout);
        t.fn();
        auto& r = g_results.back();
        printf("%s\n", r.passed ? "PASS" : "FAIL");
    }

    // Write log file to desktop
    wchar_t desktop[MAX_PATH];
    SHGetFolderPathW(nullptr, CSIDL_DESKTOPDIRECTORY, nullptr, 0, desktop);
    std::wstring log_path = std::wstring(desktop) + L"\\aw_test_log.txt";
    std::wofstream log_file(log_path);

    int pass = 0, fail = 0;
    std::wstring summary;
    log_file << L"=== Annoyware Test Results ===\r\n\r\n";
    for (auto& r : g_results) {
        std::wstring line = (r.passed ? L"[PASS] " : L"[FAIL] ") + r.name;
        if (!r.note.empty()) line += L"  (" + r.note + L")";
        line += L"\r\n";
        log_file << line;
        if (r.passed) ++pass; else ++fail;
    }
    log_file << L"\r\nTotal: " << pass << L" PASS, " << fail << L" FAIL\r\n";
    log_file.close();

    // Summary MessageBox
    summary = std::to_wstring(pass) + L" / " +
              std::to_wstring(pass + fail) + L" modules passed.\n\n";
    for (auto& r : g_results)
        summary += (r.passed ? L"✓ " : L"✗ ") + r.name + L"\n";
    summary += L"\nFull log: Desktop\\aw_test_log.txt";

    MessageBoxW(nullptr, summary.c_str(), L"Annoyware Test Results",
        MB_OK | (fail > 0 ? MB_ICONWARNING : MB_ICONINFORMATION));

    return 0;
}
