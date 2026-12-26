# Third-party code

| Part | Version | Licence | Used for |
|---|---|---|---|
| CommonLibSSE-NG (github.com/alandtse/CommonLibVR) | v4.39.3, commit 635c416802c801c2f9b6ca37dabf9682f852f763 | MIT, (c) 2018 Ryan-rsm-McKenzie | Linked into the DLL |
| Stable Cosserat Rods (github.com/jerryhsu32/StableCosseratRods) | 2025 | MIT, (c) 2025 Jerry Hsu, full text below | Rod steps in src/core/Strand.cpp, adapted |

CommonLibSSE-NG changed to GPL-3.0-or-later on 25 July 2026 (commit 12f85186).
v4.39.3 is the last release before that. **Do not raise the version** without
deciding to change this mod's licence. CI checks the commit and the licence file.

The library's own packages (spdlog, DirectXMath, DirectXTK, rapidcsv, openvr
headers) keep their own licences; list their notices here before a public release.

SKSE Menu Framework (GPL-3.0) is optional and nothing of it is included: its functions
are looked up by name in the player's own copy.

No code or assets from OStrands are used.

## Stable Cosserat Rods licence

Copyright 2025 Jerry Hsu

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
