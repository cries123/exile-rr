#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winhttp.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#pragma comment(lib, "winhttp.lib")

#define KA_NAME    "ExileCheats%27s%20Application"
#define KA_OWNERID "M15nrKAArk"
#define KA_VERSION "1.0"
#define KA_HOST    L"keyauth.win"

#define KEY_FILE   "exile.key"
#define OVERLAY    "ExileRR.exe"

static char g_session[64];
static char g_hwid[128];

static void get_hwid(char* out, int max) {
    DWORD serial = 0;
    GetVolumeInformationA("C:\\", NULL, 0, &serial, NULL, NULL, NULL, 0);
    SYSTEM_INFO si; GetSystemInfo(&si);
    char comp[MAX_COMPUTERNAME_LENGTH + 1] = {0};
    DWORD comp_sz = sizeof(comp);
    GetComputerNameA(comp, &comp_sz);
    snprintf(out, max, "EXILE-%08X-%s-%04X-%u-%u",
        serial, comp, si.wProcessorArchitecture,
        si.dwNumberOfProcessors, si.dwPageSize);
}

static int ka_post(const wchar_t* path, const char* body, char* resp, int resp_max) {
    HINTERNET ses = WinHttpOpen(L"ExileRR/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!ses) return 0;
    HINTERNET con = WinHttpConnect(ses, KA_HOST, INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (!con) { WinHttpCloseHandle(ses); return 0; }
    HINTERNET req = WinHttpOpenRequest(con, L"POST", path, NULL, WINHTTP_NO_REFERER,
                                       WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
    if (!req) { WinHttpCloseHandle(con); WinHttpCloseHandle(ses); return 0; }

    const wchar_t* hdr = L"Content-Type: application/x-www-form-urlencoded";
    BOOL ok = WinHttpSendRequest(req, hdr, (DWORD)wcslen(hdr),
                                  (LPVOID)body, (DWORD)strlen(body), (DWORD)strlen(body), 0);
    if (!ok || !WinHttpReceiveResponse(req, NULL)) {
        WinHttpCloseHandle(req); WinHttpCloseHandle(con); WinHttpCloseHandle(ses);
        return 0;
    }

    DWORD read = 0, total = 0;
    while (WinHttpReadData(req, resp + total, resp_max - total - 1, &read) && read > 0)
        total += read;
    resp[total] = 0;

    WinHttpCloseHandle(req);
    WinHttpCloseHandle(con);
    WinHttpCloseHandle(ses);
    return total > 0;
}

static const char* json_str(const char* json, const char* key, char* out, int max) {
    char needle[64];
    snprintf(needle, sizeof(needle), "\"%s\":\"", key);
    const char* p = strstr(json, needle);
    if (!p) return NULL;
    p += strlen(needle);
    int i = 0;
    while (*p && *p != '"' && i < max - 1) out[i++] = *p++;
    out[i] = 0;
    return out;
}

static int ka_init_dbg(char* dbg_out, int dbg_max) {
    char body[512];
    snprintf(body, sizeof(body),
        "type=init&name=%s&ownerid=%s&ver=%s",
        KA_NAME, KA_OWNERID, KA_VERSION);
    if (!ka_post(L"/api/1.2/", body, dbg_out, dbg_max)) return 0;
    char sess[64];
    if (!json_str(dbg_out, "sessionid", sess, sizeof(sess))) return 0;
    strncpy(g_session, sess, sizeof(g_session) - 1);
    return strstr(dbg_out, "\"success\":true") != NULL;
}

static int ka_license_dbg(const char* key, char* dbg_out, int dbg_max) {
    get_hwid(g_hwid, sizeof(g_hwid));
    char body[1024];
    snprintf(body, sizeof(body),
        "type=license&key=%s&hwid=%s&sessionid=%s&name=%s&ownerid=%s",
        key, g_hwid, g_session, KA_NAME, KA_OWNERID);
    if (!ka_post(L"/api/1.2/", body, dbg_out, dbg_max)) return 0;
    return strstr(dbg_out, "\"success\":true") != NULL;
}

static void save_key(const char* key) {
    FILE* f = fopen(KEY_FILE, "w");
    if (f) { fputs(key, f); fclose(f); }
}

static int load_key(char* key, int max) {
    FILE* f = fopen(KEY_FILE, "r");
    if (!f) return 0;
    if (!fgets(key, max, f)) { fclose(f); return 0; }
    fclose(f);
    key[strcspn(key, "\r\n")] = 0;
    return key[0] != 0;
}

static int prompt_key(char* key, int max) {
    AllocConsole();
    SetConsoleTitleA("Exile RR - License");
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    HANDLE in = GetStdHandle(STD_INPUT_HANDLE);
    const char* msg = "\n  Exile Cheats - License Activation\n  ===================================\n\n  Enter your license key: ";
    DWORD w;
    WriteConsoleA(out, msg, (DWORD)strlen(msg), &w, NULL);
    DWORD r;
    ReadConsoleA(in, key, max - 1, &r, NULL);
    key[r] = 0;
    key[strcspn(key, "\r\n")] = 0;
    return key[0] != 0;
}

static void console_msg(const char* msg) {
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD w;
    WriteConsoleA(out, msg, (DWORD)strlen(msg), &w, NULL);
}

int WINAPI WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR lpCmd, int nShow) {
    (void)hInst; (void)hPrev; (void)lpCmd; (void)nShow;

    if (IsDebuggerPresent()) ExitProcess(0);

    char key[128] = {0};
    int have_key = load_key(key, sizeof(key));

    if (!have_key) {
        if (!prompt_key(key, sizeof(key))) {
            MessageBoxA(NULL, "No key entered.", "Exile RR", MB_ICONERROR);
            return 1;
        }
    } else {
        AllocConsole();
        SetConsoleTitleA("Exile RR");
    }

    console_msg("\n  [*] Connecting to auth server...\n");

    char init_resp[4096] = {0};
    if (!ka_init_dbg(init_resp, sizeof(init_resp))) {
        console_msg("  [!] Failed to connect to auth server.\n");
        console_msg("  Response: "); console_msg(init_resp); console_msg("\n");
        MessageBoxA(NULL, "Could not reach auth server. Check your internet.", "Exile RR", MB_ICONERROR);
        return 1;
    }
    console_msg("  [+] Init OK, session: "); console_msg(g_session); console_msg("\n");

    console_msg("  [*] Validating license...\n");

    char lic_resp[4096] = {0};
    if (!ka_license_dbg(key, lic_resp, sizeof(lic_resp))) {
        console_msg("  [!] Invalid or expired license key.\n");
        console_msg("  Response: "); console_msg(lic_resp); console_msg("\n");
        remove(KEY_FILE);
        MessageBoxA(NULL, "Invalid or expired license key.", "Exile RR", MB_ICONERROR);
        return 1;
    }

    save_key(key);
    console_msg("  [+] License valid!\n");
    console_msg("  [*] Launching overlay...\n");

    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    memset(&pi, 0, sizeof(pi));

    if (!CreateProcessA(OVERLAY, NULL, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
        char err[128];
        snprintf(err, sizeof(err), "  [!] Failed to launch %s (error %lu)\n", OVERLAY, GetLastError());
        console_msg(err);
        MessageBoxA(NULL, "Could not launch the overlay. Make sure ExileRR.exe is in the same folder.", "Exile RR", MB_ICONERROR);
        return 1;
    }

    console_msg("  [+] Overlay launched. You can close this window.\n\n");
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    Sleep(2000);
    FreeConsole();
    return 0;
}
