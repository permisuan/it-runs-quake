# It runs Quake: Doom and Quake on the My Arcade Micro Player Max

<img src="docs/quake.jpg" alt="Quake starting up on the Namco Micro Player Max cabinet" width="400">

Native ports of Doom and Quake for the My Arcade Micro Player Max (tested on model DGUNL-7200, the Namco cabinet).
The console boots Linux from internal flash but runs its emulator from an unsigned microSD card, so everything here
lives on a **cloned card**. Nothing is written to internal flash. To go back to stock, put the original card back in.

Two menu entries are taken over: **Pac & Pal starts Doom** and **Dangerous Seed starts Quake**. The other games are unchanged.

## Hardware

| | |
|---|---|
| SoC | HiChip HC16xx, MIPS 74Kc at about 590 MHz, with FPU |
| Memory | about 49 MB visible to Linux |
| OS | Linux 4.4.186, Buildroot, glibc |
| Display | 240x320 portrait, 32-bit `/dev/fb0`, rows scanned right to left |
| Audio | ALSA `/dev/snd/pcmC0D0p`, one speaker |
| Input | memory-mapped `/dev/dfjy_mcu` ([format](docs/input.md)) |
| Card | MBR, one ext4 partition, mounted at `/media/mmc` |

## Read this first

- **Never modify the original card.** Image it, verify the image, write it to a spare card, and work on the spare.
- **Never put `dfjy_update.bin`, `dtb_update.bin` or `logo_update.img` on a card.** The stock software flashes those files
  to internal memory, and a bad one could brick the console.
- Other My Arcade models may use different hardware. Only the DGUNL-7200 has been tested.
- This is at your own risk.

## Install

Needs Linux, `git`, `curl`, and `podman` or `docker`. Python with Pillow is optional and relabels the menu.

1. Clone the original card to a spare microSD and check that the clone boots the stock games.
2. Build. This downloads the sources, the Doom shareware WAD and the Quake shareware data:
   ```
   ./build.sh
   ```
3. Mount the **clone** and install onto it. The clone's partition needs about 26 MB free:
   ```
   ./install.sh /path/to/mounted/card
   ```
4. Unmount the card, put it in the console, and pick Pac & Pal or Dangerous Seed.

To remove it, move `emus/fbneo/real/fbneo` back to `emus/fbneo/fbneo`, or re-clone the card.

## Quake controls

| Control | In game | In menus |
|---|---|---|
| Stick | Move and turn | Navigate |
| A | Fire | Select / yes |
| B | Jump | Back / no |
| CREDIT/SELECT, tapped | Next weapon | |
| CREDIT/SELECT + stick | Strafe, look up and down | |
| 1P START | Menu | Back |
| 2P START | Score | |

Doom's button map is in [`doomgeneric_namco.c`](doom/doomgeneric_namco.c). Each game writes a log next to its
program on the card, including its frame rate.

## How it works

The stock menu runs `/media/mmc/emus/fbneo/fbneo <rom>` as root. [`launcher.sh`](launcher.sh) takes that name, starts Doom or
Quake for two of the ROM names, and passes everything else to the real emulator. The games are static MIPS32r2
binaries that draw straight to the framebuffer.

## What is not here

No ROMs, firmware, card images or game data are included, and none will be. Please don't post them in issues.

## Credits and license

GPL-2.0, see [LICENSE](LICENSE). Built on [doomgeneric](https://github.com/ozkl/doomgeneric),
[Chocolate Doom](https://github.com/chocolate-doom/chocolate-doom) (OPL music),
[quakegeneric](https://github.com/erysdren/quakegeneric) and id Software's
[Quake source](https://github.com/id-Software/Quake). Reverse engineering and porting were done with Claude Code.

Not affiliated with My Arcade, Bandai Namco or id Software. Names are trademarks of their owners.
