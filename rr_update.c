#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winhttp.h>
#include <bcrypt.h>
#include <stdio.h>
#include <string.h>

#include "rr_update.h"

#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "bcrypt.lib")

#define UPDATE_HOST  L"exile-d3f11.web.app"
#define UPDATE_PATH  L"/api/version.json"

static int http_get(const wchar_t* host, const wchar_t* path, char* resp, int max) {
    HINTERNET ses = WinHttpOpen(L"ExileRR/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!ses) return 0;
    HINTERNET con = WinHttpConnect(ses, host, INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (!con) { WinHttpCloseHandle(ses); return 0; }
    HINTERNET req = WinHttpOpenRequest(con, L"GET", path, NULL, WINHTTP_NO_REFERER,
                                       WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
    if (!req) { WinHttpCloseHandle(con); WinHttpCloseHandle(ses); return 0; }

    if (!WinHttpSendRequest(req, NULL, 0, NULL, 0, 0, 0) ||
        !WinHttpReceiveResponse(req, NULL)) {
        WinHttpCloseHandle(req); WinHttpCloseHandle(con); WinHttpCloseHandle(ses);
        return 0;
    }

    DWORD rd = 0, total = 0;
    while (WinHttpReadData(req, resp + total, max - total - 1, &rd) && rd > 0) total += rd;
    resp[total] = 0;

    WinHttpCloseHandle(req);
    WinHttpCloseHandle(con);
    WinHttpCloseHandle(ses);
    return total > 0;
}

static int http_download(const wchar_t* host, const wchar_t* path, const char* out_file) {
    HINTERNET ses = WinHttpOpen(L"ExileRR/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!ses) return 0;
    HINTERNET con = WinHttpConnect(ses, host, INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (!con) { WinHttpCloseHandle(ses); return 0; }
    HINTERNET req = WinHttpOpenRequest(con, L"GET", path, NULL, WINHTTP_NO_REFERER,
                                       WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
    if (!req) { WinHttpCloseHandle(con); WinHttpCloseHandle(ses); return 0; }

    if (!WinHttpSendRequest(req, NULL, 0, NULL, 0, 0, 0) ||
        !WinHttpReceiveResponse(req, NULL)) {
        WinHttpCloseHandle(req); WinHttpCloseHandle(con); WinHttpCloseHandle(ses);
        return 0;
    }

    HANDLE f = CreateFileA(out_file, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) {
        WinHttpCloseHandle(req); WinHttpCloseHandle(con); WinHttpCloseHandle(ses);
        return 0;
    }

    char buf[8192];
    DWORD rd = 0, total = 0;
    int ok = 1;
    while (WinHttpReadData(req, buf, sizeof(buf), &rd) && rd > 0) {
        DWORD written;
        if (!WriteFile(f, buf, rd, &written, NULL) || written != rd) { ok = 0; break; }
        total += rd;
    }
    CloseHandle(f);
    WinHttpCloseHandle(req); WinHttpCloseHandle(con); WinHttpCloseHandle(ses);
    return ok && total > 0;
}

static const char* json_val(const char* json, const char* key, char* out, int max) {
    char needle[64];
    snprintf(needle, sizeof(needle), "\"%s\"", key);
    const char* p = strstr(json, needle);
    if (!p) return NULL;
    p += strlen(needle);
    while (*p == ' ' || *p == ':' || *p == '\t') p++;
    if (*p == '"') {
        p++;
        int i = 0;
        while (*p && *p != '"' && i < max - 1) out[i++] = *p++;
        out[i] = 0;
        return out;
    }
    return NULL;
}

static int sha256_file(const char* path, char* hex_out, int hex_max) {
    hex_out[0] = 0;
    HANDLE f = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return 0;

    BCRYPT_ALG_HANDLE alg = NULL;
    BCRYPT_HASH_HANDLE hash = NULL;
    int ok = 0;

    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, NULL, 0) != 0) goto done;
    if (BCryptCreateHash(alg, &hash, NULL, 0, NULL, 0, 0) != 0) goto done;

    char buf[8192];
    DWORD rd;
    while (ReadFile(f, buf, sizeof(buf), &rd, NULL) && rd > 0) {
        if (BCryptHashData(hash, (PUCHAR)buf, rd, 0) != 0) goto done;
    }

    UCHAR digest[32];
    if (BCryptFinishHash(hash, digest, 32, 0) != 0) goto done;

    if (hex_max < 65) goto done;
    for (int i = 0; i < 32; i++)
        snprintf(hex_out + i * 2, 3, "%02x", digest[i]);
    hex_out[64] = 0;
    ok = 1;

done:
    if (hash) BCryptDestroyHash(hash);
    if (alg) BCryptCloseAlgorithmProvider(alg, 0);
    CloseHandle(f);
    return ok;
}

void rr_cleanup_old(void) {
    char exe_path[MAX_PATH];
    GetModuleFileNameA(NULL, exe_path, MAX_PATH);

    char old_path[MAX_PATH];
    snprintf(old_path, sizeof(old_path), "%s.old", exe_path);
    DeleteFileA(old_path);

    char* last_slash = strrchr(exe_path, '\\');
    if (last_slash) {
        char dir[MAX_PATH];
        memcpy(dir, exe_path, last_slash - exe_path + 1);
        dir[last_slash - exe_path + 1] = 0;

        char bat_path[MAX_PATH];
        snprintf(bat_path, sizeof(bat_path), "%supdate.bat", dir);
        DeleteFileA(bat_path);

        char tmp_path[MAX_PATH];
        snprintf(tmp_path, sizeof(tmp_path), "%sExileRR_update.tmp", dir);
        DeleteFileA(tmp_path);
    }
}

static int version_newer(const char* remote, const char* local) {
    int r1=0,r2=0,r3=0, l1=0,l2=0,l3=0;
    sscanf(remote, "%d.%d.%d", &r1, &r2, &r3);
    sscanf(local,  "%d.%d.%d", &l1, &l2, &l3);
    if (r1 != l1) return r1 > l1;
    if (r2 != l2) return r2 > l2;
    return r3 > l3;
}

int rr_check_update(char* new_version, int max_ver, char* download_url, int url_max) {
    if (new_version) new_version[0] = 0;
    if (download_url) download_url[0] = 0;

    char resp[4096];
    if (!http_get(UPDATE_HOST, UPDATE_PATH, resp, sizeof(resp)))
        return 0;

    char ver[32] = {0};
    if (!json_val(resp, "version", ver, sizeof(ver)))
        return 0;

    if (!version_newer(ver, EXILE_VERSION))
        return 0;

    if (new_version) strncpy(new_version, ver, max_ver - 1);

    char url[512] = {0};
    if (json_val(resp, "url", url, sizeof(url)) && download_url)
        strncpy(download_url, url, url_max - 1);

    return 1;
}

static void parse_url(const char* url, wchar_t* host, int hmax, wchar_t* path, int pmax) {
    host[0] = 0; path[0] = L'/'; path[1] = 0;
    const char* s = url;
    if (strncmp(s, "https://", 8) == 0) s += 8;
    else if (strncmp(s, "http://", 7) == 0) s += 7;
    const char* slash = strchr(s, '/');
    int hlen = slash ? (int)(slash - s) : (int)strlen(s);
    for (int i = 0; i < hlen && i < hmax - 1; i++) host[i] = (wchar_t)s[i];
    host[hlen < hmax ? hlen : hmax - 1] = 0;
    if (slash) {
        for (int i = 0; slash[i] && i < pmax - 1; i++) path[i] = (wchar_t)slash[i];
        path[strlen(slash) < (size_t)(pmax - 1) ? strlen(slash) : pmax - 1] = 0;
    }
}

int rr_auto_update(void) {
    rr_cleanup_old();

    char resp[4096];
    if (!http_get(UPDATE_HOST, UPDATE_PATH, resp, sizeof(resp)))
        return 0;

    char ver[32] = {0};
    if (!json_val(resp, "version", ver, sizeof(ver)))
        return 0;
    if (!version_newer(ver, EXILE_VERSION))
        return 0;

    char dl_url[512] = {0};
    json_val(resp, "url", dl_url, sizeof(dl_url));
    if (!dl_url[0]) return 0;

    char expected_hash[128] = {0};
    json_val(resp, "hash", expected_hash, sizeof(expected_hash));

    char changelog[1024] = {0};
    json_val(resp, "changelog", changelog, sizeof(changelog));

    char msg[2048];
    if (changelog[0]) {
        snprintf(msg, sizeof(msg),
            "Update v%s available (you have v%s).\n\n"
            "What's new:\n%s\n\n"
            "Download and install now?",
            ver, EXILE_VERSION, changelog);
    } else {
        snprintf(msg, sizeof(msg),
            "Update v%s available (you have v%s).\n"
            "Download and install now?",
            ver, EXILE_VERSION);
    }
    if (MessageBoxA(NULL, msg, "Exile RR Update", MB_YESNO | MB_ICONQUESTION) != IDYES)
        return 0;

    char exe_path[MAX_PATH], temp_path[MAX_PATH], bat_path[MAX_PATH];
    GetModuleFileNameA(NULL, exe_path, MAX_PATH);

    char* last_slash = strrchr(exe_path, '\\');
    char dir[MAX_PATH];
    if (last_slash) { memcpy(dir, exe_path, last_slash - exe_path + 1); dir[last_slash - exe_path + 1] = 0; }
    else { dir[0] = '.'; dir[1] = '\\'; dir[2] = 0; }

    snprintf(temp_path, sizeof(temp_path), "%sExileRR_update.tmp", dir);
    snprintf(bat_path, sizeof(bat_path), "%supdate.bat", dir);

    wchar_t host[256], path[512];
    parse_url(dl_url, host, 256, path, 512);

    if (!http_download(host, path, temp_path)) {
        MessageBoxA(NULL, "Download failed. Try again later.", "Exile RR", MB_ICONERROR);
        DeleteFileA(temp_path);
        return 0;
    }

    if (expected_hash[0]) {
        char actual_hash[128] = {0};
        if (!sha256_file(temp_path, actual_hash, sizeof(actual_hash)) ||
            _stricmp(actual_hash, expected_hash) != 0) {
            MessageBoxA(NULL,
                "Download integrity check failed.\n"
                "The file may be corrupted or tampered with.\n"
                "Try again later.",
                "Exile RR", MB_ICONERROR);
            DeleteFileA(temp_path);
            return 0;
        }
    }

    DWORD attr = GetFileAttributesA(temp_path);
    if (attr == INVALID_FILE_ATTRIBUTES) {
        MessageBoxA(NULL, "Download incomplete.", "Exile RR", MB_ICONERROR);
        return 0;
    }

    char old_path[MAX_PATH];
    snprintf(old_path, sizeof(old_path), "%s.old", exe_path);

    FILE* bat = fopen(bat_path, "w");
    if (!bat) {
        MessageBoxA(NULL, "Could not create updater.", "Exile RR", MB_ICONERROR);
        DeleteFileA(temp_path);
        return 0;
    }
    fprintf(bat, "@echo off\n");
    fprintf(bat, "ping 127.0.0.1 -n 3 > nul\n");
    fprintf(bat, "if exist \"%s\" del /f \"%s\"\n", old_path, old_path);
    fprintf(bat, "move /Y \"%s\" \"%s\"\n", exe_path, old_path);
    fprintf(bat, "move /Y \"%s\" \"%s\"\n", temp_path, exe_path);
    fprintf(bat, "start \"\" \"%s\"\n", exe_path);
    fprintf(bat, "del \"%%~f0\"\n");
    fclose(bat);

    STARTUPINFOA si; PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof(si)); si.cb = sizeof(si);
    memset(&pi, 0, sizeof(pi));
    char cmd[MAX_PATH + 16];
    snprintf(cmd, sizeof(cmd), "cmd /c \"%s\"", bat_path);
    if (CreateProcessA(NULL, cmd, NULL, NULL, FALSE,
        CREATE_NO_WINDOW, NULL, dir, &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }

    return 1;
}
