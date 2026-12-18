/*
 * aml.h - the ACPI Machine Language interpreter (ACPI stage 3)
 *
 * Loads the DSDT and every SSDT into a namespace and evaluates control methods, so the kernel can ask the firmware what only AML knows:
 * PCI interrupt routing (_PRT and its link devices), sleep-state values (_S3_, _S5_), device identity (_HID, _ADR, _STA, _CRS).
 *
 * Covered: the whole namespace grammar (Scope, Device, Method, Name, Alias, External, Processor, PowerResource, ThermalZone,
 * OperationRegion, Field, IndexField, BankField, Create*Field, Mutex, Event), control flow, the integer/string/buffer/package
 * operators, references (RefOf, DerefOf, Index, CondRefOf), and field access to SystemMemory, SystemIO and PCI_Config regions.
 * Embedded-controller, SMBus and other address spaces read as zero and ignore writes; Load/LoadTable/Unload are deferred.
 */
#ifndef X86_AML_H
#define X86_AML_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct aml_node aml_node;
typedef struct aml_obj aml_obj;

enum {   /* the ObjectType values of the ACPI specification */
    AML_UNINIT = 0, AML_INTEGER = 1, AML_STRING = 2, AML_BUFFER = 3, AML_PACKAGE = 4, AML_FIELD = 5, AML_DEVICE = 6,
    AML_EVENT = 7, AML_METHOD = 8, AML_MUTEX = 9, AML_REGION = 10, AML_POWER = 11, AML_PROCESSOR = 12, AML_THERMAL = 13,
    AML_BUFFIELD = 14, AML_DEBUG = 16, AML_REFERENCE = 20
};

/* Load DSDT then SSDTs (whole tables, header included). int64: DSDT revision 2 or later (32-bit integers before). */
bool aml_load(const uint8_t *const tables[], uint32_t count, bool int64);

aml_node *aml_root(void);
aml_node *aml_lookup(aml_node *scope, const char *path);   /* "\\_SB_.PCI0" from the root, or one segment "_PRT" below `scope` */
aml_node *aml_first_child(aml_node *n);
aml_node *aml_next(aml_node *n);
int aml_node_type(aml_node *n);
void aml_node_path(aml_node *n, char *buf, size_t len);

/* Evaluation. aml_begin() starts a new evaluation: everything returned before it (results, objects made with aml_make_int) is gone.
 * aml_eval runs a method (with args) or reads a named object; NULL on failure or when the node is missing. */
void aml_begin(void);
aml_obj *aml_make_int(uint64_t v);
aml_obj *aml_eval(aml_node *n, aml_obj *const args[], int argc);
aml_obj *aml_eval_child(aml_node *n, const char *seg);   /* aml_eval of a direct child, no arguments */

int aml_type(const aml_obj *o);
uint64_t aml_int(const aml_obj *o);                      /* integers, and strings/buffers converted as AML converts them */
uint32_t aml_len(const aml_obj *o);                      /* string/buffer length, package element count */
const uint8_t *aml_bytes(const aml_obj *o);              /* string/buffer contents */
aml_obj *aml_elem(const aml_obj *pkg, uint32_t i);
aml_node *aml_ref_node(const aml_obj *o);                /* the named object a reference (or a name in a package) points to */

/* Notify(object, value) from AML. Called in the middle of an evaluation: the handler must only record it (no aml_* calls). */
typedef void (*aml_notify_fn)(aml_node *n, uint64_t value);
void aml_set_notify(aml_notify_fn fn);

#endif /* X86_AML_H */
