# Licensing

LazarusOS is free software, licensed under the **GNU General Public License, version 3 or (at your option) any later version** (`GPL-3.0-or-later`). The full text is in [LICENSE](LICENSE).

## Origins and third-party parts

- The project grew out of an earlier open-source System 7 reimplementation, released under the MIT License, Copyright (c) 2025 Kelsi Rae Davis. The MIT License is compatible with the GPL, and the original notice is kept, as the MIT License requires, in [LICENSES/MIT-original.txt](LICENSES/MIT-original.txt). Code that came from that project remains available under those terms as well.
- **GNU Unifont** (`resources/fonts/unifont-*`): GPL-2.0-or-later with the GNU font embedding exception, or SIL OFL 1.1. See `resources/fonts/UNIFONT-COPYING`.
- **Outline fonts** (`resources/fonts/ttf`): SIL Open Font License; each license file is in `resources/fonts/OFL-*.txt`, and `resources/fonts/README.md` lists which font is which.
- **Vulkan API headers** (`include/vulkan/`, `include/vk_video/`, from KhronosGroup/Vulkan-Headers): Apache-2.0 OR MIT, used under MIT. See [LICENSES/Khronos-Vulkan-Headers.txt](LICENSES/Khronos-Vulkan-Headers.txt).
- **Venus protocol encoders** (`src/Vulkan/vn_protocol.h`, cut by `scripts/mkvenus.pl` from venus-protocol's generated driver headers as carried by Mesa 25.1): MIT. See [LICENSES/venus-protocol.txt](LICENSES/venus-protocol.txt).
- **AMD GPU microcode** (`resources/firmware/amdgpu/`, the Polaris CP, RLC and SDMA images from the linux-firmware collection): AMD's redistribution licence, binary form only, loaded and never modified. See [resources/firmware/amdgpu/LICENSE.amdgpu](resources/firmware/amdgpu/LICENSE.amdgpu); the disk image carries the licence in the same folder as the images.
- **stb_truetype** (`include/FontManager/stb_truetype.h`): public domain or MIT, at your choice.
- The keyboard layouts and their icons in `resources/system/KeyboardLayouts.rsrc` (`KCHR`, `kcs#`, `kcs4`) were extracted from a classic Mac OS System file by the maintainer, who has chosen to include them in the repository. They are not covered by the GPL and remain the property of their original owners. The System file's alert sounds are LazarusOS's own (`scripts/mksystemsnd.pl`).
- The icon, bundle and resource-fork files under `src/Apps/*/resources/` were extracted from classic Macintosh software by the maintainer, who has chosen to include them in the repository. They are not covered by the GPL and remain the property of their original owners. "Macintosh", "System 7", "QuickDraw" and related names are trademarks of Apple Inc.

## Contributions

By contributing you agree that your work is licensed under `GPL-3.0-or-later`.
