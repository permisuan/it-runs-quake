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

1. Clone the original card to a spare microSD. **`dd` erases whatever it writes to**, so run `lsblk` after every card
   swap and replace `sdX` with the card you mean. Keep the image outside this repository.

   With the **original** in the reader, read it and verify the image:
   ```
   lsblk -o NAME,SIZE,MODEL,LABEL,MOUNTPOINTS
   udisksctl unmount -b /dev/sdX1      # if it was mounted automatically
   sudo dd if=/dev/sdX of="$HOME/card.img" bs=1M conv=excl status=progress
   sudo cmp /dev/sdX "$HOME/card.img" && echo OK
   ```
   Swap in the **spare**, run `lsblk` again, unmount any of its partitions, then write and verify it:
   ```
   sudo flock /dev/sdX sh -c 'dd if="$1" of=/dev/sdX bs=1M oflag=direct conv=fsync status=progress &&
     blockdev --flushbufs /dev/sdX && cmp -n "$(stat -c %s "$1")" /dev/sdX "$1" && echo OK' sh "$HOME/card.img"
   ```
   Both must print `OK`. Check that the clone boots the stock games before going on.
2. Build. This downloads the sources, the Doom shareware WAD and the Quake shareware data:
   ```
   ./build.sh
   ```
3. Mount the **clone** and install onto it. The clone's partition needs about 26 MB free, which a stock card has:
   ```
   udisksctl mount -b /dev/sdX1        # prints the mount path
   ./install.sh /path/to/mounted/card
   ```
   The installer asks you to type `CLONE` to confirm that this is not the original card. Try it without `sudo` first:
   the files on the card belong to user ID 1000, so you may need `sudo` if yours (`id -u`) is different.

   Without Pillow the games still install, but the menu keeps the names Pac & Pal and Dangerous Seed. To get the DOOM
   and QUAKE labels, install Pillow in a virtual environment and run the installer from the same shell. It is safe to
   run again:
   ```
   python3 -m venv ~/pillow-venv && . ~/pillow-venv/bin/activate && pip install Pillow
   ```
4. Unmount the card with `udisksctl unmount -b /dev/sdX1`, put it in the console, and pick Pac & Pal (DOOM) or
   Dangerous Seed (QUAKE).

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
program on the card, including its frame rate: `doom/doom.log` and `quake/quake.log`. The previous run is kept as
`.log.1`. Quit the game and wait about 30 seconds before switching off, or the log may be empty.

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
