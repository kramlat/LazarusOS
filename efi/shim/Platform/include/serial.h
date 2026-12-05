/* The loader's stand-in for the kernel's serial.h: the shared virtio drivers log through it. */
#ifndef LOADER_SHIM_SERIAL_H
#define LOADER_SHIM_SERIAL_H
void serial_puts(const char *s);
#endif
