#ifndef RR_SKINS_H
#define RR_SKINS_H

#ifdef __cplusplus
extern "C" {
#endif

#define SKIN_OUTFIT      0
#define SKIN_HAIR        1
#define SKIN_HEAD        2
#define SKIN_BEARD       3
#define SKIN_MARKS       4
#define SKIN_BAG         5
#define SKIN_MASK        6
#define SKIN_KEYCHAIN    7
#define SKIN_TATTOO      8
#define SKIN_HAIR_COLOR  9
#define SKIN_SKIN_COLOR  10
#define SKIN_EYE_COLOR   11
#define SKIN_MAKEUP      12
#define SKIN_WEAPON      13
#define SKIN_CATEGORY_COUNT 14

#define SKIN_ID_MAX 96
#define SKIN_LIST_MAX 512

typedef struct {
    uint64_t description;
    char id[SKIN_ID_MAX];
} RR_SkinEntry;

typedef struct {
    RR_SkinEntry entries[SKIN_LIST_MAX];
    int count;
    int category;
    int female;
} RR_SkinCatalog;

int rr_skin_build_catalog(int category, int female, RR_SkinCatalog* out);
int rr_skin_apply(int category, int female, uint64_t selected);
void rr_skin_restore(void);
int rr_skin_detect_female(int* known);
const char* rr_skin_category_label(int category);

#ifdef __cplusplus
}
#endif

#endif
