# MIKA for the TIDRADIO TD-H8 (Gen 2): how to work here

- **State (December 29, 2026):** receive-only 0.3 (`test/`, 61,311 of 63,488 bytes) passes its 38 receive tests; its screens from the emulator are in `test/screens`. KITSUNE CPS
  offers it as a test version (`release_firmware.py --test --cps 2.98 tdh8`) and puts the maker's firmware back (confirmed on a real radio). 0.3 wasn't on a real one yet. The page still says not ready
- New in 0.3, to be looked at on the radio: the whole-band spectrum (`fw/spectrum.c`), 40 FM stations with names (`fw/fm.c`), the twelve themes (`tools/mkthemes.py`), EXIT and VFO/MR as two
  keys: EXIT is A/B on the main screen. The spectrum waits 10 ms a step, the port author's guess, so 70 cm takes about half a minute
- **FM memory:** stations 1-25 are the factory's own (0x0CD0, bits at 0x1B70). 26-40 are at 0x1A40, the 40 names of 8 letters at 0x1CD0-0x1E0F, CALL ID at 0x1E10: all 0 on a real radio before
- **Space is the problem:** 2,177 bytes left, and the transmitter isn't in yet. Candidates to go then: REMOTE's screen copy, the start picture, FM's search for all stations
- 0.2 confirmed on the real radio (December 29, 2026): a full battery shows 97 %, the top line is fully visible, 0 held opens FM broadcast, side key 1 held opens the spectrum.
  A station is heard in FM. Side key 1 is the upper round key under PTT. Side key 2: weather, held the monitor. Not reported yet: the other held digits
- **No second PTT on this radio** (the owner, December 29, 2026): side key 1 short stays power, and only says RECEIVE ONLY until it transmits
- Keys on the case: PTT with two round side keys under it, VFO/MR, BL and A/B left of the speaker, MENU, up, down, EXIT over the digits. The screens say V/M for VFO/MR
- **Battery scale:** 3176 uV a count, worked out from 0.1 showing 15 % for a full pack, not measured with a meter; 0.2 shows 97 % for it. The port author's 2822 was for his radio. BATT CAL in the menu trims it
- The loader listens for about a second after switching on: KITSUNE CPS has to be waiting before that
- The memory's power 2 is the maker's High, but this source takes it for its own MID: sort that out before it transmits
- `.github/workflows/build.yml` builds and tests every push on GitHub. Build with normal Python: PyPy leaves `asmcheck.py`'s file unwritten
- **The TD-H8 is in KITSUNE CPS since 2.97**, on its factory firmware (`cps/radios/tdh8.js`; reading, writing and the full backup confirmed on a real one). Its full backup says whether the factory power table came along: no MIKA on a radio without that
- **First version is receive only** (`make -C fw h8rx VER=0.1`). `radio.c` stops a transmit build: its band table is still European
- Needs SDCC 4.5.0. The transmit tests in `fw/test_h8fw.py` still expect the European bands: change them with the transmit table
- Begin with the page of a finished radio, for example MIKA-RT-890. Copy `tools/check_page.py` and `tools/page.json` from there, add a `CHANGELOG.md`

What this radio has (board TID-H8RDAPCB1GZ1, factory firmware 230923):

- Seen on the board: BK1080 for FM broadcast (no RDS known), Bluetooth module BT422
- Not seen, from the port this is based on: 8051 processor TA3782F, 62 KB for firmware, AT1846S radio chip, 160 x 128 screen, 8 KB memory, 199 channels
- The AT1846S has no AM: nothing under 137 MHz
- **Never install the factory's 25xxxx versions or a "4829"/Gen 3 build:** they are for another board
- **Update mode here is the flashlight key held while switching on, not PTT.** The loader is the maker's, and PTT shares its line with the
  computer. The page has to say so
- **The way back:** the maker's `H8_230923.BIN`, 61,521 bytes, SHA-256 f0c51cfa9eba14e47d01527243ed147030c634db46c2cd224ba219583981e534. The maker's page doesn't have it any more; the owner has a copy.
  Checked on December 28, 2026: at least 99.9 % the same as seven modified versions made from it. It never goes into the repository. One file for all three modes, open, GMRS and HAM.
  By the maker's guide, its updater is started first and then the radio is switched on, with no key named; an update that broke off is simply done again
- The same package has `TD-H8_TXPOWER_TUNE`, which writes the maker's standard power values. Never use it: it could replace the radio's own table
- **The factory power table is in the memory at 0x1F50-0x1F7F and 0x1FF0, different on each radio.** A full backup of each radio comes before its
  first MIKA. Never write one radio's table to another
- Seen in the full backup of a real one (December 28, 2026): the table and its mark are there, read through the factory firmware. 13 of the 14 pairs are usable; the last, 1.25 m, has no
  high value (FF), so the restore must accept that. The third row isn't blank as on the port author's radio, but nearly the same as the second
- Powers measured by the port's author on one radio, 2 m / 70 cm: high 6.3 / 8-9 W, medium 3.2 / 3.6 W, low 1.8 / 0.1 W. Low must become 1 W, ULP must go

Still to do before it transmits: US bands, GMRS and MURS, the three powers, zones, the standard settings, and KITSUNE CPS for MIKA's own settings, stations and names.

Based on limehawk's td-h3-fw and EA5JQP's TD-H8 port of it (MIT, parts Apache 2.0): keep `LICENSE`, `LICENSE-APACHE`, `NOTICE` and `docs/FONTS.md`.

<!-- shared: the text below is the same in every MIKA and KITSUNE repository. Change it in all of them. -->
## The front page is part of every update

An update isn't finished until GitHub shows it. With **every** change that reaches a radio:

1. Raise the version in the source, build, test, and put the new firmware file in place of the old one.
2. `README.md` describes what the current version does, as a whole. Change Highlights, keys, settings, power, limits and install steps
   wherever the update made them different. Nothing outdated stays.
3. `README.md` has one "New in" section, for the current version. The one before moves to the top of `CHANGELOG.md`, which has them all.
4. Take new pictures from the released firmware if a screen has changed. Then set `pictures` in `tools/page.json`.
5. `python3 tools/check_page.py` must say ok.
6. Fetch first, because other chats push here too, and keep their changes. Then push to `main`.
7. If the radio is in KITSUNE CPS, its firmware goes there too: in KITSUNE-Amateur-Radio-CPS run `cps/release_firmware.py` with the file and what is
   new, and push. **No new version of the program for that**; only when a page, a setting or a text of the program has to change: `cps/release.py`
   first, then the firmware with `--cps` and that version. The tables on that page are brought up to date.

Order of the page: icon, title with the version, what it is and that it is unofficial, how far it is tested, pictures, **Highlights** with
the best first, **New in**, **Install** (update mode, broken-off update, going back), **Buttons and settings**, **Transmit power**, **When it
transmits**, **What it can't do**, **Build**, **The other radios**, **License**. A receiver leaves out the two about transmitting.

## The same on every radio that transmits

- **Buttons:** upper side key power, held spectrum. Lower side key weather, held monitor. EXIT goes back, and on the main screen
  switches A/B. `*` scans, held it locks the keys, unless the lock is printed on another key. `#` channels or VFO, in FM the list or
  the frequency. Held digits: 0 FM broadcast, 1 scan, 2 A/B, 3 channels or VFO, 4 copy frequency, 5 weather, 6 power, 7 VOX, 8 reverse
- **Power:** Low 1 W, Medium half of High, High all the radio has. No others, on every radio we have and every new one. They are fixed in the
  firmware: nobody has to measure or set anything. GMRS 8 to 14: at most half a watt, narrow; a radio that can't do that reliably stays below
- **FM broadcast:** 40 stations with names, RDS where the chip has it
- **Update mode:** hold PTT and switch on. The maker's own loader is never overwritten
- **Lamp:** green while a computer reads, red while it writes, flashing during an update and while scanning ("Scan lamp", on as standard)
- **Standard settings:** transmit limit 3 minutes, light 30 seconds, dual watch, key beep, quiet tail and battery saver on, scan goes on
  after the signal, VOX, roger beep and weather alert off
- **Sounds:** startup beep, key beep and voice prompts, each with its own switch, in the group Sounds of KITSUNE CPS, in this order. Where a
  radio doesn't make one of them, the line stays and says so
- **Every setting and button is in KITSUNE CPS too**, with the same name
- Where a radio can't do one of these, its page says so

## Working with the owner

- **Don't ask for power measurements** on the radios we have (decided December 27, 2026): RT-4D, RT-890, RT-752, UV60D, UV-13 Pro. The powers
  stay as they are. What wasn't measured stays marked as calculated on the pages. Other tests are fine
- A new radio gets basic tests
- One radio at a time. Don't start on another one, or bring one up, until the owner says so

## Always

- Plain English, for people who use radios. Say honestly what was measured, what was tried on a real radio, and what only in an emulator
- No personal data: made-up channel names and stations, no backups, no call signs, no place names of the owner
- No code or files of the makers. Keep the credits and licenses of others
<!-- end of shared -->
