/* Declarations shared between idt and its users. */
#ifndef LAZARUS_IDT_H
#define LAZARUS_IDT_H

#include "SystemTypes.h"

extern void exc0(void);  extern void exc1(void);  extern void exc2(void);
extern void exc12(void); extern void exc13(void); extern void exc14(void);
extern void exc15(void); extern void exc16(void); extern void exc17(void);
extern void exc18(void); extern void exc19(void);
extern void exc3(void);  extern void exc4(void);  extern void exc5(void);
extern void exc6(void);  extern void exc7(void);  extern void exc8(void);
extern void exc9(void);  extern void exc10(void); extern void exc11(void);
extern void irq0(void);
extern void irq1(void);
extern void irq10(void);
extern void irq11(void);
extern void irq12(void);
extern void irq13(void);
extern void irq14(void);
extern void irq15(void);
extern void irq2(void);
extern void irq3(void);
extern void irq4(void);
extern void irq5(void);
extern void irq6(void);
extern void irq7(void);
extern void irq8(void);
extern void irq9(void);
extern void irq16(void); extern void irq17(void); extern void irq18(void); extern void irq19(void);
extern void irq20(void); extern void irq21(void); extern void irq22(void); extern void irq23(void);
extern void irq24(void); extern void irq25(void); extern void irq26(void); extern void irq27(void);
extern void irq28(void); extern void irq29(void); extern void irq30(void); extern void irq31(void);
extern void isr_default(void);

#endif /* LAZARUS_IDT_H */
