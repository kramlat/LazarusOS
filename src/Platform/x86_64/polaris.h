/* polaris.h - AMD Polaris (RX 470-590): the driver behind the Polaris Graphics Extension. See polaris.c. */
#ifndef POLARIS_H
#define POLARIS_H

/* Stage 1: find the card and report what it is (PCI, registers, VBIOS) to the diagnostic log. Reads only. */
void Polaris_Probe(void);

#endif
