// Self-contained synthetic fault-injecting child backend for coordination/neon/desktop-stress/.
// Speaks the Phase 9 length-prefixed pipe protocol and injects controlled slow/broken behaviors
// selected via NEON_FAULT_MODE. Never touches any user files or windows.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int read_exact(HANDLE h, uint8_t *buf, uint32_t len) {
    uint32_t off = 0;
    while (off < len) {
        DWORD got = 0;
        if (!ReadFile(h, buf + off, len - off, &got, NULL) || got == 0) return 0;
        off += got;
    }
    return 1;
}

static int write_exact(HANDLE h, const uint8_t *buf, uint32_t len) {
    uint32_t off = 0;
    while (off < len) {
        DWORD wrote = 0;
        if (!WriteFile(h, buf + off, len - off, &wrote, NULL) || wrote == 0) return 0;
        off += wrote;
    }
    return 1;
}

static void send_reply(HANDLE out, uint64_t mode, uint64_t n, uint64_t err, const uint8_t *payload, uint32_t plen) {
    uint64_t hdr[11];
    memset(hdr, 0, sizeof(hdr));
    hdr[0] = mode;
    hdr[1] = n;
    hdr[3] = plen;
    hdr[9] = err;
    write_exact(out, (const uint8_t *)hdr, 88);
    if (plen > 0 && payload) {
        write_exact(out, payload, plen);
    }
}

static uint32_t build_synth_page(uint8_t *dst, uint32_t cap, uint32_t skip, uint32_t take, uint32_t total) {
    uint32_t off = 0;
    uint32_t end = skip + take;
    if (end > total) end = total;
    for (uint32_t i = skip; i < end; ++i) {
        char name[64];
        int nlen = _snprintf_s(name, sizeof(name), _TRUNCATE, "synth_item_%04u.txt", i);
        if (nlen <= 0) break;
        if (off + 24u + (uint32_t)nlen > cap) break;
        uint32_t un = (uint32_t)nlen;
        uint64_t sz = (uint64_t)(i * 10u);
        uint64_t ts = 133000000000000000ULL + i;
        uint32_t attr = 32u;
        memcpy(dst + off + 0, &un, 4);
        memcpy(dst + off + 4, &sz, 8);
        memcpy(dst + off + 12, &ts, 8);
        memcpy(dst + off + 20, &attr, 4);
        memcpy(dst + off + 24, name, un);
        off += 24u + un;
    }
    return off;
}

int main(void) {
    char mode[64] = "slow_250ms";
    GetEnvironmentVariableA("NEON_FAULT_MODE", mode, (DWORD)sizeof(mode));

    if (strcmp(mode, "crash_immediate") == 0) {
        return 42;
    }

    HANDLE hin = GetStdHandle(STD_INPUT_HANDLE);
    HANDLE hout = GetStdHandle(STD_OUTPUT_HANDLE);
    uint8_t req_buf[8192];
    uint8_t page_buf[65536];

    for (;;) {
        uint32_t body_len = 0;
        if (!read_exact(hin, (uint8_t *)&body_len, 4)) break;
        if (body_len < 9 || body_len > sizeof(req_buf)) break;
        if (!read_exact(hin, req_buf, body_len)) break;

        uint8_t op = req_buf[0];
        uint32_t x = 0, y = 0;
        memcpy(&x, req_buf + 1, 4);
        memcpy(&y, req_buf + 5, 4);

        if (op == 5) {
            // Configure reply: MODE_OK (0)
            if (strcmp(mode, "hang_startup") == 0) {
                Sleep(10000);
                return 0;
            }
            send_reply(hout, 0, 0, 0, NULL, 0);
            continue;
        }

        if (op == 0 || op == 1 || op == 10 || op == 11) {
            if (strcmp(mode, "slow_250ms") == 0) {
                Sleep(250);
                uint32_t plen = build_synth_page(page_buf, sizeof(page_buf), x, y ? y : 64u, 150u);
                send_reply(hout, 1, 150u, 0, page_buf, plen);
            } else if (strcmp(mode, "hang_close") == 0) {
                // Exceed the host deadline so a normal child exit cannot mask a timeout.
                Sleep(30000);
                return 0;
            } else if (strcmp(mode, "truncated_header") == 0) {
                uint8_t partial[30];
                memset(partial, 0xAA, sizeof(partial));
                write_exact(hout, partial, sizeof(partial));
                return 1;
            } else if (strcmp(mode, "oversized_payload") == 0) {
                // Claim 100,000 byte payload (> 65536 PAYLOAD) and stall forever.
                uint64_t hdr[11];
                memset(hdr, 0, sizeof(hdr));
                hdr[0] = 1;
                hdr[1] = 64;
                hdr[3] = 100000;
                write_exact(hout, (const uint8_t *)hdr, 88);
                Sleep(10000);
                return 0;
            } else if (strcmp(mode, "garbage_mode") == 0) {
                // Invalid mode 99 with error=0 -> tests whether folders.c:125 closes broken child!
                send_reply(hout, 99, 10, 0, NULL, 0);
            } else if (strcmp(mode, "bad_rows") == 0) {
                // Valid header claiming 1 row, but row name is "..\\evil" (path traversal -> publish() MUST reject!).
                const char *bad = "..\\evil";
                uint32_t un = (uint32_t)strlen(bad);
                uint64_t sz = 5, ts = 1;
                uint32_t attr = 32;
                memcpy(page_buf + 0, &un, 4);
                memcpy(page_buf + 4, &sz, 8);
                memcpy(page_buf + 12, &ts, 8);
                memcpy(page_buf + 20, &attr, 4);
                memcpy(page_buf + 24, bad, un);
                send_reply(hout, 1, 1, 0, page_buf, 24u + un);
            } else {
                uint32_t plen = build_synth_page(page_buf, sizeof(page_buf), x, y ? y : 64u, 70u);
                send_reply(hout, 1, 70u, 0, page_buf, plen);
            }
        } else {
            send_reply(hout, 0, 0, 0, NULL, 0);
        }
    }
    return 0;
}
