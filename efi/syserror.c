/* syserror.c - the System Error dialog ("Sorry, a system error occurred."), a routine that lives in the
 * loader and stays resident next to the Sad Sun (see include/LoaderServices.h). Included into
 * bootx86_64.c after sadsun.c.
 *
 * The Sad Sun is for failures before the system is up. This is for a fatal fault while it is running -
 * the classic SysError(): a dialog over whatever was on screen, with a Jolly Roger where the bomb used
 * to be, the error's name and ID, and a Restart button. Like the Sad Sun it trusts nothing: raw pixels
 * into the framebuffer, the built-in 8x16 font, raw keyboard-controller polling, no Toolbox, no heap. */
#include "jollyroger.h"

/* The Restart button of the dialog just drawn (set by the two layouts), and the screen's size, for the pointer. */
static int g_seBtnX, g_seBtnY, g_seBtnW, g_seBtnH;
static int g_seDlgX, g_seDlgY, g_seDlgW, g_seDlgH;

/* A system error is a modal dialog like any other: with the Appearance Manager's look it has a blank title bar in the
 * accent colour (purple; Platinum's is red) and an outline and shadow to match. The title bar sits above (x0, y0), the
 * origin the layouts position their items from, so a layout does not move. */
#define SE_BAR 18
static void se_frame(const BootCardFB *f, int x0, int y0, int dw, int dh) {
    uint32_t white = fb_pack(255, 255, 255), acc = fb_pack(0x7E, 0x43, 0xFF), light = fb_pack(0xA5, 0x82, 0xFF);
    uint32_t dark = fb_pack(0x4B, 0x22, 0xB8), edge = fb_pack(0x5B, 0x2D, 0xCC);
    int top = y0 - SE_BAR, h = dh + SE_BAR;
    bc_rect(f, x0, top, dw, h, dark);                                       /* outline */
    bc_rect(f, x0 + 1, top + 1, dw - 3, h - 2, white);                      /* the face; the right 2 px stay as the shadow edge */
    bc_rect(f, x0 + dw - 3, top + 1, 2, h - 2, edge);
    bc_rect(f, x0 + 1, top + h - 3, dw - 3, 2, edge);
    bc_rect(f, x0 + 1, top + 1, dw - 2, SE_BAR - 2, acc);                   /* the blank title bar */
    bc_rect(f, x0 + 1, top + 1, dw - 2, 1, light);
    bc_rect(f, x0, top + SE_BAR - 1, dw, 1, dark);                          /* its separator */
    g_seDlgX = x0; g_seDlgY = top; g_seDlgW = dw; g_seDlgH = h;
}

/* Arrow pointer, 12 x 19: '#' black, '.' white. */
static const char *const kSeArrow[19] = {
    "#...........", "##..........", "#.#.........", "#..#........", "#...#.......", "#....#......", "#.....#.....", "#......#....",
    "#.......#...", "#........#..", "#.........#.", "#......#####", "#...#..#....", "#..##..#....", "#.#..#..#...", "##...#..#...",
    "#.....#..#..", "......#..#..", ".......##...",
};
static uint32_t g_seUnder[19][12];
static int g_seCurX = -1, g_seCurY, g_seScrW, g_seScrH;
static uint32_t *se_px(int x, int y) { return (uint32_t *)((uint8_t *)g_fb.addr + (uint64_t)y * g_fb.pitch) + x; }
static void se_cursor_hide(void) {
    if (g_seCurX < 0) return;
    for (int r = 0; r < 19; r++) for (int c = 0; c < 12; c++) if (g_seCurX + c < g_seScrW && g_seCurY + r < g_seScrH) *se_px(g_seCurX + c, g_seCurY + r) = g_seUnder[r][c];
    g_seCurX = -1;
}
static void se_cursor_show(int x, int y) {
    uint32_t black = fb_pack(0, 0, 0), white = fb_pack(255, 255, 255);
    for (int r = 0; r < 19; r++) for (int c = 0; c < 12; c++) {
        if (x + c >= g_seScrW || y + r >= g_seScrH) continue;
        g_seUnder[r][c] = *se_px(x + c, y + r);
        char ch = kSeArrow[r][c];
        if (ch == '#') *se_px(x + c, y + r) = black; else if (ch == '.') *se_px(x + c, y + r) = white;
    }
    g_seCurX = x; g_seCurY = y;
}

static int se_kbc_wait_write(void) { for (int i = 0; i < 100000; i++) { if (!(inb(0x64) & 2)) return 1; } return 0; }
static void se_mouse_cmd(uint8_t cmd) {                                      /* to the mouse, then its ACK */
    if (!se_kbc_wait_write()) return;
    outb(0x64, 0xD4);
    if (!se_kbc_wait_write()) return;
    outb(0x60, cmd);
    for (int i = 0; i < 100000; i++) { if (inb(0x64) & 1) { (void)inb(0x60); break; } }
}

/* Wait for Return, Enter or Space - or a click of the mouse on the Restart button - then restart through the keyboard
 * controller. The pointer is drawn and followed here: the kernel is stopped, nothing else will move it. */
static void se_wait_and_restart(void) {
    int bytes = 0, mouseDown = 1; uint8_t pkt[3];
    g_seScrW = (int)g_fb.w; g_seScrH = (int)g_fb.h;
    while (inb(0x64) & 1) (void)inb(0x60);                 /* drop whatever was in flight */
    se_mouse_cmd(0xF6);                                    /* defaults: plain 3-byte packets (the kernel had the wheel on, which makes 4) */
    se_mouse_cmd(0xF4);                                    /* and streaming on */
    int mx = g_seBtnX + g_seBtnW / 2, my = g_seBtnY - 40;  /* starts above the button: the real pointer's place is not known here */
    if (g_fb.ok) se_cursor_show(mx, my);
    for (;;) {
        uint8_t st = inb(0x64);
        if (!(st & 1)) { __asm__ volatile("pause"); continue; }
        uint8_t b = inb(0x60);
        if (st & 0x20) {                                   /* a mouse byte: collect a 3-byte packet */
            if (bytes == 0 && !(b & 8)) continue;          /* out of sync: bit 3 of byte 0 is always set */
            pkt[bytes++] = b;
            if (bytes == 3) {
                bytes = 0;
                int dx = (int8_t)pkt[1], dy = -(int)(int8_t)pkt[2];
                if (pkt[0] & 0xC0) { dx = 0; dy = 0; }     /* overflow */
                mx += dx; my += dy;
                if (mx < 0) mx = 0;
                if (my < 0) my = 0;
                if (mx >= g_seScrW) mx = g_seScrW - 1;
                if (my >= g_seScrH) my = g_seScrH - 1;
                if (g_fb.ok) { se_cursor_hide(); se_cursor_show(mx, my); }
                int down = pkt[0] & 1;
                if (down && !mouseDown && mx >= g_seBtnX && mx < g_seBtnX + g_seBtnW && my >= g_seBtnY && my < g_seBtnY + g_seBtnH) break;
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

/* A name may carry up to three more lines after its first, split with '\n' (the kernel's System Error with a message of its own): they
 * stand where the dialog otherwise suggests turning off extensions. */
typedef struct { char first[48]; char more[3][48]; int n; } SeText;
static void se_text_split(const char *name, SeText *t) {
    t->n = 0; t->first[0] = 0; int c = 0; char *dst = t->first;
    for (const char *s = name ? name : ""; *s; s++) {
        if (*s == '\n') { if (t->n >= 3) break; dst = t->more[t->n++]; dst[0] = 0; c = 0; continue; }
        if (c < 47) { dst[c++] = *s; dst[c] = 0; }
    }
}

static void se_draw_builtin(uint32_t id, const char *name, const char *idline) {
    (void)id;
    SeText t; se_text_split(name, &t);
    if (g_fb.ok) {
        BootCardFB f = { (uint8_t *)g_fb.addr, g_fb.pitch, g_fb.w, g_fb.h, fb_pack, 0, 0 };
        uint32_t black = fb_pack(0, 0, 0), white = fb_pack(255, 255, 255);
        const int dw = 480, dh = 184;
        int x0 = ((int)g_fb.w - dw) / 2, y0 = ((int)g_fb.h - dh) / 3;
        if (x0 < 0) x0 = 0;
        if (y0 < 0) y0 = 0;
        y0 += SE_BAR;
        se_frame(&f, x0, y0, dw, dh);
        se_icon(&f, x0 + 22, y0 + 22, black);
        int tx = x0 + 106;
        se_bold(&f, tx, y0 + 22, "Sorry, a system error occurred.", black);
        bc_text(&f, tx, y0 + 46, t.first, black);
        bc_text(&f, tx, y0 + 64, idline, black);
        if (t.n) {
            for (int i = 0; i < t.n; i++) bc_text(&f, tx, y0 + 80 + 16 * i, t.more[i], black);
        } else {
            bc_text(&f, tx, y0 + 90, "To temporarily turn off extensions,", black);
            bc_text(&f, tx, y0 + 106, "restart and hold down the shift key.", black);
        }
        /* the Restart button, the default: ringed */
        int bx = x0 + dw - 124, by = y0 + dh - 50;
        bc_rect(&f, bx - 4, by - 4, 100, 36, black); bc_rect(&f, bx - 2, by - 2, 96, 32, white);
        bc_rect(&f, bx, by, 92, 28, black); bc_rect(&f, bx + 1, by + 1, 90, 26, white);
        bc_text(&f, bx + (92 - 8 * 7) / 2, by + 6, "Restart", black);
        g_seBtnX = bx; g_seBtnY = by; g_seBtnW = 92; g_seBtnH = 28;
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
static int se_draw_dsat(uint32_t id, const char *name, const uint8_t *d, uint32_t n, const char *idline) {
    SeText t; se_text_split(name, &t);
    DsatEntry e[DSAT_MAX]; int count = dsat_parse(d, n, e);
    if (!count || !g_fb.ok) return 0;
    const DsatEntry *frame = dsat_find(e, count, 0);
    if (!frame || frame->type != 1) return 0;
    /* which entries show for this code: its map entry, else the one for "any other" (errorID 0) */
    const DsatEntry *map = 0, *any = 0;
    for (int i = 0; i < count; i++) if (e[i].type == 5) { int eid = se_be16(e[i].p); if (eid == (int)id) map = &e[i]; if (eid == 0) any = &e[i]; }
    if (!map) map = any;
    if (!map) return 0;
    BootCardFB f = { (uint8_t *)g_fb.addr, g_fb.pitch, g_fb.w, g_fb.h, fb_pack, 0, 0 };
    uint32_t black = fb_pack(0, 0, 0), white = fb_pack(255, 255, 255);
    int dw = se_be16(frame->p + 6) - se_be16(frame->p + 2), dh = se_be16(frame->p + 4) - se_be16(frame->p);
    int x0 = ((int)g_fb.w - dw) / 2, y0 = ((int)g_fb.h - dh) / 3;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    y0 += SE_BAR;
    se_frame(&f, x0, y0, dw, dh);
    int textID = se_be16(map->p + 2), iconID = se_be16(map->p + 4), buttonID = se_be16(map->p + 6);
    for (int i = 0; i < count; i++) {
        const uint8_t *p = e[i].p;
        if (e[i].type == 2 && e[i].id == iconID) {                                  /* the icon */
            int top = se_be16(p), left = se_be16(p + 2), w = se_be16(p + 6) - left, h = se_be16(p + 4) - top;
            const uint8_t *bits = p + 8; int rb = (w + 7) / 8;
            for (int r = 0; r < h; r++) for (int c = 0; c < w; c++)
                if (bits[r * rb + c / 8] & (0x80 >> (c & 7))) bc_rect(&f, x0 + left + c, y0 + top + r, 1, 1, black);
        } else if ((e[i].type == 3 || e[i].type == 6) && ((e[i].id >= 10 && e[i].id <= 19 && !(t.n && (e[i].id == 11 || e[i].id == 12))) || e[i].id == textID)) {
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
            g_seBtnX = bx; g_seBtnY = by; g_seBtnW = bw; g_seBtnH = bh;
        }
    }
    for (int i = 0; i < t.n; i++) bc_text(&f, x0 + 106, y0 + 80 + 16 * i, t.more[i], black);   /* the message of a failure the system reports itself */
    return 1;
}

/* The System Error dialog. dsat/dsatSize: DSAT 2 from the System file (the kernel keeps a copy for
 * exactly this); without it, or if it cannot be read, the built-in layout is used. */
__attribute__((ms_abi, noreturn)) static void system_error(uint32_t id, const char *name, const uint8_t *dsat, uint32_t dsatSize) {
    __asm__ volatile("cli");
    char idline[16] = "ID = 00";
    idline[5] = (char)('0' + (id / 10) % 10); idline[6] = (char)('0' + id % 10);
    say("\nSYSTEM ERROR: "); say(name ? name : "?"); say(" ("); say(idline); say(")\n");
    if (!se_draw_dsat(id, name, dsat, dsatSize, idline)) se_draw_builtin(id, name, idline);
    se_wait_and_restart();
    for (;;) __asm__ volatile("hlt");
}
