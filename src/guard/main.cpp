// VitrineGuard: watches the shell and gives the desktop back to Explorer when it fails.
//   --watch <pid>     restore the taskbar when the shell ends; restart it after a crash
//   --shell           started by Windows at sign-in when Vitrine replaces Explorer
//   --restore         undo everything and make sure Explorer is running
//   --enable-shell    (elevated) turn on the sign-in replacement for this user
//   --disable-shell   (elevated) turn it off
#include "recover.h"
#include <sddl.h>
#include <tlhelp32.h>
#include <memory>

using namespace vt::recover;

static HANDLE launch(const std::wstring& exe, const std::wstring& args) {
    std::wstring cmd = L"\"" + exe + L"\" " + args;
    STARTUPINFOW si{ sizeof si };
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, folder().c_str(), &si, &pi)) return nullptr;
    CloseHandle(pi.hThread);
    return pi.hProcess;
}

static void startExplorer() {
    wchar_t win[MAX_PATH];
    GetWindowsDirectoryW(win, MAX_PATH);
    if (HANDLE h = launch(std::wstring(win) + L"\\explorer.exe", L"")) CloseHandle(h);
}

static void ensureExplorer() {
    for (int i = 0; i < 20 && !explorerIsShell(); ++i) {
        if (i == 0) startExplorer();
        Sleep(500);
    }
    restoreTaskbar();
}

// Runs the shell and returns its exit code, or 1 when it never became ready.
static DWORD runShell(const wchar_t* args) {
    HANDLE ready = CreateEventW(nullptr, TRUE, FALSE, kReadyEvent);
    if (ready) ResetEvent(ready);
    HANDLE p = launch(folder() + L"\\Vitrine.exe", args);
    if (!p) { if (ready) CloseHandle(ready); return 1; }
    HANDLE both[] = { p, ready };
    DWORD r = WaitForMultipleObjects(ready ? 2 : 1, both, FALSE, 30000), code = 1;
    if (r == WAIT_TIMEOUT) TerminateProcess(p, 1);
    WaitForSingleObject(p, r == WAIT_TIMEOUT ? 5000 : INFINITE);
    GetExitCodeProcess(p, &code);
    CloseHandle(p);
    if (ready) CloseHandle(ready);
    return r == WAIT_TIMEOUT ? 1 : code;
}

// Restarts after crashes, but gives up after three within five minutes.
static void keepAlive(const wchar_t* args, DWORD code) {
    ULONGLONG crashes[3] = {};
    for (int i = 0; code != 0; ++i) {
        restoreTaskbar();
        ULONGLONG now = GetTickCount64(), &slot = crashes[i % 3];
        if (slot && now - slot < 5 * 60 * 1000) break;
        slot = now;
        Sleep(1500);
        code = runShell(args);
    }
}

static int setPolicy(bool on, const wchar_t* sid) {
    // The policy key is writable by administrators only, so this runs elevated. The caller's SID
    // is passed in because another administrator's account may have approved the prompt.
    PSID parsed = nullptr;
    if (!sid || !ConvertStringSidToSidW(sid, &parsed)) return 2;
    LocalFree(parsed);
    if (on && !edition().supported) return 3;
    std::wstring key = std::wstring(sid) + L"\\" + kPolicyKey;
    HKEY k;
    if (RegCreateKeyExW(HKEY_USERS, key.c_str(), 0, nullptr, 0, KEY_READ | KEY_WRITE, nullptr, &k, nullptr) != ERROR_SUCCESS) return 4;
    wchar_t now[1024] = {};
    DWORD n = sizeof now;
    bool present = RegGetValueW(k, nullptr, L"Shell", RRF_RT_REG_SZ, nullptr, now, &n) == ERROR_SUCCESS;
    LSTATUS r = ERROR_SUCCESS;
    if (present && !isOurShell(now)) r = on ? ERROR_ALREADY_EXISTS : ERROR_SUCCESS; // another product's policy is left alone
    else if (on) {
        std::wstring v = L"\"" + folder() + L"\\VitrineGuard.exe\" --shell";
        r = RegSetValueExW(k, L"Shell", 0, REG_SZ, reinterpret_cast<const BYTE*>(v.c_str()), static_cast<DWORD>((v.size() + 1) * sizeof(wchar_t)));
    } else if (present) r = RegDeleteValueW(k, L"Shell");
    RegCloseKey(k);
    return r == ERROR_SUCCESS ? 0 : 5;
}

static std::wstring userSid() {
    HANDLE t;
    std::wstring out;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &t)) return out;
    BYTE b[256];
    DWORD n;
    wchar_t* s = nullptr;
    if (GetTokenInformation(t, TokenUser, b, sizeof b, &n) && ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(b)->User.Sid, &s)) { out = s; LocalFree(s); }
    CloseHandle(t);
    return out;
}

static int elevate(const wchar_t* verb) {
    std::wstring exe = folder() + L"\\VitrineGuard.exe", args = std::wstring(verb) + L" " + userSid();
    SHELLEXECUTEINFOW e{ sizeof e };
    e.fMask = SEE_MASK_NOCLOSEPROCESS;
    e.lpVerb = L"runas";
    e.lpFile = exe.c_str();
    e.lpParameters = args.c_str();
    if (!ShellExecuteExW(&e) || !e.hProcess) return 6;
    WaitForSingleObject(e.hProcess, INFINITE);
    DWORD code = 6;
    GetExitCodeProcess(e.hProcess, &code);
    CloseHandle(e.hProcess);
    return static_cast<int>(code);
}

static void stopShell() {
    UINT quit = RegisterWindowMessageW(kQuitMessage);
    PostMessageW(HWND_BROADCAST, quit, 0, 0);
    DWORD session = 0;
    ProcessIdToSessionId(GetCurrentProcessId(), &session);
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    PROCESSENTRY32W pe{ sizeof pe };
    for (BOOL ok = Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe)) {
        DWORD s = 0;
        if (_wcsicmp(pe.szExeFile, L"Vitrine.exe") || !ProcessIdToSessionId(pe.th32ProcessID, &s) || s != session) continue;
        HANDLE p = OpenProcess(SYNCHRONIZE | PROCESS_TERMINATE, FALSE, pe.th32ProcessID);
        if (!p) continue;
        if (WaitForSingleObject(p, 4000) == WAIT_TIMEOUT) TerminateProcess(p, 0);
        CloseHandle(p);
    }
    CloseHandle(snap);
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    int argc = 0;
    std::unique_ptr<LPWSTR, decltype(&LocalFree)> argv(CommandLineToArgvW(GetCommandLineW(), &argc), LocalFree);
    std::wstring verb = argc > 1 ? argv.get()[1] : L"--restore";
    const wchar_t* arg = argc > 2 ? argv.get()[2] : nullptr;

    if (verb == L"--watch" && arg) {
        HANDLE p = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, wcstoul(arg, nullptr, 10));
        DWORD code = 1;
        if (p) {
            SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1));
            WaitForSingleObject(p, INFINITE);
            GetExitCodeProcess(p, &code);
            CloseHandle(p);
        }
        keepAlive(L"--guarded", code);
        restoreTaskbar();
        return 0;
    }
    if (verb == L"--shell") {
        // Holding Shift at sign-in skips Vitrine, which is a way back that needs no working shell.
        if (GetAsyncKeyState(VK_SHIFT) >= 0) keepAlive(L"--guarded --shell", runShell(L"--guarded --shell"));
        ensureExplorer();
        return 0;
    }
    if (verb == L"--enable-shell" || verb == L"--disable-shell") {
        if (!arg) return elevate(verb.c_str());
        return setPolicy(verb == L"--enable-shell", arg);
    }
    if (verb == L"--restore") {
        bool quiet = arg && !wcscmp(arg, L"--quiet");
        stopShell();
        int policy = isOurShell(policyShell()) ? elevate(L"--disable-shell") : 0;
        ensureExplorer();
        if (!quiet) MessageBoxW(nullptr, policy ? L"Explorer is running again, but the sign-in setting could not be removed. Run this again and approve the administrator prompt."
                                                : L"Explorer and the Windows taskbar have been restored.", L"Vitrine recovery", MB_OK | MB_ICONINFORMATION | MB_SETFOREGROUND);
        return policy;
    }
    return 1;
}
