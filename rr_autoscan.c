#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <string.h>
#include "rr_mem.h"
#include "rr_autoscan.h"

static const char* TARGETS[] = {
    "WorldModel", "BattleCameraModel", "WorldEntitiesModel", "BattleCharacterModel"
};
#define NTARGETS 4

static int read_class_name(uint64_t ptr, char* out, int max) {
    if (ptr < 0x10000 || ptr > 0x7FFFFFFFFFFF) return 0;
    uint64_t name_ptr = rr_u64(ptr + 0x10);
    if (!rr_ok() || name_ptr < 0x10000 || name_ptr > 0x7FFFFFFFFFFF) return 0;
    if (!rr_read(name_ptr, out, max > 128 ? 128 : max)) return 0;
    out[max - 1] = 0;
    for (int i = 0; i < max - 1; i++) {
        if (out[i] == 0) return i > 0;
        if ((unsigned char)out[i] < 0x20) { out[i] = 0; return i > 0; }
    }
    return 1;
}

RR_SCAN_RESULT rr_autoscan(uint64_t ga_base, uint32_t ga_size) {
    RR_SCAN_RESULT res;
    memset(&res, 0, sizeof(res));

    uint8_t hdr[4096];
    if (!rr_read(ga_base, hdr, 4096)) return res;

    DWORD pe_off = *(DWORD*)(hdr + 0x3C);
    if (pe_off > 3000) return res;
    WORD num_sec = *(WORD*)(hdr + pe_off + 6);
    WORD opt_sz = *(WORD*)(hdr + pe_off + 20);
    uint8_t* sec_start = hdr + pe_off + 24 + opt_sz;

    typedef struct { char name[8]; DWORD vsize, vaddr, rawsize, rawaddr, x1, x2, x3; DWORD chars; } SEC;

    uint32_t rvas[NTARGETS] = {0};
    int found = 0;

    for (int s = 0; s < num_sec && s < 32; s++) {
        SEC* sec = (SEC*)(sec_start + s * 40);
        char sn[9]; memcpy(sn, sec->name, 8); sn[8] = 0;
        if (strcmp(sn, ".data") != 0) continue;
        if (sec->vsize < 8) continue;

        uint64_t sec_base = ga_base + sec->vaddr;
        DWORD scan_size = sec->vsize;
        if (scan_size > 0x2000000) scan_size = 0x2000000;

        uint8_t chunk[4096];
        for (DWORD off = 0; off < scan_size && found < NTARGETS; off += 4096) {
            DWORD want = scan_size - off;
            if (want > 4096) want = 4096;
            if (!rr_read(sec_base + off, chunk, want)) continue;

            for (DWORD i = 0; i + 8 <= want && found < NTARGETS; i += 8) {
                uint64_t val = *(uint64_t*)(chunk + i);
                if (val < 0x10000 || val > 0x7FFFFFFFFFFF) continue;

                char name[128];
                if (!read_class_name(val, name, sizeof(name))) continue;
                if (strlen(name) < 3 || strlen(name) > 80) continue;

                for (int t = 0; t < NTARGETS; t++) {
                    if (rvas[t]) continue;
                    if (strcmp(name, TARGETS[t]) == 0) {
                        rvas[t] = sec->vaddr + off + i;
                        found++;
                    }
                }
            }
        }
    }

    res.rva_world_model = rvas[0];
    res.rva_battle_camera_model = rvas[1];
    res.rva_world_entities_model = rvas[2];
    res.rva_battle_character_model = rvas[3];
    res.found = found;
    return res;
}
