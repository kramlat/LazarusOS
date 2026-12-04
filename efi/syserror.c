/* syserror.c - the System Error dialog ("Sorry, a system error occurred."), a routine that lives in the
 * loader and stays resident next to the Sad Sun (see include/LoaderServices.h). Included into
 * bootx86_64.c after sadsun.c.
 *
 * The Sad Sun is for failures before the system is up. This is for a fatal fault while it is running -
 * the classic SysError(): a dialog over whatever was on screen, with a Jolly Roger where the bomb used
 * to be, the error's name and ID, and a Restart button. Like the Sad Sun it trusts nothing: raw pixels
 * into the framebuffer, the built-in 8x16 font, raw keyboard-controller polling, no Toolbox, no heap. */
#include "jollyroger.h"

/* Wait for Return, Enter or Space - or a click of the mouse button after the button was seen up - then
 * restart through the keyboard controller. */
static void se_wait_and_restart(void) {
    int mouseDown = 1, bytes = 0; uint8_t pkt[3];
    for (;;) {
        uint8_t st = inb(0x64);
        if (!(st & 1)) { __asm__ volatile("pause"); continue; }
        uint8_t b = inb(0x60);
        if (st & 0x20) {                                   /* a mouse byte: collect a 3-byte packet */
            if (bytes == 0 && !(b & 8)) continue;          /* out of sync: bit 3 of byte 0 is always set */
            pkt[bytes++] = b;
            if (bytes == 3) {
                bytes = 0;
                int down = pkt[0] & 1;
                if (down && !mouseDown) break;             /* a fresh click */
                mouseDown = down;
            }
        } else if (b == 0x1C || b == 0x39) {               /* Return / Space (make codes) */
            break;
        }
    }
    for (int i = 0; i < 100000; i++) { if (!(inb(0x64) & 2)) break; }
    outb(0x64, 0xFE);                                      /* pulse the CPU reset line */
    for (;;) __asm__ volatile("hlt");
}

static void se_icon(const BootCardFB *f, int x, int y, uint32_t ink) {
    for (int r = 0; r < 64; r++)
        for (int c = 0; c < 64; c++) {
            uint32_t bit = c < 32 ? (kJollyRoger[r][0] >> (31 - c)) & 1 : (kJollyRoger[r][1] >> (63 - c)) & 1;
            if (bit && x + c < (int)f->w && y + r < (int)f->h) ((uint32_t *)(f->fb + (uint64_t)(y + r) * f->pitch))[x + c] = ink;
        }
}

static void se_bold(const BootCardFB *f, int x, int y, const char *s, uint32_t ink) { bc_text(f, x, y, s, ink); bc_text(f, x + 1, y, s, ink); }

static void se_draw_builtin(uint32_t id, const char *name, const char *idline) {
    (void)id;
    if (g_fb.ok) {
        BootCardFB f = { (uint8_t *)g_fb.addr, g_fb.pitch, g_fb.w, g_fb.h, fb_pack };
        uint32_t black = fb_pack(0, 0, 0), white = fb_pack(255, 255, 255);
        const int dw = 480, dh = 184;
        int x0 = ((int)g_fb.w - dw) / 2, y0 = ((int)g_fb.h - dh) / 3;
        if (x0 < 0) x0 = 0;
        if (y0 < 0) y0 = 0;
        bc_rect(&f, x0 + 5, y0 + 5, dw, dh, black);                         /* shadow */
        bc_rect(&f, x0, y0, dw, dh, black);                                  /* classic double frame: black, white, black */
        bc_rect(&f, x0 + 2, y0 + 2, dw - 4, dh - 4, white);
        bc_rect(&f, x0 + 5, y0 + 5, dw - 10, dh - 10, black);
        bc_rect(&f, x0 + 6, y0 + 6, dw - 12, dh - 12, white);
        se_icon(&f, x0 + 22, y0 + 22, black);
        int tx = x0 + 106;
        se_bold(&f, tx, y0 + 22, "Sorry, a system error occurred.", black);
        bc_text(&f, tx, y0 + 46, name ? name : "", black);
        bc_text(&f, tx, y0 + 64, idline, black);
        bc_text(&f, tx, y0 + 90, "To temporarily turn off extensions,", black);
        bc_text(&f, tx, y0 + 106, "restart and hold down the shift key.", black);
        /* the Restart button, the default: ringed */
        int bx = x0 + dw - 124, by = y0 + dh - 50;
        bc_rect(&f, bx - 4, by - 4, 100, 36, black); bc_rect(&f, bx - 2, by - 2, 96, 32, white);
        bc_rect(&f, bx, by, 92, 28, black); bc_rect(&f, bx + 1, by + 1, 90, 26, white);
        bc_text(&f, bx + (92 - 8 * 7) / 2, by + 6, "Restart", black);
    }
}

/* ---- DSAT: the Default System Alert Table (see scripts/mkdsat.pl) ---- */
typedef struct { int16_t id, type; const uint8_t *p; } DsatEntry;
static int se_be16(const uint8_t *p) { return (int16_t)(p[0] << 8 | p[1]); }
#define DSAT_MAX 160

/* Splits the table into entries. Returns the count, or 0 if it is not a table this reader understands. */
static int dsat_parse(const uint8_t *d, uint32_t n, DsatEntry *e) {
    if (!d || n < 2) return 0;
    int count = se_be16(d); uint32_t off = 2;
    if (count < 1 || count > DSAT_MAX) return 0;
    for (int i = 0; i < count; i++) {
        if (off + 4 > n) return 0;
        e[i].id = (int16_t)se_be16(d + off); e[i].type = (int16_t)se_be16(d + off + 2); e[i].p = d + off + 4;
        uint32_t len = 0; const uint8_t *p = e[i].p;
        switch (e[i].type) {
            case 1: len = 8; break;                                                        /* frame */
            case 2: { if (off + 12 > n) return 0; int w = se_be16(p + 6) - se_be16(p + 2), h = se_be16(p + 4) - se_be16(p);
                      len = 8 + (uint32_t)((w + 7) / 8) * (uint32_t)h; break; }            /* icon */
            case 3: case 6: { if (off + 9 > n) return 0; len = 4 + ((1u + p[4] + 1u) & ~1u); break; }   /* text */
            case 4: { if (off + 15 > n) return 0; len = 10 + ((1u + p[10] + 1u) & ~1u); break; }       /* button */
            case 5: len = 8; break;                                                        /* error map */
            default: return 0;
        }
        if (off + 4 + len > n) return 0;
        off += 4 + len;
    }
    return count;
}
static const DsatEntry *dsat_find(const DsatEntry *e, int n, int id) { for (int i = 0; i < n; i++) if (e[i].id == id) return &e[i]; return 0; }

/* Draws the alert for error `id` from the table. Returns 0 if the table has nothing for it. */
static int se_draw_dsat(uint32_t id, const uint8_t *d, uint32_t n, const char *idline) {
    DsatEntry e[DSAT_MAX]; int count = dsat_parse(d, n, e);
    if (!count || !g_fb.ok) return 0;
    const DsatEntry *frame = dsat_find(e, count, 0);
    if (!frame || frame->type != 1) return 0;
    /* which entries show for this code: its map entry, else the one for "any other" (errorID 0) */
    const DsatEntry *map = 0, *any = 0;
    for (int i = 0; i < count; i++) if (e[i].type == 5) { int eid = se_be16(e[i].p); if (eid == (int)id) map = &e[i]; if (eid == 0) any = &e[i]; }
    if (!map) map = any;
    if (!map) return 0;
    BootCardFB f = { (uint8_t *)g_fb.addr, g_fb.pitch, g_fb.w, g_fb.h, fb_pack };
    uint32_t black = fb_pack(0, 0, 0), white = fb_pack(255, 255, 255);
    int dw = se_be16(frame->p + 6) - se_be16(frame->p + 2), dh = se_be16(frame->p + 4) - se_be16(frame->p);
    int x0 = ((int)g_fb.w - dw) / 2, y0 = ((int)g_fb.h - dh) / 3;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    bc_rect(&f, x0 + 5, y0 + 5, dw, dh, black);                                   /* shadow */
    bc_rect(&f, x0, y0, dw, dh, black);                                            /* double frame */
    bc_rect(&f, x0 + 2, y0 + 2, dw - 4, dh - 4, white);
    bc_rect(&f, x0 + 5, y0 + 5, dw - 10, dh - 10, black);
    bc_rect(&f, x0 + 6, y0 + 6, dw - 12, dh - 12, white);
    int textID = se_be16(map->p + 2), iconID = se_be16(map->p + 4), buttonID = se_be16(map->p + 6);
    for (int i = 0; i < count; i++) {
        const uint8_t *p = e[i].p;
        if (e[i].type == 2 && e[i].id == iconID) {                                  /* the icon */
            int top = se_be16(p), left = se_be16(p + 2), w = se_be16(p + 6) - left, h = se_be16(p + 4) - top;
            const uint8_t *bits = p + 8; int rb = (w + 7) / 8;
            for (int r = 0; r < h; r++) for (int c = 0; c < w; c++)
                if (bits[r * rb + c / 8] & (0x80 >> (c & 7))) bc_rect(&f, x0 + left + c, y0 + top + r, 1, 1, black);
        } else if ((e[i].type == 3 || e[i].type == 6) && ((e[i].id >= 10 && e[i].id <= 19) || e[i].id == textID)) {
            int v = se_be16(p), h = se_be16(p + 2); char s[96]; int len = p[4]; if (len > 90) len = 90;
            for (int k = 0; k < len; k++) s[k] = (char)p[5 + k];
            s[len] = 0;
            if (e[i].id == 15) {                                                    /* "ID = 00": the number goes here */
                for (int k = 0; k + 1 < len; k++) if (s[k] == '0' && s[k + 1] == '0') { s[k] = idline[5]; s[k + 1] = idline[6]; break; }
            }
            bc_text(&f, x0 + h, y0 + v - 12, s, black);
            if (e[i].type == 6) bc_text(&f, x0 + h + 1, y0 + v - 12, s, black);
        } else if (e[i].type == 4 && e[i].id == buttonID) {                          /* the button: the default, ringed */
            int top = se_be16(p + 2), left = se_be16(p + 4), bottom = se_be16(p + 6), right = se_be16(p + 8);
            int bx = x0 + left, by = y0 + top, bw = right - left, bh = bottom - top;
            bc_rect(&f, bx - 4, by - 4, bw + 8, bh + 8, black); bc_rect(&f, bx - 2, by - 2, bw + 4, bh + 4, white);
            bc_rect(&f, bx, by, bw, bh, black); bc_rect(&f, bx + 1, by + 1, bw - 2, bh - 2, white);
            char s[40]; int len = p[10]; if (len > 38) len = 38;
            for (int k = 0; k < len; k++) s[k] = (char)p[11 + k];
            s[len] = 0;
            bc_text(&f, bx + (bw - 8 * len) / 2, by + (bh - 16) / 2, s, black);
        }
    }
    return 1;
}

/* The System Error dialog. dsat/dsatSize: DSAT 2 from the System file (the kernel keeps a copy for
 * exactly this); without it, or if it cannot be read, the built-in layout is used. */
__attribute__((ms_abi, noreturn)) static void system_error(uint32_t id, const char *name, const uint8_t *dsat, uint32_t dsatSize) {
    __asm__ volatile("cli");
    char idline[16] = "ID = 00";
    idline[5] = (char)('0' + (id / 10) % 10); idline[6] = (char)('0' + id % 10);
    say("\nSYSTEM ERROR: "); say(name ? name : "?"); say(" ("); say(idline); say(")\n");
    if (!se_draw_dsat(id, dsat, dsatSize, idline)) se_draw_builtin(id, name, idline);
    se_wait_and_restart();
    for (;;) __asm__ volatile("hlt");
}
