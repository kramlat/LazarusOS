/*
 * hid_report.h - a HID report descriptor, read for the one thing the pointer driver needs: where the buttons, X, Y and the wheels are in
 * an input report. Boot-protocol mice need none of this; tablets and mice that have no boot interface (or are only trusted in report
 * protocol) do. A descriptor with no mouse or pointer in it (a keyboard's media keys, a vendor interface) gives valid == false.
 */
#ifndef X86_HID_REPORT_H
#define X86_HID_REPORT_H
#include <stdbool.h>
#include <stdint.h>

typedef struct { uint16_t off; uint8_t size; bool sign; } hid_field_t;     /* bit offset in the report after the ID byte; size 0 = not present */

typedef struct {
    bool     valid;
    bool     absolute;               /* X and Y are positions (a tablet), not movement */
    uint8_t  report_id;              /* 0: the reports carry no ID byte */
    uint16_t buttons_off;            /* the first button's bit */
    uint8_t  buttons;                /* how many (at most 8 are used) */
    hid_field_t x, y, wheel, pan;
    int32_t  x_min, x_max, y_min, y_max;   /* logical ranges, for scaling a tablet to the screen */
} hid_pointer_t;

bool    HidReport_ParsePointer(const uint8_t* desc, uint32_t len, hid_pointer_t* out);
int32_t HidReport_Field(const uint8_t* report, uint32_t len, const hid_pointer_t* p, const hid_field_t* f);   /* 0 when the field is absent or past the end */
uint8_t HidReport_Buttons(const uint8_t* report, uint32_t len, const hid_pointer_t* p);                       /* bit n = button n+1 */

#endif
