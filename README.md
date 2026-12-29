# Ghost VR

[![Buy Me a Coffee](https://img.shields.io/badge/Buy_Me_a_Coffee-Support_this_project-8466FF?style=for-the-badge&logo=buymeacoffee&logoColor=white)](https://buymeacoffee.com/theghostonline) [![Ko-fi](https://img.shields.io/badge/Ko--fi-8466FF?style=for-the-badge&logo=kofi&logoColor=white)](https://ko-fi.com/theghostonline) [![Discord](https://img.shields.io/badge/Discord-%23ghost--vr-8466FF?style=for-the-badge&logo=discord&logoColor=white)](https://discord.gg/EDgef9yqbF)

Play PS4 PS VR games, PC VR games, flat PC games in VR and Quest games on **PlayStation VR2**, on a
jailbroken PS5. One app with your whole VR library: over 15,000 games with their art, installed, played
and marked as working from the console.

![The Home screen: the game you're on up top, one-press buttons, then rows of games and mods](https://theghostonline1.github.io/Ghost-VR/shots/home.webp)

## What it plays

- **PS4 PS VR games, through TGOVR:** Superhot VR, Batman: Arkham VR, Star Wars: Squadrons, Farpoint,
  DOOM VFR, Moss, Beat Saber, Tetris Effect, Astro Bot Rescue Mission, Until Dawn: Rush of Blood,
  The Playroom VR, Marvel's Iron Man VR and Dreams. Head tracking, Sense controllers in place of Move
  and Aim (Dreams included, with its own camera tracking), and hand tracking for games that follow the
  DualShock 4's light bar.
- **DRIVECLUB:** the full PS4 game in VR, not DRIVECLUB VR, from your own copy with update 1.28. You sit in the car, with a
  DualSense, the Sense controllers held like a wheel, or a racing wheel. [How it works](https://theghostonline1.github.io/Ghost-VR/driveclub.html)
- **PC VR games:** Half-Life: Alyx, Beat Saber, Pistol Whip, The Lab, Google Earth VR and many more
  from Steam, a folder or a link. Each game gets its own Home tile with its cover and background.
- **Flat PC games in VR:** UEVR games like Stray, and Resident Evil 7 and Resident Evil 2 through
  REFramework.
- **Community mods:** the Catalog has them all under Mods, with their makers' names and links, and installs, updates
  and removes them. [Add yours](https://theghostonline1.github.io/Ghost-VR/make-mods.html).
- **Mods from Nexus Mods:** VR mods for 118 PC games, straight from Nexus Mods with your own account.
  Ghost VR puts each one in with the loader it needs (BepInEx, MelonLoader, UE4SS or Unity Mod Manager)
  and takes it out again. [How it works](https://theghostonline1.github.io/Ghost-VR/nexus-mods.html).
- **PS5 games with a mod:** Grand Theft Auto VI, with thenayr's [VIVR](https://github.com/thenayr/vivr).
  The mod's page gets VIVR's newest release, sets it up in Payload Manager and keeps it up to date. VIVR
  needs firmware 13.60 and the game's PPSA38500 copy. Mods that change a PS5 game's own files go over
  your copy of it and come off again.
- **Quest games:** the whole Meta Quest store is in the library, played through Venture, the Quest
  emulator, from your own APK and OBB files or your Meta account.
- **Streaming to a Quest:** PC VR games play on a Meta Quest over your home network instead of PS VR2,
  with Ghost VR Wireless (WiVRn's headset app, changed for the PS5) from the release.
- **Streaming from a PC:** PS VR2 becomes a headset for a PC running WiVRn's server, with the Sense
  controllers and eye tracking going back to the PC.
- **Wheels and flight sticks:** plugged into the PS5, PC games see them as a wheel or stick, and PS4
  games get them over the Aim.
- **Picture size:** every PC game picks the biggest size it holds by itself, and a heavy game can be
  set smaller on its page.

## Settings for every game

Every game's page has the same panels, for PS4, PC and Quest games. All of it is off until you turn it on, and most
of it can be changed while you play: press **L1 + R1 + touchpad**, or squeeze both Sense grips and click both sticks.
The [manual's page](https://theghostonline1.github.io/Ghost-VR/game-settings.html) has the details.

- **Picture:** sharpening, smoother edges, better upscaling, colours, dark scenes you can see into, 10-bit colour on
  PC. With eye tracking on, only where you look.
- **Graphics:** shadows, reflections, far detail, texture filtering and more in Unreal games and in PS4 Unity games,
  with presets.
- **More frames:** 90 or 120 from Unreal and Unity PS4 games themselves, frame generation for every game, one eye at a
  time with the other filled in for UEVR and REFramework, and quad views for the PC games that can draw them.
- **AI upscaling:** FSR 4, FSR 3 or your own DLSS files in PC games that have DLSS, FSR or XeSS.
- **Comfort:** turning in steps or smoothly, blinders, height, seated play, looking further than your neck turns.
- **Buttons:** any button does any job, left-handed play, press on and off instead of holding, dead zones.
- **Rumble and triggers:** the game's own rumble in the headset and on the adaptive triggers.
- **Performance view:** what the game draws, what was made, what the headset shows, the slowest one percent, GPU time
  and temperatures.

If a game crashes after you changed something, it starts without your settings the next time.

Every game page says what's known about that game. Players mark games as working from the app, so the
list grows every day: [theghostonline.dev/gvr](https://theghostonline.dev/gvr/).

Can't run:

- Easy Anti-Cheat games. They're marked in the library and never run.
- Oculus Store games, and Viveport games that use Viveport's licence check. Viveport games without it
  run like any PC game.
- Windows Vulkan games.

If a game is cracked, the crack may be why it doesn't work. A legit copy may work.

## Requirements

- A jailbroken PS5 with kstuff, an ELF loader on port 9021 (Payload Manager or elfldr) and
  ShadowMount+ (it installs the app and each PC game's Home tile)
- PS VR2 and its Sense controllers, set up
- Firmware: made on **13.60** and **14.23**. PS4 games are set up for 14.42, 14.23, 14.00, 13.60, 13.42, 13.40, 13.20, 13.00, 12.70,
  12.60, 12.40, 12.20, 12.02, 12.00, 11.60, 11.40, 11.00, 10.60, 10.40, 10.20, 10.01, 9.60, 9.40, 9.20, 9.05, 9.00, 8.60, 8.40, 7.61,
  7.40, 7.20, 6.50, 6.02 and 5.50. Players run PC games on 9.00 and up.
- For PC games, the game itself: from your Steam account, a folder on the console or a link

## Manual

New here? The [Ghost VR manual](https://theghostonline1.github.io/Ghost-VR/) takes you from
installing to playing, page by page, and explains how it all works under the hood.

## Install

1. Download `Ghost-VR-PPSA99480.zip` and `tgovr.elf` from the
   [latest release](https://github.com/theghostonline1/Ghost-VR/releases).
2. Unzip the app and copy the `PPSA99480` folder to `/data/homebrew/`. ShadowMount+ installs
   it as a "Ghost VR" tile.
3. Upload `tgovr.elf` to Payload Manager as `tgovr`. PS4 games need it. The app adds it to
   Payload Manager's autoload the first time it opens, so it's running after every console start
   (Settings > PS VR games turns that off). You can also send it to port 9021 once after each start.
4. Open Ghost VR. The first PC game you install downloads the PC runtime it needs (about 300 MB)
   once.

## Using it

| | |
|---|---|
| Find a game | Triangle searches from anywhere. The Catalog has every game and mod, with filters |
| Buttons | The line at the bottom of the screen says what they do. [All of them](https://theghostonline1.github.io/Ghost-VR/app.html#buttons) |
| Play | PS4 games from the app or Home, with TGOVR running. PC games from their own Home tile |
| How to play | On the game's page: how that kind of game plays and what to do if it doesn't |
| It works | On the game's page, once it really plays in VR. It shows as working for everyone |
| Report | On the game's page after playing it once. It sends that run's log |
| Picture, Playing, This copy | The three panels on every game's page, with all its settings |
| Menu in the headset | L1 + R1 + touchpad, or both Sense grips and both sticks clicked in. You choose whether to keep what you changed |
| Picture size | On a PC game's page: Ghost VR's pick, or a fixed size per eye for a heavy game, from its next start |
| Showcase | On the game's page: pick a clip you recorded in that game and send it to #showcase on Discord. I watch each one before it goes up, and you can remove yours any time |
| Stream to headset | On a PC game's page: the game plays on a Quest instead of PS VR2 from its next start. PIN and paired headsets in Settings > Streaming ([guide](https://theghostonline1.github.io/Ghost-VR/stream-to-headset.html)) |
| Stream from PC | Settings > Streaming > Stream from PC: type your PC's address once, then PS VR2 plays what WiVRn's server on the PC sends ([guide](https://theghostonline1.github.io/Ghost-VR/stream-from-pc.html)) |
| Swap hands | On a PS4 Move game's page, when your left hand is the right one in the game. It takes effect the next time the game starts |
| Reports | [theghostonline.dev/gvr](https://theghostonline.dev/gvr/), every game players have marked or reported |
| Hand tracking | Settings > PS VR games. Off by default: a few games crash the console with it on |
| Show the resolution | Settings > In the headset. The game's size, what goes to the headset and the frame rate, in both eyes |
| Mods | Catalog > Mods, or the list on a game's page |
| Share my fix | On a game's page, after you changed something that got it working |
| Link Discord | Settings > Accounts. A short code to type on Discord, for your name on your fixes and your role there |
| Themes, size, music and sounds | Settings > Look, and Settings > Sound and feel |
| What's new | On Home, or Settings > About |

## Updates

Ghost VR updates itself. When a new release is out, it downloads it in the background and
you get it the next time you open the app. If TGOVR is in Payload Manager as `tgovr`, it's
updated too and loads with the next console start.

Fixes for single games come even quicker, see below.

## Add your mod or fix

**A fix:** got a game working with a changed setting? Press **Share my fix** on its page. You see what would
be sent, and then others can use it with one button, with your name on it.

**A mod:** put a `ghostvr.json` in your own repository. Your releases, Discord and donation page stay
yours, and Ghost VR lists it, installs it and keeps it up to date. The
[guide](https://theghostonline1.github.io/Ghost-VR/make-mods.html) has an example for each kind: PC VR mods, UEVR
profiles, PS4 and PS5 game files and payloads. The [Ghost VR kit](https://github.com/theghostonline1/Ghost-VR-Kit)
has the PS VR2 code and firmware tables for mods of your own.

**Code:** pull requests are welcome, [CONTRIBUTING.md](CONTRIBUTING.md) says how. Your name goes on the
commit, in the release notes and in [CONTRIBUTORS.md](CONTRIBUTORS.md).

## Your firmware

If TGOVR doesn't support your firmware yet, it says so and saves the files it needs in
`/data/tgovr/firmware-X.YY`. Send them over on Discord and your firmware gets added.

On 14.10, 14.20, 14.22 and 14.40 it first tries to find what it needs in your console's own files. No one has
sent files from these yet. To send yours, load
[tgovr-fw14.elf](https://github.com/theghostonline1/Ghost-VR/releases/tag/fw14-dumper) once.

**On 14.xx, reading those files can crash the console.** TGOVR does it the first time it loads. Close every game, app and
download first, and don't open anything until it says it's done. If the console freezes or turns off, start it again and
run the jailbreak again.

## Building

For the launcher and its PS VR2 environment, see [Twilight Loft](engine/psvr2/README.md). Run `python3 engine/prepare_app.py` to restore the bundled PS5 React revision, apply the Ghost VR patch and prepare the matching kit.

It builds on a Mac (Apple silicon) against the
[PS5 payload SDK](https://github.com/ps5-payload-dev/sdk). The app runs on
[PS5 React](https://github.com/half144/ps5-react), with the changes in `engine/ps5-react/`: `engine/ps5_react.py get`
puts it in a folder of your choice, and `PS5_REACT` tells the build where it is.

    engine/ps5_react.py get ../ps5-react && export PS5_REACT=$PWD/../ps5-react
    make -C ps4                                   # tgovr.elf
    pc/deps.sh && pc/build.sh shell && pc/build.sh runtime && pc/build.sh runtime pw020 && pc/build.sh runtime kit012
    engine/build_tool.sh && engine/build_kit.sh && engine/build_app.py
    tests/run.sh

## Support

If Ghost VR got a game into your headset, you can buy me a coffee.

<a href="https://buymeacoffee.com/theghostonline"><img src="https://cdn.buymeacoffee.com/buttons/v2/default-violet.png" alt="Buy Me a Coffee" height="50"></a> <a href="https://ko-fi.com/theghostonline"><img src="https://raw.githubusercontent.com/theghostonline1/.github/main/assets/kofi-button.png" alt="Support on Ko-fi" height="50"></a>

Can't donate? Testing games, pressing It works or Report and sending clips to the showcase helps the most.
Every release gets posted on Discord, and it's the quickest place to get help:
[#ghost-vr](https://discord.gg/EDgef9yqbF).

## Credits

The people whose work is in Ghost VR: [CONTRIBUTORS.md](CONTRIBUTORS.md).

The app runs on PS5 React, created by half144 and PS5 React contributors
(https://github.com/half144/ps5-react).

Streaming uses [WiVRn](https://github.com/WiVRn/WiVRn) by Guillaume Meunier, Patrick Nicolas and WiVRn
contributors (GPL-3.0): its connection and session code runs on the PS5, Ghost VR Wireless is its
headset app with the patches in `remote/patches/wivrn/`, and Stream from PC is that same headset app
built for the PS5 with the patches in `remote/patches/wivrn-client/`. Its video decoder follows
[EVO Player](https://github.com/sainsaji/EVO-PLAYER-PS5) by sainsaji (GPL-3.0).

DRIVECLUB's VR follows the VR mode of [DriveClub Recomp](https://github.com/OverkillLabs3/driveclub-recomp) by OverkillLabs3 and its
contributors (GPL-2.0-or-later). A wheel's forces over USB come from [VIVR](https://github.com/thenayr/vivr) by thenayr (GPL-3.0),
and the higher clocks of PS4 and PC games from [NeoEnabler](https://github.com/gasb07/NeoEnabler) by gasb07 (GPL-3.0).

Eye tracking inside PS4 games, the smoothing that follows your eyes and the way Unreal's PS VR games get to 90 and 120
follow [SummerLessonVR2](https://github.com/mtp-24/SummerLessonVR2) by mtp (GPL-3.0). Sharpening and upscaling are AMD's FidelityFX
CAS and FSR 1, smooth edges are FXAA by Timothy Lottes (NVIDIA).

AI upscaling goes through [OptiScaler](https://github.com/optiscaler/OptiScaler) (GPL-3.0) and
[bc250-fsr4-fork](https://github.com/daniel-h-0/bc250-fsr4-fork) (MIT). Ghost VR downloads both from their makers' own
releases on your console when you press Install, and never includes them.

Mods from Nexus Mods come through [Nexus Mods](https://www.nexusmods.com)' own API. Each mod is its maker's:
Ghost VR downloads it on your console with your own account and never hosts it.

GTA VI's VR mode is [VIVR](https://github.com/thenayr/vivr) by thenayr (GPL-3.0). Ghost VR downloads it
from VIVR's own releases on your console and never includes it.

Third-party components and their licences are in
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) and [LICENSES](LICENSES).

## License

GPL-3.0-or-later, see [LICENSE](LICENSE).

## Disclaimer

Homebrew. Not affiliated with or endorsed by Sony. You need your own copies of the games;
nothing from them, and nothing of Sony's, is included. The PS VR2 libraries TGOVR uses are
built on your console from its own firmware.
