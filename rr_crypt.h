#ifndef RR_CRYPT_H
#define RR_CRYPT_H

#include <string.h>

static __forceinline void xdec(char* out, const unsigned char* enc, int len, unsigned char key) {
    for (int i = 0; i < len; i++) out[i] = (char)(enc[i] ^ (key + i));
    out[len] = 0;
}

static __forceinline void xdecw(wchar_t* out, const unsigned char* enc, int count, unsigned char key) {
    const unsigned short* src = (const unsigned short*)enc;
    for (int i = 0; i < count; i++) out[i] = (wchar_t)(src[i] ^ (key + i));
    out[count] = 0;
}

#define XS_A(name, key, ...) \
    static const unsigned char name##_enc[] = { __VA_ARGS__ }; \
    static __forceinline void name##_dec(char* out) { \
        xdec(out, name##_enc, sizeof(name##_enc), key); \
    }

#define XS_W(name, key, ...) \
    static const unsigned char name##_enc[] = { __VA_ARGS__ }; \
    static __forceinline void name##_dec(wchar_t* out) { \
        xdecw(out, name##_enc, sizeof(name##_enc)/2, key); \
    }

#endif
