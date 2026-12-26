# Hardware checklist

What to try on a real console, and what is known so far. An emulator does not show everything: it forgives bad timing, memory
that was never set and a clock that stops at the wrong moment.

## What you need

- A **DSi, DSi XL, or a console of the 3DS family** that can start homebrew. The game needs DSi mode and its 16 MB of RAM.
  **A DS or DS Lite cannot run it.** At most it shows a message that says so.
- An SD card, FAT32, best with 32 KB clusters. The game has to be on the SD card, not on a flashcard, because flashcards start
  programs in DS mode.
- A current [TWiLight Menu++](https://github.com/DS-Homebrew/TWiLightMenu) or another loader from the table in
  [dsi.md](dsi.md#starting-it-on-a-console).
- `dkr64ds.nds`, [built](../../README.md#building) from your own ROM. Do not share this file: it contains the game's data.

## Results

| Console | Build | Result |
|---|---|---|
| DSi family | `3205700` | Starts; title screen, menus and Player Select work. **Crashed when the lid was closed** (data abort in `plat_pad`) |
| DSi family | `2350f5e` | Closing the lid works, with the new sleep mode (see [below](#why-the-lid-is-on-the-list)) |
| DSi family | `e8fb327` | Saving works |
| DSi with hiyaCFW or similar ("custom system"), reported by a player on GBAtemp | up to `378c99b` | **A tap on the power button crashed** instead of going back to the menu; no icon of its own. Changed after that (see [below](#why-the-power-button-is-on-the-list)) |
| DSi family | `aa1ab10` | The power button works, with the new way of restarting |

## The list

Start

- [ ] The menu shows Diddy's portrait as the icon
- [ ] In the loader's settings for the game, choose DSi mode. "Loading..." goes away within about ten seconds
- [ ] The intro, the title screen and its music play
- [ ] Turning the console off and starting again works just as well, five times in a row

Picture

- [ ] No flickering, garbled or missing textures in the menus, in the hub and in a race
- [ ] No missing polygons or horizontal streaks, above all at the start of a race with all racers in view
- [ ] The touch screen shows position changes, bananas, time and the map correctly, and the item is at the bottom left of the top screen
- [ ] Time Trials: the touch screen shows the time of each lap
- [ ] Leave the Dino Domain lobby and wait in the tunnel to Timber's Island: the character and the lamps are visible all the time
- [ ] Fire Mountain: a row for each of the four players on the touch screen, with three places for eggs
- [ ] Win a balloon: while Taj hands it over, the number on the touch screen goes up
- [ ] Win a piece of an amulet: it is large and in the middle of the top screen, the text is on the touch screen

Speed and sound

- [ ] Races run about as in the emulator: 23 to 26 frames per second, about 20 at the start
- [ ] Music and effects without crackling, wrong notes or sounds that never end

Buttons

- [ ] A accelerates, B brakes, R hops and drifts, L and X use the item, START pauses

Lid and power

- [ ] Close the lid for ten seconds on Player Select: screens and sound go off, and the game goes on after opening
- [ ] The same in a race
- [ ] The same while a track loads. The console may take a few seconds to go to sleep
- [ ] Close and open the lid quickly, ten times
- [ ] Leave the lid closed for ten minutes
- [ ] Tap the power button in the menus, in a race and while a track loads: the console goes back to its menu each time. The same
      after starting the game from another loader, because each leaves the console in a different state
- [ ] Tap it while "Saving..." is on the screen: the console goes back to the menu, and the save is there afterwards
- [ ] Hold it for a second: the console switches off
- [ ] Tap it on an error screen, for example with the SD card pulled out during the game: the console still goes back to the menu

Saving

- [ ] Collect a golden balloon on Timber's Island: "Saving... Do not turn off the power." appears at the bottom of the top screen. Once it is
      gone, turn the console off and on: the balloon still counts
- [ ] Start an adventure, win a race, turn the console off and on: the balloon is still there
- [ ] `dkr64ds.sav` is on the card: 512 bytes long, and longer after the first time trial
- [ ] Best times are kept as well
- [ ] Beat a best time in Tracks and sign it: it is there after turning the console off and on, and Time Trials still has its own
- [ ] Finish a track in Time Trials, turn the console off and on, and start the same track with the same vehicle again: your
      ghost drives along
- [ ] "Erase" in the file selection empties that game only; "Erase Best Times" in the options clears the times and the ghosts

Endurance

- [ ] A complete race on each of several tracks, with car, hovercraft and plane
- [ ] Half an hour of play without a crash

## When it crashes

Open an issue with

1. a **photo of both screens**. The numbers on a red "Guru Meditation Error" screen, or the text under "The game has stopped",
   say where it happened
2. the commit that was built. The addresses only mean something together with that build, so keep `build/port/nds/dkr64ds.elf`
3. the console, the loader and its version, and the size of the SD card
4. what you did last, and whether it happens every time

To find the place yourself, look up the `pc` and the code addresses on the stack:

```
arm-none-eabi-addr2line -f -e build/port/nds/dkr64ds.elf 02086718
```

## Why the lid is on the list

Sleep mode stops the clock of the whole console. libnds lets the main processor wait in a loop meanwhile. At the DSi's double
speed, that loop is over after about 12 ms, going by the timings in [GBATEK](https://problemkaputt.de/gbatek.htm). The second processor
is still fading out the sound then, so the game went on, and the clock stopped in the middle of its work. The main processor now
halts and only an answer from the second one wakes it: `sleep_until_opened()` in `port/nds/arm9/platform_nds.c` and
`port/nds/arm7/main.c`.

The [emulator](emulator.md) forgives this, but `dsi-run` reports it: `asleep in frame 1920; ARM9 halted` is right, `ARM9 RUNNING`
is the bug.

## Why the power button is on the list

On a DSi, a tap on the power button is not always a restart. Register 12h of the power chip decides: either the chip restarts the console
by itself, or the program gets an interrupt and has to do it. Which of them is on depends on what ran before, so a game can work from one
loader and crash from another.

libnds's usual way, returning from `main()` on the ARM7, has two problems for a large game:

- If the loader has left its "bootstub" in memory, the ARM9 has to jump there. It does so from an interrupt handler, wherever the game is
  at that moment. The stub then loads `BOOT.NDS` from the SD card, on a console that is still set up for the game. If that file is missing or
  something is not as the stub expects, the console hangs.
- Nobody waits for a file that is being written. In the emulator, a tap during "Saving..." lost the save.

GBATEK ("DSi Power Button") says what DSi games do: finish writing, then restart the console through the power chip. The port does that now:
`power_leave()` in `port/nds/arm7/main.c` and `save_begin()` in `port/nds/arm9/platform_nds.c`. It always asks for the interrupt, waits at
most four seconds for a save, and never uses the stub.

This works on a console since `aa1ab10`. Which step of the old way had failed there is not known: the emulator shows the lost save and the jump out
of the interrupt, but not a crash.

## For other ports

What this game taught us about real consoles and may save time in the next port to the DSi:

| What | Emulator | Console | What to do |
|---|---|---|---|
| Lid | Nothing happens | Crash, if the ARM9 still runs when the clock stops | Halt the ARM9 until the ARM7 wakes it ([details](#why-the-lid-is-on-the-list)) |
| Power button | Restarts by itself | Depends on the loader | Take the interrupt, finish the save, restart through the power chip; confirmed on a console ([details](#why-the-power-button-is-on-the-list)) |
| Saving | Instant | Takes a moment, and the player can switch off | Show a message first, write in place, make everything else wait |
| Loader | Starts from the cartridge slot | Starts from the SD card, with registers and memory as the loader left them | Set everything the game relies on; test with `dsi-run --sd DIR --garbage 1` |
| Icon and title | Nobody sees them | The first thing a player sees | Give `ndstool` an icon of 32 x 32 pixels with 16 colours |
| Polygons | More than 2048 are dropped, if the emulator is exact | The same: what is drawn last is missing | Draw what matters first, or leave out what is far away |
