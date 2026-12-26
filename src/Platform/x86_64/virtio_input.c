/* virtio_input.c - virtio-input (PCI 0x1AF4:0x1052): a tablet, mouse or keyboard of the virtual machine, on the shared virtio transport.
 * Queue 0 (eventq) carries 8-byte evdev events {type, code, value} from the device; an EV_SYN ends a group. A tablet's absolute
 * positions need no pointer capture and no acceleration; keys are fed to the PS/2 keyboard decoder as set 1 scan codes, so the key map, modifiers and key queue are the ones
 * a PS/2 keyboard fills. Polled, no interrupts. */
#include "virtio_pci.h"
#include "Platform/x86_64/virtio_input.h"
#include "Platform/include/serial.h"
#include "Platform/include/input.h"
#include "MemoryMgr/PhysicalPages.h"
#include "PS2Controller.h"
#include "EventManager/MouseEvents.h"
#include "EventManager/EventManager.h"
#include "TimeManager/TimeBase.h"
#include "EventManager/KeyboardEvents.h"
#include "main.h"
#include <stdint.h>
#include <string.h>

enum { EV_SYN = 0, EV_KEY = 1, EV_REL = 2, EV_ABS = 3 };
enum { REL_X = 0, REL_Y = 1, REL_HWHEEL = 6, REL_WHEEL = 8 };
enum { ABS_X = 0, ABS_Y = 1 };
enum { BTN_LEFT = 0x110, BTN_RIGHT = 0x111, BTN_MIDDLE = 0x112 };
enum { CFG_EV_BITS = 0x11, CFG_ABS_INFO = 0x12 };
#define MAX_INPUTS 4
#define EVENT_SLOTS VQ_MAX_SLOTS

typedef struct { uint16_t type, code; int32_t value; } VEvent;

typedef struct {
    VDev dev; VQueue q;
    VEvent* ev;                                     /* EVENT_SLOTS buffers, one per slot */
    int tablet;                                     /* reports EV_ABS ABS_X/ABS_Y */
    int32_t absMin[2], absMax[2], abs[2];
    int32_t relX, relY, wheel, pan;
    uint8_t buttons, moved;
} VInput;

static VInput g_in[MAX_INPUTS]; static int g_count;

/* A Linux key code as the PS/2 set 1 scan code the PS/2 keyboard decoder takes (the codes below 89 are the same numbers); the
 * extended keys follow an 0xE0 prefix. Returns 0 for a key that has none. */
static uint8_t scan_of(uint16_t code, int* extended) {
    *extended = 0;
    if (code >= 1 && code <= 88) return (uint8_t)code;
    *extended = 1;
    switch (code) {
        case 96: return 0x1C;  case 97: return 0x1D;  case 98: return 0x35;  case 100: return 0x38;
        case 102: return 0x47; case 103: return 0x48; case 104: return 0x49;  case 105: return 0x4B;
        case 106: return 0x4D; case 107: return 0x4F; case 108: return 0x50;  case 109: return 0x51;
        case 110: return 0x52; case 111: return 0x53; case 125: return 0x5B;  case 126: return 0x5C;
        default: *extended = 0; return 0;
    }
}

static void cfg_select(VInput* in, uint8_t sel, uint8_t sub) {
    volatile uint8_t* c = in->dev.device;
    c[0] = sel; c[1] = sub; __sync_synchronize();
}

/* Does the device report events of this type (EV_ABS ...)? The config space answers with a bitmap of codes, empty if none. */
static int has_events(VInput* in, uint8_t type) {
    if (!in->dev.device) return 0;
    cfg_select(in, CFG_EV_BITS, type);
    return ((volatile uint8_t*)in->dev.device)[2] != 0;
}

static void read_abs(VInput* in, int axis) {
    cfg_select(in, CFG_ABS_INFO, (uint8_t)axis);
    volatile uint32_t* a = (volatile uint32_t*)(in->dev.device + 8);       /* {min, max, fuzz, flat, res} */
    in->absMin[axis] = (int32_t)a[0]; in->absMax[axis] = (int32_t)a[1];
}

static int post_all(VInput* in) {
    int n = 0;
    for (int i = 0; i < EVENT_SLOTS && i * 4 + 3 < in->q.size; i++) {
        if (in->q.busy[i]) continue;
        VBuf b = { (uint64_t)(uintptr_t)&in->ev[i], sizeof(VEvent), 1 };
        if (VQ_Post(&in->q, &b, 1) == i) n++;
    }
    return n;
}

static int start(VInput* in, int nth) {
    if (!VDev_FindNth(&in->dev, 0x1052, nth)) return 0;
    if (!VDev_Begin(&in->dev)) return 0;
    if (!VQ_Setup(&in->dev, &in->q, 0)) return 0;
    in->ev = (VEvent*)(uintptr_t)PhysPages_Alloc(1);
    if (!in->ev) return 0;
    memset(in->ev, 0, 4096);
    in->tablet = has_events(in, EV_ABS);
    if (in->tablet) { read_abs(in, ABS_X); read_abs(in, ABS_Y); if (in->absMax[0] <= in->absMin[0] || in->absMax[1] <= in->absMin[1]) in->tablet = 0; }
    VDev_Ready(&in->dev);
    post_all(in);
    return 1;
}

int VirtioInput_Probe(void) {
    for (int i = 0; i < MAX_INPUTS; i++) {
        if (!start(&g_in[g_count], i)) break;
        VInput* in = &g_in[g_count++];
        serial_puts(in->tablet ? "virtio-input: tablet\n" : has_events(in, EV_REL) ? "virtio-input: mouse\n" : "virtio-input: keyboard\n");
    }
    if (!g_count) { serial_puts("virtio-input: none\n"); return 0; }
    if (VirtioInput_HasTablet()) hal_input_set_mouse_source(kMouseSourceUSBTablet);      /* the PS/2 mouse is then ignored */
    return g_count;
}

int VirtioInput_HasTablet(void) {
    for (int i = 0; i < g_count; i++) if (g_in[i].tablet) return 1;
    return 0;
}

static void key_event(VInput* in, uint16_t code, int32_t value) {
    if (code == BTN_LEFT || code == BTN_RIGHT || code == BTN_MIDDLE) {
        uint8_t bit = code == BTN_LEFT ? 1 : code == BTN_RIGHT ? 2 : 4;
        if (value) in->buttons |= bit; else in->buttons &= (uint8_t)~bit;
        in->moved = 1;
        return;
    }
    if (value == 2) return;                                                  /* autorepeat: the Event Manager repeats by itself */
    int ext;
    uint8_t sc = scan_of(code, &ext);
    if (!sc) return;
    if (ext) PS2_InjectScancode(0xE0);
    PS2_InjectScancode(value ? sc : (uint8_t)(sc | 0x80));
}

static void sync(VInput* in) {
    if (in->tablet && in->moved) {
        int32_t xr = in->absMax[0] - in->absMin[0], yr = in->absMax[1] - in->absMin[1];
        if ((int32_t)desk_width > 0 && (int32_t)desk_height > 0) {
            int32_t sx = (int32_t)(((int64_t)(in->abs[0] - in->absMin[0]) * ((int32_t)desk_width - 1) + xr / 2) / xr);
            int32_t sy = (int32_t)(((int64_t)(in->abs[1] - in->absMin[1]) * ((int32_t)desk_height - 1) + yr / 2) / yr);
            UpdateMouseStateAbsolute((SInt16)sx, (SInt16)sy, in->buttons);
        }
    } else if (!in->tablet && in->moved) {
        int32_t dx = in->relX, dy = in->relY;
        if (dx > 32767) dx = 32767; else if (dx < -32767) dx = -32767;
        if (dy > 32767) dy = 32767; else if (dy < -32767) dy = -32767;
        UpdateMouseStateDelta((SInt16)dx, (SInt16)-dy, in->buttons);
    }
    if (in->wheel) ProcessScrollWheelEvent(0, (SInt16)-in->wheel, (SInt16)GetModifierState(), TickCount());
    if (in->pan) ProcessScrollWheelEvent((SInt16)in->pan, 0, (SInt16)GetModifierState(), TickCount());
    in->relX = in->relY = in->wheel = in->pan = 0; in->moved = 0;
}

static void handle(VInput* in, const VEvent* e) {
    switch (e->type) {
        case EV_SYN: sync(in); break;
        case EV_KEY: key_event(in, e->code, e->value); break;
        case EV_REL:
            if (e->code == REL_X) { in->relX += e->value; in->moved = 1; }
            else if (e->code == REL_Y) { in->relY += e->value; in->moved = 1; }
            else if (e->code == REL_WHEEL) in->wheel += e->value;
            else if (e->code == REL_HWHEEL) in->pan += e->value;
            break;
        case EV_ABS:
            if (e->code == ABS_X || e->code == ABS_Y) { in->abs[e->code] = e->value; in->moved = 1; }
            break;
        default: break;
    }
}

void VirtioInput_Poll(void) {
    for (int k = 0; k < g_count; k++) {
        VInput* in = &g_in[k];
        int slot;
        while ((slot = VQ_Reap(&in->q, 0)) >= 0) handle(in, &in->ev[slot]);
        post_all(in);
    }
}
