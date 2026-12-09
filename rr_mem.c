/* rr_mem.c - RdrSync IOCTL transport and target-module lookup.
 *
 * Adapted to use the RdrSync driver
 * (\\.\RdrSync) with READ_REQUEST/WRITE_REQUEST structs.
 * PEB is obtained via NtQueryInformationProcess from usermode.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winioctl.h>
#include <winternl.h>
#include <tlhelp32.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include "rr_mem.h"
#include "rr_crypt.h"

#define IOCTL_READ_MEMORY  CTL_CODE(FILE_DEVICE_UNKNOWN, 0x800, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define IOCTL_WRITE_MEMORY CTL_CODE(FILE_DEVICE_UNKNOWN, 0x801, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define IOCTL_HANDSHAKE    CTL_CODE(FILE_DEVICE_UNKNOWN, 0x803, METHOD_BUFFERED, FILE_ANY_ACCESS)

#define HANDSHAKE_KEY_SIZE 16
static const unsigned char g_handshake_key[HANDSHAKE_KEY_SIZE] = {
    0xA7, 0x3B, 0xF2, 0x91, 0x0D, 0xE8, 0x54, 0xC6,
    0x7F, 0x1A, 0xB3, 0x48, 0xD5, 0x62, 0x9E, 0x03
};

#define RW_MAX_SIZE 4096

#pragma pack(push, 1)
typedef struct { ULONG ProcessId; ULONG Size; ULONGLONG Address; } READ_REQUEST;
typedef struct { ULONG ProcessId; ULONG Size; ULONGLONG Address; } WRITE_REQUEST;
#pragma pack(pop)

static HANDLE   g_dev    = NULL;
static uint64_t g_peb    = 0;
static __declspec(thread) int g_ok = 0;

uint32_t g_rr_pid = 0;

static volatile long g_calls = 0;
static volatile long g_bytes = 0;

long rr_stat_calls(void) { return g_calls; }
long rr_stat_bytes(void) { return g_bytes; }
void rr_stat_reset(void) { g_calls = 0; g_bytes = 0; }

/* Device. */

static int send_handshake(void) {
    DWORD ret = 0;
    return DeviceIoControl(g_dev, IOCTL_HANDSHAKE,
        (LPVOID)g_handshake_key, HANDSHAKE_KEY_SIZE,
        NULL, 0, &ret, NULL) ? 1 : 0;
}

static int open_device(void) {
    if (g_dev == INVALID_HANDLE_VALUE) g_dev = NULL;
    if (g_dev) return 1;
    char dp[16];
    xdec(dp, (const unsigned char[]){0xF7,0xF0,0x83,0xF2,0xFD,0xD4,0xC3,0xE1,0xCA,0xDA,0xD6}, 11, 0xAB);
    g_dev = CreateFileA(dp, GENERIC_READ | GENERIC_WRITE,
                        FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (g_dev == INVALID_HANDLE_VALUE) { g_dev = NULL; return 0; }
    if (!send_handshake()) {
        CloseHandle(g_dev);
        g_dev = NULL;
        return 0;
    }
    return 1;
}

int rr_drv_open(void) {
    if (rr_drv_ready()) return 1;
    return open_device();
}

void rr_drv_close(void) {
    if (g_dev && g_dev != INVALID_HANDLE_VALUE) CloseHandle(g_dev);
    g_dev = NULL;
    g_peb = 0;
    g_ok = 0;
}

int rr_drv_live(void) { return g_ok; }
int rr_drv_ready(void) { return (g_dev && g_dev != INVALID_HANDLE_VALUE) ? 1 : 0; }

/* Hide - not supported by RdrSync. */
int rr_drv_hide_process(uint32_t pid, int hide) {
    (void)pid; (void)hide;
    return 0;
}

/* Alloc - not supported by RdrSync. */
int rr_drv_alloc_remote(uint32_t pid, size_t size, uint32_t protect, uint64_t* out) {
    (void)pid; (void)size; (void)protect;
    if (out) *out = 0;
    return 0;
}

/* Thread context - not supported by RdrSync. */
long rr_drv_get_context(uint32_t thread_id, RR_THREAD_CTX* out) {
    (void)thread_id;
    if (out) memset(out, 0, sizeof(*out));
    return -1;
}

/* Region query via VirtualQueryEx. */
int rr_query_region(uint64_t addr, RR_REGION* out) {
    MEMORY_BASIC_INFORMATION mbi;
    HANDLE hp;
    if (!out || !g_rr_pid) return 0;
    memset(out, 0, sizeof(*out));
    hp = OpenProcess(PROCESS_QUERY_INFORMATION, FALSE, g_rr_pid);
    if (!hp) hp = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, g_rr_pid);
    if (!hp) return 0;
    SIZE_T r = VirtualQueryEx(hp, (LPCVOID)(uintptr_t)addr, &mbi, sizeof(mbi));
    CloseHandle(hp);
    if (r < sizeof(mbi)) return 0;
    out->base = (uint64_t)(uintptr_t)mbi.BaseAddress;
    out->size = (uint64_t)mbi.RegionSize;
    out->state = mbi.State;
    out->protect = mbi.Protect;
    out->type = mbi.Type;
    return 1;
}

/* Batch - sequential individual reads through rr_read(). */
long g_batch_status = 0, g_batch_info = 0, g_batch_expected = 0;

int rr_read_batch(RR_RD_REQ* items, int n) {
    int ok = 0;
    if (!items || n <= 0 || n > 64) return 0;
    for (int i = 0; i < n; i++) {
        if (rr_read(items[i].addr, items[i].dst, items[i].size))
            ok++;
    }
    return ok > 0 ? ok : -1;
}

/* Read - chunks at RW_MAX_SIZE (4096). */

int rr_read(uint64_t addr, void* out, size_t n) {
    g_ok = 0;
    if (!rr_drv_ready() || !out || n == 0) return 0;
    uint8_t* dst = (uint8_t*)out;
    size_t remaining = n;
    uint64_t src = addr;
    while (remaining > 0) {
        ULONG chunk = (ULONG)(remaining > RW_MAX_SIZE ? RW_MAX_SIZE : remaining);
        READ_REQUEST req;
        req.ProcessId = g_rr_pid;
        req.Size = chunk;
        req.Address = src;
        DWORD bytes_out = 0;
        if (!DeviceIoControl(g_dev, IOCTL_READ_MEMORY,
                &req, sizeof(req), dst, chunk, &bytes_out, NULL) || bytes_out != chunk)
            return 0;
        g_calls++;
        g_bytes += (long)chunk;
        dst += chunk;
        src += chunk;
        remaining -= chunk;
    }
    g_ok = 1;
    return 1;
}

int rr_write(uint64_t addr, const void* in, size_t n) {
    if (!rr_drv_ready() || !in || n == 0) return 0;
    const uint8_t* src = (const uint8_t*)in;
    size_t remaining = n;
    uint64_t dst_addr = addr;
    while (remaining > 0) {
        ULONG chunk = (ULONG)(remaining > RW_MAX_SIZE ? RW_MAX_SIZE : remaining);
        size_t pkt_size = sizeof(WRITE_REQUEST) + chunk;
        uint8_t* pkt = (uint8_t*)malloc(pkt_size);
        if (!pkt) return 0;
        WRITE_REQUEST* req = (WRITE_REQUEST*)pkt;
        req->ProcessId = g_rr_pid;
        req->Size = chunk;
        req->Address = dst_addr;
        memcpy(pkt + sizeof(WRITE_REQUEST), src, chunk);
        DWORD bytes_out = 0;
        int ok = DeviceIoControl(g_dev, IOCTL_WRITE_MEMORY,
                    pkt, (DWORD)pkt_size, NULL, 0, &bytes_out, NULL);
        free(pkt);
        if (!ok) return 0;
        g_calls++;
        g_bytes += (long)chunk;
        src += chunk;
        dst_addr += chunk;
        remaining -= chunk;
    }
    return 1;
}

int rr_ok(void) { return g_ok; }

uint64_t rr_u64(uint64_t a) { uint64_t v = 0; g_ok = 0; rr_read(a, &v, 8); return v; }
uint32_t rr_u32(uint64_t a) { uint32_t v = 0; g_ok = 0; rr_read(a, &v, 4); return v; }
int32_t  rr_i32(uint64_t a) { int32_t  v = 0; g_ok = 0; rr_read(a, &v, 4); return v; }
float    rr_f32(uint64_t a) { float    v = 0; g_ok = 0; rr_read(a, &v, 4); return v; }

/* Process. */

typedef struct _RR_PE32 { DWORD dwSize, cntUsage, th32ProcessID; ULONG_PTR th32DefaultHeapID;
    DWORD th32ModuleID, cntThreads, th32ParentProcessID; LONG pcPriClassBase; DWORD dwFlags;
    CHAR szExeFile[MAX_PATH]; } RR_PE32;

int rr_process_visible(uint32_t pid) {
    if (!pid) return 0;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return -1;
    RR_PE32 e;
    e.dwSize = sizeof(e);
    typedef BOOL (WINAPI* F)(HANDLE, RR_PE32*);
    F first = (F)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "Process32First");
    F next  = (F)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "Process32Next");
    int found = 0;
    if (first && first(snap, &e)) {
        do {
            if (e.th32ProcessID == pid) { found = 1; break; }
        } while (next && next(snap, &e));
    }
    CloseHandle(snap);
    return found;
}

int rr_attach(const char* exe_name) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;
    RR_PE32 e;
    e.dwSize = sizeof(e);
    typedef BOOL (WINAPI* F)(HANDLE, RR_PE32*);
    F first = (F)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "Process32First");
    F next  = (F)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "Process32Next");
    int found = 0;
    if (first && first(snap, &e)) {
        do {
            if (!_stricmp(e.szExeFile, exe_name)) { g_rr_pid = e.th32ProcessID; found = 1; break; }
        } while (next && next(snap, &e));
    }
    CloseHandle(snap);
    g_peb = 0;
    return found;
}

/* PEB via NtQueryInformationProcess. */

uint64_t rr_peb(void) {
    if (g_peb) return g_peb;
    if (!g_rr_pid) return 0;

    typedef NTSTATUS (WINAPI* fNtQIP)(HANDLE, ULONG, PVOID, ULONG, PULONG);
    char qi[32];
    xdec(qi, (const unsigned char[]){0x10,0x2B,0x31,0x14,0x07,0x11,0x1D,0x2C,0x08,0x01,0x07,0x1B,0x07,0x0A,0x18,0x04,0x01,0x01,0x20,0x03,0x1D,0x10,0x11,0x06,0x05}, 25, 0x5E);
    fNtQIP pNtQIP = (fNtQIP)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), qi);
    if (!pNtQIP) return 0;

    HANDLE hp = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, g_rr_pid);
    if (!hp) hp = OpenProcess(PROCESS_QUERY_INFORMATION, FALSE, g_rr_pid);
    if (!hp) return 0;

    PROCESS_BASIC_INFORMATION pbi;
    memset(&pbi, 0, sizeof(pbi));
    ULONG ret_len = 0;
    NTSTATUS st = pNtQIP(hp, 0 /*ProcessBasicInformation*/, &pbi, sizeof(pbi), &ret_len);
    CloseHandle(hp);

    if (st >= 0 && pbi.PebBaseAddress)
        g_peb = (uint64_t)(uintptr_t)pbi.PebBaseAddress;
    return g_peb;
}

/* Image base from PEB+0x10. */
uint64_t rr_image_base(void) {
    uint64_t peb = rr_peb();
    if (!peb) return 0;
    return rr_u64(peb + 0x10);
}

/* Module lookup through the target PEB. Same LDR walk as original. */
#define PL(v) ((v) >= 0x10000ULL && (v) < 0x00007FFFFFFFFFFFULL)

int rr_module(const char* name, uint64_t* base, uint32_t* size) {
    *base = 0;
    if (size) *size = 0;
    uint64_t peb = rr_peb();
    if (!peb) return 0;

    uint64_t ldr = rr_u64(peb + 0x18);
    if (!PL(ldr)) return 0;
    uint64_t head = ldr + 0x10;
    uint64_t cur  = rr_u64(head);
    if (!PL(cur)) return 0;

    wchar_t want[64];
    MultiByteToWideChar(CP_ACP, 0, name, -1, want, 64);

    for (int i = 0; i < 512; i++) {
        if (cur == head || !PL(cur)) break;
        USHORT blen = (USHORT)rr_u32(cur + 0x58);
        uint64_t bbuf = rr_u64(cur + 0x60);
        if (blen > 0 && blen < 512 && PL(bbuf)) {
            wchar_t got[256];
            size_t chars = blen / 2;
            if (chars > 255) chars = 255;
            if (rr_read(bbuf, got, chars * 2)) {
                got[chars] = 0;
                if (_wcsicmp(got, want) == 0) {
                    *base = rr_u64(cur + 0x30);
                    if (size) *size = rr_u32(cur + 0x40);
                    return PL(*base) ? 1 : 0;
                }
            }
        }
        cur = rr_u64(cur);
    }
    return 0;
}

int rr_modules(char* names, uint64_t* bases, uint32_t* sizes, int max) {
    if (!names || !bases || max <= 0) return 0;
    uint64_t peb = rr_peb();
    if (!peb) return 0;
    uint64_t ldr = rr_u64(peb + 0x18);
    if (!PL(ldr)) return 0;
    uint64_t head = ldr + 0x10;
    uint64_t cur = rr_u64(head);
    if (!PL(cur)) return 0;

    int n = 0;
    for (int i = 0; i < 512 && n < max; i++) {
        if (cur == head || !PL(cur)) break;
        USHORT blen = (USHORT)rr_u32(cur + 0x58);
        uint64_t bbuf = rr_u64(cur + 0x60);
        char* slot = names + (size_t)n * 64;
        slot[0] = 0;
        if (blen > 0 && blen < 512 && PL(bbuf)) {
            wchar_t got[256];
            size_t chars = blen / 2;
            if (chars > 255) chars = 255;
            if (rr_read(bbuf, got, chars * 2)) {
                got[chars] = 0;
                WideCharToMultiByte(CP_ACP, 0, got, -1, slot, 64, NULL, NULL);
            }
        }
        bases[n] = rr_u64(cur + 0x30);
        if (sizes) sizes[n] = rr_u32(cur + 0x40);
        if (slot[0]) n++;
        cur = rr_u64(cur);
    }
    return n;
}

/* Pattern scan. */

int rr_scan(uint64_t start, uint64_t size, const uint8_t* pat, const char* mask,
            uint64_t* hits, int max_hits) {
    if (!size || !pat || !mask) return 0;
    size_t plen = strlen(mask);
    if (!plen || plen > 128 || size < plen) return 0;

    enum { CHUNK = 4096 };
    static uint8_t buf[CHUNK + 128];
    int found = 0;

    for (uint64_t off = 0; off + plen <= size; off += CHUNK) {
        size_t want = (size_t)((size - off) < CHUNK ? (size - off) : CHUNK);
        size_t read_n = want + plen - 1;
        if (read_n > sizeof(buf)) read_n = sizeof(buf);
        if (!rr_read(start + off, buf, read_n)) continue;

        for (size_t i = 0; i + plen <= read_n; i++) {
            size_t k = 0;
            for (; k < plen; k++) {
                if (mask[k] == 'x' && buf[i + k] != pat[k]) break;
            }
            if (k == plen) {
                if (found < max_hits) hits[found] = start + off + i;
                found++;
                if (found >= max_hits) return found;
            }
        }
    }
    return found;
}
