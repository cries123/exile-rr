#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winhttp.h>
#include <stdio.h>
#include <string.h>
#include "rr_buildcheck.h"
#include "rr_mem.h"

#pragma comment(lib, "winhttp.lib")

#define EXPECTED_TIMESTAMP    0x6B12E2A6u
#define EXPECTED_SIZE_OF_IMAGE 0x09064000u

#define WEBHOOK_HOST L"discord.com"
#define WEBHOOK_PATH L"/api/webhooks/1580041825052524705/GCgoMc-9prjRTZUZwZ1ae_csn9IFv94w2iEYrCJFp8b-8GUKhCQWIbcz1WETo596cGuf"

RR_BUILD_INFO rr_read_build(uint64_t ga_base) {
    RR_BUILD_INFO info = {0};
    if (!ga_base) return info;

    uint8_t hdr[4096];
    if (!rr_read(ga_base, hdr, sizeof(hdr))) return info;

    if (hdr[0] != 'M' || hdr[1] != 'Z') return info;

    DWORD pe_off = *(DWORD*)(hdr + 0x3C);
    if (pe_off + 0x58 > sizeof(hdr)) return info;
    if (hdr[pe_off] != 'P' || hdr[pe_off + 1] != 'E') return info;

    info.timestamp     = *(uint32_t*)(hdr + pe_off + 8);
    info.size_of_image = *(uint32_t*)(hdr + pe_off + 0x50);
    info.valid = 1;
    return info;
}

static void notify_discord(uint32_t found_ts, uint32_t found_size) {
    char flag_path[MAX_PATH];
    GetTempPathA(MAX_PATH, flag_path);
    strcat(flag_path, "exile_reported.tmp");

    HANDLE f = CreateFileA(flag_path, GENERIC_READ, FILE_SHARE_READ, NULL,
                           OPEN_EXISTING, 0, NULL);
    if (f != INVALID_HANDLE_VALUE) {
        char prev[64] = {0};
        DWORD rd;
        ReadFile(f, prev, sizeof(prev) - 1, &rd, NULL);
        CloseHandle(f);
        char current[64];
        snprintf(current, sizeof(current), "%08X_%08X", found_ts, found_size);
        if (strstr(prev, current)) return;
    }

    char json[1024];
    snprintf(json, sizeof(json),
        "{\"embeds\":[{\"title\":\"Game Updated\","
        "\"description\":\"A customer detected a game update.\\n\\n"
        "**New Build:**\\nTimeDateStamp: `0x%08X`\\nSizeOfImage: `0x%08X`\\n\\n"
        "**Expected:**\\nTimeDateStamp: `0x%08X`\\nSizeOfImage: `0x%08X`\\n\\n"
        "Cheat is showing **Waiting for update** to customers.\","
        "\"color\":16711680}]}",
        found_ts, found_size,
        EXPECTED_TIMESTAMP, EXPECTED_SIZE_OF_IMAGE);

    HINTERNET ses = WinHttpOpen(L"ExileRR/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!ses) return;
    HINTERNET con = WinHttpConnect(ses, WEBHOOK_HOST, INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (!con) { WinHttpCloseHandle(ses); return; }
    HINTERNET req = WinHttpOpenRequest(con, L"POST", WEBHOOK_PATH, NULL,
                                       WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                       WINHTTP_FLAG_SECURE);
    if (!req) { WinHttpCloseHandle(con); WinHttpCloseHandle(ses); return; }

    LPCWSTR hdrs = L"Content-Type: application/json";
    WinHttpSendRequest(req, hdrs, -1, (LPVOID)json, (DWORD)strlen(json),
                       (DWORD)strlen(json), 0);
    WinHttpReceiveResponse(req, NULL);

    WinHttpCloseHandle(req);
    WinHttpCloseHandle(con);
    WinHttpCloseHandle(ses);

    f = CreateFileA(flag_path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                    FILE_ATTRIBUTE_NORMAL, NULL);
    if (f != INVALID_HANDLE_VALUE) {
        char tag[64];
        int len = snprintf(tag, sizeof(tag), "%08X_%08X", found_ts, found_size);
        DWORD w;
        WriteFile(f, tag, len, &w, NULL);
        CloseHandle(f);
    }
}

int rr_verify_build(uint64_t ga_base) {
    RR_BUILD_INFO bi = rr_read_build(ga_base);
    if (!bi.valid) {
        MessageBoxA(NULL,
            "Could not read game build info.\n"
            "Make sure the game is fully loaded.",
            "Exile RR", MB_ICONWARNING);
        return 0;
    }

    if (bi.timestamp != EXPECTED_TIMESTAMP ||
        bi.size_of_image != EXPECTED_SIZE_OF_IMAGE) {
        notify_discord(bi.timestamp, bi.size_of_image);

        char msg[512];
        snprintf(msg, sizeof(msg),
            "Game updated — offsets may be wrong.\n\n"
            "Expected: TS=0x%08X  Size=0x%08X\n"
            "Found:    TS=0x%08X  Size=0x%08X\n\n"
            "Waiting for cheat update.\n"
            "Check exilecheats.net for the latest version.",
            EXPECTED_TIMESTAMP, EXPECTED_SIZE_OF_IMAGE,
            bi.timestamp, bi.size_of_image);
        MessageBoxA(NULL, msg, "Exile RR — Game Version Mismatch", MB_ICONERROR);
        return 0;
    }
    return 1;
}
