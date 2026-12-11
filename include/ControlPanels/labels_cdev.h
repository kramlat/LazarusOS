/* Declarations for functions defined in src/ControlPanels/labels_cdev.c and used from other files.
 * (Generated from the definitions when the missing-prototypes gate was introduced;
 * edit freely, but keep one declaration per function and no `extern` copies elsewhere.) */
#ifndef INCLUDE_CONTROLPANELS_LABELS_CDEV_H
#define INCLUDE_CONTROLPANELS_LABELS_CDEV_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "SystemTypes.h"

#ifdef __cplusplus
extern "C" {
#endif

void LabelsPanel_Open(void);
Boolean LabelsPanel_HandleEvent(EventRecord* ev);

#ifdef __cplusplus
}
#endif

#endif /* INCLUDE_CONTROLPANELS_LABELS_CDEV_H */
