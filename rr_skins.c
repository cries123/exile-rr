#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <limits.h>

#include "rr_mem.h"
#include "rr_game.h"
#include "rr_skins.h"
#include "robrun_offsets.h"

typedef struct {
    const char* label;
    const char* male_type;
    const char* female_type;
    uint64_t male_rva;
    uint64_t female_rva;
    uint16_t male_tmp_off;
    uint16_t female_tmp_off;
} SkinSpec;

static const SkinSpec SPECS[SKIN_CATEGORY_COUNT] = {
    { "Outfit",     "CharacterBodyDescription",      "CharacterFBodyDescription",      0x81AF390, 0x81B7038, 0x38,  0xB0  },
    { "Hair",       "CharacterHairDescription",      "CharacterFHairDescription",      0x81B9AD8, 0x81B74F8, 0x40,  0xB8  },
    { "Head",       "CharacterHeadDescription",      "CharacterFHeadDescription",      0x81BA2B8, 0x81B7820, 0x48,  0xC0  },
    { "Beard",      "CharacterBeardDescription",     "CharacterBeardDescription",      0x81AEBA8, 0x81AEBA8, 0x30,  0x30  },
    { "Face Marks", "CharacterMarkDescription",      "CharacterFMarkDescription",      0x81BF010, 0x81B84C0, 0x98,  0x118 },
    { "Bag",        "CharacterBagDescription",       "CharacterBagDescription",        0x81AE6F0, 0x81AE6F0, 0x80,  0xE8  },
    { "Mask",       "CharacterMaskDescription",      "CharacterMaskDescription",       0x81BF338, 0x81BF338, 0x88,  0xF0  },
    { "Keychain",   "CharacterKeychainDescription",  "CharacterKeychainDescription",   0x81BD860, 0x81BD860, 0xA0,  0x120 },
    { "Tattoo",     "TattooDescription",             "TattooDescription",              0x8189860, 0x8189860, 0xA8,  0x128 },
    { "Hair Color", "CharacterHairColorDescription", "CharacterHairColorDescription",  0x81B97B0, 0x81B97B0, 0x50,  0xC8  },
    { "Skin Color", "CharacterSkinColorDescription", "CharacterSkinColorDescription",  0x81C5348, 0x81C5348, 0x78,  0xE0  },
    { "Eye Color",  "CharacterEyeColorDescription",  "CharacterEyeColorDescription",   0x81B6D10, 0x81B6D10, 0x90,  0xF8  },
    { "Makeup",     "CharacterFMakeupDescription",   "CharacterFMakeupDescription",    0x81B7B48, 0x81B7B48, 0x100, 0x100 },
    { "Weapon",     "WeaponSkinDescription",         "WeaponSkinDescription",          0x8221050, 0x8221050, 0,     0     }
};

static uint64_t g_ga_base;

static int sane(uint64_t p) { return p > 0x10000 && p < 0x7FFFFFFFFFFF; }
static uint64_t ru64(uint64_t a) { uint64_t v = 0; rr_read(a, &v, 8); return v; }
static uint32_t ru32(uint64_t a) { uint32_t v = 0; rr_read(a, &v, 4); return v; }

static int cnamed(uint64_t obj, const char* name) {
    if (!sane(obj)) return 0;
    uint64_t klass = ru64(obj);
    if (!sane(klass)) return 0;
    uint64_t nptr = ru64(klass + 0x10);
    if (!sane(nptr)) return 0;
    char buf[64] = {0};
    rr_read(nptr, buf, sizeof(buf) - 1);
    return strcmp(buf, name) == 0;
}

static int managed_id(uint64_t obj, char* out, int max) {
    if (!sane(obj)) return 0;
    out[0] = 0;
    uint64_t str = ru64(obj + 0x10);
    if (!sane(str)) return 0;
    int32_t len = (int32_t)ru32(str + 0x10);
    if (len <= 0 || len > 96) return 0;
    wchar_t wide[97] = {0};
    if (!rr_read(str + 0x14, wide, (size_t)len * 2)) return 0;
    int written = WideCharToMultiByte(CP_UTF8, 0, wide, len, out, max - 1, NULL, NULL);
    if (written <= 0) return 0;
    out[written] = 0;
    return 1;
}

static int enum_matches(uint64_t enumeration, const char* expected) {
    uint64_t list = sane(enumeration) ? ru64(enumeration + 0x10) : 0;
    uint64_t items = sane(list) ? ru64(list + 0x10) : 0;
    int32_t count = sane(list) ? (int32_t)ru32(list + 0x18) : 0;
    int32_t cap = sane(items) ? (int32_t)ru32(items + 0x18) : 0;
    if (count <= 0 || count > 1024 || cap < count || cap > 4096) return 0;
    int probe = count < 16 ? count : 16;
    for (int i = 0; i < probe; i++) {
        uint64_t desc = ru64(items + 0x20 + (uint64_t)i * 8);
        if (cnamed(desc, expected)) return 1;
    }
    return 0;
}

static uint64_t enum_from_typeinfo(uint64_t klass, const char* expected) {
    if (!sane(klass)) return 0;
    uint16_t offsets[] = { 0xB8, 0xB0, 0xC0, 0xA8, 0xC8 };
    for (int o = 0; o < 5; o++) {
        uint64_t statics = ru64(klass + offsets[o]);
        if (!sane(statics)) continue;
        if (enum_matches(statics, expected)) return statics;
        for (uint16_t f = 0; f <= 0x80; f += 8) {
            uint64_t cand = ru64(statics + f);
            if (enum_matches(cand, expected)) return cand;
        }
    }
    return 0;
}

static uint64_t find_char_temporary(void) {
    uint64_t glm = game_find_global_model();
    if (!sane(glm)) return 0;
    uint16_t dlg_offs[] = { 0x1E0, 0x178 };
    for (int d = 0; d < 2; d++) {
        uint64_t dlg = ru64(glm + dlg_offs[d]);
        uint64_t scene = cnamed(dlg, "SkinCenterDialogModel") ? ru64(dlg + 0x30) : 0;
        uint64_t tmp = cnamed(scene, "SkinCenterSceneModel") ? ru64(scene + 0x38) : 0;
        uint64_t ch = cnamed(tmp, "SkinCenterTemporaryModel") ? ru64(tmp + 0x10) : 0;
        if (cnamed(ch, "CharacterTemporaryModel")) return ch;
    }
    return 0;
}

const char* rr_skin_category_label(int cat) {
    if (cat < 0 || cat >= SKIN_CATEGORY_COUNT) return "Unknown";
    return SPECS[cat].label;
}

int rr_skin_detect_female(int* known) {
    if (known) *known = 0;
    uint64_t tmp = find_char_temporary();
    if (!cnamed(tmp, "CharacterTemporaryModel")) return 0;
    uint64_t val = ru64(tmp + 0x28);
    uint64_t sex = sane(val) ? ru64(val + 0x18) : 0;
    if (!cnamed(sex, "CharacterSexDescription")) return 0;
    if (known) *known = 1;
    return ru32(sex + 0x18) == 1 ? 1 : 0;
}

int rr_skin_build_catalog(int category, int female, RR_SkinCatalog* out) {
    if (!out || category < 0 || category >= SKIN_CATEGORY_COUNT) return 0;
    memset(out, 0, sizeof(*out));
    out->category = category;
    out->female = female;

    if (!g_ga_base) {
        uint64_t base = 0; uint32_t sz = 0;
        rr_module("GameAssembly.dll", &base, &sz);
        g_ga_base = base;
    }
    if (!g_ga_base) return 0;

    const SkinSpec* spec = &SPECS[category];
    const char* expected = female ? spec->female_type : spec->male_type;
    uint16_t tmp_off = female ? spec->female_tmp_off : spec->male_tmp_off;
    uint64_t rva = female ? spec->female_rva : spec->male_rva;

    uint64_t enumeration = 0;
    uint64_t tmp = find_char_temporary();

    if (!enumeration && sane(tmp) && tmp_off) {
        uint64_t prim = ru64(tmp + tmp_off);
        enumeration = sane(prim) ? ru64(prim + 0x10) : 0;
    }
    if (!enum_matches(enumeration, expected)) {
        uint64_t klass = ru64(g_ga_base + rva);
        enumeration = enum_from_typeinfo(klass, expected);
    }
    if (!enum_matches(enumeration, expected)) return 0;

    uint64_t list = ru64(enumeration + 0x10);
    uint64_t items = sane(list) ? ru64(list + 0x10) : 0;
    int32_t count = sane(list) ? (int32_t)ru32(list + 0x18) : 0;
    if (!sane(items) || count <= 0 || count > SKIN_LIST_MAX) return 0;

    int n = 0;
    for (int i = 0; i < count && n < SKIN_LIST_MAX; i++) {
        uint64_t desc = ru64(items + 0x20 + (uint64_t)i * 8);
        if (!cnamed(desc, expected)) continue;
        RR_SkinEntry* e = &out->entries[n];
        e->description = desc;
        if (!managed_id(desc, e->id, SKIN_ID_MAX)) continue;
        n++;
    }
    out->count = n;
    return n;
}

static struct {
    uint64_t updater;
    uint64_t orig_model;
    uint64_t orig_version;
    uint64_t mask_vis_model;
    uint8_t mask_vis_orig;
    int redirected;
    int mask_forced;
} g_char_state;

int rr_skin_apply(int category, int female, uint64_t selected) {
    if (category < 0 || category >= SKIN_WEAPON) return 0;
    const SkinSpec* spec = &SPECS[category];
    const char* expected = female ? spec->female_type : spec->male_type;
    if (!cnamed(selected, expected)) return 0;

    uint64_t tmp = find_char_temporary();
    if (!cnamed(tmp, "CharacterTemporaryModel")) return 0;
    uint64_t ver_model = ru64(tmp + 0x20);
    if (!cnamed(ver_model, "CharacterTemporaryVersionModel")) return 0;

    uint16_t val_off = female ? spec->female_tmp_off : spec->male_tmp_off;
    uint64_t value = val_off ? ru64(tmp + val_off) : 0;
    if (!sane(value)) return 0;

    uint64_t updater = g_char_state.updater;
    if (!cnamed(updater, "CharacterCustomizationLoadingModelUpdater")) {
        updater = game_find_view_updater("CharacterCustomizationLoadingModelUpdater");
    }
    if (!cnamed(updater, "CharacterCustomizationLoadingModelUpdater")) return 0;

    if (g_char_state.updater != updater) {
        g_char_state.updater = updater;
        g_char_state.orig_model = ru64(updater + 0x18);
        g_char_state.orig_version = ru64(updater + 0x20);
        g_char_state.redirected = 0;
    }

    int ok = 1;
    if (ru64(updater + 0x18) != tmp)
        ok = rr_write(updater + 0x18, &tmp, 8);
    if (ok && ru64(updater + 0x20) != ver_model)
        ok = rr_write(updater + 0x20, &ver_model, 8);
    g_char_state.redirected = ok;
    if (!ok) return 0;

    if (category == SKIN_HAIR_COLOR) {
        uint16_t m_off[] = { 0x50, 0x58, 0x60, 0x68, 0x70 };
        uint16_t f_off[] = { 0xC8, 0xD0, 0xD8 };
        uint16_t* offs = female ? f_off : m_off;
        int cnt = female ? 3 : 5;
        for (int i = 0; i < cnt; i++) {
            uint64_t prim = ru64(tmp + offs[i]);
            if (!sane(prim) || !rr_write(prim + 0x18, &selected, 8)) return 0;
        }
    } else if (category == SKIN_MASK) {
        uint16_t mask_offs[] = { 0x88, 0xF0 };
        for (int i = 0; i < 2; i++) {
            uint64_t prim = ru64(tmp + mask_offs[i]);
            if (sane(prim) && ru64(prim + 0x18) != selected)
                if (!rr_write(prim + 0x18, &selected, 8)) return 0;
        }
        uint64_t vis = ru64(updater + 0x10);
        if (cnamed(vis, "CharacterCustomizationModel")) {
            if (g_char_state.mask_vis_model != vis) {
                g_char_state.mask_vis_model = vis;
                rr_read(vis + 0x12, &g_char_state.mask_vis_orig, 1);
                g_char_state.mask_forced = 1;
            }
            uint8_t v = 1;
            rr_write(vis + 0x12, &v, 1);
        }
    } else {
        if (!rr_write(value + 0x18, &selected, 8)) return 0;
    }

    int32_t ver = (int32_t)ru32(ver_model + 0x10);
    ver = ver == INT_MAX ? 0 : ver + 1;
    return rr_write(ver_model + 0x10, &ver, 4);
}

void rr_skin_restore(void) {
    if (g_char_state.mask_forced && sane(g_char_state.mask_vis_model))
        rr_write(g_char_state.mask_vis_model + 0x12, &g_char_state.mask_vis_orig, 1);
    if (g_char_state.redirected && cnamed(g_char_state.updater, "CharacterCustomizationLoadingModelUpdater")) {
        rr_write(g_char_state.updater + 0x18, &g_char_state.orig_model, 8);
        rr_write(g_char_state.updater + 0x20, &g_char_state.orig_version, 8);
    }
    memset(&g_char_state, 0, sizeof(g_char_state));
}
