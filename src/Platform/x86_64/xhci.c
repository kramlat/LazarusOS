/*
 * xhci.c - Minimal x86 xHCI controller bring-up (QEMU)
 *
 * Note: This is a minimal Phase-1 implementation that detects an xHCI
 * controller, enables MMIO + bus mastering, performs a controller reset,
 * and logs port connect status. HID keyboard/mouse polling is supported.
 */

#include "xhci.h"
#include "pci.h"
#include "usb_core.h"
#include "Platform/include/serial.h"
#include "PS2Controller.h"
#include "EventManager/KeyboardEvents.h"
#include "EventManager/MouseEvents.h"
#include "EventManager/EventTypes.h"
#include "EventManager/EventManager.h"
#include "OSUtils/OSUtils.h"
#include "SystemTypes.h"
#include "FileManagerTypes.h"
#include "Platform/include/storage.h"
#include "EventManager/SystemEvents.h"
#include <stdint.h>
#include <string.h>
#include <limits.h>
#include "dma.h"
#include "Platform/x86_64/mmio.h"
#include "main.h"
#include "TimeManager/TimeBase.h"
#include "pci_irq.h"
#include "lapic.h"
#include "Platform/include/boot.h"


#define XHCI_CLASS_CODE 0x0C
#define XHCI_SUBCLASS   0x03
#define XHCI_PROG_IF    0x30

/* Capability registers */
#define XHCI_CAPLENGTH    0x00
#define XHCI_HCSPARAMS1   0x04
#define XHCI_HCSPARAMS2   0x08
#define XHCI_HCIVERSION   0x02
#define XHCI_DBOFF        0x14
#define XHCI_RTSOFF       0x18
#define XHCI_HCCPARAMS1   0x10

/* Operational registers (offset from operational base) */
#define XHCI_USBCMD       0x00
#define XHCI_USBSTS       0x04
#define XHCI_CONFIG       0x38
#define XHCI_DNCTRL       0x14
#define XHCI_DCBAAP_LO    0x30
#define XHCI_DCBAAP_HI    0x34
#define XHCI_CRCR_LO      0x18
#define XHCI_CRCR_HI      0x1C
#define XHCI_PORTSC_BASE  0x400
#define XHCI_PORTSC_STRIDE 0x10

/* USBCMD bits */
#define XHCI_CMD_RUN      (1u << 0)
#define XHCI_CMD_RESET    (1u << 1)
#define XHCI_CMD_INTE     (1u << 2)

/* USBSTS bits */
#define XHCI_STS_HCH      (1u << 0)
#define XHCI_STS_CNR      (1u << 11)
#define XHCI_STS_CE       (1u << 2)
#define XHCI_STS_EINT     (1u << 3)

#define XHCI_PORTSC_CCS   (1u << 0)
#define XHCI_PORTSC_PED   (1u << 1)
#define XHCI_PORTSC_PR    (1u << 4)
#define XHCI_PORTSC_PP    (1u << 9)
#define XHCI_PORTSC_PRC   (1u << 21)
#define XHCI_PORTSC_PEC   (1u << 19)

/* Runtime registers (offset from runtime base) */
#define XHCI_RT_IMAN      0x20
#define XHCI_RT_IMOD      0x24
#define XHCI_RT_ERSTSZ    0x28
#define XHCI_RT_ERSTBA_LO 0x30
#define XHCI_RT_ERSTBA_HI 0x34
#define XHCI_RT_ERDP_LO   0x38
#define XHCI_RT_ERDP_HI   0x3C

/* Doorbell */
#define XHCI_DB0          0x00

/* TRB */
typedef struct __attribute__((packed)) {
    uint32_t dword0;
    uint32_t dword1;
    uint32_t dword2;
    uint32_t dword3;
} xhci_trb_t;

#define XHCI_TRB_TYPE_SHIFT 10
#define XHCI_TRB_TYPE_MASK  (0x3F << XHCI_TRB_TYPE_SHIFT)
#define XHCI_TRB_TYPE_NOOP  23
#define XHCI_TRB_TYPE_EVT_CMD_COMPLETE 33
#define XHCI_TRB_TYPE_ENABLE_SLOT 9
#define XHCI_TRB_TYPE_ADDRESS_DEVICE 11
#define XHCI_TRB_TYPE_DISABLE_SLOT 10
#define XHCI_TRB_TYPE_CONFIGURE_ENDPOINT 12
#define XHCI_TRB_TYPE_SETUP_STAGE 2
#define XHCI_TRB_TYPE_DATA_STAGE 3
#define XHCI_TRB_TYPE_STATUS_STAGE 4
#define XHCI_TRB_TYPE_NORMAL 1
#define XHCI_TRB_TYPE_EVT_TRANSFER 32
#define XHCI_TRB_CYCLE      (1u << 0)
#define XHCI_TRB_IOC        (1u << 5)
#define XHCI_TRB_IDT        (1u << 6)

typedef struct __attribute__((packed)) {
    uint64_t seg_base;
    uint32_t seg_size;
    uint32_t rsvd;
} xhci_erst_entry_t;

typedef struct __attribute__((packed)) {
    uint8_t bmRequestType;
    uint8_t bRequest;
    uint16_t wValue;
    uint16_t wIndex;
    uint16_t wLength;
} usb_setup_packet_t;

#include "hid_report.h"

#define MAX_XHCI_PORTS 32
#define MAX_XHCI_SLOTS 32


typedef struct {
    xhci_trb_t ring[32] __attribute__((aligned(64)));
    uint32_t buf[64] __attribute__((aligned(64)));
} xhci_hid_io_t;

typedef struct {
    xhci_trb_t in_ring[32] __attribute__((aligned(64)));
    xhci_trb_t out_ring[32] __attribute__((aligned(64)));
    uint32_t data_buf[512] __attribute__((aligned(64)));
    uint8_t cbw[32] __attribute__((aligned(64)));
    uint8_t csw[16] __attribute__((aligned(64)));
    xhci_trb_t uasp_cmd_ring[32] __attribute__((aligned(64)));
    xhci_trb_t uasp_data_in_ring[32] __attribute__((aligned(64)));
    xhci_trb_t uasp_data_out_ring[32] __attribute__((aligned(64)));
    xhci_trb_t uasp_status_ring[32] __attribute__((aligned(64)));
    uint8_t uasp_cmd_iu[32] __attribute__((aligned(64)));
    uint8_t uasp_status_iu[32] __attribute__((aligned(64)));
} xhci_msc_io_t;

#define MAX_MSC_LUNS 8

typedef struct {
    uint8_t slot;
    uint8_t ep_addr;
    uint16_t mps;
    uint8_t interval;
    uint8_t ep_id;
    uint8_t interface_num;
    uint8_t alt_setting;
    uint32_t ring_index;
    uint32_t cycle;
    bool pending;
    uint32_t pending_tick;
    uint32_t last_submit_tick;
    uint8_t last_report[8];
    xhci_trb_t *ring;
    uint32_t *buf;
    bool configured;
    uint8_t port;
    xhci_hid_io_t *io;
    bool present;
    bool absolute_pointer;
    bool boot;                  /* the boot-protocol layout (3 bytes: buttons, dx, dy) is in use; otherwise ptr says where things are */
    uint16_t rlen;              /* the report descriptor's length, from the HID descriptor (0 = unknown) */
    hid_pointer_t ptr;
} xhci_hid_dev_t;

/* A HID interface that is neither a boot keyboard nor a boot mouse: it is the pointer only if its report descriptor says so. */
typedef struct { uint8_t iface, alt, ep_addr, interval; uint16_t mps, rlen; } xhci_hid_cand_t;
#define XHCI_MAX_CANDS 4


typedef struct {
    uint8_t slot;
    uint8_t bulk_in_ep;
    uint8_t bulk_out_ep;
    uint16_t bulk_in_mps;
    uint16_t bulk_out_mps;
    uint8_t bulk_in_ep_id;
    uint8_t bulk_out_ep_id;
    bool bot_present;
    bool bot_configured;
    uint8_t bot_in_ep;
    uint8_t bot_out_ep;
    uint16_t bot_in_mps;
    uint16_t bot_out_mps;
    uint8_t bot_in_ep_id;
    uint8_t bot_out_ep_id;
    bool uasp;
    uint8_t uasp_cmd_out_ep;
    uint8_t uasp_data_out_ep;
    uint8_t uasp_status_in_ep;
    uint8_t uasp_data_in_ep;
    uint16_t uasp_cmd_out_mps;
    uint16_t uasp_data_out_mps;
    uint16_t uasp_status_in_mps;
    uint16_t uasp_data_in_mps;
    uint8_t uasp_cmd_out_ep_id;
    uint8_t uasp_data_out_ep_id;
    uint8_t uasp_status_in_ep_id;
    uint8_t uasp_data_in_ep_id;
    uint32_t uasp_cmd_ring_index;
    uint32_t uasp_data_in_ring_index;
    uint32_t uasp_data_out_ring_index;
    uint32_t uasp_status_ring_index;
    uint32_t uasp_cmd_cycle;
    uint32_t uasp_data_in_cycle;
    uint32_t uasp_data_out_cycle;
    uint32_t uasp_status_cycle;
    uint32_t in_ring_index;
    uint32_t out_ring_index;
    uint32_t in_cycle;
    uint32_t out_cycle;
    bool configured;
    uint32_t tag;
    uint32_t block_size;
    uint64_t block_count;
    bool readonly;
    uint8_t last_sense_key;
    uint8_t last_asc;
    uint8_t last_ascq;
    uint8_t last_status;
    bool uasp_failed;
    uint8_t max_lun;
    uint8_t interface_num;
    uint8_t port;
    uint32_t lun_block_size[MAX_MSC_LUNS];
    uint64_t lun_block_count[MAX_MSC_LUNS];
    bool lun_valid[MAX_MSC_LUNS];
    xhci_msc_io_t *io;
    bool present;
} xhci_msc_dev_t;


#define MSC_IO(dev) ((dev)->io)
#define MSC_DATA(dev) ((dev)->io->data_buf)
#define MSC_CBW(dev) ((dev)->io->cbw)
#define MSC_CSW(dev) ((dev)->io->csw)
#define MSC_UASP_CMD_IU(dev) ((dev)->io->uasp_cmd_iu)
#define MSC_UASP_STATUS_IU(dev) ((dev)->io->uasp_status_iu)
#define MSC_IN_RING(dev) ((dev)->io->in_ring)
#define MSC_OUT_RING(dev) ((dev)->io->out_ring)
#define MSC_UASP_CMD_RING(dev) ((dev)->io->uasp_cmd_ring)
#define MSC_UASP_DATA_IN_RING(dev) ((dev)->io->uasp_data_in_ring)
#define MSC_UASP_DATA_OUT_RING(dev) ((dev)->io->uasp_data_out_ring)
#define MSC_UASP_STATUS_RING(dev) ((dev)->io->uasp_status_ring)



/* One controller's whole state: a board can have several (CPU, chipset, add-in), each with its own rings and devices.
 * The old file-scope names are macros onto g_cc, the controller being worked on. */
#define XHCI_MAX_CTL 4
/* Events are copied off the controller's 32-entry ring as soon as they arrive (by the MSI handler, or by whoever is waiting), so the ring
 * never fills while the main loop is busy; their owners take them from this queue. */
#define XHCI_EVQ_LEN 128

typedef struct xhci_ctl {
    xhci_trb_t cmd_ring[32] __attribute__((aligned(64)));
    xhci_trb_t evt_ring[32] __attribute__((aligned(64)));
    xhci_erst_entry_t erst[1] __attribute__((aligned(64)));
    uint64_t dcbaa[256] __attribute__((aligned(64)));
    uint32_t input_ctx[33 * 16] __attribute__((aligned(64)));
    uint32_t dev_ctx[MAX_XHCI_SLOTS][32 * 16] __attribute__((aligned(64)));
    xhci_trb_t ep0_ring[MAX_XHCI_SLOTS][32] __attribute__((aligned(64)));
    uint32_t ep0_buf[MAX_XHCI_SLOTS][64] __attribute__((aligned(64)));
    xhci_hid_io_t hid_kbd_io[MAX_XHCI_PORTS];
    xhci_hid_io_t hid_mouse_io[MAX_XHCI_PORTS];
    xhci_msc_io_t msc_io[MAX_XHCI_PORTS];
    bool port_connected[MAX_XHCI_PORTS];
    uint32_t ctx_size;
    xhci_hid_dev_t hid_kbd[MAX_XHCI_PORTS];
    xhci_hid_dev_t hid_mouse[MAX_XHCI_PORTS];
    xhci_msc_dev_t msc[MAX_XHCI_PORTS];
    uint32_t cmd_ring_index;
    uint32_t cmd_cycle;
    uint32_t evt_cycle;
    uint32_t evt_ring_index;
    uint32_t ep0_ring_index[MAX_XHCI_SLOTS];
    uint32_t ep0_cycle[MAX_XHCI_SLOTS];
    uintptr_t xhci_base;
    uint32_t xhci_dboff;
    uintptr_t xhci_rt_base;
    uint8_t xhci_cap_len;
    uint8_t xhci_ports;
    uint8_t xhci_max_slots;
    uint8_t xhci_enum_port;
    uint8_t msc_last_luns[MAX_XHCI_PORTS];
    uint8_t slot_num_configs[MAX_XHCI_SLOTS];
    uint8_t ep0_status_in[MAX_XHCI_SLOTS];
    /* the device tree: a device is identified by its slot; root ports and hub ports point at slots */
    uint8_t port_slot[MAX_XHCI_PORTS];          /* root port -> slot of the device on it (0 none) */
    uint8_t slot_parent[MAX_XHCI_SLOTS];        /* hub slot above this device (0 = on a root port) */
    uint8_t slot_root[MAX_XHCI_SLOTS];          /* the root port (1-based) it hangs from */
    uint8_t slot_depth[MAX_XHCI_SLOTS];         /* tier: 1 on a root port */
    uint8_t slot_speed[MAX_XHCI_SLOTS];         /* xHCI speed id: 1 FS, 2 LS, 3 HS, 4 SS */
    uint8_t slot_kind[MAX_XHCI_SLOTS];          /* 0 nothing usable, 1 HID/storage configured, 2 hub */
    uint8_t slot_hub_ports[MAX_XHCI_SLOTS];     /* number of downstream ports of a hub, else 0 */
    uint8_t slot_tt_slot[MAX_XHCI_SLOTS];       /* the hub whose transaction translator serves this LS/FS device */
    uint8_t slot_tt_port[MAX_XHCI_SLOTS];
    uint32_t slot_route[MAX_XHCI_SLOTS];        /* route string */
    uint8_t hub_child[MAX_XHCI_SLOTS][16];      /* hub slot, port -> slot of the device on it */
    uint32_t hub_poll_tick;
    uint64_t scratch_arr[64] __attribute__((aligned(64)));      /* scratchpad buffer pointers (DCBAA entry 0) */
    uint8_t scratch_pg[64][4096] __attribute__((aligned(4096)));  /* the scratchpad pages the controller keeps its own state in */
    uint8_t last_comp;
    uint8_t last_cmd_comp;                      /* completion code of the last command (1 = success) */
    uint8_t msi;                                /* MSI is on: the interrupt drains the event ring into evq */
    volatile uint32_t evq_head, evq_tail;       /* events taken off the controller's ring, not yet handled */
    xhci_trb_t evq[XHCI_EVQ_LEN];
    uint32_t ep0_tmp_buf[(1024 + 3) / 4] __attribute__((aligned(64)));
} __attribute__((aligned(64))) xhci_ctl_t;
static xhci_ctl_t g_ctls[XHCI_MAX_CTL];
static xhci_ctl_t *g_cc = &g_ctls[0];
static int g_ctl_count = 0;
#define g_cmd_ring (g_cc->cmd_ring)
#define g_evt_ring (g_cc->evt_ring)
#define g_erst (g_cc->erst)
#define g_dcbaa (g_cc->dcbaa)
#define g_input_ctx (g_cc->input_ctx)
#define g_dev_ctx (g_cc->dev_ctx)
#define g_ep0_ring (g_cc->ep0_ring)
#define g_ep0_buf (g_cc->ep0_buf)
#define g_hid_kbd_io (g_cc->hid_kbd_io)
#define g_hid_mouse_io (g_cc->hid_mouse_io)
#define g_msc_io (g_cc->msc_io)
#define g_port_connected (g_cc->port_connected)
#define g_ctx_size (g_cc->ctx_size)
#define g_hid_kbd (g_cc->hid_kbd)
#define g_hid_mouse (g_cc->hid_mouse)
#define g_msc (g_cc->msc)
#define g_cmd_ring_index (g_cc->cmd_ring_index)
#define g_cmd_cycle (g_cc->cmd_cycle)
#define g_evt_cycle (g_cc->evt_cycle)
#define g_evt_ring_index (g_cc->evt_ring_index)
#define g_ep0_ring_index (g_cc->ep0_ring_index)
#define g_ep0_cycle (g_cc->ep0_cycle)
#define g_xhci_base (g_cc->xhci_base)
#define g_xhci_dboff (g_cc->xhci_dboff)
#define g_xhci_rt_base (g_cc->xhci_rt_base)
#define g_xhci_cap_len (g_cc->xhci_cap_len)
#define g_xhci_ports (g_cc->xhci_ports)
#define g_xhci_max_slots (g_cc->xhci_max_slots)
#define g_xhci_enum_port (g_cc->xhci_enum_port)
#define g_msc_last_luns (g_cc->msc_last_luns)
#define g_slot_num_configs (g_cc->slot_num_configs)
#define g_ep0_status_in (g_cc->ep0_status_in)
#define g_port_slot (g_cc->port_slot)
#define g_slot_parent (g_cc->slot_parent)
#define g_slot_root (g_cc->slot_root)
#define g_slot_depth (g_cc->slot_depth)
#define g_slot_speed (g_cc->slot_speed)
#define g_slot_kind (g_cc->slot_kind)
#define g_slot_hub_ports (g_cc->slot_hub_ports)
#define g_slot_tt_slot (g_cc->slot_tt_slot)
#define g_slot_tt_port (g_cc->slot_tt_port)
#define g_slot_route (g_cc->slot_route)
#define g_hub_child (g_cc->hub_child)
#define g_hub_poll_tick (g_cc->hub_poll_tick)
#define g_scratch_arr (g_cc->scratch_arr)
#define g_scratch_pg (g_cc->scratch_pg)
#define g_last_comp (g_cc->last_comp)
#define g_last_cmd_comp (g_cc->last_cmd_comp)
#define g_ep0_tmp_buf (g_cc->ep0_tmp_buf)

static inline uint32_t mmio_read32(uintptr_t base, uint32_t off);
static inline void mmio_write32(uintptr_t base, uint32_t off, uint32_t value);
static xhci_hid_dev_t *xhci_hid_find_by_slot(xhci_hid_dev_t *devs, uint8_t slot_id);
static xhci_msc_dev_t *xhci_msc_get_present_by_index(uint8_t index, uint8_t *out_port_index);
static void xhci_msc_smoke_test(xhci_msc_dev_t *dev, uintptr_t base, uint32_t dboff, uintptr_t rt_base);
static bool xhci_uasp_exec_scsi(xhci_msc_dev_t *dev, uint8_t lun, uint8_t *cdb, uint8_t cdb_len,
                                const void *data, uint32_t data_len, bool data_in);
static void xhci_msc_delay_ticks(uint32_t ticks);
static bool xhci_msc_test_unit_ready(xhci_msc_dev_t *dev, uintptr_t base, uint32_t dboff,
                                     uintptr_t rt_base, uint8_t lun);
static bool xhci_msc_configure_bot(xhci_msc_dev_t *dev, uintptr_t base, uint32_t dboff,
                                   uintptr_t rt_base);
static bool xhci_msc_get_max_lun(xhci_msc_dev_t *dev, uintptr_t base, uint32_t dboff,
                                 uintptr_t rt_base, uint8_t slot_id);
static bool xhci_msc_ensure_lun_info(xhci_msc_dev_t *dev, uint8_t lun);
static void xhci_msc_fire_events(uint8_t port_index, bool inserted);
static uint8_t xhci_msc_get_lun_count_dev(xhci_msc_dev_t *dev);
static bool xhci_port_reset(uintptr_t op_base, uint8_t port);
static void xhci_poll_ports_hotplug(void);
static void xhci_enumerate_port(uint8_t port_index);
static const char *xhci_speed_name(uint32_t portsc);

static void xhci_ring_doorbell(uintptr_t base, uint32_t db_off, uint32_t target) {
    mmio_write32(base + db_off, XHCI_DB0 + target * 4, 0);
}

static void xhci_ring_init(void) {
    memset(g_cmd_ring, 0, sizeof(g_cmd_ring));
    memset(g_evt_ring, 0, sizeof(g_evt_ring));
    memset(g_erst, 0, sizeof(g_erst));
    memset(g_dcbaa, 0, sizeof(g_dcbaa));
    memset(g_dev_ctx, 0, sizeof(g_dev_ctx));
    memset(g_ep0_ring, 0, sizeof(g_ep0_ring));
    memset(g_ep0_buf, 0, sizeof(g_ep0_buf));
    memset(g_port_connected, 0, sizeof(g_port_connected));
    memset(g_hid_kbd_io, 0, sizeof(g_hid_kbd_io));
    memset(g_hid_mouse_io, 0, sizeof(g_hid_mouse_io));
    memset(g_msc_io, 0, sizeof(g_msc_io));
    memset(g_hid_kbd, 0, sizeof(g_hid_kbd));
    memset(g_hid_mouse, 0, sizeof(g_hid_mouse));
    memset(g_msc, 0, sizeof(g_msc));
    memset(g_msc_last_luns, 0, sizeof(g_msc_last_luns));
    g_cmd_ring_index = 0;
    g_cmd_cycle = 1;
    g_evt_cycle = 1;
    g_evt_ring_index = 0;
    for (int i = 0; i < MAX_XHCI_SLOTS; i++) {
        g_ep0_ring_index[i] = 0;
        g_ep0_cycle[i] = 1;
    }

    for (int i = 0; i < MAX_XHCI_PORTS; i++) {
        g_hid_kbd[i].io = &g_hid_kbd_io[i];
        g_hid_kbd[i].ring = g_hid_kbd_io[i].ring;
        g_hid_kbd[i].buf = g_hid_kbd_io[i].buf;
        g_hid_kbd[i].ring_index = 0;
        g_hid_kbd[i].cycle = 1;
        g_hid_kbd[i].port = (uint8_t)(i + 1);
        g_hid_kbd[i].interface_num = 0xFF;
        g_hid_kbd[i].alt_setting = 0xFF;

        g_hid_mouse[i].io = &g_hid_mouse_io[i];
        g_hid_mouse[i].ring = g_hid_mouse_io[i].ring;
        g_hid_mouse[i].buf = g_hid_mouse_io[i].buf;
        g_hid_mouse[i].ring_index = 0;
        g_hid_mouse[i].cycle = 1;
        g_hid_mouse[i].port = (uint8_t)(i + 1);
        g_hid_mouse[i].interface_num = 0xFF;
        g_hid_mouse[i].alt_setting = 0xFF;

        g_msc[i].io = &g_msc_io[i];
        g_msc[i].in_ring_index = 0;
        g_msc[i].out_ring_index = 0;
        g_msc[i].in_cycle = 1;
        g_msc[i].out_cycle = 1;
        g_msc[i].tag = 1;
        g_msc[i].bot_present = false;
        g_msc[i].bot_configured = false;
        g_msc[i].uasp_cmd_ring_index = 0;
        g_msc[i].uasp_data_in_ring_index = 0;
        g_msc[i].uasp_data_out_ring_index = 0;
        g_msc[i].uasp_status_ring_index = 0;
        g_msc[i].uasp_cmd_cycle = 1;
        g_msc[i].uasp_data_in_cycle = 1;
        g_msc[i].uasp_data_out_cycle = 1;
        g_msc[i].uasp_status_cycle = 1;
        g_msc[i].max_lun = 1;
        g_msc[i].interface_num = 0;
        g_msc[i].port = (uint8_t)(i + 1);
    }
}

static xhci_hid_dev_t *xhci_hid_find_by_slot(xhci_hid_dev_t *devs, uint8_t slot_id) {
    if (!devs || slot_id == 0) {
        return NULL;
    }
    uint8_t ports = MAX_XHCI_PORTS;
    for (uint8_t i = 0; i < ports; i++) {
        if (devs[i].slot == slot_id) {
            return &devs[i];
        }
    }
    return NULL;
}

static xhci_msc_dev_t *xhci_msc_get_present_by_index(uint8_t index, uint8_t *out_port_index) {
    uint8_t count = 0;
    uint8_t ports = MAX_XHCI_PORTS;
    if (ports > MAX_XHCI_PORTS) {
        ports = MAX_XHCI_PORTS;
    }
    for (uint8_t i = 0; i < ports; i++) {
        if (g_msc[i].present) {
            if (count == index) {
                if (out_port_index) {
                    *out_port_index = i;
                }
                return &g_msc[i];
            }
            count++;
        }
    }
    return NULL;
}

/* The command ring is 32 TRBs, the last of which is a Link back to the start; the cycle bit flips each lap. The Link carries the
 * cycle of the lap it ends, not always 1. */
static void xhci_cmd_wrap_check(void) {
    if (g_cmd_ring_index >= 31) {
        xhci_trb_t *link = &g_cmd_ring[g_cmd_ring_index++];
        link->dword0 = (uint32_t)(DMA(&g_cmd_ring[0]) & 0xFFFFFFFFu);
        link->dword1 = (uint32_t)(DMA(&g_cmd_ring[0]) >> 32);
        link->dword2 = 0;
        link->dword3 = (6u << XHCI_TRB_TYPE_SHIFT) | (g_cmd_cycle ? XHCI_TRB_CYCLE : 0) | (1u << 1);
        g_cmd_ring_index = 0;
        g_cmd_cycle ^= 1;
    }
}

static void xhci_cmd_ring_enqueue_noop(void) {
    xhci_trb_t *trb = &g_cmd_ring[g_cmd_ring_index++];
    trb->dword0 = 0;
    trb->dword1 = 0;
    trb->dword2 = 0;
    trb->dword3 = (XHCI_TRB_TYPE_NOOP << XHCI_TRB_TYPE_SHIFT) | (g_cmd_cycle ? XHCI_TRB_CYCLE : 0);

    xhci_cmd_wrap_check();
}

/* About one microsecond per call on a PC (a write to the unused POST-code port waits for the ISA bus): a delay that does not depend on the
 * timer interrupt, which may not be running yet while the controllers are brought up. */
static void xhci_udelay(uint32_t us) { for (uint32_t i = 0; i < us; i++) __asm__ volatile("outb %%al, $0x80" :: "a"(0)); }

/* ---- Events -------------------------------------------------------------------------------------------------------------------------
 * The controller writes events into its ring and raises an interrupt (MSI, through the local APIC). The handler only copies them into the
 * controller's queue and hands the ring space back (ERDP); it does no USB work. Code that waits for a command or a transfer sleeps in
 * HLT until an event arrives or its deadline passes, and events that are not its own (a keyboard report that lands while a disk command
 * is running) are given to their owner instead of being thrown away, so no endpoint is ever left without its next transfer.
 *
 * Without MSI (no capability, or no usable local APIC), or before interrupts are switched on during boot, the waits drain the ring
 * themselves: the same code, just woken by the 1 ms timer or a short delay instead of by the controller.
 *
 * Deadlines are by the clock. A command completes in microseconds, but a control transfer to a full- or low-speed device goes out in 1 ms
 * frames and a disk that has to spin up can take seconds. (A wait that counted reads instead ran out after about a millisecond on a 4 GHz
 * CPU; QEMU finishes the work inside the doorbell write, so that never showed there.) */
#define XHCI_CMD_TIMEOUT_US      1000000u
#define XHCI_TRANSFER_TIMEOUT_US 5000000u

/* Copy every new event off controller cc's ring. Runs with interrupts off (in the MSI handler, or under cli). */
static void xhci_drain_ring(xhci_ctl_t *cc) {
    uint32_t n = 0;
    while (cc->evq_head - cc->evq_tail < XHCI_EVQ_LEN) {
        volatile xhci_trb_t *e = &cc->evt_ring[cc->evt_ring_index];
        uint32_t d3 = e->dword3;
        if ((d3 & XHCI_TRB_CYCLE) != (cc->evt_cycle ? XHCI_TRB_CYCLE : 0)) break;
        xhci_trb_t *q = &cc->evq[cc->evq_head % XHCI_EVQ_LEN];
        q->dword0 = e->dword0; q->dword1 = e->dword1; q->dword2 = e->dword2; q->dword3 = d3;
        cc->evq_head++;
        if (++cc->evt_ring_index >= (uint32_t)(sizeof(cc->evt_ring) / sizeof(cc->evt_ring[0]))) { cc->evt_ring_index = 0; cc->evt_cycle ^= 1; }
        n++;
    }
    if (n) {
        uintptr_t erdp = DMA(&cc->evt_ring[cc->evt_ring_index]);
        mmio_write32(cc->xhci_rt_base, XHCI_RT_ERDP_LO, (uint32_t)(erdp & ~0xFu) | (1u << 3));      /* bit 3: event handler busy, cleared */
        mmio_write32(cc->xhci_rt_base, XHCI_RT_ERDP_HI, (uint32_t)((uint64_t)erdp >> 32));
    }
}

static inline uint64_t xhci_irq_save(void) { uint64_t f; __asm__ volatile("pushfq; popq %0; cli" : "=r"(f) :: "memory"); return f; }
static inline void xhci_irq_restore(uint64_t f) { if (f & (1u << 9)) __asm__ volatile("sti" ::: "memory"); }

/* Take the current controller's next event, if there is one. */
static bool xhci_take_event(xhci_trb_t *out) {
    uint64_t f = xhci_irq_save();
    xhci_drain_ring(g_cc);
    bool got = g_cc->evq_tail != g_cc->evq_head;
    if (got) { *out = g_cc->evq[g_cc->evq_tail % XHCI_EVQ_LEN]; g_cc->evq_tail++; }
    xhci_irq_restore(f);
    return got;
}

/* Wait up to timeout_us for the current controller's next event. With interrupts on, the CPU sleeps until the controller's MSI or the
 * timer wakes it ("sti; hlt" is one step: an interrupt between the check and the sleep still wakes it). */
static bool xhci_next_event(xhci_trb_t *out, uint32_t timeout_us) {
    uint64_t f; __asm__ volatile("pushfq; popq %0" : "=r"(f));
    bool irqs_on = (f & (1u << 9)) != 0;
    uint32_t start = hal_get_irq0_ticks(), limit_ms = timeout_us / 1000u + 1u, spun = 0;
    for (;;) {
        if (xhci_take_event(out)) return true;
        if (irqs_on) {
            if (hal_get_irq0_ticks() - start >= limit_ms) return false;
            __asm__ volatile("cli");
            if (g_cc->evq_tail == g_cc->evq_head) __asm__ volatile("sti; hlt" ::: "memory");
            else __asm__ volatile("sti" ::: "memory");
        } else {
            if (spun >= timeout_us) return false;
            xhci_udelay(5); spun += 5;
        }
    }
}

static void xhci_route_event(const xhci_trb_t *e);      /* gives an event that nobody is waiting for to its owner (a HID endpoint) */

static uint32_t xhci_evt_type(const xhci_trb_t *e) { return (e->dword3 & XHCI_TRB_TYPE_MASK) >> XHCI_TRB_TYPE_SHIFT; }

static bool xhci_poll_cmd_complete(uintptr_t rt_base, uint8_t *out_slot_id) {
    (void)rt_base;
    xhci_trb_t e;
    while (xhci_next_event(&e, XHCI_CMD_TIMEOUT_US)) {
        if (xhci_evt_type(&e) == XHCI_TRB_TYPE_EVT_CMD_COMPLETE) {
            if (out_slot_id) *out_slot_id = (uint8_t)((e.dword3 >> 24) & 0xFF);
            g_last_cmd_comp = (uint8_t)((e.dword2 >> 24) & 0xFF);
            return true;
        }
        xhci_route_event(&e);
    }
    serial_printf("[XHCI] command timeout (evt_idx=%u)\n", g_evt_ring_index);
    return false;
}

static bool xhci_is_hid_event(const xhci_trb_t *e);

static bool xhci_poll_transfer_complete(uintptr_t rt_base, uint8_t slot_id) {
    (void)rt_base;
    xhci_trb_t e;
    while (xhci_next_event(&e, XHCI_TRANSFER_TIMEOUT_US)) {
        if (xhci_evt_type(&e) == XHCI_TRB_TYPE_EVT_TRANSFER && !xhci_is_hid_event(&e)) {
            uint8_t evt_slot = (uint8_t)((e.dword3 >> 24) & 0xFF);
            uint32_t comp = (e.dword2 >> 24) & 0xFF;
            if (comp != 1 && comp != 13)
                serial_printf("[XHCI] transfer slot=%u ep=%u code=%u residue=%u\n", evt_slot, (unsigned)((e.dword3 >> 16) & 0x1F), comp, e.dword2 & 0xFFFFFF);
            if (evt_slot == slot_id) { g_last_comp = (uint8_t)comp; return true; }
            continue;                                   /* a late event for another device's finished wait: nobody wants it now */
        }
        xhci_route_event(&e);
    }
    serial_printf("[XHCI] Transfer poll timeout for slot %u (evt_idx=%u)\n", slot_id, g_evt_ring_index);
    return false;
}

static void xhci_cmd_ring_enqueue_enable_slot(void) {
    xhci_trb_t *trb = &g_cmd_ring[g_cmd_ring_index++];
    trb->dword0 = 0;
    trb->dword1 = 0;
    trb->dword2 = 0;
    trb->dword3 = (XHCI_TRB_TYPE_ENABLE_SLOT << XHCI_TRB_TYPE_SHIFT) |
                  (g_cmd_cycle ? XHCI_TRB_CYCLE : 0);

    xhci_cmd_wrap_check();
}

static uint16_t xhci_ep0_mps(uint32_t speed) {
    switch (speed) {
        case 2: /* low */ return 8;
        case 1: /* full */ return 8;
        case 3: /* high */ return 64;
        case 4: /* super */ return 512;
        default: return 8;
    }
}

static void xhci_build_contexts(uint8_t slot_id, uint8_t port, uint32_t speed, uint32_t route, uint8_t tt_slot, uint8_t tt_port) {
    memset(g_input_ctx, 0, sizeof(g_input_ctx));
    if (slot_id == 0 || slot_id > MAX_XHCI_SLOTS) {
        return;
    }
    uint8_t slot_index = (uint8_t)(slot_id - 1);
    memset(g_dev_ctx[slot_index], 0, sizeof(g_dev_ctx[slot_index]));

    uint32_t ctx_dwords = g_ctx_size / 4;
    uint32_t *ictl = &g_input_ctx[0];
    uint32_t *slot = &g_input_ctx[ctx_dwords * 1];
    uint32_t *ep0  = &g_input_ctx[ctx_dwords * 2];

    /* Input control context: DWord0=Drop, DWord1=Add */
    ictl[1] = (1u << 0) | (1u << 1); /* add slot + ep0 */

    /* Slot context */
    slot[0] = (2u << 27) | (speed << 20) | (route & 0xFFFFFu); /* context entries=2 (slot+EP0), speed, route string */
    slot[1] = ((uint32_t)port << 16); /* root hub port number [23:16] */
    if (tt_slot) slot[2] = (uint32_t)tt_slot | ((uint32_t)tt_port << 8);   /* a LS/FS device behind a high-speed hub: that hub's translator */

    /* EP0 context */
    uint16_t mps = xhci_ep0_mps(speed);
    ep0[0] = 0;
    ep0[1] = (4u << 3) | (3u << 1) | ((uint32_t)mps << 16); /* EP type=control, CErr=3, MPS */
    ep0[2] = (uint32_t)((DMA(&g_ep0_ring[slot_index][0]) & 0xFFFFFFFEu) | 1u); /* DCS=1 */
    ep0[3] = 0;

    /* Device context placeholder */
    g_dcbaa[slot_id] = (uint64_t)DMA(&g_dev_ctx[slot_index][0]);
}

static void xhci_build_hid_endpoint_context(uint8_t ep_id, uint16_t mps, uint8_t interval,
                                            xhci_trb_t *ring) {
    uint32_t ctx_dwords = g_ctx_size / 4;
    uint32_t *ictl = &g_input_ctx[0];
    uint32_t *slot = &g_input_ctx[ctx_dwords * 1];
    uint32_t *ep = &g_input_ctx[ctx_dwords * (1 + ep_id)];

    ictl[1] |= (1u << 0) | (1u << ep_id); /* Add Slot Context + EP */

    /* Update Slot Context: Context Entries must cover this ep_id */
    uint32_t cur_entries = (slot[0] >> 27) & 0x1F;
    if (ep_id > cur_entries) {
        slot[0] = (slot[0] & ~(0x1Fu << 27)) | ((uint32_t)ep_id << 27);
    }

    /* EP context: interrupt IN (type 7). */
    ep[0] = ((uint32_t)interval << 16);
    ep[1] = (7u << 3) | (3u << 1) | ((uint32_t)(mps & 0x7FFu) << 16) | ((uint32_t)((mps >> 11) & 3u) << 8); /* EP type=7, CErr=3, MPS, Max Burst (a high-speed endpoint's extra transactions) */
    ep[2] = (uint32_t)((DMA(ring) & 0xFFFFFFFEu) | 1u); /* DCS=1 */
    ep[3] = 0;
    {   /* a periodic endpoint states what it moves per service interval; strict controllers refuse the endpoint without it */
        uint32_t esit = (uint32_t)(mps & 0x7FFu) * (1u + ((mps >> 11) & 3u));
        ep[4] = esit | (esit << 16);                           /* Average TRB Length, Max ESIT Payload */
    }
}

/* bInterval to the xHCI Interval field (an exponent: 2^n x 125 us). Full- and low-speed devices say milliseconds, high- and super-speed ones
 * already say an exponent plus one. Passed through raw, a low-speed mouse asking for 10 ms was polled every 128 ms. */
static uint8_t xhci_hid_interval(uint8_t speed, uint8_t b_interval) {
    uint32_t n;
    if (speed == 1 || speed == 2) {                            /* FS, LS: frames */
        uint32_t us = (b_interval ? b_interval : 1u) * 8u;     /* in 125 us units */
        n = 0; while ((2u << n) <= us) n++;                    /* floor(log2) */
        if (n < 3) n = 3;
        if (n > 10) n = 10;
    } else {                                                   /* HS, SS */
        n = b_interval ? (uint32_t)b_interval - 1u : 0u;
        if (n > 15) n = 15;
    }
    return (uint8_t)n;
}

static void xhci_build_bulk_endpoint_context(uint8_t ep_id, uint16_t mps, uint8_t type,
                                             xhci_trb_t *ring) {
    uint32_t ctx_dwords = g_ctx_size / 4;
    uint32_t *ictl = &g_input_ctx[0];
    uint32_t *slot = &g_input_ctx[ctx_dwords * 1];
    uint32_t *ep = &g_input_ctx[ctx_dwords * (1 + ep_id)];

    ictl[1] |= (1u << 0) | (1u << ep_id); /* Add Slot Context + EP */

    /* Update Slot Context: Context Entries must cover this ep_id */
    uint32_t cur_entries = (slot[0] >> 27) & 0x1F;
    if (ep_id > cur_entries) {
        slot[0] = (slot[0] & ~(0x1Fu << 27)) | ((uint32_t)ep_id << 27);
    }

    ep[0] = 0;
    ep[1] = ((uint32_t)type << 3) | (3u << 1) | ((uint32_t)mps << 16); /* EP type, CErr=3, MPS */
    ep[2] = (uint32_t)((DMA(ring) & 0xFFFFFFFEu) | 1u); /* DCS=1 */
    ep[3] = 0;
}

static bool xhci_address_device(uintptr_t base, uint32_t dboff, uintptr_t rt_base,
                                uint8_t slot_id, uint8_t port, uint32_t speed, uint32_t route, uint8_t tt_slot, uint8_t tt_port) {
    xhci_build_contexts(slot_id, port, speed, route, tt_slot, tt_port);

    xhci_trb_t *trb = &g_cmd_ring[g_cmd_ring_index++];
    uintptr_t ictx = DMA(&g_input_ctx[0]);
    trb->dword0 = (uint32_t)(ictx & 0xFFFFFFFFu);
    trb->dword1 = 0;
    trb->dword2 = 0;
    trb->dword3 = (XHCI_TRB_TYPE_ADDRESS_DEVICE << XHCI_TRB_TYPE_SHIFT) |
                  ((uint32_t)slot_id << 24) |
                  (g_cmd_cycle ? XHCI_TRB_CYCLE : 0);
    xhci_cmd_wrap_check();

    xhci_ring_doorbell(base, dboff, 0);
    if (xhci_poll_cmd_complete(rt_base, NULL)) {
        if (g_last_cmd_comp != 1) {
            serial_printf("[XHCI] Address Device FAILED for slot %u: code %u\n", slot_id, g_last_cmd_comp);
            return false;
        }
        serial_printf("[XHCI] Address Device complete for slot %u\n", slot_id);
        return true;
    }

    serial_printf("[XHCI] Address Device timeout for slot %u\n", slot_id);
    return false;
}

static bool xhci_configure_endpoint(uintptr_t base, uint32_t dboff, uintptr_t rt_base, uint8_t slot_id) {
    xhci_trb_t *trb = &g_cmd_ring[g_cmd_ring_index++];
    uintptr_t ictx = DMA(&g_input_ctx[0]);
    trb->dword0 = (uint32_t)(ictx & 0xFFFFFFFFu);
    trb->dword1 = 0;
    trb->dword2 = 0;
    trb->dword3 = (XHCI_TRB_TYPE_CONFIGURE_ENDPOINT << XHCI_TRB_TYPE_SHIFT) |
                  ((uint32_t)slot_id << 24) |
                  (g_cmd_cycle ? XHCI_TRB_CYCLE : 0);
    xhci_cmd_wrap_check();

    xhci_ring_doorbell(base, dboff, 0);
    if (xhci_poll_cmd_complete(rt_base, NULL)) {
        if (g_last_cmd_comp != 1) {
            serial_printf("[XHCI] Configure Endpoint FAILED for slot %u: code %u\n", slot_id, g_last_cmd_comp);
            return false;
        }
        serial_printf("[XHCI] Configure Endpoint complete for slot %u\n", slot_id);
        return true;
    }
    serial_printf("[XHCI] Configure Endpoint timeout for slot %u\n", slot_id);
    return false;
}

/* A control transfer takes at most 3 TRBs (setup, data, status); the ring is 32 with a Link in the last slot. Make room, wrapping with
 * the Link when fewer than 3 are left, so a device that is talked to often (a hub being polled) cannot run off its ring. */
static void xhci_ep0_make_room(uint8_t slot_index) {
    if (g_ep0_ring_index[slot_index] + 3 > 31) {
        xhci_trb_t *link = &g_ep0_ring[slot_index][g_ep0_ring_index[slot_index]];
        uintptr_t base = DMA(&g_ep0_ring[slot_index][0]);
        link->dword0 = (uint32_t)base; link->dword1 = (uint32_t)(base >> 32); link->dword2 = 0;
        link->dword3 = (6u << XHCI_TRB_TYPE_SHIFT) | (g_ep0_cycle[slot_index] ? XHCI_TRB_CYCLE : 0) | (1u << 1);
        g_ep0_ring_index[slot_index] = 0;
        g_ep0_cycle[slot_index] ^= 1;
    }
}

static void xhci_ep0_enqueue_setup(uint8_t slot_id, const usb_setup_packet_t *setup) {
    if (slot_id == 0 || slot_id > MAX_XHCI_SLOTS) {
        return;
    }
    uint8_t slot_index = (uint8_t)(slot_id - 1);
    xhci_ep0_make_room(slot_index);
    xhci_trb_t *trb = &g_ep0_ring[slot_index][g_ep0_ring_index[slot_index]++];
    uint32_t words[2];                      /* the 8-byte setup packet as two little-endian words */
    __builtin_memcpy(words, setup, sizeof words);
    trb->dword0 = words[0];
    trb->dword1 = words[1];
    trb->dword2 = 8;
    /* transfer type: 0 no data, 2 OUT data stage, 3 IN data stage; the status stage runs the other way (IN after no data or OUT) */
    uint32_t trt = setup->wLength == 0 ? 0u : ((setup->bmRequestType & 0x80) ? 3u : 2u);
    g_ep0_status_in[slot_index] = (setup->wLength == 0 || !(setup->bmRequestType & 0x80)) ? 1 : 0;
    trb->dword3 = (XHCI_TRB_TYPE_SETUP_STAGE << XHCI_TRB_TYPE_SHIFT) |
                  (trt << 16) |
                  XHCI_TRB_IDT |
                  (g_ep0_cycle[slot_index] ? XHCI_TRB_CYCLE : 0);
}

static void xhci_ep0_enqueue_data_in(uint8_t slot_id, uintptr_t buf, uint32_t len) {
    if (slot_id == 0 || slot_id > MAX_XHCI_SLOTS) {
        return;
    }
    uint8_t slot_index = (uint8_t)(slot_id - 1);
    xhci_trb_t *trb = &g_ep0_ring[slot_index][g_ep0_ring_index[slot_index]++];
    trb->dword0 = (uint32_t)(buf & 0xFFFFFFFFu);
    trb->dword1 = 0;
    trb->dword2 = len;
    trb->dword3 = (XHCI_TRB_TYPE_DATA_STAGE << XHCI_TRB_TYPE_SHIFT) |
                  (1u << 16) | /* IN */
                  (g_ep0_cycle[slot_index] ? XHCI_TRB_CYCLE : 0);
}

static void xhci_ep0_enqueue_status(uint8_t slot_id) {
    if (slot_id == 0 || slot_id > MAX_XHCI_SLOTS) {
        return;
    }
    uint8_t slot_index = (uint8_t)(slot_id - 1);
    xhci_trb_t *trb = &g_ep0_ring[slot_index][g_ep0_ring_index[slot_index]++];
    trb->dword0 = 0;
    trb->dword1 = 0;
    trb->dword2 = 0;
    trb->dword3 = (XHCI_TRB_TYPE_STATUS_STAGE << XHCI_TRB_TYPE_SHIFT) |
                  XHCI_TRB_IOC | (g_ep0_status_in[slot_index] ? (1u << 16) : 0u) |
                  (g_ep0_cycle[slot_index] ? XHCI_TRB_CYCLE : 0);
    /* the slot after this transfer must not look owned by the controller: it may hold a TRB from an earlier lap with this lap's cycle */
    if (g_ep0_ring_index[slot_index] < 32) g_ep0_ring[slot_index][g_ep0_ring_index[slot_index]].dword3 = g_ep0_cycle[slot_index] ? 0u : XHCI_TRB_CYCLE;
}

static void xhci_ep0_ring_doorbell(uintptr_t base, uint32_t dboff, uint8_t slot_id) {
    mmio_write32(base + dboff, XHCI_DB0 + (uint32_t)slot_id * 4, 1);
}

static void __attribute__((unused)) xhci_ep0_reset_ring(uint8_t slot_id) {
    if (slot_id == 0 || slot_id > MAX_XHCI_SLOTS) {
        return;
    }
    uint8_t slot_index = (uint8_t)(slot_id - 1);
    g_ep0_ring_index[slot_index] = 0;
    g_ep0_cycle[slot_index] = 1;
}

static bool xhci_ep0_control_no_data(uintptr_t base, uint32_t dboff, uintptr_t rt_base,
                                     uint8_t slot_id, const usb_setup_packet_t *setup) {
    if (!setup) {
        return false;
    }
    xhci_ep0_enqueue_setup(slot_id, setup);
    xhci_ep0_enqueue_status(slot_id);
    xhci_ep0_ring_doorbell(base, dboff, slot_id);
    return xhci_poll_transfer_complete(rt_base, slot_id);
}

static bool xhci_ep0_clear_halt(uintptr_t base, uint32_t dboff, uintptr_t rt_base,
                                uint8_t slot_id, uint8_t ep_addr) {
    usb_setup_packet_t setup = {
        .bmRequestType = 0x02, /* Host->Device | Standard | Endpoint */
        .bRequest = 1,         /* CLEAR_FEATURE */
        .wValue = 0,
        .wIndex = ep_addr,
        .wLength = 0
    };
    return xhci_ep0_control_no_data(base, dboff, rt_base, slot_id, &setup);
}

static bool xhci_ep0_mass_storage_reset(xhci_msc_dev_t *dev, uintptr_t base, uint32_t dboff,
                                        uintptr_t rt_base) {
    usb_setup_packet_t setup = {
        .bmRequestType = 0x21, /* Host->Device | Class | Interface */
        .bRequest = 0xFF,      /* Mass Storage Reset */
        .wValue = 0,
        .wIndex = dev ? dev->interface_num : 0,
        .wLength = 0
    };
    if (!dev || dev->slot == 0) {
        return false;
    }
    return xhci_ep0_control_no_data(base, dboff, rt_base, dev->slot, &setup);
}

static bool xhci_uasp_recover(xhci_msc_dev_t *dev, uintptr_t base, uint32_t dboff,
                              uintptr_t rt_base) {
    if (!dev || dev->slot == 0) {
        return false;
    }
    if (!xhci_ep0_mass_storage_reset(dev, base, dboff, rt_base)) {
        return false;
    }
    if (dev->uasp_cmd_out_ep) {
        xhci_ep0_clear_halt(base, dboff, rt_base, dev->slot, dev->uasp_cmd_out_ep);
    }
    if (dev->uasp_data_out_ep) {
        xhci_ep0_clear_halt(base, dboff, rt_base, dev->slot, dev->uasp_data_out_ep);
    }
    if (dev->uasp_status_in_ep) {
        xhci_ep0_clear_halt(base, dboff, rt_base, dev->slot, dev->uasp_status_in_ep);
    }
    if (dev->uasp_data_in_ep) {
        xhci_ep0_clear_halt(base, dboff, rt_base, dev->slot, dev->uasp_data_in_ep);
    }
    dev->uasp_cmd_ring_index = 0;
    dev->uasp_data_in_ring_index = 0;
    dev->uasp_data_out_ring_index = 0;
    dev->uasp_status_ring_index = 0;
    dev->uasp_cmd_cycle = 1;
    dev->uasp_data_in_cycle = 1;
    dev->uasp_data_out_cycle = 1;
    dev->uasp_status_cycle = 1;
    return true;
}
static bool xhci_ep0_set_configuration(uintptr_t base, uint32_t dboff, uintptr_t rt_base,
                                       uint8_t slot_id, uint8_t config_value) {
    usb_setup_packet_t setup = {
        .bmRequestType = 0x00,
        .bRequest = 9,
        .wValue = config_value,
        .wIndex = 0,
        .wLength = 0
    };

    xhci_ep0_enqueue_setup(slot_id, &setup);
    xhci_ep0_enqueue_status(slot_id);
    xhci_ep0_ring_doorbell(base, dboff, slot_id);

    serial_printf("[XHCI] SET_CONFIGURATION %u for slot %u\n", config_value, slot_id);
    return xhci_poll_transfer_complete(rt_base, slot_id);
}

static bool xhci_ep0_set_interface(uintptr_t base, uint32_t dboff, uintptr_t rt_base,
                                   uint8_t slot_id, uint8_t interface_num, uint8_t alt_setting) {
    usb_setup_packet_t setup = {
        .bmRequestType = 0x01, /* Host->Device | Standard | Interface */
        .bRequest = 11,        /* SET_INTERFACE */
        .wValue = alt_setting,
        .wIndex = interface_num,
        .wLength = 0
    };

    xhci_ep0_enqueue_setup(slot_id, &setup);
    xhci_ep0_enqueue_status(slot_id);
    xhci_ep0_ring_doorbell(base, dboff, slot_id);
    return xhci_poll_transfer_complete(rt_base, slot_id);
}

static bool xhci_ep0_set_protocol(uintptr_t base, uint32_t dboff, uintptr_t rt_base,
                                  uint8_t slot_id, uint8_t interface_num, uint8_t protocol) {
    usb_setup_packet_t setup = {
        .bmRequestType = 0x21, /* Host->Device | Class | Interface */
        .bRequest = 0x0B,      /* SET_PROTOCOL */
        .wValue = protocol,
        .wIndex = interface_num,
        .wLength = 0
    };

    xhci_ep0_enqueue_setup(slot_id, &setup);
    xhci_ep0_enqueue_status(slot_id);
    xhci_ep0_ring_doorbell(base, dboff, slot_id);
    return xhci_poll_transfer_complete(rt_base, slot_id);
}

/* What Linux's usbhid does to every HID interface before using it, and which some keyboards and mice need before they send anything:
 * SET_IDLE(0) ("report only when something changes"), and for a keyboard a SET_REPORT that sets the LEDs (all off): "some keyboards don't work
 * until their LEDs have been set" (hid-core's usbhid_start). A device that does not know SET_IDLE stalls it: that is fine and ignored. */
static bool xhci_ep0_set_idle(uintptr_t base, uint32_t dboff, uintptr_t rt_base, uint8_t slot_id, uint8_t interface_num) {
    usb_setup_packet_t setup = { .bmRequestType = 0x21, .bRequest = 0x0A, .wValue = 0, .wIndex = interface_num, .wLength = 0 };
    xhci_ep0_enqueue_setup(slot_id, &setup);
    xhci_ep0_enqueue_status(slot_id);
    xhci_ep0_ring_doorbell(base, dboff, slot_id);
    return xhci_poll_transfer_complete(rt_base, slot_id);
}

static bool xhci_ep0_set_leds_off(uintptr_t base, uint32_t dboff, uintptr_t rt_base, uint8_t slot_id, uint8_t interface_num) {
    usb_setup_packet_t setup = { .bmRequestType = 0x21, .bRequest = 0x09 /* SET_REPORT */, .wValue = 0x0200 /* output report 0 */, .wIndex = interface_num, .wLength = 1 };
    uint8_t si = (uint8_t)(slot_id - 1);
    g_ep0_buf[si][0] = 0;
    xhci_ep0_enqueue_setup(slot_id, &setup);
    {   xhci_trb_t *trb = &g_ep0_ring[si][g_ep0_ring_index[si]++];                  /* the data stage, OUT */
        uintptr_t buf = DMA(&g_ep0_buf[si][0]);
        trb->dword0 = (uint32_t)(buf & 0xFFFFFFFFu); trb->dword1 = 0; trb->dword2 = 1;
        trb->dword3 = (XHCI_TRB_TYPE_DATA_STAGE << XHCI_TRB_TYPE_SHIFT) | (g_ep0_cycle[si] ? XHCI_TRB_CYCLE : 0); }
    xhci_ep0_enqueue_status(slot_id);
    xhci_ep0_ring_doorbell(base, dboff, slot_id);
    return xhci_poll_transfer_complete(rt_base, slot_id);
}

/* A control request the device refuses (a STALL, completion code 6) halts its control endpoint until the host resets it: Reset Endpoint,
 * then Set TR Dequeue Pointer to the next free slot of the ring. Without this one refused optional request (SET_IDLE) would break every
 * request after it. */
static void xhci_ep0_recover_if_stalled(uint8_t slot_id) {
    if (g_last_comp != 6 || slot_id == 0 || slot_id > MAX_XHCI_SLOTS) return;
    uint8_t si = (uint8_t)(slot_id - 1);
    xhci_trb_t *trb = &g_cmd_ring[g_cmd_ring_index++];
    trb->dword0 = 0; trb->dword1 = 0; trb->dword2 = 0;
    trb->dword3 = (14u << XHCI_TRB_TYPE_SHIFT) | (1u << 16) | ((uint32_t)slot_id << 24) | (g_cmd_cycle ? XHCI_TRB_CYCLE : 0);     /* Reset Endpoint, DCI 1 */
    xhci_cmd_wrap_check();
    xhci_ring_doorbell(g_xhci_base, g_xhci_dboff, 0);
    xhci_poll_cmd_complete(g_xhci_rt_base, NULL);
    xhci_ep0_make_room(si);
    uintptr_t dq = DMA(&g_ep0_ring[si][g_ep0_ring_index[si]]);
    trb = &g_cmd_ring[g_cmd_ring_index++];
    trb->dword0 = (uint32_t)(dq & 0xFFFFFFF0u) | (g_ep0_cycle[si] ? 1u : 0u); trb->dword1 = (uint32_t)((uint64_t)dq >> 32); trb->dword2 = 0;
    trb->dword3 = (16u << XHCI_TRB_TYPE_SHIFT) | (1u << 16) | ((uint32_t)slot_id << 24) | (g_cmd_cycle ? XHCI_TRB_CYCLE : 0);       /* Set TR Dequeue Pointer */
    xhci_cmd_wrap_check();
    xhci_ring_doorbell(g_xhci_base, g_xhci_dboff, 0);
    xhci_poll_cmd_complete(g_xhci_rt_base, NULL);
    g_last_comp = 1;
}

static bool xhci_ep0_get_device_descriptor(uintptr_t base, uint32_t dboff, uintptr_t rt_base, uint8_t slot_id) {
    usb_setup_packet_t setup = {
        .bmRequestType = 0x80,
        .bRequest = 6,
        .wValue = 0x0100,
        .wIndex = 0,
        .wLength = 18
    };

    xhci_ep0_enqueue_setup(slot_id, &setup);
    xhci_ep0_enqueue_data_in(slot_id, DMA(&g_ep0_buf[slot_id - 1][0]), 18);
    xhci_ep0_enqueue_status(slot_id);
    xhci_ep0_ring_doorbell(base, dboff, slot_id);

    serial_printf("[XHCI] GET_DESCRIPTOR issued for slot %u\n", slot_id);
    if (!xhci_poll_transfer_complete(rt_base, slot_id)) {
        return false;
    }

    uint8_t *desc = (uint8_t *)&g_ep0_buf[slot_id - 1][0];
    uint16_t vid = (uint16_t)(desc[8] | (desc[9] << 8));
    uint16_t pid = (uint16_t)(desc[10] | (desc[11] << 8));
    g_slot_num_configs[slot_id - 1] = desc[17];
    serial_printf("[XHCI] Device descriptor: VID=0x%04x PID=0x%04x class=0x%02x\n",
                  vid, pid, desc[4]);
    return true;
}

/* A HID interface's report descriptor, into g_ep0_tmp_buf. Only after SET_CONFIGURATION, as Linux does it. Returns its length, 0 if refused. */
static uint32_t xhci_ep0_get_report_descriptor(uintptr_t base, uint32_t dboff, uintptr_t rt_base, uint8_t slot_id, uint8_t iface, uint16_t rlen) {
    uint32_t want = rlen ? rlen : 256u;
    if (want > sizeof(g_ep0_tmp_buf)) want = (uint32_t)sizeof(g_ep0_tmp_buf);
    usb_setup_packet_t setup = { .bmRequestType = 0x81, .bRequest = 6, .wValue = 0x2200, .wIndex = iface, .wLength = (uint16_t)want };
    memset(g_ep0_tmp_buf, 0, sizeof(g_ep0_tmp_buf));
    xhci_ep0_enqueue_setup(slot_id, &setup);
    xhci_ep0_enqueue_data_in(slot_id, DMA(&g_ep0_tmp_buf[0]), want);
    xhci_ep0_enqueue_status(slot_id);
    xhci_ep0_ring_doorbell(base, dboff, slot_id);
    if (!xhci_poll_transfer_complete(rt_base, slot_id) || (g_last_comp != 1 && g_last_comp != 13)) { xhci_ep0_recover_if_stalled(slot_id); return 0; }
    return want;
}

static bool xhci_ep0_get_config_descriptor(uintptr_t base, uint32_t dboff, uintptr_t rt_base,
                                           uint8_t slot_id, uint8_t config_index) {
    const uint16_t max_len = (uint16_t)sizeof(g_ep0_tmp_buf);
    usb_setup_packet_t setup = {
        .bmRequestType = 0x80,
        .bRequest = 6,
        .wValue = (uint16_t)(0x0200 | config_index),
        .wIndex = 0,
        .wLength = 9
    };

    memset(g_ep0_tmp_buf, 0, sizeof(g_ep0_tmp_buf));
    xhci_ep0_enqueue_setup(slot_id, &setup);
    xhci_ep0_enqueue_data_in(slot_id, DMA(&g_ep0_tmp_buf[0]), 9);
    xhci_ep0_enqueue_status(slot_id);
    xhci_ep0_ring_doorbell(base, dboff, slot_id);

    serial_printf("[XHCI] GET_CONFIG header for slot %u\n", slot_id);
    if (!xhci_poll_transfer_complete(rt_base, slot_id)) {
        return false;
    }

    uint8_t *buf = (uint8_t *)&g_ep0_tmp_buf[0];
    uint16_t total = (uint16_t)(buf[2] | (buf[3] << 8));
    uint8_t config_value = buf[5];
    if (total > max_len) {
        total = max_len;
    }

    if (total > 9) {
        setup.wLength = total;
        memset(g_ep0_tmp_buf, 0, sizeof(g_ep0_tmp_buf));
        xhci_ep0_enqueue_setup(slot_id, &setup);
        xhci_ep0_enqueue_data_in(slot_id, DMA(&g_ep0_tmp_buf[0]), total);
        xhci_ep0_enqueue_status(slot_id);
        xhci_ep0_ring_doorbell(base, dboff, slot_id);

        serial_printf("[XHCI] GET_CONFIG full len=%u for slot %u\n", total, slot_id);
        if (!xhci_poll_transfer_complete(rt_base, slot_id)) {
            return false;
        }
        buf = (uint8_t *)&g_ep0_tmp_buf[0];
    }

    serial_printf("[XHCI] Config total length=%u\n", total);

    uint8_t port_index = (uint8_t)(slot_id - 1);                /* devices are tracked by slot, so hub children work like root devices */
    xhci_hid_dev_t *kbd = &g_hid_kbd[port_index];
    xhci_hid_dev_t *mouse = &g_hid_mouse[port_index];
    xhci_msc_dev_t *msc = &g_msc[port_index];

    uint32_t off = 0;
    uint8_t current_proto = 0;
    uint8_t current_class = 0;
    uint8_t current_sub = 0;
    uint8_t current_if_num = 0;
    uint8_t current_alt = 0;
    uint8_t current_hid_role = 0; /* 1=keyboard, 2=pointer */
    uint8_t uasp_in_eps[2] = {0};
    uint8_t uasp_out_eps[2] = {0};
    uint16_t uasp_in_mps[2] = {0};
    uint16_t uasp_out_mps[2] = {0};
    uint8_t uasp_in_count = 0;
    uint8_t uasp_out_count = 0;
    kbd->slot = 0;
    kbd->ep_addr = 0;
    kbd->ep_id = 0;
    kbd->mps = 0;
    kbd->interval = 0;
    kbd->pending = false;
    kbd->configured = false;
    kbd->present = false;
    kbd->ring_index = 0;
    kbd->cycle = 1;
    kbd->interface_num = 0xFF;
    kbd->alt_setting = 0xFF;
    kbd->interface_num = 0xFF;
    kbd->absolute_pointer = false;
    memset(kbd->last_report, 0, sizeof(kbd->last_report));

    mouse->boot = false; mouse->rlen = 0; memset(&mouse->ptr, 0, sizeof mouse->ptr);
    mouse->slot = 0;
    mouse->ep_addr = 0;
    mouse->ep_id = 0;
    mouse->mps = 0;
    mouse->interval = 0;
    mouse->pending = false;
    mouse->configured = false;
    mouse->present = false;
    mouse->ring_index = 0;
    mouse->cycle = 1;
    mouse->interface_num = 0xFF;
    mouse->alt_setting = 0xFF;
    mouse->interface_num = 0xFF;
    mouse->absolute_pointer = false;

    msc->slot = 0;
    msc->bulk_in_ep = 0;
    msc->bulk_out_ep = 0;
    msc->bulk_in_ep_id = 0;
    msc->bulk_out_ep_id = 0;
    msc->bulk_in_mps = 0;
    msc->bulk_out_mps = 0;
    msc->configured = false;
    msc->bot_present = false;
    msc->bot_configured = false;
    msc->bot_in_ep = 0;
    msc->bot_out_ep = 0;
    msc->bot_in_ep_id = 0;
    msc->bot_out_ep_id = 0;
    msc->bot_in_mps = 0;
    msc->bot_out_mps = 0;
    msc->uasp = false;
    msc->uasp_cmd_out_ep = 0;
    msc->uasp_data_out_ep = 0;
    msc->uasp_status_in_ep = 0;
    msc->uasp_data_in_ep = 0;
    msc->uasp_cmd_out_ep_id = 0;
    msc->uasp_data_out_ep_id = 0;
    msc->uasp_status_in_ep_id = 0;
    msc->uasp_data_in_ep_id = 0;
    msc->uasp_cmd_out_mps = 0;
    msc->uasp_data_out_mps = 0;
    msc->uasp_status_in_mps = 0;
    msc->uasp_data_in_mps = 0;
    msc->tag = 1;
    msc->in_ring_index = 0;
    msc->out_ring_index = 0;
    msc->in_cycle = 1;
    msc->out_cycle = 1;
    msc->uasp_cmd_ring_index = 0;
    msc->uasp_data_in_ring_index = 0;
    msc->uasp_data_out_ring_index = 0;
    msc->uasp_status_ring_index = 0;
    msc->uasp_cmd_cycle = 1;
    msc->uasp_data_in_cycle = 1;
    msc->uasp_data_out_cycle = 1;
    msc->uasp_status_cycle = 1;
    msc->max_lun = 1;
    msc->interface_num = 0;
    msc->block_size = 0;
    msc->block_count = 0;
    msc->readonly = false;
    msc->uasp_failed = false;
    msc->present = false;
    memset(msc->lun_valid, 0, sizeof(msc->lun_valid));

    bool found_supported = false;
    xhci_hid_cand_t cand[XHCI_MAX_CANDS]; int cand_n = 0, current_cand = -1;
    memset(cand, 0, sizeof cand);
    bool have_boot_mouse = false;       /* a boot-protocol mouse interface exists: vendor/other HID interfaces (proto 0) are then not the pointer */
    for (uint32_t o = 0; o + 9 <= total && buf[o] >= 2; o += buf[o])
        if (buf[o + 1] == 4 && buf[o] >= 9 && buf[o + 5] == 0x03 && buf[o + 6] == 0x01 && buf[o + 7] == 0x02) have_boot_mouse = true;
    while (off + 1 < total) {
        uint8_t len = buf[off];
        uint8_t type = buf[off + 1];
        if (len < 2) {
            break;
        }
        if (type == 4 && len >= 9) {
            uint8_t cls = buf[off + 5];
            uint8_t sub = buf[off + 6];
            uint8_t proto = buf[off + 7];
            uint8_t if_num = buf[off + 2];
            uint8_t alt = buf[off + 3];
            serial_printf("[XHCI] IF cls=0x%02x sub=0x%02x proto=0x%02x\n", cls, sub, proto);
            current_class = cls;
            current_sub = sub;
            current_proto = proto;
            current_if_num = if_num;
            current_alt = alt;
            current_hid_role = 0;
            current_cand = -1;
            if (cls == 0x08 && (proto == 0x50 || proto == 0x62)) {
                msc->slot = slot_id;
                msc->uasp = (proto == 0x62);
                msc->interface_num = if_num;
                found_supported = true;
            }
            if (cls == 0x03 && sub == 0x01 && (proto == 0x01 || proto == 0x02)) {          /* a boot keyboard or boot mouse */
                bool is_keyboard = (proto == 0x01);
                xhci_hid_dev_t *dev = is_keyboard ? kbd : mouse;
                serial_printf("[XHCI] HID iface cls=0x%02x sub=0x%02x proto=0x%02x kbd=%d\n", cls, sub, proto, is_keyboard);
                if (dev->ep_addr == 0 && dev->interface_num == 0xFF) {
                    dev->slot = slot_id;
                    dev->interface_num = if_num;
                    dev->alt_setting = alt;
                    dev->absolute_pointer = false;
                    dev->boot = true;
                    current_hid_role = is_keyboard ? 1 : 2;
                    found_supported = true;
                }
            } else if (cls == 0x03 && !have_boot_mouse && cand_n < XHCI_MAX_CANDS) {       /* any other HID interface: the pointer if its report descriptor says so */
                cand[cand_n].iface = if_num; cand[cand_n].alt = alt;
                current_cand = cand_n++;
                serial_printf("[XHCI] HID iface cls=0x%02x sub=0x%02x proto=0x%02x: candidate pointer\n", cls, sub, proto);
            }
        }
        if (type == 0x21 && len >= 9) {                                                    /* the HID descriptor: where the report descriptor's length is */
            for (uint32_t k = 0; k < buf[off + 5] && off + 9 + 3 * k <= total; k++) {
                if (buf[off + 6 + 3 * k] != 0x22) continue;
                uint16_t rl = (uint16_t)(buf[off + 7 + 3 * k] | (buf[off + 8 + 3 * k] << 8));
                if (current_cand >= 0) cand[current_cand].rlen = rl;
                else if (current_hid_role == 2) mouse->rlen = rl;
            }
        }
        if (type == 5 && len >= 7) {
            uint8_t ep_addr = buf[off + 2];
            uint8_t attrs = buf[off + 3];
            uint16_t mps = (uint16_t)(buf[off + 4] | (buf[off + 5] << 8));
            uint8_t interval = buf[off + 6];
            uint8_t ep_type = attrs & 0x3;
            if ((ep_addr & 0x80) && ep_type == 3 && current_cand >= 0 && cand[current_cand].ep_addr == 0) {
                cand[current_cand].ep_addr = ep_addr; cand[current_cand].mps = mps; cand[current_cand].interval = interval;
            }
            if ((ep_addr & 0x80) && ep_type == 3 && current_hid_role != 0) {
                xhci_hid_dev_t *dev = (current_hid_role == 1) ? kbd : mouse;
                if (dev->ep_addr == 0 && dev->slot == slot_id &&
                    dev->interface_num == current_if_num &&
                    dev->alt_setting == current_alt) {
                    dev->slot = slot_id;
                    dev->ep_addr = ep_addr;
                    if (current_hid_role == 1 && mps > sizeof(dev->last_report)) {
                        mps = (uint16_t)sizeof(dev->last_report);
                    }
                    dev->mps = mps;
                    dev->interval = interval;
                    dev->ep_id = (uint8_t)(2 * (ep_addr & 0x0F) + 1);
                    dev->pending = false;
                    if (current_hid_role == 1) {
                        memset(dev->last_report, 0, sizeof(dev->last_report));
                    }
                    serial_printf("[XHCI] HID %s%s INT IN ep=0x%02x mps=%u interval=%u\n",
                                  (current_hid_role == 1) ? "kbd" : "mouse",
                                  (dev->absolute_pointer ? "(abs)" : ""),
                                  ep_addr, mps, interval);
                    found_supported = true;
                }
            }
            if (current_class == 0x08 && current_sub == 0x06 && ep_type == 2) {
                found_supported = true;
                if (ep_addr & 0x80) {
                    if (msc->uasp && uasp_in_count < 2) {
                        uasp_in_eps[uasp_in_count] = ep_addr;
                        uasp_in_mps[uasp_in_count] = mps;
                        uasp_in_count++;
                    } else if (!msc->uasp) {
                        msc->bulk_in_ep = ep_addr;
                        msc->bulk_in_mps = mps;
                        msc->bulk_in_ep_id = (uint8_t)(2 * (ep_addr & 0x0F) + 1);
                    }
                    if (current_proto == 0x50) {
                        msc->bot_present = true;
                        msc->bot_in_ep = ep_addr;
                        msc->bot_in_mps = mps;
                        msc->bot_in_ep_id = (uint8_t)(2 * (ep_addr & 0x0F) + 1);
                    }
                } else {
                    if (msc->uasp && uasp_out_count < 2) {
                        uasp_out_eps[uasp_out_count] = ep_addr;
                        uasp_out_mps[uasp_out_count] = mps;
                        uasp_out_count++;
                    } else if (!msc->uasp) {
                        msc->bulk_out_ep = ep_addr;
                        msc->bulk_out_mps = mps;
                        msc->bulk_out_ep_id = (uint8_t)(2 * (ep_addr & 0x0F) + 0);
                    }
                    if (current_proto == 0x50) {
                        msc->bot_present = true;
                        msc->bot_out_ep = ep_addr;
                        msc->bot_out_mps = mps;
                        msc->bot_out_ep_id = (uint8_t)(2 * (ep_addr & 0x0F) + 0);
                    }
                }
                serial_printf("[XHCI] MSC bulk %s ep=0x%02x mps=%u\n",
                              (ep_addr & 0x80) ? "IN" : "OUT", ep_addr, mps);
            }
        }
        off += len;
    }

    if (msc->uasp && uasp_in_count >= 2 && uasp_out_count >= 2) {
        uint8_t in0 = uasp_in_eps[0];
        uint8_t in1 = uasp_in_eps[1];
        uint16_t in0_mps = uasp_in_mps[0];
        uint16_t in1_mps = uasp_in_mps[1];
        uint8_t out0 = uasp_out_eps[0];
        uint8_t out1 = uasp_out_eps[1];
        uint16_t out0_mps = uasp_out_mps[0];
        uint16_t out1_mps = uasp_out_mps[1];

        if ((in1 & 0x0F) < (in0 & 0x0F)) {
            uint8_t t = in0; in0 = in1; in1 = t;
            uint16_t tm = in0_mps; in0_mps = in1_mps; in1_mps = tm;
        }
        if ((out1 & 0x0F) < (out0 & 0x0F)) {
            uint8_t t = out0; out0 = out1; out1 = t;
            uint16_t tm = out0_mps; out0_mps = out1_mps; out1_mps = tm;
        }

        msc->uasp_status_in_ep = in0;
        msc->uasp_status_in_mps = in0_mps;
        msc->uasp_data_in_ep = in1;
        msc->uasp_data_in_mps = in1_mps;
        msc->uasp_cmd_out_ep = out0;
        msc->uasp_cmd_out_mps = out0_mps;
        msc->uasp_data_out_ep = out1;
        msc->uasp_data_out_mps = out1_mps;

        msc->uasp_status_in_ep_id = (uint8_t)(2 * (msc->uasp_status_in_ep & 0x0F) + 1);
        msc->uasp_data_in_ep_id = (uint8_t)(2 * (msc->uasp_data_in_ep & 0x0F) + 1);
        msc->uasp_cmd_out_ep_id = (uint8_t)(2 * (msc->uasp_cmd_out_ep & 0x0F) + 0);
        msc->uasp_data_out_ep_id = (uint8_t)(2 * (msc->uasp_data_out_ep & 0x0F) + 0);

        serial_printf("[XHCI] UASP cmd-out=0x%02x data-out=0x%02x status-in=0x%02x data-in=0x%02x\n",
                      msc->uasp_cmd_out_ep, msc->uasp_data_out_ep,
                      msc->uasp_status_in_ep, msc->uasp_data_in_ep);
    }

    for (int ci = 0; ci < cand_n; ci++) if (cand[ci].ep_addr) found_supported = true;     /* settled once the device is configured and its report descriptors can be read */

    if (!found_supported) {
        return false;
    }

    if (config_value != 0) {
        xhci_ep0_set_configuration(base, dboff, rt_base, slot_id, config_value);
    }

    /* The interfaces that were not boot devices: the first whose report descriptor holds a pointer is the mouse. Media keys, vendor
     * interfaces and the like are left alone (they used to be taken for an absolute pointer). */
    if (mouse->interface_num == 0xFF) {
        for (int ci = 0; ci < cand_n; ci++) {
            xhci_hid_cand_t *c = &cand[ci];
            hid_pointer_t hp;
            if (!c->ep_addr) continue;
            uint32_t n = xhci_ep0_get_report_descriptor(base, dboff, rt_base, slot_id, c->iface, c->rlen);
            if (!n || !HidReport_ParsePointer((const uint8_t *)g_ep0_tmp_buf, n, &hp)) continue;
            mouse->slot = slot_id; mouse->interface_num = c->iface; mouse->alt_setting = c->alt;
            mouse->ep_addr = c->ep_addr; mouse->mps = c->mps; mouse->interval = c->interval;
            mouse->ep_id = (uint8_t)(2 * (c->ep_addr & 0x0F) + 1);
            mouse->pending = false; mouse->boot = false; mouse->ptr = hp; mouse->absolute_pointer = hp.absolute;
            serial_printf("[XHCI] HID pointer from report descriptor: iface %u id=%u abs=%d buttons=%u x=%u:%u y=%u:%u wheel=%u\n",
                          c->iface, hp.report_id, hp.absolute, hp.buttons, hp.x.off, hp.x.size, hp.y.off, hp.y.size, hp.wheel.size);
            found_supported = true;
            break;
        }
    }

    if (kbd->interface_num != 0xFF && kbd->alt_setting != 0xFF) {
        xhci_ep0_set_interface(base, dboff, rt_base, slot_id, kbd->interface_num, kbd->alt_setting);
        /* Request boot protocol for keyboards */
        xhci_ep0_set_protocol(base, dboff, rt_base, slot_id, kbd->interface_num, 0);
        xhci_ep0_set_idle(base, dboff, rt_base, slot_id, kbd->interface_num); xhci_ep0_recover_if_stalled(slot_id);
        xhci_ep0_set_leds_off(base, dboff, rt_base, slot_id, kbd->interface_num); xhci_ep0_recover_if_stalled(slot_id);
    }
    if (mouse->interface_num != 0xFF && mouse->alt_setting != 0xFF) {
        xhci_ep0_set_interface(base, dboff, rt_base, slot_id, mouse->interface_num, mouse->alt_setting);
        /* A mouse starts in report protocol, where gaming mice use report IDs and 16-bit axes: ask for the 3-byte boot format. If it
         * refuses, its report descriptor says what it sends instead. */
        if (mouse->boot) {
            bool ok = xhci_ep0_set_protocol(base, dboff, rt_base, slot_id, mouse->interface_num, 0) && (g_last_comp == 1 || g_last_comp == 13);
            if (!ok) {
                hid_pointer_t hp;
                xhci_ep0_recover_if_stalled(slot_id);
                uint32_t n = xhci_ep0_get_report_descriptor(base, dboff, rt_base, slot_id, mouse->interface_num, mouse->rlen);
                if (n && HidReport_ParsePointer((const uint8_t *)g_ep0_tmp_buf, n, &hp)) {
                    mouse->boot = false; mouse->ptr = hp; mouse->absolute_pointer = hp.absolute;
                    serial_puts("[XHCI] mouse refused SET_PROTOCOL: using its report descriptor\n");
                }
            }
        }
        xhci_ep0_set_idle(base, dboff, rt_base, slot_id, mouse->interface_num); xhci_ep0_recover_if_stalled(slot_id);
    }

    if (kbd->ep_id != 0 && kbd->slot == slot_id) {
        memset(g_input_ctx, 0, sizeof(g_input_ctx));
        /* Copy output Slot Context into input context so speed/port are preserved */
        {
            uint32_t ctx_dwords = g_ctx_size / 4;
            uint32_t *out_slot = &g_dev_ctx[slot_id - 1][0];
            uint32_t *in_slot = &g_input_ctx[ctx_dwords * 1];
            for (uint32_t ci = 0; ci < ctx_dwords; ci++) {
                in_slot[ci] = out_slot[ci];
            }
        }
        xhci_build_hid_endpoint_context(kbd->ep_id, kbd->mps,
                                        xhci_hid_interval(g_slot_speed[slot_id - 1], kbd->interval), kbd->ring);
        kbd->configured = xhci_configure_endpoint(base, dboff, rt_base, slot_id);
        if (kbd->configured) {
            kbd->present = true;
            serial_printf("[XHCI] HID keyboard connected (port %u)\n", kbd->port);
        }
    }

    if (mouse->ep_id != 0 && mouse->slot == slot_id) {
        serial_printf("[XHCI] Configuring mouse ep_id=%u slot=%u abs=%d\n",
                      mouse->ep_id, mouse->slot, mouse->absolute_pointer);
        memset(g_input_ctx, 0, sizeof(g_input_ctx));
        /* Copy output Slot Context into input context so speed/port are preserved */
        {
            uint32_t ctx_dwords = g_ctx_size / 4;
            uint32_t *out_slot = &g_dev_ctx[slot_id - 1][0];
            uint32_t *in_slot = &g_input_ctx[ctx_dwords * 1];
            for (uint32_t ci = 0; ci < ctx_dwords; ci++) {
                in_slot[ci] = out_slot[ci];
            }
        }
        xhci_build_hid_endpoint_context(mouse->ep_id, mouse->mps,
                                        xhci_hid_interval(g_slot_speed[slot_id - 1], mouse->interval), mouse->ring);
        mouse->configured = xhci_configure_endpoint(base, dboff, rt_base, slot_id);
        if (mouse->configured) {
            mouse->present = true;
            serial_printf("[XHCI] HID mouse connected (port %u) abs=%d\n",
                          mouse->port, mouse->absolute_pointer);
        } else {
            serial_puts("[XHCI] HID mouse configure_endpoint FAILED\n");
        }
    } else if (mouse->ep_id == 0) {
        serial_printf("[XHCI] No mouse endpoint found for slot %u\n", slot_id);
    }

    if (msc->uasp && msc->uasp_cmd_out_ep_id && msc->uasp_data_out_ep_id &&
        msc->uasp_status_in_ep_id && msc->uasp_data_in_ep_id && msc->slot == slot_id) {
        memset(g_input_ctx, 0, sizeof(g_input_ctx));
        xhci_build_bulk_endpoint_context(msc->uasp_cmd_out_ep_id, msc->uasp_cmd_out_mps, 2,
                                         MSC_UASP_CMD_RING(msc));
        xhci_build_bulk_endpoint_context(msc->uasp_data_out_ep_id, msc->uasp_data_out_mps, 2,
                                         MSC_UASP_DATA_OUT_RING(msc));
        xhci_build_bulk_endpoint_context(msc->uasp_status_in_ep_id, msc->uasp_status_in_mps, 6,
                                         MSC_UASP_STATUS_RING(msc));
        xhci_build_bulk_endpoint_context(msc->uasp_data_in_ep_id, msc->uasp_data_in_mps, 6,
                                         MSC_UASP_DATA_IN_RING(msc));
        msc->configured = xhci_configure_endpoint(base, dboff, rt_base, slot_id);
        if (msc->configured) {
            serial_puts("[XHCI] UASP endpoints configured\n");
            msc->max_lun = 1;
            msc->present = true;
            xhci_msc_smoke_test(msc, base, dboff, rt_base);
            g_msc_last_luns[port_index] = xhci_msc_get_lun_count_dev(msc);
            xhci_msc_fire_events(port_index, true);
        }
    } else if (!msc->uasp && msc->bulk_in_ep_id != 0 && msc->bulk_out_ep_id != 0 &&
               msc->slot == slot_id) {
        memset(g_input_ctx, 0, sizeof(g_input_ctx));
        xhci_build_bulk_endpoint_context(msc->bulk_out_ep_id, msc->bulk_out_mps, 2,
                                         MSC_OUT_RING(msc));
        xhci_build_bulk_endpoint_context(msc->bulk_in_ep_id, msc->bulk_in_mps, 6,
                                         MSC_IN_RING(msc));
        msc->configured = xhci_configure_endpoint(base, dboff, rt_base, slot_id);
        if (msc->configured) {
            serial_puts("[XHCI] MSC endpoints configured\n");
            msc->max_lun = 1;
            msc->present = true;
            xhci_msc_get_max_lun(msc, base, dboff, rt_base, slot_id);
            xhci_msc_smoke_test(msc, base, dboff, rt_base);
            g_msc_last_luns[port_index] = xhci_msc_get_lun_count_dev(msc);
            xhci_msc_fire_events(port_index, true);
        }
    } else if (msc->bot_present && msc->slot == slot_id) {
        if (xhci_msc_configure_bot(msc, base, dboff, rt_base)) {
            msc->max_lun = 1;
            msc->present = true;
            xhci_msc_get_max_lun(msc, base, dboff, rt_base, slot_id);
            xhci_msc_smoke_test(msc, base, dboff, rt_base);
            g_msc_last_luns[port_index] = xhci_msc_get_lun_count_dev(msc);
            xhci_msc_fire_events(port_index, true);
        }
    }

    return true;
}

static void xhci_hid_enqueue_interrupt_in(xhci_hid_dev_t *dev, uintptr_t buf, uint32_t len) {
    /* Insert Link TRB to wrap around before writing data at end of ring */
    if (dev->ring_index >= 31) {
        xhci_trb_t *link = &dev->ring[dev->ring_index];
        link->dword0 = (uint32_t)(DMA(&dev->ring[0]) & 0xFFFFFFFFu);
        link->dword1 = 0;
        link->dword2 = 0;
        link->dword3 = (6u << XHCI_TRB_TYPE_SHIFT) |
                       (dev->cycle ? XHCI_TRB_CYCLE : 0) |
                       (1u << 1); /* Toggle Cycle bit */
        dev->ring_index = 0;
        dev->cycle ^= 1;
    }

    /* Enqueue the actual Normal TRB */
    xhci_trb_t *trb = &dev->ring[dev->ring_index++];
    trb->dword0 = (uint32_t)(buf & 0xFFFFFFFFu);
    trb->dword1 = 0;
    trb->dword2 = len;
    trb->dword3 = (XHCI_TRB_TYPE_NORMAL << XHCI_TRB_TYPE_SHIFT) |
                  XHCI_TRB_IOC |
                  (dev->cycle ? XHCI_TRB_CYCLE : 0);
}

static void xhci_msc_enqueue_out(xhci_msc_dev_t *dev, uintptr_t buf, uint32_t len) {
    xhci_trb_t *trb = &MSC_OUT_RING(dev)[dev->out_ring_index++];
    trb->dword0 = (uint32_t)(buf & 0xFFFFFFFFu);
    trb->dword1 = 0;
    trb->dword2 = len;
    trb->dword3 = (XHCI_TRB_TYPE_NORMAL << XHCI_TRB_TYPE_SHIFT) |
                  XHCI_TRB_IOC |
                  (dev->out_cycle ? XHCI_TRB_CYCLE : 0);

    if (dev->out_ring_index >= 31) {
        xhci_trb_t *link = &MSC_OUT_RING(dev)[dev->out_ring_index++];
        link->dword0 = (uint32_t)(DMA(&MSC_OUT_RING(dev)[0]) & 0xFFFFFFFFu);
        link->dword1 = 0;
        link->dword2 = 0;
        link->dword3 = (6u << XHCI_TRB_TYPE_SHIFT) | (dev->out_cycle ? XHCI_TRB_CYCLE : 0) | (1u << 1);
        dev->out_ring_index = 0;
        dev->out_cycle ^= 1;
    }
}

static void xhci_msc_enqueue_in(xhci_msc_dev_t *dev, uintptr_t buf, uint32_t len) {
    xhci_trb_t *trb = &MSC_IN_RING(dev)[dev->in_ring_index++];
    trb->dword0 = (uint32_t)(buf & 0xFFFFFFFFu);
    trb->dword1 = 0;
    trb->dword2 = len;
    trb->dword3 = (XHCI_TRB_TYPE_NORMAL << XHCI_TRB_TYPE_SHIFT) |
                  XHCI_TRB_IOC |
                  (dev->in_cycle ? XHCI_TRB_CYCLE : 0);

    if (dev->in_ring_index >= 31) {
        xhci_trb_t *link = &MSC_IN_RING(dev)[dev->in_ring_index++];
        link->dword0 = (uint32_t)(DMA(&MSC_IN_RING(dev)[0]) & 0xFFFFFFFFu);
        link->dword1 = 0;
        link->dword2 = 0;
        link->dword3 = (6u << XHCI_TRB_TYPE_SHIFT) | (dev->in_cycle ? XHCI_TRB_CYCLE : 0) | (1u << 1);
        dev->in_ring_index = 0;
        dev->in_cycle ^= 1;
    }
}

static void xhci_uasp_enqueue_cmd(xhci_msc_dev_t *dev, uintptr_t buf, uint32_t len) {
    xhci_trb_t *trb = &MSC_UASP_CMD_RING(dev)[dev->uasp_cmd_ring_index++];
    trb->dword0 = (uint32_t)(buf & 0xFFFFFFFFu);
    trb->dword1 = 0;
    trb->dword2 = len;
    trb->dword3 = (XHCI_TRB_TYPE_NORMAL << XHCI_TRB_TYPE_SHIFT) |
                  XHCI_TRB_IOC |
                  (dev->uasp_cmd_cycle ? XHCI_TRB_CYCLE : 0);

    if (dev->uasp_cmd_ring_index >= 31) {
        xhci_trb_t *link = &MSC_UASP_CMD_RING(dev)[dev->uasp_cmd_ring_index++];
        link->dword0 = (uint32_t)(DMA(&MSC_UASP_CMD_RING(dev)[0]) & 0xFFFFFFFFu);
        link->dword1 = 0;
        link->dword2 = 0;
        link->dword3 = (6u << XHCI_TRB_TYPE_SHIFT) | (dev->uasp_cmd_cycle ? XHCI_TRB_CYCLE : 0) | (1u << 1);
        dev->uasp_cmd_ring_index = 0;
        dev->uasp_cmd_cycle ^= 1;
    }
}

static void xhci_uasp_enqueue_data_in(xhci_msc_dev_t *dev, uintptr_t buf, uint32_t len) {
    xhci_trb_t *trb = &MSC_UASP_DATA_IN_RING(dev)[dev->uasp_data_in_ring_index++];
    trb->dword0 = (uint32_t)(buf & 0xFFFFFFFFu);
    trb->dword1 = 0;
    trb->dword2 = len;
    trb->dword3 = (XHCI_TRB_TYPE_NORMAL << XHCI_TRB_TYPE_SHIFT) |
                  XHCI_TRB_IOC |
                  (dev->uasp_data_in_cycle ? XHCI_TRB_CYCLE : 0);

    if (dev->uasp_data_in_ring_index >= 31) {
        xhci_trb_t *link = &MSC_UASP_DATA_IN_RING(dev)[dev->uasp_data_in_ring_index++];
        link->dword0 = (uint32_t)(DMA(&MSC_UASP_DATA_IN_RING(dev)[0]) & 0xFFFFFFFFu);
        link->dword1 = 0;
        link->dword2 = 0;
        link->dword3 = (6u << XHCI_TRB_TYPE_SHIFT) | (dev->uasp_data_in_cycle ? XHCI_TRB_CYCLE : 0) | (1u << 1);
        dev->uasp_data_in_ring_index = 0;
        dev->uasp_data_in_cycle ^= 1;
    }
}

static void xhci_uasp_enqueue_data_out(xhci_msc_dev_t *dev, uintptr_t buf, uint32_t len) {
    xhci_trb_t *trb = &MSC_UASP_DATA_OUT_RING(dev)[dev->uasp_data_out_ring_index++];
    trb->dword0 = (uint32_t)(buf & 0xFFFFFFFFu);
    trb->dword1 = 0;
    trb->dword2 = len;
    trb->dword3 = (XHCI_TRB_TYPE_NORMAL << XHCI_TRB_TYPE_SHIFT) |
                  XHCI_TRB_IOC |
                  (dev->uasp_data_out_cycle ? XHCI_TRB_CYCLE : 0);

    if (dev->uasp_data_out_ring_index >= 31) {
        xhci_trb_t *link = &MSC_UASP_DATA_OUT_RING(dev)[dev->uasp_data_out_ring_index++];
        link->dword0 = (uint32_t)(DMA(&MSC_UASP_DATA_OUT_RING(dev)[0]) & 0xFFFFFFFFu);
        link->dword1 = 0;
        link->dword2 = 0;
        link->dword3 = (6u << XHCI_TRB_TYPE_SHIFT) | (dev->uasp_data_out_cycle ? XHCI_TRB_CYCLE : 0) | (1u << 1);
        dev->uasp_data_out_ring_index = 0;
        dev->uasp_data_out_cycle ^= 1;
    }
}

static void xhci_uasp_enqueue_status(xhci_msc_dev_t *dev, uintptr_t buf, uint32_t len) {
    xhci_trb_t *trb = &MSC_UASP_STATUS_RING(dev)[dev->uasp_status_ring_index++];
    trb->dword0 = (uint32_t)(buf & 0xFFFFFFFFu);
    trb->dword1 = 0;
    trb->dword2 = len;
    trb->dword3 = (XHCI_TRB_TYPE_NORMAL << XHCI_TRB_TYPE_SHIFT) |
                  XHCI_TRB_IOC |
                  (dev->uasp_status_cycle ? XHCI_TRB_CYCLE : 0);

    if (dev->uasp_status_ring_index >= 31) {
        xhci_trb_t *link = &MSC_UASP_STATUS_RING(dev)[dev->uasp_status_ring_index++];
        link->dword0 = (uint32_t)(DMA(&MSC_UASP_STATUS_RING(dev)[0]) & 0xFFFFFFFFu);
        link->dword1 = 0;
        link->dword2 = 0;
        link->dword3 = (6u << XHCI_TRB_TYPE_SHIFT) | (dev->uasp_status_cycle ? XHCI_TRB_CYCLE : 0) | (1u << 1);
        dev->uasp_status_ring_index = 0;
        dev->uasp_status_cycle ^= 1;
    }
}


static void xhci_handle_hid_keyboard(xhci_hid_dev_t *dev, const uint8_t *report);
static void xhci_handle_hid_mouse(xhci_hid_dev_t *dev, const uint8_t *report, uint32_t len) {
    if (dev && !dev->boot && dev->ptr.valid) {                                    /* laid out by its report descriptor */
        const hid_pointer_t *p = &dev->ptr;
        if (len < 1 || (p->report_id && report[0] != p->report_id)) return;       /* another report of the same interface */
        uint8_t buttons = HidReport_Buttons(report, len, p);
        if (p->absolute && desk_width > 0 && desk_height > 0) {
            int32_t x = HidReport_Field(report, len, p, &p->x), y = HidReport_Field(report, len, p, &p->y);
            int32_t xr = p->x_max - p->x_min, yr = p->y_max - p->y_min;
            if (xr <= 0 || yr <= 0) return;
            int32_t sx = (int32_t)(((int64_t)(x - p->x_min) * (desk_width - 1) + xr / 2) / xr);
            int32_t sy = (int32_t)(((int64_t)(y - p->y_min) * (desk_height - 1) + yr / 2) / yr);
            UpdateMouseStateAbsolute((SInt16)sx, (SInt16)sy, buttons);
        } else {
            int32_t dx = HidReport_Field(report, len, p, &p->x), dy = HidReport_Field(report, len, p, &p->y);
            if (dx > 32767) { dx = 32767; } else if (dx < -32767) { dx = -32767; }
            if (dy > 32767) { dy = 32767; } else if (dy < -32767) { dy = -32767; }
            UpdateMouseStateDelta((SInt16)dx, (SInt16)-dy, buttons);
        }
        int32_t wheel = HidReport_Field(report, len, p, &p->wheel), pan = HidReport_Field(report, len, p, &p->pan);
        if (wheel) ProcessScrollWheelEvent(0, (SInt16)-wheel, GetModifierState(), TickCount());
        if (pan) ProcessScrollWheelEvent((SInt16)pan, 0, GetModifierState(), TickCount());
        return;
    }
    if (len < 3) {
        return;
    }
    uint32_t offset = 0;

    uint8_t buttons = report[offset + 0] & 0x1F;
    {
        int16_t dx = (int8_t)report[offset + 1];
        int16_t dy = (int8_t)report[offset + 2];
        UpdateMouseStateDelta(dx, -dy, buttons);
    }

    if (len >= 4 + offset) {
        int8_t wheel = (int8_t)report[3 + offset];
        if (wheel != 0) {
            UInt16 mods = GetModifierState();
            ProcessScrollWheelEvent(0, (SInt16)-wheel, mods, TickCount());
        }
    }
    if (len >= 5 + offset) {
        int8_t pan = (int8_t)report[4 + offset];
        if (pan != 0) {
            UInt16 mods = GetModifierState();
            ProcessScrollWheelEvent((SInt16)pan, 0, mods, TickCount());
        }
    }
}

/* One report's length: the endpoint's packet size (without the high-speed extra-transaction bits), never more than the buffer holds. */
static uint32_t xhci_hid_xfer_len(const xhci_hid_dev_t *dev) {
    uint32_t n = dev->mps & 0x7FFu;
    return n > sizeof(((xhci_hid_io_t *)0)->buf) ? (uint32_t)sizeof(((xhci_hid_io_t *)0)->buf) : n;
}

static void xhci_hid_submit(uintptr_t base, uint32_t dboff, xhci_hid_dev_t *dev) {
    if (!dev->configured || dev->pending || dev->slot == 0 || dev->ep_id == 0 || dev->mps == 0) {
        return;
    }

    xhci_hid_enqueue_interrupt_in(dev, DMA(dev->buf), xhci_hid_xfer_len(dev));
    mmio_write32(base + dboff, XHCI_DB0 + (uint32_t)dev->slot * 4, dev->ep_id);
    dev->pending = true;
    dev->pending_tick = TickCount();
}

/* A transfer event from a keyboard's or mouse's interrupt endpoint (slot and endpoint both match). */
static xhci_hid_dev_t *xhci_hid_for_event(const xhci_trb_t *e) {
    if (xhci_evt_type(e) != XHCI_TRB_TYPE_EVT_TRANSFER) return NULL;
    uint8_t slot = (uint8_t)((e->dword3 >> 24) & 0xFF), ep = (uint8_t)((e->dword3 >> 16) & 0x1F);
    xhci_hid_dev_t *d = xhci_hid_find_by_slot(g_hid_kbd, slot);
    if (d && d->ep_id == ep) return d;
    d = xhci_hid_find_by_slot(g_hid_mouse, slot);
    if (d && d->ep_id == ep) return d;
    return NULL;
}

static bool xhci_is_hid_event(const xhci_trb_t *e) { return xhci_hid_for_event(e) != NULL; }

static void xhci_route_event(const xhci_trb_t *e) {
    xhci_hid_dev_t *d = xhci_hid_for_event(e);
    if (!d) return;                                     /* port-status changes are picked up by the hot-plug scan of PORTSC */
    uint32_t comp = (e->dword2 >> 24) & 0xFF;
    d->pending = false;
    if (comp == 1 || comp == 13) {
        if (xhci_hid_find_by_slot(g_hid_kbd, d->slot) == d) xhci_handle_hid_keyboard(d, (const uint8_t *)d->buf);
        else { uint32_t got = xhci_hid_xfer_len(d), res = e->dword2 & 0xFFFFFFu; xhci_handle_hid_mouse(d, (const uint8_t *)d->buf, res < got ? got - res : got); }
    } else {
        serial_printf("[XHCI] HID report error: slot=%u code=%u\n", d->slot, comp);
    }
    xhci_hid_submit(g_xhci_base, g_xhci_dboff, d);       /* re-arm at once so the pipe never goes dry */
}

static void xhci_hid_poll_events(uintptr_t rt_base) {
    (void)rt_base;
    xhci_trb_t e;
    for (int i = 0; i < XHCI_EVQ_LEN && xhci_take_event(&e); i++) xhci_route_event(&e);
}

/* The controller's MSI: copy its events off the ring and acknowledge. Nothing else happens in interrupt context. */
static void xhci_msi_handler(uint8_t irq) {
    int k = (int)irq - MSI_IRQ_XHCI0;
    if (k < 0 || k >= XHCI_MAX_CTL) return;
    xhci_ctl_t *cc = &g_ctls[k];
    if (!cc->msi || !cc->xhci_rt_base) return;
    static uint8_t announced;                                                       /* once per controller: proof the interrupt arrives */
    if (!(announced & (1u << k))) { announced |= (uint8_t)(1u << k); serial_printf("[XHCI] controller %d: first MSI received\n", k); }
    mmio_write32(cc->xhci_base + cc->xhci_cap_len, XHCI_USBSTS, XHCI_STS_EINT);    /* write 1 to clear */
    mmio_write32(cc->xhci_rt_base, XHCI_RT_IMAN, 0x3);                             /* interrupt pending cleared, interrupts stay enabled */
    xhci_drain_ring(cc);
}

/* A bulk endpoint that stalled (completion code 6) is halted in the CONTROLLER until the host resets it; telling the device (CLEAR_FEATURE
 * ENDPOINT_HALT) is only half of it. The controller's dequeue pointer is wherever it stopped, so the ring is restarted from its first slot
 * with Reset Endpoint + Set TR Dequeue Pointer, and the old entries are wiped (they carry the cycle bit the restarted ring will use, and
 * would otherwise look like fresh work). */
static void xhci_ep_restart_ring(uint8_t slot_id, uint8_t dci, xhci_trb_t *ring, uint32_t entries) {
    xhci_trb_t *trb = &g_cmd_ring[g_cmd_ring_index++];
    trb->dword0 = 0; trb->dword1 = 0; trb->dword2 = 0;
    trb->dword3 = (14u << XHCI_TRB_TYPE_SHIFT) | ((uint32_t)dci << 16) | ((uint32_t)slot_id << 24) | (g_cmd_cycle ? XHCI_TRB_CYCLE : 0);      /* Reset Endpoint */
    xhci_cmd_wrap_check();
    xhci_ring_doorbell(g_xhci_base, g_xhci_dboff, 0);
    xhci_poll_cmd_complete(g_xhci_rt_base, NULL);
    memset(ring, 0, entries * sizeof(xhci_trb_t));
    uintptr_t dq = DMA(&ring[0]);
    trb = &g_cmd_ring[g_cmd_ring_index++];
    trb->dword0 = (uint32_t)(dq & 0xFFFFFFF0u) | 1u; trb->dword1 = (uint32_t)((uint64_t)dq >> 32); trb->dword2 = 0;
    trb->dword3 = (16u << XHCI_TRB_TYPE_SHIFT) | ((uint32_t)dci << 16) | ((uint32_t)slot_id << 24) | (g_cmd_cycle ? XHCI_TRB_CYCLE : 0);        /* Set TR Dequeue Pointer */
    xhci_cmd_wrap_check();
    xhci_ring_doorbell(g_xhci_base, g_xhci_dboff, 0);
    xhci_poll_cmd_complete(g_xhci_rt_base, NULL);
}

static void xhci_msc_unstall(xhci_msc_dev_t *dev, uintptr_t base, uint32_t dboff, uintptr_t rt_base, bool in) {
    uint8_t ep = in ? dev->bulk_in_ep : dev->bulk_out_ep;
    serial_printf("[XHCI] MSC bulk %s endpoint stalled: clearing\n", in ? "IN" : "OUT");
    if (ep) xhci_ep0_clear_halt(base, dboff, rt_base, dev->slot, ep);
    if (in) { dev->in_ring_index = 0; dev->in_cycle = 1; xhci_ep_restart_ring(dev->slot, dev->bulk_in_ep_id, MSC_IN_RING(dev), 32); }
    else    { dev->out_ring_index = 0; dev->out_cycle = 1; xhci_ep_restart_ring(dev->slot, dev->bulk_out_ep_id, MSC_OUT_RING(dev), 32); }
}

static bool xhci_msc_bulk_transfer(xhci_msc_dev_t *dev, uintptr_t base, uint32_t dboff,
                                   uintptr_t rt_base, bool in, const void *buf, uint32_t len) {
    if (!dev || !dev->configured) {
        return false;
    }
    if (in) {
        xhci_msc_enqueue_in(dev, DMA(buf), len);
        mmio_write32(base + dboff, XHCI_DB0 + (uint32_t)dev->slot * 4, dev->bulk_in_ep_id);
    } else {
        xhci_msc_enqueue_out(dev, DMA(buf), len);
        mmio_write32(base + dboff, XHCI_DB0 + (uint32_t)dev->slot * 4, dev->bulk_out_ep_id);
    }
    if (!xhci_poll_transfer_complete(rt_base, dev->slot)) return false;
    if (g_last_comp == 6) {                       /* a stall: Linux clears it and goes on to the status stage, and so do we */
        xhci_msc_unstall(dev, base, dboff, rt_base, in);
        return true;
    }
    return g_last_comp == 1 || g_last_comp == 13; /* success, or a short packet; anything else (bus error, babble) is a failure */
}

static bool xhci_uasp_transfer_cmd(xhci_msc_dev_t *dev, uintptr_t base, uint32_t dboff,
                                   uintptr_t rt_base, const void *buf, uint32_t len) {
    if (!dev || !dev->configured || !dev->uasp_cmd_out_ep_id) {
        return false;
    }
    xhci_uasp_enqueue_cmd(dev, DMA(buf), len);
    mmio_write32(base + dboff, XHCI_DB0 + (uint32_t)dev->slot * 4, dev->uasp_cmd_out_ep_id);
    return xhci_poll_transfer_complete(rt_base, dev->slot);
}

static bool xhci_uasp_transfer_data(xhci_msc_dev_t *dev, uintptr_t base, uint32_t dboff,
                                    uintptr_t rt_base, bool in, const void *buf, uint32_t len) {
    if (!dev || !dev->configured) {
        return false;
    }
    if (in) {
        if (!dev->uasp_data_in_ep_id) {
            return false;
        }
        xhci_uasp_enqueue_data_in(dev, DMA(buf), len);
        mmio_write32(base + dboff, XHCI_DB0 + (uint32_t)dev->slot * 4, dev->uasp_data_in_ep_id);
    } else {
        if (!dev->uasp_data_out_ep_id) {
            return false;
        }
        xhci_uasp_enqueue_data_out(dev, DMA(buf), len);
        mmio_write32(base + dboff, XHCI_DB0 + (uint32_t)dev->slot * 4, dev->uasp_data_out_ep_id);
    }
    return xhci_poll_transfer_complete(rt_base, dev->slot);
}

static bool xhci_uasp_transfer_status(xhci_msc_dev_t *dev, uintptr_t base, uint32_t dboff,
                                      uintptr_t rt_base, void *buf, uint32_t len) {
    if (!dev || !dev->configured || !dev->uasp_status_in_ep_id) {
        return false;
    }
    xhci_uasp_enqueue_status(dev, DMA(buf), len);
    mmio_write32(base + dboff, XHCI_DB0 + (uint32_t)dev->slot * 4, dev->uasp_status_in_ep_id);
    return xhci_poll_transfer_complete(rt_base, dev->slot);
}

static bool xhci_msc_send_cbw(xhci_msc_dev_t *dev, uintptr_t base, uint32_t dboff,
                              uintptr_t rt_base, uint8_t lun, uint8_t *cb, uint8_t cb_len,
                              uint32_t data_len, bool data_in) {
    uint8_t *cbw = MSC_CBW(dev);
    memset(cbw, 0, 31);
    cbw[0] = 'U';
    cbw[1] = 'S';
    cbw[2] = 'B';
    cbw[3] = 'C';
    uint32_t tag = dev->tag++;
    cbw[4] = (uint8_t)(tag & 0xFF);
    cbw[5] = (uint8_t)((tag >> 8) & 0xFF);
    cbw[6] = (uint8_t)((tag >> 16) & 0xFF);
    cbw[7] = (uint8_t)((tag >> 24) & 0xFF);
    cbw[8] = (uint8_t)(data_len & 0xFF);
    cbw[9] = (uint8_t)((data_len >> 8) & 0xFF);
    cbw[10] = (uint8_t)((data_len >> 16) & 0xFF);
    cbw[11] = (uint8_t)((data_len >> 24) & 0xFF);
    cbw[12] = data_in ? 0x80 : 0x00;
    cbw[13] = lun;
    cbw[14] = cb_len;
    memcpy(&cbw[15], cb, cb_len);

    return xhci_msc_bulk_transfer(dev, base, dboff, rt_base, false, cbw, 31);
}

static bool xhci_msc_recv_csw(xhci_msc_dev_t *dev, uintptr_t base, uint32_t dboff,
                              uintptr_t rt_base) {
    uint8_t *csw = MSC_CSW(dev);
    if (!xhci_msc_bulk_transfer(dev, base, dboff, rt_base, true, csw, 13)) {
        return false;
    }
    if (csw[0] != 'U' || csw[1] != 'S' || csw[2] != 'B' || csw[3] != 'S') {
        serial_puts("[XHCI] MSC CSW bad signature\n");
        return false;
    }
    {   uint32_t t = (uint32_t)csw[4] | ((uint32_t)csw[5] << 8) | ((uint32_t)csw[6] << 16) | ((uint32_t)csw[7] << 24);
        if (t != dev->tag - 1) {                 /* the status of some other command: out of step with the device, so the caller recovers */
            serial_printf("[XHCI] MSC CSW tag mismatch (got %u, expected %u)\n", t, dev->tag - 1);
            return false;
        }
    }
    dev->last_status = csw[12];
    if (dev->last_status != 0) {
        serial_printf("[XHCI] MSC CSW status=%u\n", dev->last_status);
        return false;
    }
    return true;
}

static void xhci_msc_parse_sense(xhci_msc_dev_t *dev, const uint8_t *buf, uint32_t len) {
    if (!buf || len < 14) {
        return;
    }
    if ((buf[0] & 0x7F) != 0x70 && (buf[0] & 0x7F) != 0x71) {
        return;
    }
    dev->last_sense_key = buf[2] & 0x0F;
    dev->last_asc = buf[12];
    dev->last_ascq = buf[13];
}

static void xhci_msc_delay_ticks(uint32_t ticks) {
    uint32_t start = TickCount();
    while ((TickCount() - start) < ticks) {
        /* busy wait */
    }
}

static bool xhci_msc_request_sense_bot(xhci_msc_dev_t *dev, uintptr_t base, uint32_t dboff,
                                       uintptr_t rt_base, uint8_t lun) {
    uint8_t cb[16];
    memset(cb, 0, sizeof(cb));
    cb[0] = 0x03; /* REQUEST SENSE */
    cb[4] = 18;
    if (!xhci_msc_send_cbw(dev, base, dboff, rt_base, lun, cb, 6, 18, true)) {
        return false;
    }
    if (!xhci_msc_bulk_transfer(dev, base, dboff, rt_base, true, MSC_DATA(dev), 18)) {
        return false;
    }
    if (!xhci_msc_recv_csw(dev, base, dboff, rt_base)) {
        return false;
    }
    xhci_msc_parse_sense(dev, (const uint8_t *)MSC_DATA(dev), 18);
    return true;
}

static bool xhci_msc_recover_bot(xhci_msc_dev_t *dev, uintptr_t base, uint32_t dboff,
                                 uintptr_t rt_base) {
    if (!dev || dev->slot == 0) {
        return false;
    }
    if (!xhci_ep0_mass_storage_reset(dev, base, dboff, rt_base)) {
        return false;
    }
    if (dev->bulk_in_ep) {
        xhci_ep0_clear_halt(base, dboff, rt_base, dev->slot, dev->bulk_in_ep);
    }
    if (dev->bulk_out_ep) {
        xhci_ep0_clear_halt(base, dboff, rt_base, dev->slot, dev->bulk_out_ep);
    }
    if (dev->bot_in_ep) {
        xhci_ep0_clear_halt(base, dboff, rt_base, dev->slot, dev->bot_in_ep);
    }
    if (dev->bot_out_ep) {
        xhci_ep0_clear_halt(base, dboff, rt_base, dev->slot, dev->bot_out_ep);
    }
    dev->in_ring_index = 0;
    dev->out_ring_index = 0;
    dev->in_cycle = 1;
    dev->out_cycle = 1;
    xhci_ep_restart_ring(dev->slot, dev->bulk_in_ep_id, MSC_IN_RING(dev), 32);       /* the controller's pointers back to the start too */
    xhci_ep_restart_ring(dev->slot, dev->bulk_out_ep_id, MSC_OUT_RING(dev), 32);
    return true;
}

static bool xhci_msc_request_sense_uasp(xhci_msc_dev_t *dev, uint8_t lun) {
    uint8_t cb[16];
    memset(cb, 0, sizeof(cb));
    cb[0] = 0x03; /* REQUEST SENSE */
    cb[4] = 18;
    if (!xhci_uasp_exec_scsi(dev, lun, cb, 6, MSC_DATA(dev), 18, true)) {
        return false;
    }
    xhci_msc_parse_sense(dev, (const uint8_t *)MSC_DATA(dev), 18);
    return true;
}

static void xhci_msc_log_sense(xhci_msc_dev_t *dev, const char *prefix) {
    if (!prefix) {
        prefix = "MSC";
    }
    serial_printf("[XHCI] %s sense key=0x%02x asc=0x%02x ascq=0x%02x\n",
                  prefix, dev->last_sense_key, dev->last_asc, dev->last_ascq);
}

static bool xhci_msc_retry_not_ready(xhci_msc_dev_t *dev, [[maybe_unused]] bool uasp, uint8_t lun) {
    if (dev->last_sense_key != 0x02) {
        return false;
    }
    for (int i = 0; i < 3; i++) {
        xhci_msc_delay_ticks(5);
        if (xhci_msc_test_unit_ready(dev, g_xhci_base, g_xhci_dboff, g_xhci_rt_base, lun)) {
            return true;
        }
    }
    return false;
}

static bool xhci_uasp_exec_scsi(xhci_msc_dev_t *dev, uint8_t lun, uint8_t *cdb, uint8_t cdb_len,
                                const void *data, uint32_t data_len, bool data_in) {
    if (!dev || !dev->uasp) {
        return false;
    }
    bool recovered = false;
    for (;;) {
        uint8_t *cmd_iu = MSC_UASP_CMD_IU(dev);
        memset(cmd_iu, 0, 32);
        /* The UAS command IU (usb-storage's struct command_iu): id, reserved, tag (big endian, 1 or more: it is also the stream id), priority and
         * task attribute (0 = simple), reserved, extra CDB length in 4-byte units (0), reserved, 8-byte LUN, 16-byte CDB. The data length is NOT
         * in it, as it is in a BOT command wrapper: the transfer itself says how much. */
        uint16_t utag = (uint16_t)((dev->tag & 0x7FFF) + 1);
        cmd_iu[0] = 0x01; /* Command IU */
        cmd_iu[2] = (uint8_t)(utag >> 8);
        cmd_iu[3] = (uint8_t)(utag & 0xFF);
        cmd_iu[9] = lun;                  /* a single-level LUN sits in the second byte of the 8-byte field */
        memcpy(&cmd_iu[16], cdb, cdb_len);

        dev->tag++;

        if (!xhci_uasp_transfer_cmd(dev, g_xhci_base, g_xhci_dboff, g_xhci_rt_base,
                                    cmd_iu, 32)) {
            /* fall through to recovery */
        } else if (data_len > 0 &&
                   !xhci_uasp_transfer_data(dev, g_xhci_base, g_xhci_dboff, g_xhci_rt_base,
                                            data_in, data, data_len)) {
            /* fall through to recovery */
        } else {
            uint8_t *status_iu = MSC_UASP_STATUS_IU(dev);
            memset(status_iu, 0, 16);
            if (!xhci_uasp_transfer_status(dev, g_xhci_base, g_xhci_dboff, g_xhci_rt_base,
                                           status_iu, 16)) {
                /* fall through to recovery */
            } else if (status_iu[0] != 0x03) {
                serial_printf("[XHCI] UASP status IU id=0x%02x\n", status_iu[0]);
                /* fall through to recovery */
            } else {
                dev->last_status = status_iu[6];        /* the SCSI status: bytes 4-5 are the status qualifier (usb-storage's struct sense_iu) */
                if (dev->last_status != 0) {
                    serial_printf("[XHCI] UASP status=0x%02x\n", dev->last_status);
                    /* fall through to recovery */
                } else {
                    return true;
                }
            }
        }

        if (!recovered && xhci_uasp_recover(dev, g_xhci_base, g_xhci_dboff, g_xhci_rt_base)) {
            recovered = true;
            continue;
        }
        return false;
    }
}

static bool xhci_msc_read_capacity(xhci_msc_dev_t *dev, uintptr_t base, uint32_t dboff,
                                   uintptr_t rt_base, uint8_t lun) {
    uint8_t cb[16];
    bool recovered = false;

    for (;;) {
        memset(cb, 0, sizeof(cb));
        cb[0] = 0x25; /* READ CAPACITY(10) */
        if (dev->uasp) {
            if (!xhci_uasp_exec_scsi(dev, lun, cb, 10, MSC_DATA(dev), 8, true)) {
                serial_puts("[XHCI] UASP READ CAPACITY failed\n");
                xhci_msc_request_sense_uasp(dev, lun);
                xhci_msc_log_sense(dev, "UASP");
                return false;
            }
        } else {
            if (!xhci_msc_send_cbw(dev, base, dboff, rt_base, lun, cb, 10, 8, true)) {
                serial_puts("[XHCI] MSC READ CAPACITY CBW failed\n");
            } else if (!xhci_msc_bulk_transfer(dev, base, dboff, rt_base, true, MSC_DATA(dev), 8)) {
                serial_puts("[XHCI] MSC READ CAPACITY data failed\n");
                xhci_msc_request_sense_bot(dev, base, dboff, rt_base, lun);
                xhci_msc_log_sense(dev, "MSC");
            } else if (!xhci_msc_recv_csw(dev, base, dboff, rt_base)) {
                serial_puts("[XHCI] MSC READ CAPACITY CSW failed\n");
                xhci_msc_request_sense_bot(dev, base, dboff, rt_base, lun);
                xhci_msc_log_sense(dev, "MSC");
            } else {
                break;
            }

            if (!recovered && xhci_msc_recover_bot(dev, base, dboff, rt_base)) {
                recovered = true;
                continue;
            }
            return false;
        }
        break;
    }

    uint8_t *data_buf = (uint8_t *)MSC_DATA(dev);
    uint32_t last_lba = (data_buf[0] << 24) | (data_buf[1] << 16) |
                        (data_buf[2] << 8) | data_buf[3];
    uint32_t blk_size = (data_buf[4] << 24) | (data_buf[5] << 16) |
                        (data_buf[6] << 8) | data_buf[7];

    if (last_lba == 0xFFFFFFFFu) {
        memset(cb, 0, sizeof(cb));
        cb[0] = 0x9E; /* READ CAPACITY(16) */
        cb[1] = 0x10; /* service action */
        cb[13] = 16;  /* allocation length */
        if (dev->uasp) {
            if (!xhci_uasp_exec_scsi(dev, lun, cb, 16, MSC_DATA(dev), 16, true)) {
                serial_puts("[XHCI] UASP READ CAPACITY(16) failed\n");
                xhci_msc_request_sense_uasp(dev, lun);
                xhci_msc_log_sense(dev, "UASP");
                return false;
            }
        } else {
            if (!xhci_msc_send_cbw(dev, base, dboff, rt_base, lun, cb, 16, 16, true)) {
                serial_puts("[XHCI] MSC READ CAPACITY(16) CBW failed\n");
                return false;
            }
            if (!xhci_msc_bulk_transfer(dev, base, dboff, rt_base, true, MSC_DATA(dev), 16)) {
                serial_puts("[XHCI] MSC READ CAPACITY(16) data failed\n");
                xhci_msc_request_sense_bot(dev, base, dboff, rt_base, lun);
                xhci_msc_log_sense(dev, "MSC");
                return false;
            }
            if (!xhci_msc_recv_csw(dev, base, dboff, rt_base)) {
                serial_puts("[XHCI] MSC READ CAPACITY(16) CSW failed\n");
                xhci_msc_request_sense_bot(dev, base, dboff, rt_base, lun);
                xhci_msc_log_sense(dev, "MSC");
                return false;
            }
        }

        uint64_t last_lba64 = ((uint64_t)data_buf[0] << 56) |
                              ((uint64_t)data_buf[1] << 48) |
                              ((uint64_t)data_buf[2] << 40) |
                              ((uint64_t)data_buf[3] << 32) |
                              ((uint64_t)data_buf[4] << 24) |
                              ((uint64_t)data_buf[5] << 16) |
                              ((uint64_t)data_buf[6] << 8) |
                              (uint64_t)data_buf[7];
        blk_size = (data_buf[8] << 24) | (data_buf[9] << 16) |
                   (data_buf[10] << 8) | data_buf[11];
        if (lun < MAX_MSC_LUNS) {
            dev->lun_block_size[lun] = blk_size;
            dev->lun_block_count[lun] = last_lba64 + 1u;
            dev->lun_valid[lun] = true;
        }
        if (lun == 0) {
            dev->block_size = blk_size;
            dev->block_count = last_lba64 + 1u;
        }
        serial_printf("[XHCI] MSC capacity last_lba=%llu block_size=%u\n",
                      (unsigned long long)last_lba64, blk_size);
        return (blk_size != 0);
    }
    if (lun < MAX_MSC_LUNS) {
        dev->lun_block_size[lun] = blk_size;
        dev->lun_block_count[lun] = (uint64_t)last_lba + 1u;
        dev->lun_valid[lun] = true;
    }
    if (lun == 0) {
        dev->block_size = blk_size;
        dev->block_count = (uint64_t)last_lba + 1u;
    }
    serial_printf("[XHCI] MSC capacity last_lba=%u block_size=%u\n", last_lba, blk_size);
    return (blk_size != 0);
}

static bool xhci_msc_configure_bot(xhci_msc_dev_t *dev, uintptr_t base, uint32_t dboff,
                                   uintptr_t rt_base) {
    if (!dev || !dev->bot_present || dev->bot_in_ep_id == 0 || dev->bot_out_ep_id == 0) {
        return false;
    }
    memset(g_input_ctx, 0, sizeof(g_input_ctx));
    xhci_build_bulk_endpoint_context(dev->bot_out_ep_id, dev->bot_out_mps, 2, MSC_OUT_RING(dev));
    xhci_build_bulk_endpoint_context(dev->bot_in_ep_id, dev->bot_in_mps, 6, MSC_IN_RING(dev));
    if (!xhci_configure_endpoint(base, dboff, rt_base, dev->slot)) {
        return false;
    }
    dev->configured = true;
    dev->bot_configured = true;
    dev->uasp = false;
    serial_puts("[XHCI] BOT endpoints configured\n");
    return true;
}

static bool xhci_msc_get_max_lun(xhci_msc_dev_t *dev, uintptr_t base, uint32_t dboff,
                                 uintptr_t rt_base, uint8_t slot_id) {
    usb_setup_packet_t setup = {
        .bmRequestType = 0xA1, /* IN | Class | Interface */
        .bRequest = 0xFE,      /* GET_MAX_LUN */
        .wValue = 0,
        .wIndex = dev->interface_num,
        .wLength = 1
    };

    memset(g_ep0_buf[slot_id - 1], 0, sizeof(g_ep0_buf[slot_id - 1]));
    xhci_ep0_enqueue_setup(slot_id, &setup);
    xhci_ep0_enqueue_data_in(slot_id, DMA(&g_ep0_buf[slot_id - 1][0]), 1);
    xhci_ep0_enqueue_status(slot_id);
    xhci_ep0_ring_doorbell(base, dboff, slot_id);

    if (!xhci_poll_transfer_complete(rt_base, slot_id)) {
        return false;
    }
    uint8_t max_lun = ((uint8_t *)&g_ep0_buf[slot_id - 1][0])[0];
    dev->max_lun = (uint8_t)(max_lun + 1);
    if (dev->max_lun == 0) {
        dev->max_lun = 1;
    }
    if (dev->max_lun > MAX_MSC_LUNS) {
        dev->max_lun = MAX_MSC_LUNS;
    }
    serial_printf("[XHCI] MSC max LUN=%u\n", (unsigned)dev->max_lun - 1);
    return true;
}

static bool xhci_msc_try_fallback_bot(xhci_msc_dev_t *dev) {
    if (!g_xhci_base || !g_xhci_rt_base) {
        return false;
    }
    if (!dev || !dev->bot_present || dev->bot_configured) {
        return false;
    }
    if (!xhci_msc_configure_bot(dev, g_xhci_base, g_xhci_dboff, g_xhci_rt_base)) {
        return false;
    }
    return true;
}

static int xhci_msc_compute_drive_base(uint8_t port_index) {
    int base = hal_storage_get_ata_count();
    uint8_t ports = MAX_XHCI_PORTS;
    if (ports > MAX_XHCI_PORTS) {
        ports = MAX_XHCI_PORTS;
    }
    for (uint8_t i = 0; i < ports && i < port_index; i++) {
        if (g_msc[i].present && g_msc_last_luns[i] > 0) {
            base += g_msc_last_luns[i];
        }
    }
    return base;
}

static void xhci_msc_fire_events(uint8_t port_index, bool inserted) {
    if (port_index >= MAX_XHCI_PORTS || g_msc_last_luns[port_index] == 0) {
        return;
    }
    int base = xhci_msc_compute_drive_base(port_index);
    uint8_t luns = g_msc_last_luns[port_index];
    serial_printf("[XHCI] MSC port %u drive base=%d luns=%u\n",
                  (unsigned)(port_index + 1), base, luns);
    for (uint8_t i = 0; i < luns; i++) {
        if (inserted) {
            ProcessDiskInsertion((SInt16)(base + i), "USB");
        } else {
            ProcessDiskEjection((SInt16)(base + i));
        }
    }
}

/* ---- the device tree: forgetting a device, and the devices under it -------------------------------------------------------- */
static void xhci_msc_clear_slot(xhci_msc_dev_t *msc) {
    msc->present = false; msc->configured = false; msc->bot_configured = false; msc->uasp_failed = false;
    msc->slot = 0; msc->block_size = 0; msc->block_count = 0;
    msc->bulk_in_ep = 0; msc->bulk_out_ep = 0; msc->bulk_in_ep_id = 0; msc->bulk_out_ep_id = 0;
    msc->bot_present = false; msc->bot_in_ep = 0; msc->bot_out_ep = 0; msc->bot_in_ep_id = 0; msc->bot_out_ep_id = 0;
    memset(msc->lun_valid, 0, sizeof(msc->lun_valid));
}

static void xhci_disable_slot(uint8_t slot_id) {
    xhci_trb_t *trb = &g_cmd_ring[g_cmd_ring_index++];
    trb->dword0 = 0; trb->dword1 = 0; trb->dword2 = 0;
    trb->dword3 = (XHCI_TRB_TYPE_DISABLE_SLOT << XHCI_TRB_TYPE_SHIFT) | ((uint32_t)slot_id << 24) | (g_cmd_cycle ? XHCI_TRB_CYCLE : 0);
    xhci_cmd_wrap_check();
    xhci_ring_doorbell(g_xhci_base, g_xhci_dboff, 0);
    xhci_poll_cmd_complete(g_xhci_rt_base, NULL);
    g_dcbaa[slot_id] = 0;
    memset(g_ep0_ring[slot_id - 1], 0, sizeof g_ep0_ring[slot_id - 1]);
    g_ep0_ring_index[slot_id - 1] = 0; g_ep0_cycle[slot_id - 1] = 1;
}

/* The device in `slot` is gone (unplugged, or the hub it hung from is): take it, and everything under it, out. */
static void xhci_teardown_slot(uint8_t slot_id, bool disable) {
    if (slot_id == 0 || slot_id > MAX_XHCI_SLOTS) return;
    uint8_t i = (uint8_t)(slot_id - 1);
    for (int pt = 1; pt < 16; pt++) if (g_hub_child[i][pt]) { xhci_teardown_slot(g_hub_child[i][pt], disable); g_hub_child[i][pt] = 0; }
    xhci_msc_dev_t *msc = &g_msc[i];
    if (msc->present) { xhci_msc_clear_slot(msc); xhci_msc_fire_events(i, false); g_msc_last_luns[i] = 0; }
    xhci_hid_dev_t *kbd = &g_hid_kbd[i];
    if (kbd->present) {
        kbd->present = false; kbd->configured = false; kbd->slot = 0; kbd->ep_addr = 0; kbd->ep_id = 0; kbd->pending = false; kbd->last_submit_tick = 0;
        serial_puts("[XHCI] HID keyboard disconnected\n");
    }
    xhci_hid_dev_t *mouse = &g_hid_mouse[i];
    if (mouse->present) {
        mouse->present = false; mouse->configured = false; mouse->slot = 0; mouse->ep_addr = 0; mouse->ep_id = 0; mouse->pending = false;
        mouse->last_submit_tick = 0; mouse->absolute_pointer = false;
        serial_puts("[XHCI] HID mouse disconnected\n");
    }
    kbd->interface_num = 0xFF; mouse->interface_num = 0xFF; kbd->alt_setting = 0xFF; mouse->alt_setting = 0xFF;
    g_slot_kind[i] = 0; g_slot_hub_ports[i] = 0; g_slot_parent[i] = 0;
    if (disable) xhci_disable_slot(slot_id);
}

static void xhci_poll_hubs(void);

static void xhci_poll_ports_hotplug(void) {
    if (!g_xhci_base || !g_xhci_cap_len) {
        return;
    }
    uintptr_t op_base = g_xhci_base + g_xhci_cap_len;
    uint8_t ports = g_xhci_ports ? g_xhci_ports : MAX_XHCI_PORTS;
    if (ports > MAX_XHCI_PORTS) {
        ports = MAX_XHCI_PORTS;
    }
    static bool logged_ports = false;
    static uint8_t retry_budget[XHCI_MAX_CTL][MAX_XHCI_PORTS];
    static uint16_t retry_cooldown[XHCI_MAX_CTL][MAX_XHCI_PORTS];
    int ci = (int)(g_cc - g_ctls);
    uint8_t *budget = retry_budget[ci]; uint16_t *cool = retry_cooldown[ci];

    for (uint8_t p = 0; p < ports; p++) {
        uint32_t off = XHCI_PORTSC_BASE + p * XHCI_PORTSC_STRIDE;
        uint32_t portsc = mmio_read32(op_base, off);
        if ((portsc & XHCI_PORTSC_PP) == 0) {
            mmio_write32(op_base, off, portsc | XHCI_PORTSC_PP);
            portsc = mmio_read32(op_base, off);
        }
        bool connected = (portsc & XHCI_PORTSC_CCS) != 0;
        if (!logged_ports) {
            serial_printf("[XHCI] port %u PORTSC=0x%08x CCS=%u\n",
                          (unsigned)(p + 1), portsc, connected ? 1u : 0u);
        }

        if (!connected && g_port_connected[p]) {
            g_port_connected[p] = false;
            budget[p] = 0;
            cool[p] = 0;
            if (g_port_slot[p]) { xhci_teardown_slot(g_port_slot[p], true); g_port_slot[p] = 0; }
            continue;
        }

        if (connected && !g_port_connected[p]) {
            g_port_connected[p] = true;
            budget[p] = 5;
            cool[p] = 0;
            xhci_enumerate_port(p);
        }
        if (connected && g_port_connected[p] && !(g_port_slot[p] && g_slot_kind[g_port_slot[p] - 1])) {
            if (cool[p] > 0) {
                cool[p]--;
            } else if (budget[p] > 0) {
                budget[p]--;
                cool[p] = 300;
                if (g_port_slot[p]) { xhci_teardown_slot(g_port_slot[p], true); g_port_slot[p] = 0; }
                xhci_enumerate_port(p);
            }
        }
    }
    logged_ports = true;
    xhci_poll_hubs();
}

static bool xhci_msc_inquiry(xhci_msc_dev_t *dev, uintptr_t base, uint32_t dboff,
                             uintptr_t rt_base, uint8_t lun) {
    uint8_t cb[16];
    bool recovered = false;
    for (;;) {
        memset(cb, 0, sizeof(cb));
        cb[0] = 0x12; /* INQUIRY */
        cb[4] = 36;
        if (dev->uasp) {
            if (!xhci_uasp_exec_scsi(dev, lun, cb, 6, MSC_DATA(dev), 36, true)) {
                serial_puts("[XHCI] UASP INQUIRY failed\n");
                xhci_msc_request_sense_uasp(dev, lun);
                xhci_msc_log_sense(dev, "UASP");
                return false;
            }
        } else {
            if (!xhci_msc_send_cbw(dev, base, dboff, rt_base, lun, cb, 6, 36, true)) {
                serial_puts("[XHCI] MSC INQUIRY CBW failed\n");
            } else if (!xhci_msc_bulk_transfer(dev, base, dboff, rt_base, true, MSC_DATA(dev), 36)) {
                serial_puts("[XHCI] MSC INQUIRY data failed\n");
                xhci_msc_request_sense_bot(dev, base, dboff, rt_base, lun);
                xhci_msc_log_sense(dev, "MSC");
            } else if (!xhci_msc_recv_csw(dev, base, dboff, rt_base)) {
                serial_puts("[XHCI] MSC INQUIRY CSW failed\n");
                xhci_msc_request_sense_bot(dev, base, dboff, rt_base, lun);
                xhci_msc_log_sense(dev, "MSC");
            } else {
                break;
            }

            if (!recovered && xhci_msc_recover_bot(dev, base, dboff, rt_base)) {
                recovered = true;
                continue;
            }
            return false;
        }
        break;
    }

    serial_printf("[XHCI] MSC INQUIRY vendor=%.8s product=%.16s\n",
                  (char *)&MSC_DATA(dev)[2], (char *)&MSC_DATA(dev)[6]);
    return true;
}

/* ---- hubs ------------------------------------------------------------------------------------------------------------------ */
static void xhci_wait_ms(uint32_t ms) { for (uint32_t i = 0; i < ms * 1000u; i++) __asm__ volatile("outb %%al, $0x80" : : "a"(0)); }   /* a write to port 0x80 takes about a microsecond */

static bool xhci_ctrl_ok(void) { return g_last_comp == 1 || g_last_comp == 13; }     /* success, or a short packet */

/* a control request with an IN data stage of `len` bytes, into out[] */
static bool xhci_ctrl_in(uint8_t slot, uint8_t bm, uint8_t req, uint16_t wval, uint16_t widx, uint16_t len, void *out) {
    usb_setup_packet_t su = { .bmRequestType = bm, .bRequest = req, .wValue = wval, .wIndex = widx, .wLength = len };
    if (len > sizeof g_ep0_tmp_buf) return false;
    memset(g_ep0_tmp_buf, 0, sizeof g_ep0_tmp_buf);
    xhci_ep0_enqueue_setup(slot, &su);
    xhci_ep0_enqueue_data_in(slot, DMA(&g_ep0_tmp_buf[0]), len);
    xhci_ep0_enqueue_status(slot);
    xhci_ep0_ring_doorbell(g_xhci_base, g_xhci_dboff, slot);
    if (!xhci_poll_transfer_complete(g_xhci_rt_base, slot) || !xhci_ctrl_ok()) return false;
    memcpy(out, g_ep0_tmp_buf, len);
    return true;
}
static bool xhci_ctrl_nodata(uint8_t slot, uint8_t bm, uint8_t req, uint16_t wval, uint16_t widx) {
    usb_setup_packet_t su = { .bmRequestType = bm, .bRequest = req, .wValue = wval, .wIndex = widx, .wLength = 0 };
    return xhci_ep0_control_no_data(g_xhci_base, g_xhci_dboff, g_xhci_rt_base, slot, &su) && xhci_ctrl_ok();
}

enum { HUB_F_PORT_RESET = 4, HUB_F_PORT_POWER = 8, HUB_F_C_CONNECTION = 16, HUB_F_C_RESET = 20 };
static bool hub_port_status(uint8_t hub, uint8_t port, uint16_t *st, uint16_t *ch) {
    uint8_t b[4];
    if (!xhci_ctrl_in(hub, 0xA3, 0, 0, port, 4, b)) return false;     /* GET_STATUS, class request to the port */
    *st = (uint16_t)(b[0] | (b[1] << 8)); *ch = (uint16_t)(b[2] | (b[3] << 8));
    return true;
}
static bool hub_set_feature(uint8_t hub, uint8_t port, uint16_t f) { return xhci_ctrl_nodata(hub, 0x23, 3, f, port); }
static bool hub_clear_feature(uint8_t hub, uint8_t port, uint16_t f) { return xhci_ctrl_nodata(hub, 0x23, 1, f, port); }

static void xhci_bring_up(uint8_t root_port, uint32_t speed, uint32_t route, uint8_t depth, uint8_t parent, uint8_t parent_port, uint8_t tt_slot, uint8_t tt_port);

/* a downstream port of hub `hub` has something on it: reset it and bring the device up */
static void xhci_enum_hub_port(uint8_t hub, uint8_t port) {
    uint8_t hi = (uint8_t)(hub - 1);
    uint16_t st, ch;
    if (g_hub_child[hi][port] || !hub_port_status(hub, port, &st, &ch) || !(st & 1)) return;
    if (g_slot_depth[hi] >= 5) { serial_puts("[XHCI] hub nesting too deep\n"); return; }
    bool ss = g_slot_speed[hi] == 4;
    hub_clear_feature(hub, port, HUB_F_C_CONNECTION);
    if (!hub_set_feature(hub, port, HUB_F_PORT_RESET)) { serial_printf("[XHCI] hub %u port %u: reset request failed\n", hub, port); return; }
    bool done = false;
    for (int t = 0; t < 60 && !done; t++) {                               /* up to about 600 ms for the reset to finish */
        xhci_wait_ms(10);
        if (hub_port_status(hub, port, &st, &ch) && (ch & (1u << 4))) done = true;
    }
    hub_clear_feature(hub, port, HUB_F_C_RESET);
    if (!done || !(st & 2)) { serial_printf("[XHCI] hub %u port %u: no device after reset (status 0x%04x)\n", hub, port, st); return; }
    uint32_t speed = ss ? 4u : (st & (1u << 9)) ? 2u : (st & (1u << 10)) ? 3u : 1u;
    serial_printf("[XHCI] hub %u port %u: device, speed %u\n", hub, port, speed);
    uint32_t route = g_slot_route[hi] | ((uint32_t)port << (4 * (g_slot_depth[hi] - 1)));
    uint8_t tt_s = 0, tt_p = 0;
    if (speed == 1 || speed == 2) {                                       /* LS/FS needs a transaction translator: the nearest high-speed hub's */
        if (g_slot_speed[hi] == 3) { tt_s = hub; tt_p = port; } else { tt_s = g_slot_tt_slot[hi]; tt_p = g_slot_tt_port[hi]; }
    }
    xhci_bring_up(g_slot_root[hi], speed, route, (uint8_t)(g_slot_depth[hi] + 1), hub, port, tt_s, tt_p);
}

/* the hub in `slot` is configured as a device: describe it to the controller, power its ports, and bring up what is on them */
static void xhci_hub_setup(uint8_t slot, uint8_t config_value) {
    uint8_t i = (uint8_t)(slot - 1);
    bool ss = g_slot_speed[i] == 4;
    if (config_value) xhci_ep0_set_configuration(g_xhci_base, g_xhci_dboff, g_xhci_rt_base, slot, config_value);
    if (ss) xhci_ctrl_nodata(slot, 0x20, 12, (uint16_t)(g_slot_depth[i] - 1), 0);     /* SET_HUB_DEPTH */
    uint8_t d[16];
    if (!xhci_ctrl_in(slot, 0xA0, 6, (uint16_t)((ss ? 0x2A : 0x29) << 8), 0, ss ? 12 : 9, d)) { serial_printf("[XHCI] hub %u: no hub descriptor\n", slot); return; }
    uint8_t nports = d[2]; if (nports > 15) nports = 15;
    uint16_t chars = (uint16_t)(d[3] | (d[4] << 8));
    uint32_t pwr_ms = ss ? 100u : (uint32_t)d[5] * 2u; if (pwr_ms < 100) pwr_ms = 100;
    serial_printf("[XHCI] hub slot %u: %u ports, characteristics 0x%04x\n", slot, nports, chars);
    /* tell the controller it is a hub: Hub flag, port count and think time in the slot context, by a Configure Endpoint */
    memset(g_input_ctx, 0, sizeof g_input_ctx);
    uint32_t cd = g_ctx_size / 4, *in_slot = &g_input_ctx[cd], *out_slot = &g_dev_ctx[i][0];
    for (uint32_t k = 0; k < cd; k++) in_slot[k] = out_slot[k];
    g_input_ctx[1] = 1u;                                                   /* add: slot context only */
    in_slot[0] |= (1u << 26);
    in_slot[1] = (in_slot[1] & 0x00FFFFFFu) | ((uint32_t)nports << 24);
    if (!ss) in_slot[2] = (in_slot[2] & ~(3u << 16)) | (((chars >> 5) & 3u) << 16);
    if (!xhci_configure_endpoint(g_xhci_base, g_xhci_dboff, g_xhci_rt_base, slot)) { serial_printf("[XHCI] hub %u: configure failed\n", slot); return; }
    g_slot_hub_ports[i] = nports; g_slot_kind[i] = 2;
    for (uint8_t pt = 1; pt <= nports; pt++) hub_set_feature(slot, pt, HUB_F_PORT_POWER);
    xhci_wait_ms(pwr_ms);
    for (uint8_t pt = 1; pt <= nports; pt++) xhci_enum_hub_port(slot, pt);
}

/* a hub's downstream ports are polled for plug and unplug, about four times a second */
static void xhci_poll_hubs(void) {
    uint32_t now = TickCount();
    if ((uint32_t)(now - g_hub_poll_tick) < 250) return;
    g_hub_poll_tick = now;
    for (uint8_t s = 1; s <= MAX_XHCI_SLOTS; s++) {
        uint8_t n = g_slot_hub_ports[s - 1];
        if (!n || g_slot_kind[s - 1] != 2) continue;
        for (uint8_t pt = 1; pt <= n; pt++) {
            uint16_t st, ch;
            if (!hub_port_status(s, pt, &st, &ch)) continue;
            if (ch & 1) {
                hub_clear_feature(s, pt, HUB_F_C_CONNECTION);
                if (g_hub_child[s - 1][pt]) { xhci_teardown_slot(g_hub_child[s - 1][pt], true); g_hub_child[s - 1][pt] = 0; }
                if (st & 1) xhci_enum_hub_port(s, pt);
            }
        }
    }
}

/* ---- one device, on a root port or a hub port ------------------------------------------------------------------------------- */
static void xhci_bring_up(uint8_t root_port, uint32_t speed, uint32_t route, uint8_t depth, uint8_t parent, uint8_t parent_port, uint8_t tt_slot, uint8_t tt_port) {
    xhci_cmd_ring_enqueue_enable_slot();
    xhci_ring_doorbell(g_xhci_base, g_xhci_dboff, 0);
    uint8_t slot_id = 0;
    if (!xhci_poll_cmd_complete(g_xhci_rt_base, &slot_id)) {
        serial_puts("[XHCI] Enable Slot timeout\n");
        return;
    }
    if (slot_id == 0 || slot_id > MAX_XHCI_SLOTS) {
        serial_printf("[XHCI] Enable Slot returned invalid slot %u\n", slot_id);
        return;
    }
    serial_printf("[XHCI] Enable Slot complete, slot=%u\n", slot_id);
    uint8_t i = (uint8_t)(slot_id - 1);
    g_slot_parent[i] = parent; g_slot_root[i] = root_port; g_slot_depth[i] = depth; g_slot_speed[i] = (uint8_t)speed;
    g_slot_route[i] = route; g_slot_tt_slot[i] = tt_slot; g_slot_tt_port[i] = tt_port; g_slot_kind[i] = 0; g_slot_hub_ports[i] = 0;
    memset(g_hub_child[i], 0, sizeof g_hub_child[i]);
    if (parent) g_hub_child[parent - 1][parent_port] = slot_id; else g_port_slot[root_port - 1] = slot_id;

    if (!xhci_address_device(g_xhci_base, g_xhci_dboff, g_xhci_rt_base, slot_id, root_port, speed, route, tt_slot, tt_port)) {
        return;
    }
    if (!xhci_ep0_get_device_descriptor(g_xhci_base, g_xhci_dboff, g_xhci_rt_base, slot_id)) {
        return;
    }
    if (((uint8_t *)&g_ep0_buf[i][0])[4] == 9) {                       /* device class: hub */
        xhci_hub_setup(slot_id, 1);                                   /* hubs have the one configuration, value 1 */
        return;
    }
    uint8_t configs = g_slot_num_configs[i];
    if (configs == 0) {
        configs = 1;
    }
    bool configured = false;
    for (uint8_t cfg = 0; cfg < configs; cfg++) {
        if (xhci_ep0_get_config_descriptor(g_xhci_base, g_xhci_dboff, g_xhci_rt_base,
                                           slot_id, cfg)) {
            configured = true;
            break;
        }
    }
    if (!configured) {
        serial_printf("[XHCI] No supported configuration found for slot %u\n", slot_id);
        return;
    }
    if (g_hid_kbd[i].configured || g_hid_mouse[i].configured || g_msc[i].configured) g_slot_kind[i] = 1;
}

static void xhci_enumerate_port(uint8_t port_index) {
    if (!g_xhci_base || !g_xhci_rt_base || !g_xhci_cap_len) {
        return;
    }
    uint8_t ports = g_xhci_ports ? g_xhci_ports : MAX_XHCI_PORTS;
    if (ports > MAX_XHCI_PORTS) {
        ports = MAX_XHCI_PORTS;
    }
    if (port_index >= ports) {
        return;
    }
    uintptr_t op_base = g_xhci_base + g_xhci_cap_len;
    uint32_t portsc = mmio_read32(op_base, XHCI_PORTSC_BASE + port_index * XHCI_PORTSC_STRIDE);
    if ((portsc & XHCI_PORTSC_CCS) == 0) {
        serial_printf("[XHCI] port %u: no device (PORTSC=0x%08x)\n", port_index + 1, portsc);
        return;
    }
    g_xhci_enum_port = (uint8_t)(port_index + 1);
    g_port_connected[port_index] = true;
    serial_printf("[XHCI] port %u connected (%s) PORTSC=0x%08x\n",
                  (unsigned)g_xhci_enum_port, xhci_speed_name(portsc), portsc);

    if (!xhci_port_reset(op_base, port_index)) {
        serial_printf("[XHCI] port %u reset failed\n", (unsigned)g_xhci_enum_port);
        return;
    }

    serial_printf("[XHCI] port %u reset ok\n", (unsigned)g_xhci_enum_port);
    portsc = mmio_read32(op_base, XHCI_PORTSC_BASE + port_index * XHCI_PORTSC_STRIDE);     /* the speed is final after the reset */
    xhci_bring_up(g_xhci_enum_port, (portsc >> 10) & 0xF, 0, 1, 0, 0, 0, 0);
}

static bool xhci_msc_test_unit_ready(xhci_msc_dev_t *dev, uintptr_t base, uint32_t dboff,
                                     uintptr_t rt_base, uint8_t lun) {
    uint8_t cb[16];
    memset(cb, 0, sizeof(cb));
    cb[0] = 0x00; /* TEST UNIT READY */
    if (dev->uasp) {
        if (!xhci_uasp_exec_scsi(dev, lun, cb, 6, NULL, 0, true)) {
            xhci_msc_request_sense_uasp(dev, lun);
            xhci_msc_log_sense(dev, "UASP");
            return xhci_msc_retry_not_ready(dev, true, lun);
        }
        return true;
    }
    bool recovered = false;
    for (;;) {
        if (!xhci_msc_send_cbw(dev, base, dboff, rt_base, lun, cb, 6, 0, false)) {
            /* fall through */
        } else if (!xhci_msc_recv_csw(dev, base, dboff, rt_base)) {
            xhci_msc_request_sense_bot(dev, base, dboff, rt_base, lun);
            xhci_msc_log_sense(dev, "MSC");
            if (xhci_msc_retry_not_ready(dev, false, lun)) {
                return true;
            }
        } else {
            return true;
        }

        if (!recovered && xhci_msc_recover_bot(dev, base, dboff, rt_base)) {
            recovered = true;
            continue;
        }
        return false;
    }
}

static void xhci_msc_smoke_test(xhci_msc_dev_t *dev, uintptr_t base, uint32_t dboff,
                                uintptr_t rt_base) {
    uint8_t cb[16];
    if (!xhci_msc_inquiry(dev, base, dboff, rt_base, 0)) {
        return;
    }
    if (!xhci_msc_read_capacity(dev, base, dboff, rt_base, 0)) {
        return;
    }

    if (dev->block_size == 0 || dev->block_size > sizeof(dev->io->data_buf)) {
        serial_puts("[XHCI] MSC block size unsupported for smoke test\n");
        return;
    }

    memset(cb, 0, sizeof(cb));
    cb[0] = 0x28; /* READ(10) */
    cb[7] = 0;
    cb[8] = 1; /* 1 block */
    if (!xhci_msc_send_cbw(dev, base, dboff, rt_base, 0, cb, 10, dev->block_size, true)) {
        serial_puts("[XHCI] MSC READ10 CBW failed\n");
        return;
    }
    if (!xhci_msc_bulk_transfer(dev, base, dboff, rt_base, true, MSC_DATA(dev), dev->block_size)) {
        serial_puts("[XHCI] MSC READ10 data failed\n");
        return;
    }
    if (!xhci_msc_recv_csw(dev, base, dboff, rt_base)) {
        serial_puts("[XHCI] MSC READ10 CSW failed\n");
        return;
    }

    serial_printf("[XHCI] MSC LBA0: %02x %02x %02x %02x\n",
                  ((uint8_t *)MSC_DATA(dev))[0], ((uint8_t *)MSC_DATA(dev))[1],
                  ((uint8_t *)MSC_DATA(dev))[2], ((uint8_t *)MSC_DATA(dev))[3]);
}

static bool xhci_msc_init_if_needed(xhci_msc_dev_t *dev) {
    if (!dev || !dev->configured || !g_xhci_base || !g_xhci_rt_base) {
        return false;
    }
    if (dev->block_size != 0 && dev->block_count != 0) {
        return true;
    }

    xhci_msc_delay_ticks(60);        /* Linux waits a second before using a newly attached storage device (usb-storage's delay_use): a disk that has just been
                                      * enumerated, a hard drive above all, is not ready to take commands at once */
    if (!xhci_msc_test_unit_ready(dev, g_xhci_base, g_xhci_dboff, g_xhci_rt_base, 0)) {
        serial_puts("[XHCI] MSC not ready\n");
    }

    if (!xhci_msc_inquiry(dev, g_xhci_base, g_xhci_dboff, g_xhci_rt_base, 0)) {
        if (dev->uasp) {
            dev->uasp_failed = true;
            if (xhci_msc_try_fallback_bot(dev)) {
                return xhci_msc_inquiry(dev, g_xhci_base, g_xhci_dboff, g_xhci_rt_base, 0) &&
                       xhci_msc_read_capacity(dev, g_xhci_base, g_xhci_dboff, g_xhci_rt_base, 0);
            }
        }
        return false;
    }
    if (!xhci_msc_read_capacity(dev, g_xhci_base, g_xhci_dboff, g_xhci_rt_base, 0)) {
        if (dev->uasp) {
            dev->uasp_failed = true;
            if (xhci_msc_try_fallback_bot(dev)) {
                return xhci_msc_read_capacity(dev, g_xhci_base, g_xhci_dboff, g_xhci_rt_base, 0);
            }
        }
        return false;
    }
    return true;
}

bool xhci_msc_available(void) {
    xhci_msc_dev_t *dev = xhci_msc_get_present_by_index(0, NULL);
    return dev ? xhci_msc_init_if_needed(dev) : false;
}

bool xhci_hid_available(void) {
    for (int k = 0; k < g_ctl_count; k++) {
        xhci_ctl_t *c = &g_ctls[k];
        for (uint8_t i = 0; i < MAX_XHCI_PORTS; i++)
            if (c->hid_kbd[i].present || c->hid_mouse[i].present) return true;
    }
    return false;
}

bool xhci_has_absolute_pointer(void) {
    for (int k = 0; k < g_ctl_count; k++) {
        xhci_ctl_t *c = &g_ctls[k];
        for (uint8_t i = 0; i < MAX_XHCI_PORTS; i++)
            if (c->hid_mouse[i].present && c->hid_mouse[i].absolute_pointer) return true;
    }
    return false;
}

static uint8_t xhci_msc_get_lun_count_dev(xhci_msc_dev_t *dev) {
    if (!dev || !xhci_msc_init_if_needed(dev)) {
        return 0;
    }
    if (dev->max_lun == 0) {
        return 1;
    }
    if (dev->max_lun > MAX_MSC_LUNS) {
        return MAX_MSC_LUNS;
    }
    return dev->max_lun;
}

OSErr xhci_msc_get_info(uint32_t *block_size, uint64_t *block_count, bool *read_only) {
    xhci_msc_dev_t *dev = xhci_msc_get_present_by_index(0, NULL);
    if (!dev || !xhci_msc_init_if_needed(dev)) {
        return paramErr;
    }
    if (dev->uasp_failed) {
        serial_puts("[XHCI] UASP failed, device may require BOT fallback\n");
    }
    if (block_size) {
        *block_size = dev->block_size;
    }
    if (block_count) {
        *block_count = dev->block_count;
    }
    if (read_only) {
        *read_only = dev->readonly;
    }
    return noErr;
}

OSErr xhci_msc_get_info_lun(uint8_t lun, uint32_t *block_size, uint64_t *block_count, bool *read_only) {
    xhci_msc_dev_t *dev = xhci_msc_get_present_by_index(0, NULL);
    if (!dev || !xhci_msc_ensure_lun_info(dev, lun)) {
        return paramErr;
    }
    if (block_size) {
        *block_size = dev->lun_block_size[lun];
    }
    if (block_count) {
        *block_count = dev->lun_block_count[lun];
    }
    if (read_only) {
        *read_only = dev->readonly;
    }
    return noErr;
}

static bool xhci_msc_ensure_lun_info(xhci_msc_dev_t *dev, uint8_t lun) {
    if (!dev || !xhci_msc_init_if_needed(dev)) {
        return false;
    }
    if (lun >= dev->max_lun || lun >= MAX_MSC_LUNS) {
        return false;
    }
    if (dev->lun_valid[lun]) {
        return true;
    }
    return xhci_msc_read_capacity(dev, g_xhci_base, g_xhci_dboff, g_xhci_rt_base, lun);
}

static OSErr xhci_msc_read_blocks_internal(xhci_msc_dev_t *dev, uint8_t lun, uint64_t start_block,
                                           uint32_t block_count, void *buffer) {
    if (!dev || !xhci_msc_init_if_needed(dev) || !buffer) {
        return paramErr;
    }
    if (!xhci_msc_ensure_lun_info(dev, lun)) {
        return ioErr;
    }
    uint32_t blk_size = dev->lun_block_size[lun];
    uint64_t blk_count = dev->lun_block_count[lun];
    if (blk_size == 0 || blk_count == 0) {
        return ioErr;
    }
    if (start_block >= blk_count) {
        return paramErr;
    }
    if (block_count == 0) {
        return noErr;
    }
    if (start_block + block_count > blk_count) {
        return paramErr;
    }
    if (blk_size > sizeof(dev->io->data_buf)) {
        return paramErr;
    }

    uint8_t *buf = (uint8_t *)buffer;
    uint32_t max_blocks = (uint32_t)(sizeof(dev->io->data_buf) / blk_size);
    if (max_blocks == 0) {
        return paramErr;
    }

    uint64_t lba = start_block;
    uint32_t remaining = block_count;

    bool tried_fallback = false;
    while (remaining > 0) {
        uint32_t chunk = remaining;
        if (chunk > max_blocks) {
            chunk = max_blocks;
        }
        if (chunk > 0xFFFFu) {
            chunk = 0xFFFFu;
        }
        if (lba > 0xFFFFFFFFu) {
            return paramErr;
        }

        uint8_t cb[16];
        memset(cb, 0, sizeof(cb));
        cb[0] = 0x28; /* READ(10) */
        cb[2] = (uint8_t)((lba >> 24) & 0xFF);
        cb[3] = (uint8_t)((lba >> 16) & 0xFF);
        cb[4] = (uint8_t)((lba >> 8) & 0xFF);
        cb[5] = (uint8_t)(lba & 0xFF);
        cb[7] = (uint8_t)((chunk >> 8) & 0xFF);
        cb[8] = (uint8_t)(chunk & 0xFF);

        uint32_t data_len = chunk * blk_size;
        if (dev->uasp) {
            if (!xhci_uasp_exec_scsi(dev, lun, cb, 10, buf, data_len, true)) {
                xhci_msc_request_sense_uasp(dev, lun);
                xhci_msc_log_sense(dev, "UASP");
                if (xhci_msc_retry_not_ready(dev, true, lun)) {
                    continue;
                }
                dev->uasp_failed = true;
                if (!tried_fallback && xhci_msc_try_fallback_bot(dev)) {
                    tried_fallback = true;
                    continue;
                }
                return ioErr;
            }
        } else {
            bool bot_ok = false;
            if (xhci_msc_send_cbw(dev, g_xhci_base, g_xhci_dboff, g_xhci_rt_base,
                                  lun, cb, 10, data_len, true) &&
                xhci_msc_bulk_transfer(dev, g_xhci_base, g_xhci_dboff, g_xhci_rt_base,
                                       true, buf, data_len) &&
                xhci_msc_recv_csw(dev, g_xhci_base, g_xhci_dboff, g_xhci_rt_base)) {
                bot_ok = true;
            } else {
                xhci_msc_request_sense_bot(dev, g_xhci_base, g_xhci_dboff, g_xhci_rt_base, lun);
                xhci_msc_log_sense(dev, "MSC");
                if (xhci_msc_retry_not_ready(dev, false, lun)) {
                    continue;
                }
            }
            if (!bot_ok) {
                if (!tried_fallback && xhci_msc_recover_bot(dev, g_xhci_base,
                                                           g_xhci_dboff, g_xhci_rt_base)) {
                    tried_fallback = true;
                    continue;
                }
                return ioErr;
            }
        }

        remaining -= chunk;
        lba += chunk;
        buf += data_len;
    }

    return noErr;
}

/* SYNCHRONIZE CACHE(10): an external drive (a MyPassport, any USB stick) acknowledges a WRITE as soon as the data is in its own cache. Without
 * this the data can still be lost when the power goes, so after a write it is told to put everything on the platters/flash. Best effort:
 * a bridge that does not know the command just rejects it. */
static void xhci_msc_sync_cache(xhci_msc_dev_t *dev, uint8_t lun) {
    uint8_t cb[16]; memset(cb, 0, sizeof(cb)); cb[0] = 0x35;
    if (dev->uasp) { if (!xhci_uasp_exec_scsi(dev, lun, cb, 10, NULL, 0, false)) (void)xhci_msc_request_sense_uasp(dev, lun); return; }
    if (xhci_msc_send_cbw(dev, g_xhci_base, g_xhci_dboff, g_xhci_rt_base, lun, cb, 10, 0, false) &&
        !xhci_msc_recv_csw(dev, g_xhci_base, g_xhci_dboff, g_xhci_rt_base))
        xhci_msc_request_sense_bot(dev, g_xhci_base, g_xhci_dboff, g_xhci_rt_base, lun);     /* a device that refuses it: read the sense, as Linux does */
}

static OSErr xhci_msc_write_blocks_internal(xhci_msc_dev_t *dev, uint8_t lun,
                                            uint64_t start_block,
                                            uint32_t block_count, const void *buffer) {
    if (!dev || !xhci_msc_init_if_needed(dev) || !buffer) {
        return paramErr;
    }
    if (!xhci_msc_ensure_lun_info(dev, lun)) {
        return ioErr;
    }
    uint32_t blk_size = dev->lun_block_size[lun];
    uint64_t blk_count = dev->lun_block_count[lun];
    if (blk_size == 0 || blk_count == 0) {
        return ioErr;
    }
    if (start_block >= blk_count) {
        return paramErr;
    }
    if (block_count == 0) {
        return noErr;
    }
    if (start_block + block_count > blk_count) {
        return paramErr;
    }
    if (dev->readonly) {
        return wPrErr;
    }
    if (blk_size > sizeof(dev->io->data_buf)) {
        return paramErr;
    }

    const uint8_t *buf = (const uint8_t *)buffer;
    uint32_t max_blocks = (uint32_t)(sizeof(dev->io->data_buf) / blk_size);
    if (max_blocks == 0) {
        return paramErr;
    }

    uint64_t lba = start_block;
    uint32_t remaining = block_count;

    bool tried_fallback = false;
    while (remaining > 0) {
        uint32_t chunk = remaining;
        if (chunk > max_blocks) {
            chunk = max_blocks;
        }
        if (chunk > 0xFFFFu) {
            chunk = 0xFFFFu;
        }
        if (lba > 0xFFFFFFFFu) {
            return paramErr;
        }

        uint8_t cb[16];
        memset(cb, 0, sizeof(cb));
        cb[0] = 0x2A; /* WRITE(10) */
        cb[2] = (uint8_t)((lba >> 24) & 0xFF);
        cb[3] = (uint8_t)((lba >> 16) & 0xFF);
        cb[4] = (uint8_t)((lba >> 8) & 0xFF);
        cb[5] = (uint8_t)(lba & 0xFF);
        cb[7] = (uint8_t)((chunk >> 8) & 0xFF);
        cb[8] = (uint8_t)(chunk & 0xFF);

        uint32_t data_len = chunk * blk_size;
        if (dev->uasp) {
            if (!xhci_uasp_exec_scsi(dev, lun, cb, 10, buf, data_len, false)) {
                xhci_msc_request_sense_uasp(dev, lun);
                xhci_msc_log_sense(dev, "UASP");
                if (xhci_msc_retry_not_ready(dev, true, lun)) {
                    continue;
                }
                dev->uasp_failed = true;
                if (!tried_fallback && xhci_msc_try_fallback_bot(dev)) {
                    tried_fallback = true;
                    continue;
                }
                return ioErr;
            }
        } else {
            bool bot_ok = false;
            if (xhci_msc_send_cbw(dev, g_xhci_base, g_xhci_dboff, g_xhci_rt_base,
                                  lun, cb, 10, data_len, false) &&
                xhci_msc_bulk_transfer(dev, g_xhci_base, g_xhci_dboff, g_xhci_rt_base,
                                       false, buf, data_len) &&
                xhci_msc_recv_csw(dev, g_xhci_base, g_xhci_dboff, g_xhci_rt_base)) {
                bot_ok = true;
            } else {
                xhci_msc_request_sense_bot(dev, g_xhci_base, g_xhci_dboff, g_xhci_rt_base, lun);
                xhci_msc_log_sense(dev, "MSC");
                if (xhci_msc_retry_not_ready(dev, false, lun)) {
                    continue;
                }
            }
            if (!bot_ok) {
                if (!tried_fallback && xhci_msc_recover_bot(dev, g_xhci_base,
                                                           g_xhci_dboff, g_xhci_rt_base)) {
                    tried_fallback = true;
                    continue;
                }
                return ioErr;
            }
        }

        remaining -= chunk;
        lba += chunk;
        buf += data_len;
    }

    xhci_msc_sync_cache(dev, lun);
    return noErr;
}

OSErr xhci_msc_read_blocks(uint64_t start_block, uint32_t block_count, void *buffer) {
    xhci_msc_dev_t *dev = xhci_msc_get_present_by_index(0, NULL);
    return dev ? xhci_msc_read_blocks_internal(dev, 0, start_block, block_count, buffer) : paramErr;
}

OSErr xhci_msc_write_blocks(uint64_t start_block, uint32_t block_count, const void *buffer) {
    xhci_msc_dev_t *dev = xhci_msc_get_present_by_index(0, NULL);
    return dev ? xhci_msc_write_blocks_internal(dev, 0, start_block, block_count, buffer) : paramErr;
}

uint8_t xhci_msc_get_lun_count(void) {
    xhci_msc_dev_t *dev = xhci_msc_get_present_by_index(0, NULL);
    return dev ? xhci_msc_get_lun_count_dev(dev) : 0;
}

OSErr xhci_msc_read_blocks_lun(uint8_t lun, uint64_t start_block, uint32_t block_count, void *buffer) {
    xhci_msc_dev_t *dev = xhci_msc_get_present_by_index(0, NULL);
    return dev ? xhci_msc_read_blocks_internal(dev, lun, start_block, block_count, buffer) : paramErr;
}

OSErr xhci_msc_write_blocks_lun(uint8_t lun, uint64_t start_block, uint32_t block_count, const void *buffer) {
    xhci_msc_dev_t *dev = xhci_msc_get_present_by_index(0, NULL);
    return dev ? xhci_msc_write_blocks_internal(dev, lun, start_block, block_count, buffer) : paramErr;
}

uint8_t xhci_msc_get_device_count(void) {
    uint8_t count = 0;
    uint8_t ports = MAX_XHCI_PORTS;
    if (ports > MAX_XHCI_PORTS) {
        ports = MAX_XHCI_PORTS;
    }
    for (uint8_t i = 0; i < ports; i++) {
        if (g_msc[i].present) {
            count++;
        }
    }
    return count;
}

uint8_t xhci_msc_get_lun_count_device(uint8_t dev_index) {
    xhci_msc_dev_t *dev = xhci_msc_get_present_by_index(dev_index, NULL);
    return dev ? xhci_msc_get_lun_count_dev(dev) : 0;
}

OSErr xhci_msc_get_info_device_lun(uint8_t dev_index, uint8_t lun,
                                   uint32_t *block_size, uint64_t *block_count,
                                   bool *read_only) {
    xhci_msc_dev_t *dev = xhci_msc_get_present_by_index(dev_index, NULL);
    if (!dev || !xhci_msc_ensure_lun_info(dev, lun)) {
        return paramErr;
    }
    if (block_size) {
        *block_size = dev->lun_block_size[lun];
    }
    if (block_count) {
        *block_count = dev->lun_block_count[lun];
    }
    if (read_only) {
        *read_only = dev->readonly;
    }
    return noErr;
}

OSErr xhci_msc_read_blocks_device_lun(uint8_t dev_index, uint8_t lun, uint64_t start_block,
                                      uint32_t block_count, void *buffer) {
    xhci_msc_dev_t *dev = xhci_msc_get_present_by_index(dev_index, NULL);
    return dev ? xhci_msc_read_blocks_internal(dev, lun, start_block, block_count, buffer) : paramErr;
}

OSErr xhci_msc_write_blocks_device_lun(uint8_t dev_index, uint8_t lun, uint64_t start_block,
                                       uint32_t block_count, const void *buffer) {
    xhci_msc_dev_t *dev = xhci_msc_get_present_by_index(dev_index, NULL);
    return dev ? xhci_msc_write_blocks_internal(dev, lun, start_block, block_count, buffer) : paramErr;
}

static UInt16 xhci_hid_modifiers(uint8_t mods) {
    UInt16 out = 0;
    if (mods & 0x01) out |= controlKey;
    if (mods & 0x02) out |= shiftKey;
    if (mods & 0x04) out |= optionKey;
    if (mods & 0x08) out |= cmdKey;
    if (mods & 0x10) out |= controlKey;
    if (mods & 0x20) out |= shiftKey;
    if (mods & 0x40) out |= optionKey;
    if (mods & 0x80) out |= cmdKey;
    return out;
}

static UInt16 xhci_hid_to_mac_scan(uint8_t hid) {
    switch (hid) {
        case 0x04: return 0x00; /* A */
        case 0x05: return 0x0B; /* B */
        case 0x06: return 0x08; /* C */
        case 0x07: return 0x02; /* D */
        case 0x08: return 0x0E; /* E */
        case 0x09: return 0x03; /* F */
        case 0x0A: return 0x05; /* G */
        case 0x0B: return 0x04; /* H */
        case 0x0C: return 0x22; /* I */
        case 0x0D: return 0x26; /* J */
        case 0x0E: return 0x28; /* K */
        case 0x0F: return 0x25; /* L */
        case 0x10: return 0x2E; /* M */
        case 0x11: return 0x2D; /* N */
        case 0x12: return 0x1F; /* O */
        case 0x13: return 0x23; /* P */
        case 0x14: return 0x0C; /* Q */
        case 0x15: return 0x0F; /* R */
        case 0x16: return 0x01; /* S */
        case 0x17: return 0x11; /* T */
        case 0x18: return 0x20; /* U */
        case 0x19: return 0x09; /* V */
        case 0x1A: return 0x0D; /* W */
        case 0x1B: return 0x07; /* X */
        case 0x1C: return 0x10; /* Y */
        case 0x1D: return 0x06; /* Z */
        case 0x1E: return 0x12; /* 1 */
        case 0x1F: return 0x13; /* 2 */
        case 0x20: return 0x14; /* 3 */
        case 0x21: return 0x15; /* 4 */
        case 0x22: return 0x17; /* 5 */
        case 0x23: return 0x16; /* 6 */
        case 0x24: return 0x1A; /* 7 */
        case 0x25: return 0x1C; /* 8 */
        case 0x26: return 0x19; /* 9 */
        case 0x27: return 0x1D; /* 0 */
        case 0x28: return kScanReturn;
        case 0x2A: return kScanDelete;
        case 0x2B: return kScanTab;
        case 0x2C: return kScanSpace;
        case 0x29: return kScanEscape;
        default: return 0xFFFF;
    }
}

static bool xhci_hid_has_key(const uint8_t *report, uint8_t key, uint8_t end) {
    for (uint8_t i = 2; i < end; i++) {
        if (report[i] == key) {
            return true;
        }
    }
    return false;
}

static void xhci_hid_handle_modifiers(uint8_t current, uint8_t previous) {
    struct {
        uint8_t mask;
        UInt16 scancode;
    } mods[] = {
        {0x01, kScanControl}, {0x02, kScanShift}, {0x04, kScanOption}, {0x08, kScanCommand},
        {0x10, kScanRightControl}, {0x20, kScanRightShift}, {0x40, kScanRightOption}, {0x80, kScanCommand}
    };

    UInt16 modifiers = xhci_hid_modifiers(current);
    UInt32 ts = TickCount();

    for (unsigned i = 0; i < sizeof(mods)/sizeof(mods[0]); i++) {
        bool now = (current & mods[i].mask) != 0;
        bool prev = (previous & mods[i].mask) != 0;
        if (now != prev) {
            ProcessRawKeyboardEvent(mods[i].scancode, now, modifiers, ts);
        }
    }
}

static void xhci_handle_hid_keyboard(xhci_hid_dev_t *dev, const uint8_t *report) {
    uint8_t prev_mods = dev->last_report[0];
    uint8_t cur_mods = report[0];
    xhci_hid_handle_modifiers(cur_mods, prev_mods);

    UInt16 modifiers = xhci_hid_modifiers(cur_mods);
    UInt32 ts = TickCount();
    uint8_t end = dev->mps;
    if (end > sizeof(dev->last_report)) {
        end = (uint8_t)sizeof(dev->last_report);
    }
    if (end < 8) {
        end = 8;
    }

    for (uint8_t i = 2; i < end; i++) {
        uint8_t key = dev->last_report[i];
        if (key > 3 && !xhci_hid_has_key(report, key, end)) {            /* 1-3 are rollover/POST error codes, not keys (as in usbkbd) */
            UInt16 sc = xhci_hid_to_mac_scan(key);
            if (sc != 0xFFFF) {
                ProcessRawKeyboardEvent(sc, false, modifiers, ts);
            }
        }
    }

    for (uint8_t i = 2; i < end; i++) {
        uint8_t key = report[i];
        if (key > 3 && !xhci_hid_has_key(dev->last_report, key, end)) {
            UInt16 sc = xhci_hid_to_mac_scan(key);
            if (sc != 0xFFFF) {
                ProcessRawKeyboardEvent(sc, true, modifiers, ts);
            }
        }
    }

    memcpy(dev->last_report, report, sizeof(dev->last_report));
}

static inline uint32_t mmio_read32(uintptr_t base, uint32_t off) {
    volatile uint32_t *ptr = (volatile uint32_t *)(base + off);
    return *ptr;
}

static inline void mmio_write32(uintptr_t base, uint32_t off, uint32_t value) {
    volatile uint32_t *ptr = (volatile uint32_t *)(base + off);
    *ptr = value;
}

/* Halt, reset, and wait until the controller is ready, in the order the spec and Linux's xhci_reset use: the reset bit must clear first (while
 * it is set the controller may not yet show "not ready", so looking at CNR alone can see the state from BEFORE the reset begins and let us
 * program registers that the reset then wipes), and only then CNR. All waits are by the clock. */
static bool xhci_reset(uintptr_t base, uint32_t cap_len) {
    uintptr_t op_base = base + cap_len;
    uint32_t cmd = mmio_read32(op_base, XHCI_USBCMD);
    cmd &= ~XHCI_CMD_RUN;
    mmio_write32(op_base, XHCI_USBCMD, cmd);

    for (uint32_t ms = 0; ms < 200; ms++) {                       /* halted within 16 ms on a working controller */
        if (mmio_read32(op_base, XHCI_USBSTS) & XHCI_STS_HCH) break;
        xhci_udelay(1000);
    }

    cmd = mmio_read32(op_base, XHCI_USBCMD) | XHCI_CMD_RESET;
    mmio_write32(op_base, XHCI_USBCMD, cmd);
    xhci_udelay(1000);                                            /* some controllers must not be touched for 1 ms after HCRST */

    bool reset_done = false;
    for (uint32_t ms = 0; ms < 1000; ms++) {
        if ((mmio_read32(op_base, XHCI_USBCMD) & XHCI_CMD_RESET) == 0) { reset_done = true; break; }
        xhci_udelay(1000);
    }
    if (!reset_done) return false;

    for (uint32_t ms = 0; ms < 1000; ms++) {
        if ((mmio_read32(op_base, XHCI_USBSTS) & XHCI_STS_CNR) == 0) return true;
        xhci_udelay(1000);
    }
    return false;
}

static bool xhci_start(uintptr_t base, uint32_t cap_len) {
    uintptr_t op_base = base + cap_len;
    mmio_write32(op_base, XHCI_USBSTS, 0x1C);                     /* clear leftover host-error / event / port-change flags (write 1 to clear) */
    uint32_t cmd = mmio_read32(op_base, XHCI_USBCMD);
    cmd |= XHCI_CMD_RUN | XHCI_CMD_INTE;
    mmio_write32(op_base, XHCI_USBCMD, cmd);

    for (uint32_t ms = 0; ms < 500; ms++) {                       /* the controller has 16 ms to leave the halted state; give it far more */
        uint32_t sts = mmio_read32(op_base, XHCI_USBSTS);
        if ((sts & XHCI_STS_HCH) == 0) {
            return true;
        }
        xhci_udelay(1000);
    }
    serial_printf("[XHCI] start failed: USBSTS=0x%08x USBCMD=0x%08x (bit2 of USBSTS = host system error: a DMA address the controller cannot reach)\n",
                  mmio_read32(op_base, XHCI_USBSTS), mmio_read32(op_base, XHCI_USBCMD));
    return false;
}

static const char *xhci_speed_name(uint32_t portsc) {
    uint32_t speed = (portsc >> 10) & 0xF;
    switch (speed) {
        case 1: return "full";
        case 2: return "low";
        case 3: return "high";
        case 4: return "super";
        case 5: return "super+";
        default: return "unknown";
    }
}

static bool xhci_port_reset(uintptr_t op_base, uint8_t port) {
    uintptr_t off = XHCI_PORTSC_BASE + port * XHCI_PORTSC_STRIDE;
    uint32_t portsc = mmio_read32(op_base, off);
    if ((portsc & XHCI_PORTSC_CCS) == 0) {
        return false;
    }

    /* Set PR (port reset). Write back only the power bit: the change bits are write-1-to-clear and PED is write-1-to-DISABLE, so echoing
     * the whole register would disable a port and swallow events. */
    mmio_write32(op_base, off, (portsc & (1u << 9)) | XHCI_PORTSC_PR);

    /* Done is "Port Reset Change" set, or PR clear with the port enabled. PR alone is not enough: right after the write a controller may
     * not show PR yet, and a read of "PR clear" then means "not started", not "finished" (the X470 chipset controller does this: our old
     * check gave up at once and the ports were enabled a moment later). A USB 2 reset lasts 10-50 ms; allow half a second. */
    xhci_udelay(1000);
    for (uint32_t ms = 0; ms < 500; ms++) {
        uint32_t now = mmio_read32(op_base, off);
        if ((now & XHCI_PORTSC_PRC) || (!(now & XHCI_PORTSC_PR) && (now & XHCI_PORTSC_PED))) {
            xhci_udelay(20000);                                   /* the device's reset recovery time (10 ms) and then some */
            now = mmio_read32(op_base, off);
            mmio_write32(op_base, off, (now & (1u << 9)) | 0x00FE0000u);   /* the change bits (17-23), to clear them */
            if (!(now & XHCI_PORTSC_PED)) serial_printf("[XHCI] port %u: reset finished but port not enabled, PORTSC=0x%08x\n", (unsigned)port + 1, now);
            return (now & XHCI_PORTSC_PED) != 0;
        }
        xhci_udelay(1000);
    }
    serial_printf("[XHCI] port %u: reset did not finish, PORTSC=0x%08x\n", (unsigned)port + 1, mmio_read32(op_base, off));
    return false;
}

/* USB Legacy Support (xECP capability 1): take the controller from the firmware, which otherwise keeps it for legacy keyboard emulation. */
static void xhci_take_from_firmware(uintptr_t base, uint32_t hccparams1) {
    uint32_t off = ((hccparams1 >> 16) & 0xFFFFu) << 2;
    for (int guard = 0; off && guard < 32; guard++) {
        uint32_t cap = mmio_read32(base, off);
        if ((cap & 0xFFu) == 1) {
            serial_printf("[XHCI] legacy support cap at +0x%x = 0x%08x\n", off, cap);
            if (cap & (1u << 16)) {                                            /* BIOS owned */
                mmio_write32(base, off, cap | (1u << 24));                      /* request OS ownership */
                for (int ms = 0; ms < 1000; ms++) {                            /* the firmware gets a second, as in Linux */
                    if (!(mmio_read32(base, off) & (1u << 16))) break;
                    xhci_udelay(1000);
                }
                serial_printf("[XHCI] handoff %s\n", (mmio_read32(base, off) & (1u << 16)) ? "timed out" : "done");
            }
            mmio_write32(base, off + 4, 0xE0000000u);                           /* SMI enables off, pending status cleared */
            return;
        }
        uint32_t next = (cap >> 8) & 0xFFu;
        if (!next) break;
        off += next << 2;
    }
}

/* stop a controller we are done with, so it stops using the rings the next one will reuse */
static void xhci_halt(uintptr_t base) {
    uintptr_t op = base + (mmio_read32(base, XHCI_CAPLENGTH) & 0xFFu);
    mmio_write32(op, XHCI_USBCMD, mmio_read32(op, XHCI_USBCMD) & ~XHCI_CMD_RUN);
    for (int ms = 0; ms < 20 && !(mmio_read32(op, XHCI_USBSTS) & XHCI_STS_HCH); ms++) xhci_udelay(1000);
    mmio_write32(op, XHCI_USBCMD, mmio_read32(op, XHCI_USBCMD) | XHCI_CMD_RESET);
}

bool xhci_init_x86(void) {
    static pci_device_t devices[PCI_MAX_SCAN];
    int found = pci_scan(devices, PCI_MAX_SCAN);
    if (found > PCI_MAX_SCAN) {
        found = PCI_MAX_SCAN;
    }

    for (int k = 0; k < g_ctl_count; k++) if (g_ctls[k].xhci_base) xhci_halt(g_ctls[k].xhci_base);     /* a second pass starts afresh */
    memset(g_ctls, 0, sizeof(g_ctls));
    g_ctl_count = 0;
    g_cc = &g_ctls[0];

    for (int i = 0; i < found; i++) {
        if (g_ctl_count >= XHCI_MAX_CTL) break;
        if (devices[i].class_code == XHCI_CLASS_CODE &&
            devices[i].subclass == XHCI_SUBCLASS &&
            devices[i].prog_if == XHCI_PROG_IF) {

            uint32_t cmd = pci_read_config_dword(
                devices[i].bus, devices[i].slot, devices[i].func, 0x04);
            cmd |= (1 << 1); /* Memory Space */
            cmd |= (1 << 2); /* Bus Master */
            pci_write_config_dword(
                devices[i].bus, devices[i].slot, devices[i].func, 0x04, cmd);

            /* A 64-bit BAR (QEMU's qemu-xhci, most real controllers) keeps its upper half in the next one, and firmware may put it above
             * the 4 GiB the boot tables identity-map: it gets a window of its own. */
            uint64_t phys = devices[i].bar_addrs[0];
            if (((devices[i].bars[0] >> 1) & 3) == 2) phys |= (uint64_t)devices[i].bar_addrs[1] << 32;
            uintptr_t base = (uintptr_t)Mmio_Map(phys, devices[i].bar_sizes[0] ? devices[i].bar_sizes[0] : 0x4000);
            if (!base) { serial_puts("[XHCI] cannot map the controller's registers\n"); continue; }
            serial_printf("[XHCI] MMIO phys=0x%llx size=0x%08x\n", (unsigned long long)phys, devices[i].bar_sizes[0]);
            usb_core_x86_register_controller(USB_CTRL_XHCI, base, true);
            g_cc = &g_ctls[g_ctl_count];

            uint8_t cap_len = (uint8_t)(mmio_read32(base, XHCI_CAPLENGTH) & 0xFF);
            uint16_t version = (uint16_t)((mmio_read32(base, XHCI_HCIVERSION)) & 0xFFFF);
            uint32_t params1 = mmio_read32(base, XHCI_HCSPARAMS1);
            uint32_t hccparams1 = mmio_read32(base, XHCI_HCCPARAMS1);
            uint32_t dboff = mmio_read32(base, XHCI_DBOFF) & ~0x3u;
            uint32_t rtsoff = mmio_read32(base, XHCI_RTSOFF) & ~0x1Fu;
            uint8_t max_slots = (uint8_t)(params1 & 0xFF);
            uint8_t ports = (uint8_t)((params1 >> 24) & 0xFF);
            if (ports == 0) {
                ports = MAX_XHCI_PORTS;
            }
            g_ctx_size = (hccparams1 & (1u << 2)) ? 64 : 32;
            g_xhci_cap_len = cap_len;
            g_xhci_ports = ports;
            g_xhci_max_slots = max_slots;

            serial_printf("[XHCI] controller %d:%02x.%x caplen=%u version=%x ports=%u slots=%u\n",
                          devices[i].bus, devices[i].slot, devices[i].func, cap_len, version, ports, max_slots);
            xhci_take_from_firmware(base, hccparams1);
            serial_printf("[XHCI] dboff=0x%08x rtsoff=0x%08x ctx=%u\n", dboff, rtsoff, g_ctx_size);

            if (!xhci_reset(base, cap_len)) {
                serial_puts("[XHCI] reset timeout\n");
                continue;
            }

            xhci_ring_init();

            uintptr_t op_base = base + cap_len;
            g_xhci_base = base;
            g_xhci_dboff = dboff;
            g_xhci_rt_base = base + rtsoff;
            /* Scratchpad buffers: most real controllers (AMD, ASMedia, Intel) keep working state in memory the host gives them, named by
             * DCBAA entry 0; without it they fail to run or misbehave. QEMU asks for none. */
            {
                uint32_t sp2 = mmio_read32(base, XHCI_HCSPARAMS2);
                uint32_t nsp = (((sp2 >> 21) & 0x1Fu) << 5) | ((sp2 >> 27) & 0x1Fu);
                if (nsp > 64) { serial_printf("[XHCI] controller wants %u scratchpad pages, only 64 provided\n", nsp); nsp = 64; }
                if (nsp) {
                    memset(g_scratch_pg, 0, sizeof g_scratch_pg);
                    for (uint32_t k = 0; k < nsp; k++) g_scratch_arr[k] = (uint64_t)DMA(&g_scratch_pg[k][0]);
                    g_dcbaa[0] = (uint64_t)DMA(&g_scratch_arr[0]);
                    serial_printf("[XHCI] %u scratchpad page(s)\n", nsp);
                }
            }
            /* Program DCBAA */
            mmio_write32(op_base, XHCI_DCBAAP_LO, (uint32_t)(DMA(&g_dcbaa[0]) & 0xFFFFFFFFu));
            mmio_write32(op_base, XHCI_DCBAAP_HI, 0);

            /* Program command ring */
            uintptr_t cmd_ring_ptr = DMA(&g_cmd_ring[0]);
            mmio_write32(op_base, XHCI_CRCR_LO, (uint32_t)(cmd_ring_ptr & 0xFFFFFFFFu) | XHCI_TRB_CYCLE);
#if UINTPTR_MAX > 0xFFFFFFFFu
            mmio_write32(op_base, XHCI_CRCR_HI, (uint32_t)(cmd_ring_ptr >> 32));
#else
            mmio_write32(op_base, XHCI_CRCR_HI, 0);
#endif

            /* Event ring (interrupter 0) */
            g_erst[0].seg_base = (uint64_t)DMA(&g_evt_ring[0]);
            g_erst[0].seg_size = (uint32_t)(sizeof(g_evt_ring) / sizeof(g_evt_ring[0]));

            uintptr_t rt_base = base + rtsoff;
            mmio_write32(rt_base, XHCI_RT_ERSTSZ, 1);
            mmio_write32(rt_base, XHCI_RT_ERSTBA_LO, (uint32_t)(DMA(&g_erst[0]) & 0xFFFFFFFFu));
            mmio_write32(rt_base, XHCI_RT_ERSTBA_HI, 0);
            mmio_write32(rt_base, XHCI_RT_ERDP_LO, (uint32_t)(DMA(&g_evt_ring[0]) & 0xFFFFFFFFu));
            mmio_write32(rt_base, XHCI_RT_ERDP_HI, 0);

            /* Enable interrupter (IE bit) */
            mmio_write32(rt_base, XHCI_RT_IMAN, 0x2);
            mmio_write32(rt_base, XHCI_RT_IMOD, 0);

            /* Set max device slots enabled */
            uint8_t slots_enabled = g_xhci_max_slots;
            if (slots_enabled == 0) {
                slots_enabled = 1;
            }
            if (slots_enabled > MAX_XHCI_SLOTS) {
                slots_enabled = MAX_XHCI_SLOTS;
            }
            mmio_write32(op_base, XHCI_CONFIG, slots_enabled);

            /* Interrupts: MSI to the local APIC on this controller's own line. Without it the waits drain the ring themselves. */
            {
                uint8_t irq = (uint8_t)(MSI_IRQ_XHCI0 + (g_cc - g_ctls));
                g_cc->evq_head = g_cc->evq_tail = 0;
                g_cc->msi = pci_msi_enable(&devices[i], irq, xhci_msi_handler) ? 1 : 0;
                serial_printf("[XHCI] interrupts: %s\n", g_cc->msi ? "MSI" : "none (no MSI capability or local APIC): polled");
            }

            if (!xhci_start(base, cap_len)) {
                serial_puts("[XHCI] start timeout\n");
                continue;
            }

            /* Power on ports if needed */
            for (uint8_t p = 0; p < ports; p++) {
                uint32_t portsc = mmio_read32(op_base, XHCI_PORTSC_BASE + p * XHCI_PORTSC_STRIDE);
                if ((portsc & XHCI_PORTSC_PP) == 0) {
                    mmio_write32(op_base, XHCI_PORTSC_BASE + p * XHCI_PORTSC_STRIDE,
                                 portsc | XHCI_PORTSC_PP);
                }
            }

            /* Wait for devices to signal connection after port power-on */
            serial_puts("[XHCI] Waiting for port power settle...\n");
            xhci_udelay(120000);        /* power-on-to-power-good (20 ms) plus the 100 ms connect debounce USB 2.0 asks for */

            /* Test: issue a NO-OP command */
            xhci_cmd_ring_enqueue_noop();
            xhci_ring_doorbell(base, dboff, 0);
            if (xhci_poll_cmd_complete(rt_base, NULL)) {
                serial_puts("[XHCI] NOOP command completed\n");
            } else {
                serial_puts("[XHCI] NOOP command timeout\n");
            }
            for (uint8_t p = 0; p < ports; p++) {
                xhci_enumerate_port(p);
            }

            serial_puts("[XHCI] Phase-1 init complete (HID keyboard/mouse enabled)\n");
            g_ctl_count++;                                                      /* kept: every controller stays running */
        }
    }
    g_cc = &g_ctls[0];
    for (int k = 0; k < g_ctl_count; k++) {                                     /* the MSC API works on g_cc: the controller with a disk, else the first with input */
        xhci_ctl_t *c = &g_ctls[k];
        for (int j = 0; j < MAX_XHCI_PORTS; j++) if (c->msc[j].present) { g_cc = c; goto picked; }
    }
picked:
    serial_printf("[XHCI] %d controller(s) running\n", g_ctl_count);
    if (g_ctl_count) return true;

    serial_puts("[XHCI] controller not found\n");
    return false;
}

void xhci_poll_hid_x86(void) {
    xhci_ctl_t *keep = g_cc;
    for (int k = 0; k < g_ctl_count; k++) {
        g_cc = &g_ctls[k];
        if (!g_xhci_base || !g_xhci_rt_base) continue;
        uint8_t ports = MAX_XHCI_PORTS;
        if (ports > MAX_XHCI_PORTS) ports = MAX_XHCI_PORTS;
        for (uint8_t i = 0; i < ports; i++) {
            xhci_hid_submit(g_xhci_base, g_xhci_dboff, &g_hid_kbd[i]);
            xhci_hid_submit(g_xhci_base, g_xhci_dboff, &g_hid_mouse[i]);
        }
        xhci_hid_poll_events(g_xhci_rt_base);
        xhci_poll_ports_hotplug();
    }
    g_cc = keep;
}
