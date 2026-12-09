#ifndef RR_AUTOSCAN_H
#define RR_AUTOSCAN_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint32_t rva_world_model;
    uint32_t rva_battle_camera_model;
    uint32_t rva_world_entities_model;
    uint32_t rva_battle_character_model;
    int found;
} RR_SCAN_RESULT;

RR_SCAN_RESULT rr_autoscan(uint64_t ga_base, uint32_t ga_size);

#ifdef __cplusplus
}
#endif

#endif
