<img width="356" height="130" alt="image" src="https://github.com/user-attachments/assets/e4084a95-3e29-4ef8-a7ec-04d032b9dd3f" />

# VGA380 - Standard VGA for XP, Vista and 7 on UEFI PCs
VGA380 gives Windows XP x64, Vista x64 and 7 x64 a working Standard VGA picture on PCs whose GPU reports PCI class 0380 ("other display controller") instead of 0300 (VGA). That includes Intel GPUs with legacy VGA turned off, such as Gemini Lake / UHD 600. On these PCs the Standard VGA driver never starts on the GPU, so Setup and Windows run with a black screen. VGAFix-XP7-efi patches the Standard VGA driver of the Windows you point it at and binds it to the GPU. It works on the XPDM display layer these Windows versions share (videoprt miniport + framebuf display driver).

It works together with [UltraWinEFI Loader](https://github.com/powerblastx/UltraWinEFI-Loader), which gives UEFI-only PCs the video BIOS (INT 10h / VESA) the Standard VGA driver draws through.



| Windows | vgapnp.sys | File offset | Change | Signature |
|---|---|---|---|---|
| XP x64 SP2 | 5.2.3790.1830 | `0x29FB` | `jne` -> `jmp` | none needed |
| Vista x64 SP1 / extended kernel | 6.0.6001.18000 | `0x1E36` | `je` -> `nop nop` | test-signed |
| 7 x64 | 6.1.7600.16385 | `0x238E` | `je` -> `nop nop` | test-signed |

  These builds get an exact, prepared result. Any other 64-bit build is patched by searching for the same check; that result is not signed.
- **INF** (`vgastd.inf`, built from the target's `display.inf`): adds `PCI\CC_0380` to the Standard VGA adapter and puts `framebuf` first. Vista / 7: staged with DISM. XP: copied to `Windows\inf`, with `CopyFiles` removed so XP never copies the original driver back.
- **Registry**: class 0380 and the GPU's own ID start the VGA driver at boot (critical device database), the GPU gets a complete "installed Standard VGA" entry (so Windows does not mark it as a failed install), and a fixed video key with `framebuf` and your screen size at 32-bit in every hardware profile.
- **XP**: the `dllcache` copy is replaced too, so Windows File Protection does not undo it.
- **Vista / 7**: test signing is turned on in the boot configuration you pick.

The original driver is kept as `vgapnp.sys.vgafix-orig`.

## Requirements

- Windows XP x64, Vista x64 or 7 x64 (64-bit only)
- UEFI-only PCs: [UltraWinEFI Loader](https://github.com/powerblastx/UltraWinEFI-Loader) with `Int10=1`
- Vista / 7: Secure Boot off, for test signing
- To run it: Windows PE x64 / Windows 7 Setup's Shift+F10 prompt, or a 64-bit Windows as administrator (PowerShell needed outside Windows PE)
- For images: `dism.exe` (Windows 7 Setup / PE or later has it)

## Install

Run `VGAFix.cmd` and pick:

1. **Install into an offline Windows (XP, Vista, 7)** - a Windows that is not running: from Windows PE / Setup's Shift+F10, or from another PC with the disk attached. It finds the Windows, shows what it found and what it will do, and asks `Y/N`.
2. **Add to a Windows image** - give a USB / DVD-folder drive letter (then choose `boot.wim`, `install.wim` or both) or the full path of a `.wim`. `boot.wim`: Setup shows a picture. `install.wim`: the Windows it installs has the fix (pick one edition or all; **install.wim is changed in place - keep a copy**). In Windows PE it asks for an NTFS drive for its work folder.

   Windows Setup's `boot.wim` has no `vgapnp.sys` of its own. VGAFix then takes the original from, in this order: a `vgapnp.sys` **you put next to `VGAFix.cmd`**, the `install.wim` next to the `boot.wim`, or a drive / folder it asks for. Use the first one when the two images are different Windows versions (e.g. a 7 `boot.wim` with a Vista `install.wim`): copy 7's `vgapnp.sys` (`C:\Windows\System32\drivers`) next to the script. A `display.inf` or `framebuf.dll` next to the script is used the same way.
3. **Uninstall from an offline Windows**
4. Exit

### Best results

The screen settings attach to the GPU by its exact device path, and a Windows only records that path after it has booted once on the PC. So for a new install:

1. Install, boot Windows once (black screen is fine), shut it down **normally** (`Win+R` > `shutdown -s -t 0`).
2. Run menu **1** again from Windows PE. The summary should now list your GPU with `[now: ...]`.
3. Boot Windows - it has a picture.

Run from Windows PE on the PC itself, VGAFix also adds the GPU that PE sees.

**Vista**: Vista's Setup finds no driver for the GPU during "installing devices" and marks it as a failed install. Run menu **1** on the installed Vista after Setup has finished (from Windows PE) - that repairs the entry and Vista starts with a picture.

## Uninstall

Menu **3**: puts the original `vgapnp.sys` back (and the XP `dllcache` copy), removes `vgastd.inf` (XP) or its driver package (Vista / 7), and removes the class 0380 entries. A patched `boot.wim` has its original saved as `boot-original.wim` in the work folder.

## Troubleshooting

- **Black screen** - boot once, shut down normally, run menu 1 again (see Best results). Vista / 7: press F8 > Disable Driver Signature Enforcement once to rule out signing.
- **Find out why** - `VGAFix-Diag.cmd`: option 1 turns on boot logging, option 2 collects the boot log, device-install logs, event logs and display registry keys into a `vgafix-diag-<drive>` folder.
- **Still black, driver loads** - check UltraWinEFI Loader is in the boot chain with `Int10=1`, and try the other screen size.
- **Logs** - `VGAFix-log.txt` next to the script.

## Files

- `VGAFix.cmd` - the installer (menu)
- `VGAFix-Diag.cmd` - collects logs when something does not work
- `vgapatch.exe`, `vgapnp.vpatch` - build the patched driver and INF from the target's own files
- `videoid.ps1` - writes the protected registry keys from a running Windows
- `vgadiag.cmd`, `vidinfo.exe` - the optional green test screen for `boot.wim`

## Tested

- Windows XP x64 SP2 - installed Windows: picture
- Windows Vista x64 SP2 (extended kernel) - installed Windows: picture (after a menu 1 run once Setup has finished)
- Windows 7 x64 - Setup `boot.wim`: picture
- Hardware: Intel Gemini Lake (UHD 600) with UltraWinEFI Loader. Other class 0380 GPUs should work the same way but have not been tested - please report.

The source of `vgapatch.exe` and the maintainer tools are in the separate source zip.

## Credits

Developed with the help of Claude AI. Not guaranteed to work on all hardware.

Thanks! - PBX Software - [www.powerblastx.com/software](https://www.powerblastx.com/software)

<img width="320" height="136" alt="PBX Software Logo" src="https://github.com/user-attachments/assets/0e64d650-b796-4fd3-ab00-adeaebc299c2" />
