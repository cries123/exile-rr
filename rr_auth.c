#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winhttp.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "rr_auth.h"
#include "rr_crypt.h"
#include "rr_update.h"

#pragma comment(lib, "winhttp.lib")

#define KA_NAME    "ExileCheats%27s%20Application"
#define KA_OWNERID "M15nrKAArk"
#define KA_VERSION "1.0"
#define KA_HOST    L"keyauth.win"
#define KEY_FILE   "exile.key"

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
        WinHttpCloseHandle(req); WinHttpCloseHandle(con); WinHttpCloseHandle(ses); return 0;
    }
    DWORD rd = 0, total = 0;
    while (WinHttpReadData(req, resp + total, resp_max - total - 1, &rd) && rd > 0) total += rd;
    resp[total] = 0;
    WinHttpCloseHandle(req); WinHttpCloseHandle(con); WinHttpCloseHandle(ses);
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

static int ka_init(void) {
    char body[512], resp[4096];
    snprintf(body, sizeof(body), "type=init&name=%s&ownerid=%s&ver=%s", KA_NAME, KA_OWNERID, KA_VERSION);
    if (!ka_post(L"/api/1.2/", body, resp, sizeof(resp))) return 0;
    char sess[64];
    if (!json_str(resp, "sessionid", sess, sizeof(sess))) return 0;
    strncpy(g_session, sess, sizeof(g_session) - 1);
    return strstr(resp, "\"success\":true") != NULL;
}

static char g_sub_name[64];
static char g_sub_expiry[32];
static int  g_days_left = -1;

static int ka_license(const char* key) {
    get_hwid(g_hwid, sizeof(g_hwid));
    char body[1024], resp[8192];
    snprintf(body, sizeof(body), "type=license&key=%s&hwid=%s&sessionid=%s&name=%s&ownerid=%s",
        key, g_hwid, g_session, KA_NAME, KA_OWNERID);
    if (!ka_post(L"/api/1.2/", body, resp, sizeof(resp))) return 0;
    if (!strstr(resp, "\"success\":true")) return 0;

    char expiry[32] = {0};
    if (json_str(resp, "expiry", expiry, sizeof(expiry)) && expiry[0]) {
        long long exp_ts = 0;
        for (int i = 0; expiry[i] >= '0' && expiry[i] <= '9'; i++)
            exp_ts = exp_ts * 10 + (expiry[i] - '0');
        if (exp_ts > 0) {
            time_t now = time(NULL);
            g_days_left = (int)((exp_ts - (long long)now) / 86400);
            if (g_days_left < 0) g_days_left = 0;
            struct tm* t = localtime((time_t*)&exp_ts);
            if (t) snprintf(g_sub_expiry, sizeof(g_sub_expiry), "%04d-%02d-%02d",
                t->tm_year + 1900, t->tm_mon + 1, t->tm_mday);
        }
    }
    json_str(resp, "subscription", g_sub_name, sizeof(g_sub_name));
    return 1;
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

/* Called from rr_auth_wv.cpp to get the saved key for auto-validation */
void rr_auth_get_saved_key(char* out, int max) {
    if (!load_key(out, max)) out[0] = 0;
}

/* Called from rr_auth_wv.cpp when user clicks ACTIVATE.
 * Returns 1 on success (result_json filled with info), 0 on failure (result_json has error msg) */
int rr_auth_activate(const char* key, char* result_json, int result_max) {
    if (!ka_init()) {
        snprintf(result_json, result_max, "Could not reach auth server");
        return 0;
    }
    if (!ka_license(key)) {
        snprintf(result_json, result_max, "Invalid or expired key");
        remove(KEY_FILE);
        return 0;
    }
    save_key(key);
    snprintf(result_json, result_max,
        "{\"plan\":\"%s\",\"expiry\":\"%s\",\"days\":%d,\"hwid\":\"%s\"}",
        g_sub_name[0] ? g_sub_name : "default",
        g_sub_expiry[0] ? g_sub_expiry : "-",
        g_days_left,
        g_hwid);
    return 1;
}

/* WebView2 auth GUI - defined in rr_auth_wv.cpp */
extern int rr_auth_webview(void);

int rr_auth_gui(void) {
    return rr_auth_webview();
}
