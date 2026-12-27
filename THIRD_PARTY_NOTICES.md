# Third-party notices

## ReXGlue SDK

https://github.com/rexglue/rexglue-sdk v0.11.0, BSD 3-Clause. Copyright (c) 2026, Tom Clay. Portions
derived from the Xenia project, Copyright (c) 2022, Ben Vanik and Xenia project contributors
(https://xenia.jp). This repository applies patches to the SDK (`patches/`), which stay under the
SDK's license.

## Components built into the release

Each text below is in `licenses/`, in the repository and in every download.

| Component | Licence | Text | Built into |
| --- | --- | --- | --- |
| ReXGlue SDK and Xenia | BSD 3-Clause | `rexglue-sdk-and-xenia.txt` | the `rex*` libraries and the game exe |
| VIXL and freedreno code in the SDK | BSD 3-Clause, MIT | `rexglue-sdk-borrowed-code.txt` | `rexbase`, GPU libraries |
| FFmpeg 4.4, xenia fork | LGPL 2.1+ (some files MIT, BSD, zlib, IJG) | `ffmpeg.txt`, `ffmpeg-file-notices.txt` | `rexkernel` |
| libmspack | LGPL 2.1 | `libmspack.txt` | `rexfilesystem` |
| ExCrypt (with Brian Gladman's SHA-2) | BSD 3-Clause | `excrypt.txt` | `rexkernel`, `rexfilesystem` |
| TLSF | BSD 3-Clause | `tlsf.txt` | `rexkernel` |
| xxHash | BSD 2-Clause | `xxhash.txt` | `rexbase`, `rexkernel`, GPU libraries |
| spdlog | MIT | `spdlog.txt` | `rexbase` |
| toml++ (with Bjoern Hoehrmann's UTF-8 decoder) | MIT | `tomlplusplus.txt` | SDK libraries |
| SIMD Everywhere | MIT | `simde.txt` | SDK libraries |
| glslang | BSD and others | `glslang.txt` | Vulkan GPU library |
| Dear ImGui | MIT | `dear-imgui.txt` | `rexui` |
| Proggy fonts (Tristan Grimmer) | MIT | `proggy-fonts.txt` | `rexui` |
| stb_image | MIT or public domain | `stb_image.txt` | `rexui` |
| RenderDoc API header | MIT | `renderdoc-api-header.txt` | GPU libraries |
| NVIDIA FXAA 3.11 shaders | BSD 3-Clause | `fxaa.txt` | GPU libraries |
| GPU pacing code from the Skullburglar recomp | BSD 3-Clause | `skullburglar.txt` | Vulkan GPU library |
| DXBC checksum (AMD, RSA MD5) | see text | `dxbc-checksum.txt` | Direct3D 12 GPU library |
| DirectXShaderCompiler API headers | NCSA | `directx-shader-compiler-headers.txt` | Direct3D 12 GPU library |
| Vulkan headers | Apache 2.0 | `vulkan-headers.txt`, `apache-2.0.txt` | Vulkan GPU library, SDL |
| Vulkan Memory Allocator | MIT | `vulkan-memory-allocator.txt` | Vulkan GPU library |
| SDL 3 | zlib | `sdl3.txt` | `SDL3` |
| HIDAPI and yuv2rgb inside SDL | BSD | `sdl3-hidapi.txt`, `sdl3-yuv2rgb.txt` | `SDL3` |
| Other notices inside SDL | see text | `sdl3-other-notices.txt` | `SDL3` |
| Wayland protocol definitions | MIT and similar | `wayland-protocols.txt` | `SDL3` (Linux) |
| Tracy client and the libraries inside it | BSD, MIT | `tracy.txt`, `tracy-bundled.txt` | `TracyClient` |
| libbacktrace inside Tracy | BSD 3-Clause | `tracy-libbacktrace.txt` | `TracyClient` (Linux) |

FFmpeg and libmspack are LGPL. Their source is public at the commits this build uses:
https://github.com/wmarti/FFmpeg/tree/0604b464c7cb4ebc94940cf1f324a3b26b87717c and
https://github.com/kyz/libmspack/tree/305907723a4e7ab2018e58040059ffb5e77db837 . Each is linked into
its own library, which you can rebuild from this repository and the SDK (see `patches/` and `tools/`)
and drop in place of the shipped one.

## AMD FidelityFX CAS and FSR 1

The SDK patch `patches/rexglue-ffx-present.patch` adds the presenter's AMD FidelityFX
Contrast Adaptive Sharpening and Super Resolution 1 passes, using the shaders as built by the
Xenia project (BSD 3-Clause, see the SDK notice above) from AMD's
[FidelityFX-CAS](https://github.com/GPUOpen-Effects/FidelityFX-CAS) and
[FidelityFX-FSR](https://github.com/GPUOpen-Effects/FidelityFX-FSR) sources.

```
MIT License

Copyright (c) 2020 Advanced Micro Devices, Inc. All rights reserved. (FidelityFX CAS)
Copyright (c) 2021 Advanced Micro Devices, Inc. All rights reserved. (FidelityFX FSR)

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in
all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
THE SOFTWARE.
```

## darkuni's recomp menus

The launcher / options menu (`blitz/src/blitz_menu.cpp`, `blitz/src/blitz_ui.h`)
adapts the layout and behaviour of the menus in
[darkuni/outrun-arcade-recomp](https://github.com/darkuni/outrun-arcade-recomp).

```
MIT License

Copyright (c) 2026 darkuni

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

## LAN play from isothetwink's fork

`blitz/src/blitz_lan*.{cpp,h}` and the LAN page of the menu come from
[isothetwink/Online-Blitz-TheLeague-II-Recomp](https://github.com/isothetwink/Online-Blitz-TheLeague-II-Recomp)
(v1.3.0).

```
MIT License

Copyright (c) 2026 isothetwink

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```
