/* hid_report.c - see hid_report.h. A small state machine over the descriptor's short items (HID 1.11, 6.2.2). */
#include "hid_report.h"
#include <string.h>

enum { kStack = 4, kIDs = 8, kUsages = 16 };

typedef struct { uint16_t page; int32_t lmin, lmax; uint32_t size, count; uint8_t id; } globals_t;

static int32_t item_value(const uint8_t* d, uint32_t n, bool sign) {
    uint32_t v = 0;
    for (uint32_t i = 0; i < n && i < 4; i++) v |= (uint32_t)d[i] << (8 * i);
    if (sign && n && n < 4 && (v & (1u << (8 * n - 1)))) v |= ~0u << (8 * n);
    return (int32_t)v;
}

bool HidReport_ParsePointer(const uint8_t* d, uint32_t len, hid_pointer_t* out) {
    memset(out, 0, sizeof *out);
    globals_t g = { 0 }, stack[kStack]; int sp = 0;
    uint8_t ids[kIDs]; uint32_t bitpos[kIDs]; int nid = 1; ids[0] = 0; bitpos[0] = 0;   /* bits used so far, per report ID */
    uint32_t usage[kUsages]; int nusage = 0; uint32_t umin = 0, umax = 0; bool have_range = false;
    int depth = 0, ptr_depth = -1;                     /* ptr_depth: the collection depth of the mouse's application collection */
    bool seen_id = false;

    for (uint32_t i = 0; i < len; ) {
        uint8_t b = d[i];
        if (b == 0xFE) { if (i + 1 >= len) break; i += 3 + d[i + 1]; continue; }          /* a long item: skipped */
        uint32_t n = b & 3; if (n == 3) n = 4;
        if (i + 1 + n > len) break;
        uint8_t type = (uint8_t)((b >> 2) & 3), tag = (uint8_t)(b >> 4);
        const uint8_t* v = d + i + 1;
        i += 1 + n;

        if (type == 1) {                                                                    /* global */
            switch (tag) {
                case 0: g.page = (uint16_t)item_value(v, n, false); break;
                case 1: g.lmin = item_value(v, n, true); break;
                case 2: g.lmax = item_value(v, n, g.lmin < 0); break;
                case 7: g.size = (uint32_t)item_value(v, n, false); break;
                case 8: g.id = (uint8_t)item_value(v, n, false); seen_id = true; break;
                case 9: g.count = (uint32_t)item_value(v, n, false); break;
                case 10: if (sp < kStack) stack[sp++] = g; break;                           /* Push */
                case 11: if (sp > 0) g = stack[--sp]; break;                                /* Pop */
                default: break;
            }
        } else if (type == 2) {                                                             /* local */
            uint32_t val = (uint32_t)item_value(v, n, false);
            if (tag == 0) { if (nusage < kUsages) usage[nusage++] = (n == 4 ? val & 0xFFFF : val); }
            else if (tag == 1) { umin = val; have_range = true; }
            else if (tag == 2) { umax = val; have_range = true; }
        } else if (type == 0) {                                                             /* main */
            uint32_t val = (uint32_t)item_value(v, n, false);
            if (tag == 10) {                                                                /* Collection */
                depth++;
                if (val == 1 && g.page == 1 && nusage && (usage[0] == 2 || usage[0] == 1) && ptr_depth < 0) ptr_depth = depth;   /* Generic Desktop: Mouse or Pointer */
            } else if (tag == 12) {                                                         /* End Collection */
                if (depth == ptr_depth) ptr_depth = -1;
                if (depth > 0) depth--;
            } else if (tag == 8) {                                                          /* Input */
                int k = 0; while (k < nid && ids[k] != g.id) k++;
                if (k == nid && nid < kIDs) { ids[nid] = g.id; bitpos[nid] = 0; nid++; }
                if (k == nid) k = 0;
                bool in_ptr = ptr_depth >= 0 && (!out->valid || out->report_id == g.id || !seen_id);
                bool constant = (val & 1) != 0, variable = (val & 2) != 0, rel = (val & 4) != 0;
                for (uint32_t f = 0; f < g.count; f++) {
                    uint32_t at = bitpos[k] + f * g.size;
                    if (!constant && variable && in_ptr) {
                        uint32_t u;
                        if (have_range) u = umin + f; else u = nusage ? usage[f < (uint32_t)nusage ? f : (uint32_t)nusage - 1] : 0;
                        if (have_range && u > umax) u = umax;
                        hid_field_t fld = { (uint16_t)at, (uint8_t)(g.size > 32 ? 32 : g.size), g.lmin < 0 };
                        if (g.page == 9 && u >= 1 && u <= 8) {                              /* Button */
                            if (!out->buttons) out->buttons_off = (uint16_t)at;
                            if (at == (uint32_t)out->buttons_off + out->buttons && g.size == 1) out->buttons++;
                            out->report_id = g.id; out->valid = true;
                        } else if (g.page == 1 && u == 0x30) { out->x = fld; out->x_min = g.lmin; out->x_max = g.lmax; out->absolute = !rel; out->report_id = g.id; out->valid = true; }
                        else if (g.page == 1 && u == 0x31) { out->y = fld; out->y_min = g.lmin; out->y_max = g.lmax; out->report_id = g.id; out->valid = true; }
                        else if (g.page == 1 && u == 0x38) out->wheel = fld;
                        else if (g.page == 0x0C && u == 0x238) out->pan = fld;              /* Consumer: AC Pan */
                    }
                }
                bitpos[k] += g.size * g.count;
            }
            nusage = 0; have_range = false; umin = umax = 0;                                /* locals end with every main item */
        }
    }
    if (!out->x.size || !out->y.size) { out->valid = false; return false; }                /* a pointer needs both axes */
    if (!seen_id) out->report_id = 0;
    return out->valid;
}

int32_t HidReport_Field(const uint8_t* r, uint32_t len, const hid_pointer_t* p, const hid_field_t* f) {
    if (!f->size) return 0;
    uint32_t base = p->report_id ? 8u : 0u, first = base + f->off, bits = f->size;
    if ((first + bits + 7) / 8 > len) return 0;
    uint32_t v = 0;
    for (uint32_t i = 0; i < bits; i++) { uint32_t at = first + i; if (r[at / 8] & (1u << (at % 8))) v |= 1u << i; }
    if (f->sign && bits < 32 && (v & (1u << (bits - 1)))) v |= ~0u << bits;
    return (int32_t)v;
}

uint8_t HidReport_Buttons(const uint8_t* r, uint32_t len, const hid_pointer_t* p) {
    uint8_t m = 0;
    uint32_t base = p->report_id ? 8u : 0u;
    for (uint8_t i = 0; i < p->buttons && i < 8; i++) {
        uint32_t at = base + p->buttons_off + i;
        if (at / 8 < len && (r[at / 8] & (1u << (at % 8)))) m |= (uint8_t)(1u << i);
    }
    return m;
}
