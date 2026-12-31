# SC-3000

SC-3000 plays Sega SC-3000 and SG-1000 cartridges on the ColecoVision, and boots SF-7000 Super Control Station disks. The two machines have the same video chip, so your console draws the picture itself, with its own sprites.

## Controls

- Joystick: the game's joystick
- Left fire: button 1. Right fire: button 2.
- \#: the SG-1000's Pause button
- Controller 2 is player 2
- Both fire buttons and # held for a second: sprite turns on or off (below)
- RESET, or both fire buttons and \* held for 2 seconds: back to the cart's menu

## USB pads

A USB pad needs a powered hub on the cart's USB port, because the cart can't power it. The buttons are named as on a Nintendo pad.

- The D-pad or the left stick is the joystick.
- B (the bottom button) is button 1, and A (the right one) is button 2.
- Plus (Start) is Pause.
- Pad 1 is player 1 and pad 2 is player 2. Hold Select and press R to make a pad player 2, or Select and L to make it player 1 again.
- Hold Select and Start for 2 seconds to go back to the cart's menu.

## The card

- Put games and disks in `/SC-3000`, or anywhere else on the card. A cartridge needs no BIOS.
- It opens `.sc` and `.sg` cartridges, `.sf7` and `.dsk` SF-7000 disk images (160K: 40 tracks x 16 sectors x 256 bytes), and `.zip`/`.7z` archives with one of those inside. In an archive the first disk image boots, else the first cartridge.
- Pick a file in the card's folders to play it, or start the plugin with no file for its status screen.
- Cartridges can be up to 48K. Cartridges with extra RAM work: The Castle, Othello, BASIC Level 3, the Music Editor and the two kinds of RAM expander.
- If the Master System plugin is on the card too, the menu asks which one opens a `.sg` file.

## SC-3000 cartridges

A `.sc` file runs on an SC-3000, the same machine with a keyboard. Plug in a USB keyboard to type. F12 is its RESET key, Escape is BREAK, Tab is FUNC and Alt is GRAPH. There is no tape, so cassette programs can't be loaded or saved.

## SF-7000 disks

A disk boots your own IPL ROM, which is not in the plugin: put `IPL.ROM` (8K, or a 16K dump) in `/SC-3000` on the card. An `IPL.ROM` inside the archive you open is used for that session instead. The keyboard works as above.

- An uncompressed `.sf7`/`.dsk` on the card: writes go back to the file. A read-only file is a write-protected disk.
- A disk in a `.zip`/`.7z`: writes last the session only.
- A real 3" disk in a drive on a Greaseweazle (through a powered hub; the cart can't power it): if it has a readable disk it is used instead of the image you picked, and from the status screen it boots on its own. With no drive, the card image is used. Written tracks go back to the real disk whole, a moment after the writing stops. This is new and not yet tested on a real Greaseweazle and drive.
- Opening a disk waits a moment while it looks for a Greaseweazle.
- No printer or serial device: what a program prints goes nowhere.

## More than 4 sprites on a line

The video chip shows 4 sprites on a line, and a fifth one there disappears. That's how the games looked on an SG-1000, so it's how they start here. With sprite turns on, the ones left out take turns with the others and flicker instead. Hold both fire buttons and # for a second to change it. The cart keeps your choice in `/SC-3000/SC3000.SAV`.

## What's different

- Sound changes once a frame. Effects that change faster than that are rougher. Q*bert's are the ones you'll notice.
- The picture is a frame later than on an SG-1000.
- Drawing tablet programs and cartridges bigger than 48K don't work.

## After a game

The menu's bottom line shows the game, the frames the cart was late with (`L`, 0 when it kept up) and the slowest frame of the last second. For a disk it also shows where the sectors came from (`GW` a Greaseweazle, `SD` the card file, `ARC` an archive) and the track.

## Credits

- The Z80 is MAME 0.288's, by Juergen Buchmueller and Andrei I. Holub, BSD 3-Clause: <https://github.com/mamedev/mame>
- The SG-1000 and SC-3000 work as MAME 0.288's do (the MAME team, BSD 3-Clause): <https://github.com/mamedev/mame>
- The video chip and the sound on the console come from the Parrot Cart MSX plugin, MIT: <https://github.com/plasticbugs/parrot-plugin-msx>
- The LZMA decoder by Igor Pavlov, public domain
- TinyUSB by Ha Thach, MIT: <https://github.com/hathach/tinyusb>
- OGX-Mini's Xbox pad drivers by wiredOpposite, OpenStickCommunity, Jason Skuby and Ryan Wendland, MIT: <https://github.com/wiredopposite/OGX-Mini>
- Parrot Cart plugin template and SDK, by the Parrot Cart contributors, MIT: <https://github.com/plasticbugs/parrot-plugin-template>
- Raspberry Pi Pico SDK, BSD 3-Clause: <https://github.com/raspberrypi/pico-sdk>

SG-1000, SC-3000 and ColecoVision are trademarks of their owners. This plugin isn't made or approved by them.

## License

MIT, with parts under BSD 3-Clause. See LICENSE and THIRD-PARTY.md in the source.
