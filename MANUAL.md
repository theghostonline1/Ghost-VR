# Ghost VR manual

Ghost VR plays **PS4 PS VR games** and **PC VR games** on **PlayStation VR2**, on a jailbroken PS5.
This manual has two halves. The first gets you playing. The second explains what goes on under the
hood, because a lot more happens between the game and your headset than it looks like from the outside.

**Contents**

- [Part 1: Playing](#part-1-playing)
  - [What you need](#what-you-need)
  - [Installing](#installing)
  - [PS4 PS VR games](#ps4-ps-vr-games)
  - [PC VR games](#pc-vr-games)
  - [Flat PC games in VR](#flat-pc-games-in-vr)
  - [The app, screen by screen](#the-app-screen-by-screen)
  - [Settings](#settings)
  - [When something goes wrong](#when-something-goes-wrong)
  - [Sending a report](#sending-a-report)
- [Part 2: How it works](#part-2-how-it-works)
  - [Two tracks](#two-tracks)
  - [The PS4 track: TGOVR](#the-ps4-track-tgovr)
  - [The PC track](#the-pc-track)
  - [The app](#the-app)
  - [Numbers](#numbers)

---

# Part 1: Playing

## What you need

| | |
|---|---|
| **Console** | A jailbroken PS5 with kstuff, an ELF loader on port 9021 (Payload Manager or elfldr) and ShadowMount+ |
| **Headset** | PS VR2 and its Sense controllers, set up in the PS5's own settings first |
| **Firmware** | Tested on 13.60. PS4 games are set up for 13.42, 13.40, 13.20, 13.00, 12.60, 12.40, 12.20, 12.02, 12.00, 11.60, 11.40, 10.60, 10.20, 10.01, 9.60, 9.00, 8.40, 7.61 and 5.50 |
| **PS4 games** | The game installed on the console as usual |
| **PC games** | The game itself: from your own Steam account, a folder on the console or a USB drive, or a link |

## Installing

1. Download `Ghost-VR-PPSA99480.zip` and `tgovr.elf` from the
   [latest release](https://theghostonline.dev/theghostonline/Ghost-VR/releases).
2. Unzip the app and copy the `PPSA99480` folder to `/data/homebrew/`. ShadowMount+ installs it as a
   **Ghost VR Beta** tile on Home.
3. Upload `tgovr.elf` to Payload Manager as `tgovr`. In the app, **Settings > PS VR GAMES > Start TGOVR
   with the console** adds it to Payload Manager's autoload for you, so it's running after every start.
   You can also send it to port 9021 by hand once after each start.
4. Open Ghost VR. That's it for the app. It updates itself from now on: when it says a new version is
   installed, close it and open it again.

The first PC game you install also downloads the PC runtime it needs (about 300 MB), once.

## PS4 PS VR games

PS4 games need **TGOVR** running. It sits in the background and waits for a PS VR game to start.

1. Make sure TGOVR is running (autoload, or sent by hand after the console started).
2. Turn on the Sense controllers and put the headset on.
3. Start the PS4 game from Home, the same way you always would. You don't have to open Ghost VR.

TGOVR notices the game, gets in before it asks for a headset and answers every PS VR question the
game asks with PS VR2. The game thinks it's talking to a PS VR.

**Controllers.** Games made for the **PS Move** get the Sense controllers as two Moves. Games made for
the **Aim controller** get both Sense controllers as one gun: hold the left one ahead of the right and
it becomes the front grip, like on the real Aim. Games that use the **DualShock 4** use your DualSense,
and games that tracked the DS4's light bar get hand tracking from the headset's cameras instead.

**Move buttons on a Sense controller:**

| Move | Sense |
|---|---|
| Move button (the big middle one) | L1 / R1 |
| Trigger (T) | L2 / R2 |
| Triangle, circle, cross, square | the Sense's own face buttons, or the stick pushed that way (up triangle, right circle, down cross, left square) |
| Select (left side) | Create, or press the left stick |
| Start (right side) | Options, or press the right stick |

**Your seat.** TGOVR places you where the headset is when VR starts, and re-seats you on its own when
the headset's tracking jumps (for example when it first finds the room).

## PC VR games

PC games run on the console through Ghost VR's own PC layer. Each one gets its own tile on Home.

1. In Ghost VR, find the game (Home, All games or search).
2. On the game's page, pick how to add it:
   - **From Steam**: sign in with your Steam account in the app and download it straight to the console.
   - **Add from a folder**: point Ghost VR at the game's folder on the console or a USB drive.
   - **From a link**: paste a download link for the game's files.
3. Ghost VR sets the game up and makes its tile. **The tile appears on Home after you close the app**
   (the console's installer doesn't run while an app is open).
4. Start the game from its tile, or with **Play** on its page.

The **first start** of a PC game takes about a minute while its Windows setup is made. After that it
starts like any game.

If the game isn't in the list, **Settings > PC GAMES > Add a game that isn't listed** lets you name it
and add it the same way.

## Flat PC games in VR

Some flat PC games become VR games with community mods, and Ghost VR sets those up for you:

| Mod | Games | What Ghost VR does |
|---|---|---|
| **UEVR** | Unreal Engine games (Stray and hundreds more) | Puts UEVR and its loader beside the game and the community profile in place |
| **REFramework** | Resident Evil 2, 3, 7, Village and other RE Engine games | Puts REFramework in, starts RE2 and RE3 in first person, and sets the picture settings the headset needs (TAA on, film grain, chromatic aberration and depth of field off) |

Flat2VR packs and other VR mods are in the list too, but haven't been tested yet.

## The app, screen by screen

- **Home** shows your games in rows: Favourites, what works for other players, what's on your console.
- **A game's page** has its versions (PS4, PC, PS5), install and play, **It works** (tell everyone
  it runs for you), and **Report a problem**.
- **Last time it ended** on a PC game's page says why its last run stopped, in plain words, when
  there was a reason (out of memory, a missing file, Wine stopped it, Steam's DRM).
- **Works** lists the games other players marked as working, and it updates every 30 seconds.

## Settings

| Setting | What it does |
|---|---|
| **Start TGOVR with the console** | Payload Manager loads TGOVR once at every start-up |
| **Game sound on the TV too** | PC games play on the TV and the headset (off: the headset only) |
| **Add a game that isn't listed** | Your own entry for a game the list doesn't have |
| **Show the resolution** | Both eyes show the size the game draws each eye at, what goes to the headset, the frame rate and refresh. PC games show it at once, PS4 games from their next start |
| **Download to** | Where downloads go (internal storage, M.2 or a USB drive) |
| **Sounds, vibration, background motion, controller light** | How the app itself feels |

## When something goes wrong

| What you see | What to do |
|---|---|
| A PS4 game runs flat on the TV | TGOVR isn't running. Send it (or turn on autoload) and start the game again |
| "TGOVR came too late" | Close the game and start it again with TGOVR already running |
| A PC game's first start stays black, then you get a message that it ran out of graphics memory | Close it and start it again. Ghost VR learns a size that fits for that game and uses it from then on |
| A PC game closes right away and the page says Steam's DRM | That copy needs the Steam client, which can't run beside the game. A copy from your own Steam account through the app works |
| A tile you just added isn't on Home | Close Ghost VR. The console installs tiles when no app is open |
| Easy Anti-Cheat games | Marked in the list and never started. Their anti-cheat can't run here |

If a game is cracked, the crack may be the reason it doesn't work. A legit copy may work.

## Sending a report

On the game's page, **Report a problem** sends what Ghost VR logged about that game's last run. Before
it goes you see each log and what it holds, and you can leave any of them out. You get a report number
back, and you can delete your own report later from the same page. Reports are how almost every fix in
Ghost VR started.

---

# Part 2: How it works

Ghost VR is not a port of one game, and it isn't a setting somewhere on the console. The PS5 has no
support at all for PS VR games on PS VR2, and none for Windows games. Everything below had to be built,
measured on the console and fixed one game at a time.

## Two tracks

| | PS4 PS VR games | PC VR games |
|---|---|---|
| **Runs in** | The PS4 game itself | Wine, inside a PS5 app made for each game |
| **What Ghost VR adds** | TGOVR: a payload that injects into the game and translates PS VR into PS VR2 | PS5XR (an OpenXR runtime for PS VR2), the bridge into Wine, and the tools each kind of game needs |
| **The game sees** | A PS VR on a PS4 | A Windows PC with a SteamVR or OpenXR headset |

## The PS4 track: TGOVR

### Getting into the game

A PS4 game is its own sealed process. TGOVR runs beside it as a payload and watches every game that
starts. When it sees a PS VR game (the game's program imports the PS VR library, or loads it later
from a menu) it:

1. **Attaches to the game and stops it at its first instruction**, before it can ask for a headset. If
   the game is already past that point, TGOVR points a few of the game's frequent calls at addresses
   that don't exist, so the next one stops the game at a safe spot in its own code.
2. **Maps its agent into the game's memory** and runs it there.
3. **Rewires the game's imports.** A PS4 game calls the system through a table of addresses. TGOVR
   points the entries for over 500 functions (headset, tracker, controllers, video, audio, memory,
   system) at its own code, and puts them back for anything it doesn't need to change.
4. **Keeps them rewired.** Games load and unload system modules while they run (Unity unloads the PS VR
   setup dialog and loads it again), and every load binds fresh addresses. TGOVR rewires each time.
5. **Marks the game as a PS VR2 app** in the console's own record of it, because the system only lets a
   PS VR2 app switch the output to the headset.

Every firmware moves things around inside the kernel and the system libraries, so TGOVR carries a
profile for each supported firmware, built from that firmware's own files.

### Translating the headset

PS VR and PS VR2 are different headsets with different libraries, lenses, screens and refresh rates.
TGOVR loads the PS VR2 libraries into the PS4 game and translates:

- **The picture.** A PS4 game hands over its eye pictures for PS VR's lenses and field of view. TGOVR
  composes them into PS VR2's eye layout on the GPU, with its own shader, written for the PS4's GPU
  generation with a small assembler made for it. It handles every way PS4 games deliver frames: plain
  eyes, overlays, the "wide and near" pairs some shooters use, multilayer frames, and 2D games shown
  on a screen in VR.
- **The timing.** 90 and 120 Hz modes, 60 fps games shown at 120, and the frame and vblank events games
  wait on. Unreal games stuck at 30 fps because of how they counted vblanks now reach 60.
- **The view.** Field of view, eye distance, seat and recentre, with the PS VR "reset view" event sent
  to the game once the tracker has settled (Owlchemy's games took your height again on every one).
- **System state.** The PS5 tells a PS4 game running in VR that it's in the background, and games pause
  on that. TGOVR shows the game what a PS4 with PS VR would.

### Tracking without lights

PS VR tracked everything with the **PS Camera and lights**: the headset's lights, the glowing sphere on
each Move, the DualShock 4's light bar, the Aim's sphere. PS VR2 has no PS Camera and tracks with
cameras on the headset instead. So every light-based device had to be rebuilt from what PS VR2 sees:

- **Move controllers** come from the Sense controllers, with the tracked point moved to where a Move's
  sphere would be, the motion sensors turned into the Move's own axes (measured on the console), and
  speed worked out from the controller's positions, because PS VR2's tracker gives the Sense
  controllers no speed at all (that's why Iron Man's punches didn't land at first).
- **The Aim controller** comes from both Sense controllers, as a gun with a front grip.
- **The DualShock 4's light bar** is replaced by hand tracking from the headset's cameras.
- **Games that track with the PS Camera themselves** (Dreams reads the camera's pictures to find the
  Moves) get a camera that draws lit spheres where your Sense controllers are.
- **Buttons, rumble and triggers** go through the Sense controllers, including rumble, which the
  system only allows from a PS5 process.

### Memory

PS VR2's libraries need memory, and many PS4 games take all of theirs at start-up. For three weeks the
"hidden 512 MB" behind each game looked unusable, until it turned out it had been asked for at the
wrong address. TGOVR now keeps what PS VR2 needs there, and when a game's own allocation would fail
it hands memory back, so the game never runs short.

### Resolution

A PS4 game draws its eyes at a size its engine picks, which is low by PS VR2 standards. TGOVR finds
where the two common engines keep that size:

- **Unity** (73 known PS VR games): TGOVR patches the game's own render-scale function so it asks for
  1.5x. Beat Saber goes from 1344x1512 to 2016x2268 an eye. Unity checks the memory first, so it's
  safe.
- **Unreal Engine 4** (67 known): TGOVR can keep the screen percentage up, but Unreal doesn't check
  memory first and Moss ran out of it, so this stays something you turn on by hand.

**Show the resolution** in Settings puts the numbers in front of you.

## The PC track

### Windows on a PS5

PC games run in **prospero-win**, a port of Wine to the PS5. Ghost VR builds on it with:

- **A tile per game.** ShadowMount+ installs each PC game as its own app on Home (FAKE79xxx). Every tile
  shares one shell, and since 0.9.10 they also share one copy of Wine, instead of 414 MB each.
- **A Steam emulator**, so games start without the Steam client, which can't run beside a game here.
  Your saves stay yours. Ghost VR also knows each game's Steam launch options (the `-vr` or
  `-store steam` a game needs to start in VR) for over 1,100 games.
- **Fixes in Wine itself**, like Google Earth VR's crash in Wine's internet code, and many in the shell:
  file limits, memory, sound on the TV, controller input.

### PS5XR

The headset side is **PS5XR**, an OpenXR runtime written for PS VR2. A PC VR game talks OpenXR (or
SteamVR, see below) as it would on Windows, and PS5XR answers with PS VR2's own libraries: tracking,
controllers, frames, the TV mirror. A bridge carries OpenXR from the Windows side of Wine to the PS5
side.

PS5XR also:

- **Learns each game's render size.** It tries the most detail the headset can show, and if a game runs
  out of graphics memory it remembers and tries less next time, until it finds the largest size that
  fits. Resident Evil 7 settled at 2400x2448 an eye, Resident Evil 2 at 3289x3355.
- **Warps the output**, putting more of the picture's pixels in the middle of the lens where you look,
  the way PS VR2's own games do.

### SteamVR games: OpenComposite

Most PC VR games use SteamVR's API rather than OpenXR. **OpenComposite** turns SteamVR calls into
OpenXR, so PS5XR can run them. Ghost VR's copy has its own fixes: Unity games' upside-down frames,
null textures from SteamVR's skybox calls, struct returns across compilers, and a bridge for OpenGL
games like Google Earth VR.

### Flat games: UEVR and REFramework

- **UEVR** can't be injected the usual way here (Wine on the PS5 can't start a second program), so
  Ghost VR loads it through its own small loader that the game picks up by itself.
- **REFramework** runs Resident Evil games in VR. On the PS5, its normal stereo mode lost Leon's body
  in RE2's right eye (only his head was drawn there), so RE2 runs one eye per frame, and RE2 and RE3
  start in REFramework's first-person mode.

## The app

The app itself is built with PS5 React. Behind it:

- **A catalog of 10,369 VR games**, from a census of PS4, PS5, Steam, Meta, Viveport and Quest, with
  each game's versions, controllers and art.
- **Installs**: Steam downloads from your own account, folders, links, mods, all set up for the console.
- **Reports and It works**: what Ghost VR logged about a run goes to the report server in one press,
  and fixes come out from there. A report that came with the wrong game's log (a reused tile) or an
  old run (the console restarted in between) now finds the right one.

## Numbers

- 130 problem reports, each one read, and most of the fixes in this manual came from one of them.
- 20 firmware versions supported for PS4 games.
- Over 500 system functions translated for PS4 games.
- 10,369 games in the catalog, 1,107 with their Steam VR launch options.
