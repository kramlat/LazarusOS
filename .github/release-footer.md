### Downloads

- `lazarusos-<lang>.img`: fat UEFI disk image for one locale (`en`, `es`, `fr`, `de`, `zh`, `tw`): one image boots on x86_64, aarch64 and riscv64 UEFI machines
- `lazarusos-all-languages.img`: the same fat image with every locale

Release builds carry no git build line in About This Computer.

### Running

Write an image to a USB stick for a UEFI machine (Secure Boot off), or boot the x86_64 side in QEMU with OVMF (the aarch64 and riscv64 sides boot under edk2 on QEMU `virt`):

```bash
qemu-system-x86_64 -machine q35 -m 1024 -device virtio-gpu-pci,max_outputs=1 -vga none \
  -drive if=pflash,format=raw,readonly=on,file=/usr/share/OVMF/OVMF_CODE_4M.fd \
  -drive if=pflash,format=raw,file=OVMF_VARS.fd \
  -drive format=raw,file=lazarusos-en.img -serial stdio
```
