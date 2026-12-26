# /dev/dfjy_mcu input format

Source: static disassembly of the stock emulator, then confirmed for the P1 controls by running Doom and Quake on the console.

Access: `open(path, O_RDONLY)`, then `mmap(NULL, getpagesize(), PROT_READ, MAP_SHARED, fd, 0)`.
The emulator polls the first 14 bytes of the page. A set bit means pressed.

| Function (game configs) | P1 byte | P2 byte | Mask |
|---|---|---|---|
| Up | 1 | 7 | 0x01 |
| Down | 1 | 7 | 0x02 |
| Left | 1 | 7 | 0x04 |
| Right | 1 | 7 | 0x08 |
| Button 1 | 1 | 7 | 0x10 |
| Button 2 | 1 | 7 | 0x20 |
| Button 3 | 1 | 7 | 0x40 |
| Start | 2 | 8 | 0x01 |
| Coin | 2 | 8 | 0x02 |

Byte 13 (0x0d), handled on change:
- bit 0: pushed to SDL as scancode 0x66 (SDL_SCANCODE_POWER) key down/up. Probably the MENU or power button.
- bits 2 and 3: clear and set an internal flag. Purpose unknown.

Unknown: whether Button 3 is wired, and the meaning of the other bytes. The cabinet 2P START button is byte 8, mask 0x01.
