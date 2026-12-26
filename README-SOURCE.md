# VGAFix-XP7-efi v1.0 Beta - source

Source of everything in the release that is not a Microsoft file.

| File | What it is |
|---|---|
| `vgapatch.c` | the patch tool (`vgapatch.exe`). Windows build uses kernel32 only, no C library; `-DVP_POSIX` builds the same code natively for testing |
| `kernel32.def` | import list for the Windows build |
| `build.sh` | builds `out/vgapatch.exe` and `out/vgapatch_host` (clang, lld, llvm) |
| `make_vpatch.py` | makes `vgapnp.vpatch` from original and finished drivers |
| `scripts/` | `VGAFix.cmd`, `VGAFix-Diag.cmd`, `videoid.ps1`, `vgadiag.cmd` (same as in the release) |

`vidinfo.exe` (the green test screen's GPU info tool) is not built from this source.

## What vgapatch does

- `vgapatch sys <vgapnp.sys> <vgapnp.vpatch> <out>`: a build listed in the patch file gets its exact patch (plus the prepared test signature for Vista / 7). Any other 64-bit build is patched by searching for the check after the `VideoPortGetVgaStatus` call:
  `FF 15 <rel32>` (call) `83 7C 24 30|40 00` (cmp) then `74 xx` (je) -> `90 90`, or `75 xx` (jne) -> `EB xx`. The PE checksum is fixed and an old signature removed.
- `vgapatch inf <display.inf> <out> nt5|nt6`: rule-based edits - adds `PCI\CC_0380`, puts `framebuf` first; nt6 adds a source-disk entry and comments out `LayoutFile` (for DISM); nt5 comments out `CopyFiles` in `[vga]` (so XP never copies the original driver back).
- Exit codes: 0 done (exact / already patched), 1 done by search (not signed), 2 not done (nothing written).

## Patch file format (`vgapnp.vpatch`)

Plain text, one `BUILD` block per known driver build:

```
BUILD <name>
SRC-SIZE / SRC-SHA256   the original file
DST-SIZE / DST-SHA256   the finished file
SET <offset> <old hex> <new hex>   (up to 8, 16 bytes each)
APPEND <hex>            bytes added at the end (the test signature)
```

The `SET` lines only hold header fields and the 2-byte jump; `APPEND` is the signature made with the project's own test certificate. No Microsoft code is in the file.

## Adding a driver build

1. `out/vgapatch_host sys orig.sys /dev/null patched.sys` (the search patches it and fixes the checksum).
2. Vista / 7: sign it with the project's test certificate (SHA-1, which Vista / 7 need), for example
   `osslsigncode sign -certs cert.pem -key key.pem -h sha1 -n "VGAFix-XP7-efi Standard VGA driver" -in patched.sys -out final.sys`.
   XP x64 needs no signature (final = patched).
3. `python3 make_vpatch.py vgapnp.vpatch "name|orig.sys|final.sys" ...` with every build.

Keep the private key of the signing certificate out of any release.
