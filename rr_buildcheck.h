#ifndef RR_BUILDCHECK_H
#define RR_BUILDCHECK_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint32_t timestamp;
    uint32_t size_of_image;
    int      valid;
} RR_BUILD_INFO;

RR_BUILD_INFO rr_read_build(uint64_t ga_base);
int rr_verify_build(uint64_t ga_base);

#ifdef __cplusplus
}
#endif

#endif
