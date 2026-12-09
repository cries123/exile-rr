#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include "menu_bridge.h"

int br_config_save_profile(const char* name) {
    if (!name || !name[0]) return 0;
    char path[MAX_PATH];
    snprintf(path, sizeof(path), "CoreRR_%s.cfg", name);
    BR_Config* b = br_get();
    FILE* f = fopen(path, "wb");
    if (!f) return 0;
    fwrite(b, sizeof(BR_Config), 1, f);
    fclose(f);
    return 1;
}

int br_config_load_profile(const char* name) {
    if (!name || !name[0]) return 0;
    char path[MAX_PATH];
    snprintf(path, sizeof(path), "CoreRR_%s.cfg", name);
    BR_Config* b = br_get();
    FILE* f = fopen(path, "rb");
    if (!f) return 0;
    BR_Config tmp;
    if (fread(&tmp, sizeof(BR_Config), 1, f) != 1) { fclose(f); return 0; }
    fclose(f);
    int menu = b->menu_open;
    *b = tmp;
    b->menu_open = menu;
    return 1;
}

int br_config_list_profiles(char names[][32], int max) {
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA("CoreRR_*.cfg", &fd);
    if (h == INVALID_HANDLE_VALUE) return 0;
    int n = 0;
    do {
        if (n >= max) break;
        const char* s = fd.cFileName + 7;
        const char* dot = strrchr(s, '.');
        if (!dot || dot == s) continue;
        int len = (int)(dot - s);
        if (len >= 32) len = 31;
        memcpy(names[n], s, len);
        names[n][len] = 0;
        n++;
    } while (FindNextFileA(h, &fd));
    FindClose(h);
    return n;
}
