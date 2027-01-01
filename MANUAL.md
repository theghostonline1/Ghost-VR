# Ghost VR manual

The manual is easier to read on the web, with a menu and diagrams: [https://theghostonline1.github.io/Ghost-VR/](https://theghostonline1.github.io/Ghost-VR/)


## Start here

Ghost VR plays **PS4 PS VR games**, **PC VR games**, **flat PC games in VR** and **Quest games** on
**PlayStation VR2**, on a jailbroken PS5.
It's one app with your whole VR library: install, play and say what works, all from the console.

- **New here?**: Get the app and TGOVR on your console in four steps.
- **PS4 games**: Start a PS VR game the way you always did, and play it on PS VR2.
- **PC games**: Add a game from Steam, a folder or a link, and play it from its own tile.
- **How it works**: What goes on between the game and your headset.

> **Tell me how your games go.** The library has every VR game I could find, over 15,000, and most haven't been reported on yet. Give yours a go and press **It works** or **Report** either way. Both show up for everyone on theghostonline.dev/gvr, and reports are what the fixes come from.

### What Ghost VR does

The PS5 can't play PS VR games on PS VR2 by itself, and it can't run Windows games at all. Ghost VR
adds both:


- **PS4 games** run as they are. A small program called **TGOVR** steps in between the game and the
  console and answers every PS VR question with PS VR2.
- **PC games** run in a Windows layer on the PS5, with Ghost VR's own VR runtime talking to the headset.

You don't need to know any of that to play. The [How it works](https://theghostonline1.github.io/Ghost-VR/how-it-works.html) pages explain it for
anyone curious.

### How this manual is laid out

The **Playing** pages, in order, take you from nothing to playing. The **How it works** pages explain
what was built to make it possible. Use the menu on the left, or the buttons at the bottom of each page.


## What you need

| | |
|---|---|
| **Console** | A jailbroken PS5 with **kstuff**, an ELF loader on port 9021 (**Payload Manager** or elfldr) and **ShadowMount+** |
| **Headset** | **PS VR2** and its **Sense controllers**, set up in the PS5's own settings first |
| **PS4 games** | The game installed on the console, as usual |
| **PC games** | The game itself: from your own Steam account, a folder on the console or a USB drive, or a link |

### Firmware

Ghost VR is made on **13.60** and **14.23**. PS4 games are set up for every firmware below. Players run PC games
on 9.00 and up as well; on another firmware, send a report either way.

On **14.10, 14.20, 14.22 and 14.40** I have no files yet. Ghost VR tries to find what it needs in your console's
own files there, and stops and says so on screen if something doesn't match. To get your firmware added, close every
game, load [tgovr-fw14.elf](https://github.com/theghostonline1/Ghost-VR/releases/tag/fw14-dumper) once, and send me the
folder it saves in /data/tgovr in a private thread in #private-support on Discord. It works on older firmwares that
aren't listed here too.

> **Reading the files can crash the console.** The first time TGOVR loads on 14.xx, and every time tgovr-fw14.elf saves files, it switches a kernel pointer for a moment to read them. Close every game, app and download first, and don't open anything until it says it's done. If the console freezes or turns off, start it again and run the jailbreak again. If you got tgovr-fw14.elf before 27 December, download it again: the first one took my own 14.23 console down.

14.42, 14.23, 14.00, 13.60, 13.42, 13.40, 13.20, 13.00, 12.70, 12.60, 12.40, 12.20, 12.02, 12.00, 11.60, 11.40, 11.00, 10.60, 10.40, 10.20, 10.01, 9.60, 9.40, 9.20, 9.05, 9.00, 8.60, 8.40, 7.61, 7.40, 7.20, 6.50, 6.02, 5.50

> **Not sure what you have?.** Your firmware is in the PS5's **Settings > System > System Software**. The jailbreak tools you use will also tell you.

### Storage

- The app is about 25 MB.
- The **PC runtime** is downloaded once, the first time you install a PC game (about 300 MB). All
  your PC games share it.
- PC games themselves are as big as they are on a PC. Ghost VR can download to internal storage, an
  M.2 drive or a USB drive.


## Installing

1. **Download the release.** Get `Ghost-VR-PPSA99480.zip` and `tgovr.elf` from the
   [latest release](https://github.com/theghostonline1/Ghost-VR/releases).
2. **Copy the app.** Unzip it and copy the `PPSA99480` folder to `/data/homebrew/` on the console.
   ShadowMount+ installs it as a **Ghost VR** tile on Home.
3. **Add TGOVR.** Upload `tgovr.elf` to Payload Manager as `tgovr`. PS4 games need it running.
4. **Open Ghost VR**, then restart the console once. **Start TGOVR with the console** is on by default,
   so Payload Manager loads TGOVR after every start (Settings > PS VR games turns it off).

> **Without autoload.** You can also send `tgovr.elf` to port 9021 by hand, once after each console start.

> **Updating TGOVR.** When a release comes with a new `tgovr.elf`, replace the file in Payload Manager and **restart the console** so the new one loads. Don't send a new TGOVR over one that's already running.

### Updates

The app updates itself, also when its folder is on a USB or M.2 drive. When it says a new version is installed, close it and open it again. If it says it can't update itself, the message says why (a drive that can't be written to, for example): copy the new version from the release page into the app's folder by hand.

The first PC game you install also downloads the PC runtime (about 300 MB), once. After that the app
keeps the runtime up to date by itself.


## PS4 PS VR games

PS4 games need **TGOVR** running. It sits in the background and waits for a PS VR game to start.

1. **TGOVR is running.** It is after a console start while **Start TGOVR with the console** is on (the default).
2. **Controllers on.** Turn on the Sense controllers (and the DualSense, if the game uses it).
3. **Start the game** from Home, the same way you always would. You don't need to open Ghost VR.

TGOVR notices the game, gets in before it asks for a headset, and answers every PS VR question with
PS VR2. The game thinks it's talking to a PS VR.

### Controllers

| The game was made for | You use |
|---|---|
| **PS Move** | The two Sense controllers, as two Moves |
| **Aim controller** | Both Sense controllers as one gun: hold the left one ahead of the right and it becomes the front grip, like on the real Aim |
| **DualShock 4** | Your DualSense |
| **DualShock 4 light bar tracking** | Hand tracking from the headset's cameras, once you turn it on: the game's page says when it's off and has a **Hand tracking** button (or **Settings > PS VR games > Hand tracking**). Off, the controller stays at its place and only turns, and it slowly drifts |

### Move buttons on a Sense controller


| Move | Sense |
|---|---|
| Move button (the big middle one) | **L1 / R1** |
| Trigger (T) | **L2 / R2** |
| Triangle, circle, cross, square | The Sense's own face buttons, or the stick pushed that way: up triangle, right circle, down cross, left square |
| Select (left side) | **Create**, or press the left stick |
| Start (right side) | **Options**, or press the right stick |

> **Missing a face button?.** Each Sense controller only has two face buttons, but a Move has four. Push the stick the way the button sits on a Move and it presses that button.

> **The stick presses things in a menu?.** A Move has no stick, so in a Move game the stick is buttons. If the game also takes a DualShock 4, turn on **Sense as gamepad** in its **VR settings > Buttons**: both Sense controllers are then its DualShock 4, with real sticks. **Create** is the touch pad's click there.

### Hands at the wrong angle

If the Moves in a game point a little too high, too low or to one side, open the game's page. **Move hand angle** turns
them up or down and **Move hand turn** turns them left or right, in 4° steps. Set it, then start the game.
**as it is** puts each back to the game's own.

### Your seat

TGOVR places you where the headset is when VR starts. It re-seats you on its own when the headset's
tracking jumps, for example when it first finds the room.

### Astro Bot's DualSense

In **ASTRO BOT Rescue Mission** the controller you see in the game can be a DualSense. Open Astro Bot's
page in Ghost VR and press **DualSense**. The first time, it downloads the DualSense (about 47 MB); from
the next start the intro, the hub, the levels, the calibration screen and the tutorial videos show it,
and its buttons, sticks and touchpad move with yours. The button is lit while it's on. Press it again to
get the DualShock 4 back.

### Astro Bot extras

mtp's AstroBotVR2 work for **ASTRO BOT Rescue Mission 1.00** (CUSA12392). Open Astro Bot's page and press
**Astro Bot extras**, then turn them on. From the next start:

- **Eyes:** each eye renders up to 2400x2560 and steps down in busy scenes. 2000x2136 and 1728x1840 give more
  headroom; "the game's" is its own 1440x1536.
- **Field of view:** the game draws PS VR2's whole view, as AstroBotVR2 does, instead of PS VR's smaller one.
- **Adaptive triggers** follow the gadget in your hand, and **Triggers on the touchpad** lets R2 press the
  touchpad, L2 pull the catapult back and R1 swipe forward.
- **Headset vibration** when something hits your head.
- **Texture filtering**, **Detail distance** and **Shadows** are off until you pick them.

TGOVR has all of this built in. If you still load AstroBotVR2 on its own, take it out of Payload Manager.

Any other copy of Astro Bot runs the same as before. The game stays at 60 fps reprojected to 120 Hz.
If the game was already running before Ghost VR could stop it, the extras stay off for that start and the headset
says so: close the game and start it again.

### Make it look and play better

Every PS VR game's page has **Picture settings** (sharpness, smoother edges, colours), **Frame rate** (90 or 120 frames from the
game itself, or pictures made between its own), **Comfort**, **Buttons** and **Rumble and triggers**. Games made with Unreal 4 or Unity
have **Graphics** too: shadows, far detail, picture size. All of it is off until you set it, game by game, and most of it changes
while you play, also from the menu in the headset (L1 + R1 + touchpad). See [Picture, comfort and buttons](https://theghostonline1.github.io/Ghost-VR/game-settings.html).


## DRIVECLUB in VR

This is the full PS4 **DRIVECLUB**: every track, car, weather and event of your own copy, played from the driver's seat on
PS VR2. It isn't DRIVECLUB VR, the smaller game Sony sold for PS VR. TGOVR puts the VR into the game when it starts, and no
file of the game is changed.

### What you need

- Your own copy of **DRIVECLUB** with **update 1.28**, from any region: Europe, the US and the others (CUSA00003, CUSA00093, CUSA00064,
  CUSA00066 or CUSA00879). Version 1.28 is the same program in all of them.
- **TGOVR** running, as for every [PS4 PS VR game](https://theghostonline1.github.io/Ghost-VR/ps4-games.html).
- A DualSense, the two Sense controllers, or a racing wheel the PS4 game knows.

With another version, or a copy whose program was changed in the same places, the game plays on the flat screen as usual and a
notification says why.

### Playing

1. **Start the game** from Home, then put the headset on. Menus, results and replays show on a big screen.
2. **Start a race and press R1** until you sit in the driver's seat. The game starts behind the car, that's four presses, and it keeps
   the seat for your next races. The first time the view centres itself.
3. **Sits wrong?** Look straight ahead and hold the **touch pad** for a second. On the Sense controllers and a racing wheel, hold **Options**.

The cockpit, bonnet, bumper, dashboard and chase views all follow your head. The TV shows a normal picture for anyone
watching. Speed, position and map float in front of you, where you can read them without leaning.

### Controls

| You use | What it does |
|---|---|
| **DualSense** | The game's own controls, tilt steering too. The triggers show what the car does: brakes that lock, wheelspin, the rev limiter and gear changes |
| **Sense controllers** | Work as a gamepad by themselves. **Sense steering: like a wheel** lets you hold both in front of you and turn them |
| **Racing wheel** | Goes straight to the game, with pedals, shifter and the game's own forces |

| In the race | DualSense | Sense controllers |
|---|---|---|
| Back on the track | Press the touch pad's left half | Press **Create** |
| Photo mode | Press the touch pad's right half | Hold **Create** |
| Next view | **R1** | **R1** |
| D-pad | D-pad | Hold **Create** and push the right stick |

> **Racing wheels aren't tried yet.** The wheel part was checked against the game's own wheel library and recorded Logitech G29 data, not with a wheel on a console. If yours steers but you feel no forces, set **Force route** to **over USB** and send a report either way. That route is for the Logitech G29 and G923.

### Settings

Open DRIVECLUB's page in Ghost VR: **Driving** has the seat, the view, the HUD and the controllers, **Graphics** has the light and the detail.
In a race, the same settings are in the headset's menu (L1 + R1 + touchpad, on the Sense controllers both grips and both sticks pressed in). Most change at once. Those that say so count from the next start.

#### Seat and view

- **Seat forward** and **Seat sideways** move you inside the car. **Height** is under **Comfort**.
- **Lock to horizon** keeps the view level while the car tips over crests and banked corners, in the cockpit or in every view.
- **Camera shake** is off. Bring back 30%, 60% or all of the game's own.
- **Steady head** takes out small movements of your head.
- **Second eye:** each frame draws one eye, and the other is made from that frame and its depth. **Both from the middle** and
  **from the last frame** are there if you see shimmer round near things.

#### Graphics

- **Exposure** is set by the road ahead of the car, whichever way you look, so a glance at the door or the wheel doesn't change it. Darker, brighter and the game's own are there too.
- **Glow of lights** at half or off, for night races.
- **Road sharpness** keeps the road and walls sharp at a flat angle.
- **Things far off** shows trees, barriers and cars as early as on a TV, or earlier. The game leaves out what is small in the
  picture, and in a headset everything is smaller.
- **Frame rate:** 60 a second. 30 is the game's own.
- **Keep the speed:** at 60 the game slows down when the console can't keep up. **Automatic** then makes room, with
  what you see least first: the reflections on your car are drawn 30 times a second as on a PS4, then the picture extras go. It all
  comes back when there is time again.
- **Console speed** (under **Frames**): Ghost VR asks the console for its higher clocks while the game runs. A full grid in heavy rain needs
  them, so leave it on.
- **HDR look**, sharpening, smoother edges, upscaling and colours are under **Picture settings**. HDR look makes lamps and the sun
  stand out by making everything else a little darker.

#### HUD and controls

- **HUD** floating, in the picture or off, and its **distance** and **size**.
- **Full lock at:** how far you turn the Sense controllers for full steering.
- **Wheel forces:** the game's own, **improved** ones made from the car's front tyres, or off. **Wheel strength** goes with both.
- **Reset timer** off: the game doesn't put you back on the track by itself.

> **No motion blur and no field of view setting?.** Motion blur and depth of field are always off, because both smear in a headset. The field of view is always the headset's own: any other makes the world swim when you turn your head.

### What it was tested on

On my PS5 (firmware 14.23) with the European copy: full 12-car races and time trials on eight tracks in Canada, Chile, India, Japan,
Norway and Scotland, by day, at night and in heavy rain. All of them held 60 frames a second. The heaviest
races I could set up, 12 cars at night in heavy rain, ran at 59 to 60. Half an hour of racing in one go ran without a crash.

Not tried yet: a real racing wheel, the other regions' copies, other firmwares, and riding in DRIVECLUB BIKES, which is an add-on I
don't have. If you have one of those, [send a report](https://theghostonline1.github.io/Ghost-VR/reports.html) either way.

### If something is wrong

- **Flat in the headset:** check that TGOVR runs and the game is version 1.28.
- **A notification says this console doesn't give the higher clocks:** if a race then runs in slow motion, set **Frame rate** to 30.
- **Slow motion:** set **Keep the speed** to automatic, and **Things far off** and **Road sharpness** back to the game's own.
  **Frame rate 30** always has time to spare.
- **Things missing or doubled round the dashboard:** try **Second eye: both from the middle**.
- **Anything else:** [send a report](https://theghostonline1.github.io/Ghost-VR/reports.html) after the race, with what you saw and on which track.

### Who made it

The VR follows the VR mode of **DriveClub Recomp** by OverkillLabs3 and its contributors, the PC version of the same game. The names of
everyone whose work is in here are on the game's page in Ghost VR, under **Credits**.


## PC VR games

PC games run on the console through Ghost VR's own PC layer. Each one gets its own tile on Home.

1. **Find the game** in Ghost VR: Home, All games or search.
2. **Add it** from the game's page:
   **From Steam** (sign in with your Steam account in the app and download it to the console),
   **Add from a folder** (the game's folder on the console or a USB drive) or
   **From a link** (a download link for the game's files).
3. **Close Ghost VR.** The game's tile appears on Home once the app is closed. The console's
   installer doesn't run while an app is open.
4. **Start the game** from its tile, or with **Play** on its page.

> **The first start takes about a minute.** The first time, Ghost VR makes the game's Windows setup. After that it starts like any game.

> **A demanding game may need a second start.** Ghost VR gives each PC game the most detail it can. If a game runs out of graphics memory on its first start, you get a message: close the game and start it again. Ghost VR remembers a size that fits for that game from then on.

### A game that isn't in the list

**Settings > PC games > Add a game that isn't listed.** Name it, then add it the same way as any
other PC game.

### Picking the program

If Ghost VR starts the wrong program in a game's folder, use **Add from a folder**, open the game's
folder and pick **Pick the .exe**. Your pick stays when you reinstall or update the game.

The list also shows shortcuts (.lnk) and batch files (.bat, .cmd). Pick the one you'd start the game
with on a PC and Ghost VR reads the program and its launch arguments out of it (it never runs the file
itself), then starts that program with them.

### Launch arguments

Some games need an argument to start in VR or to run properly, like `-vr` or `-force-d3d11`. On an
installed PC game's page, **Launch arguments** opens the keyboard: type them and they go after the ones
Ghost VR already uses. They stay when you reinstall or update the game. Clear the text to take them off.

### The menu button

Most PC VR games have their menu on the left controller, which is **Create** on PS VR2. **Options** on the right one
opens it too, unless the game has its own use for it. Hold either for a second to recentre. With a racing wheel, hold
its **Options** button.

### Steam

Games from your own Steam account start without the Steam client: Ghost VR puts a Steam emulator in
place, and knows the launch options Steam would use for over 1,100 VR games (like the `-vr` some need
to start in VR). Your saves stay yours.

Some games look for SteamVR through Steam's library list (`steamapps\libraryfolders.vdf`), like VR Kanojo with its
"OpenXR runtime must be set to SteamVR". Ghost VR writes that list for every PC game, with Steam online and offline.

#### DLC

DLC that's in the game's folder is turned on: Resident Evil's `dlc` files, and the DLC a folder downloaded with
DepotDownloader lists in `.DepotDownloader/depot.config`. A folder copied from a PC's Steam install has no such list.
Then turn the DLC on yourself in the emulator's `steam_settings/configs.app.ini` next to the game's `steam_api64.dll`.
Ghost VR keeps a file you changed and doesn't write over it.

#### Another Steam version of a game

A game you got with **From Steam** has **Steam version** on its page. It shows the build you have (`public` is
the newest). Press it to go through the other versions the game's developer keeps on Steam (the first press
asks Steam for the list, so sign in first). When it shows the one you want, press **Get** with that name: Ghost VR
downloads that build into the game's folder over the one you have, and your saves stay.

Half-Life: Alyx is the one that needs it right now: its newest Steam build stops at its first loading screen on
the PS5, and **previous_release** runs.

### Saves, Remove and moving a game

Most PC games keep their saves in Windows's own folders (AppData, Documents) or in the registry. On the console those
are in the game's Windows setup, `/data/prospero-win/prefixes/` and the tile's number in small letters, like
`fake79004`. Narcosis keeps its saves in `drive_c/users/prospero/AppData/LocalLow/Honor Code/Narcosis` in there,
Stray in `AppData/Local/Hk_project`. **Remove** leaves that folder on the console, and when you add the same game
again, its new tile takes it back with your saves in it. A game removed with Ghost VR 1.4.10 or older gets a new
folder instead: its old one is still there, so copy the saves from it into the new one over FTP.

A few games keep their saves in their own folder instead, like Half-Life: Alyx in `game/hlvr/SAVE`. **Remove**
deletes the folder of a game Ghost VR downloaded (**From Steam** or **From a link**), and those saves with it. A
folder you added yourself stays where it is.

To move a game to another drive, for example from a USB drive to the console's storage:

1. **A game Ghost VR downloaded:** if it keeps its saves in its own folder, copy them somewhere else over FTP first.
   Press **Remove**, pick the drive you want in **Settings > Storage**, and get the game again. Copy those saves
   back into its folder.
2. **A folder you added yourself:** press **Remove**, move the folder over FTP, and add it again with
   **Add from a folder**.

### Mods for Skyrim VR and Fallout 4 VR

Copy the mods into the game's folder on the console, the same way they sit on a PC:

1. **SKSEVR** (Skyrim VR) or **F4SEVR** (Fallout 4 VR): its loader and DLL files go next to the game's program, its
   scripts into `Data`. Keep `sksevr_loader.exe` or `f4sevr_loader.exe` there too.
2. **The mods** go into the `Data` folder.
3. Start the game from its tile as usual. Don't pick the loader as the program: Ghost VR starts the script extender
   inside the game.

A game only uses the plugins (.esm, .esp) on its list, which a mod manager writes on a PC. Ghost VR makes that list
from what's in `Data`. If you want your own order, copy `plugins.txt` from your PC
(`AppData\Local\Skyrim VR` or `AppData\Local\Fallout4VR`) next to the game's program and the game gets that one.
A plugin whose master file is missing is left out, because the game stops on it.

To play without the script extender, take its loader .exe out of the folder.

### Hand angle

The page of a PC game has **Hand angle**. Ghost VR turns the Sense controllers into the hands and pointers a PC game
expects at one angle that suits most games. If a game's hands or laser sit too high or too low, press it to go
through 4° steps down or up, then start the game. **Hand angle: as it is** goes back to Ghost VR's own.

If they point to one side, **Hand turn** turns both hands left or right the same way, also in 4° steps.

Up to 1.4.4 some games with OpenXR of their own had hands or lasers far too high. If you set an angle for one of those,
put it back to **as it is** first.

### Picture width

A few PC games put their crosshair or HUD in the wrong place in headsets with a wide view. Borderlands 2 VR does it on
Quest headsets too, where its crosshair sits to the right of where the gun shoots. **Picture width** on the game's page
draws a little less at the sides, like Virtual Desktop's Horizontal FOV Tangent.

Try 88% first, then go a step up or down until the crosshair is where you shoot. It takes effect from the game's next
start. **full** is the whole width of the headset.

### Microphone

PC games get the console's microphone, the one built into PS VR2 or a headset you've plugged in, the way a PC
gives them its own. It's only on while a game is listening, so games that talk to you by voice (spells, voice
commands, voice chat) hear you, and nothing is recorded otherwise.

### Unity games that don't start in VR

Some Unity games only switch to VR when something on a PC tells them to. Ghost VR reads how the game is set up
and starts it with Unity's own VR switch when it needs one, so it opens straight into the headset.

### Games that ask something in a window first

Some PC games start in an ordinary desktop window and wait there for a choice, such as VR or desktop. When a game
has shown nothing in VR for a few seconds, Ghost VR puts that window on a screen in front of you in the headset. Point
a Sense controller at it and pull the trigger to click. The screen goes away when the game starts to draw in VR.
A notification tells you when a window like that is up, with what it says, so you know what the game is asking.

### 32-bit games

Older PC VR games are often 32-bit (Qantas VR, Fruit Ninja VR, Home Sweet Home). They run like any other: Ghost VR
gives them its 32-bit parts. A game you installed before 1.0.21 gets them the next time the app starts; if it still
shows nothing in the headset, press **Reinstall VR** on its page.

### Steam online (experimental)

A Steam game can also run with Valve's own Steam client next to it, signed in as you, the way it runs on
a PC. The game then gets what only real Steam gives it: leaderboards, achievements, friends, online play and
the Steam login tickets some games need. A game that stops at a message such as "Steam isn't running" or
"Unable to load library steamclient64.dll" needs Valve's client too, and the headset says so. It's experimental
and off until you turn it on:

1. Over FTP, make the file `/data/ghostvr/features.txt` with one line in it: `online-steam`. Start Ghost VR
   again.
2. Sign in to Steam in Ghost VR (Settings > Accounts, **Sign in to Steam**).
3. On the game's page press **Steam: offline** so it says **Steam: online**, then **Play**. A game that has
   never been started starts offline the first time (that run makes its Windows folder), so press Play again.

The first time, Ghost VR downloads Valve's Steam client from Valve (about 65 MB). Ghost VR never ships
Valve's files.

Good to know:

- While the game runs, your Steam sign-in sits in that game's own folder, so anything running inside the game
  (a mod, say) could read it. That's why it's set per game.
- Don't use it for games whose Steam page says Valve Anti-Cheat (VAC). A VAC ban is for that game.
- A game signs in only when you start it from Ghost VR. **Steam online: sign in from Home too** in Settings
  signs it in from the PS5 Home screen as well. Settings also has **Steam online: say who's signed in** and
  **Steam online: appear offline**.
- Signing out of Steam in Ghost VR takes your sign-in out of every game.
- Easy Anti-Cheat games still don't run, Steam or not.

The Steam host that runs Valve's client next to the game is Playden's (leolobato), the same one Playden uses.

#### Denuvo games (experimental)

Games with Denuvo, such as STAR WARS: Galactic Racer, make Windows system calls straight from their own code. The PS5
closes a game that does that (CE-108255-1). Ghost VR can now hand those calls to Wine instead, with a kstuff that has
Syscall User Dispatch (SUD).

**This is untested in Ghost VR.** The SUD kstuff is for firmware 13.60 and lower and my console is on a newer one, so I
can't run it myself. Playden's developer got other Denuvo games into gameplay with it on 13.60.

1. After each boot, load
   [kstuff-ng-e065672.elf](https://github.com/leolobato/playden-ps5/releases/download/v0.14.0-beta.8/kstuff-ng-e065672.elf)
   from Playden's release **in place of** your usual kstuff, not on top of it.
2. Download the game with **Get from Steam**. The game's own licence check still runs, so a copy added from a folder
   doesn't get this.
3. Turn on Steam online as above, press **Steam: offline** on the game's page so it says **Steam: online**, then
   **Play**.

If it runs, or if it doesn't, press **Report** on its page so I know. It's only on for these games, because it slows a
game down. The kernel side is by youss17x and drakmor (kstuff-ng), the Wine side by leolobato (prospero-win).

### Games that need the EA app

Some EA games, bought on Steam or not, only start when the EA app answers them. Playden can do that on the console:

1. Install the game in **Playden**, sign in to EA there and start it once.
2. In Ghost VR, press **Add from a folder** on the game's page and pick Playden's copy. It's in `/data/playden-games`, or in
   `playden/games` on your drive.

Ghost VR sees that Playden signed the game in and starts it the same way, with the VR mod or UEVR on top. The sign-in lasts
about three days: open Playden for a minute to renew it. Games with online anti-cheat still don't run. So far this has only
been played with [Titanfall 2](flat-games.html#titanfall-2), so tell me how others do.

### Viveport games

A Viveport game runs like any other PC game: copy its folder over and use **Add from a folder**.
Some Viveport games have Viveport's licence check, which waits for the Viveport app. A PS5 can't run
that app, so those games may stop before their menu. Ghost VR spots the check when you add the game
and says so on its page.


## Flat PC games in VR

Some flat PC games become VR games with community mods. Ghost VR sets those up for you when you
install the game.

| Mod | Games | What Ghost VR does |
|---|---|---|
| **UEVR** | Unreal Engine games: Stray and hundreds more | Puts UEVR and its loader beside the game, with the community profile in place |
| **REFramework** | Resident Evil 2, 3, 7, Village and other RE Engine games | Puts REFramework in, starts RE2 and RE3 in first person, and sets the picture settings the headset needs |

> **Picture settings for RE Engine games.** REFramework games get TAA on and film grain, chromatic aberration and depth of field off. In the lenses, those flat-screen camera effects read as noise and blur. Everything else is what you set in the game's own menu: shadows, textures, ray tracing, FidelityFX.

> **Picture size for RE Engine games.** They start at 2000x2040 per eye, which is what RE7 has the memory for. If a game runs out of memory anyway, the next start is smaller. For a sharper picture in a game that runs well, set **Picture size** on its page. RE7 runs at 60 with its own graphics settings as they are, with **Turbo** on (**Frame rate** on its page), which every PC game has. RE2 reaches 60 and drops to 40 in its heavier views. The first time a game draws a new place it can dip for a few seconds. If it stays slow, lower ray tracing, shadows and textures in its own menu first.

> **RE7's menus with the Sense controllers.** Cross picks and **Square on the left controller** goes back.

### Titanfall 2

**Titanfall 2 VR** by CircuitLord turns the campaign into a VR game, with Northstar as its loader. grinard0 got it running
on a PS5 Pro. The game asks EA for your licence each time, so it starts from a copy that Playden has signed in:

1. In **Playden**, install Titanfall 2, sign in to EA and start it once.
2. In Ghost VR, open **Titanfall 2** and press **Use Playden's copy**. Ghost VR downloads the mod from its maker's own
   release and puts it in. Your game's own files stay as they are.
3. Press **Play**, put the headset on and choose the campaign.

- **EA's sign-in lasts about three days.** If the game closes at the start, open Playden, let it renew the sign-in and start
  the game there once.
- grinard0 played the EA copy on a PS5 Pro with firmware 13.40: mostly 60 fps, 40 in busy fights. A Steam copy, a normal PS5
  and other firmwares haven't been tried yet.
- The mod's small HUD text is hard to read in the headset.

### Playing UEVR games

**The d-pad.** Hold the left controller by the left side of your head and push the left stick. The
controller pulses when the stick becomes the d-pad. UEVR's usual d-pad needs a thumbrest the Sense
controllers don't have, so Ghost VR switches every UEVR game to this way once. If you pick another way in
UEVR's menu, yours stays.

**Graphics.** Ghost VR puts an Unreal game on its top settings every time it starts, which looks best in the lenses. When a
game runs slow, open **Graphics** on its page and lower shadows, reflections or far detail one by one, or pick **faster** or
**fastest**. **The rest: set in the game** leaves everything else to the game's own menu.

**More frames.** **Frame rate** on the game's page makes pictures between the game's own, or lets the game draw one eye at a time
and fills in the other. A game with DLSS, FSR or XeSS has **AI upscaling** too. See
[Picture, comfort and buttons](https://theghostonline1.github.io/Ghost-VR/game-settings.html).

> **Older copies of RE7, RE2 and RE3.** REFramework has a separate build for older versions of these games, like RE7 from before its ray tracing update. If an older copy closes on its first start because REFramework can't read it, open Ghost VR again and give it a few seconds: it reads which version REFramework found and swaps in the right build. Then press Play.

### Ace Combat 7

With a headset on, Ace Combat 7 starts its missions in third person and ignores the view button. Ghost VR's
setup puts the views back:

- Each mission starts in the cockpit.
- A short click of the right stick goes from the cockpit to first person, then third person. The game keeps
  your pick for the next missions until you close it.
- The flight HUD (speed, altitude, weapons, radar) is on screen.
- Menus and the hangar are a flat screen. Missions are in VR.

If you had the game in Ghost VR before 1.0.25, its page shows **Update VR**. Press it once. You don't need to
download the game again.

**Better cockpits.** The game's own cockpits are the flat game's. Kosnag's
[UEVR Compatibility Mod](https://www.nexusmods.com/acecombat7skiesunknown/mods/2387) puts PS VR cockpits with
working instruments in every aircraft. Nexus Mods needs you to sign in, so Ghost VR can't fetch it for you:

1. Download the main file from its **Files** page. Leave it packed.
2. Put it in `/data/ghostvr/mods` on the PS5, or in the main folder of a USB drive.
3. Open the game's page in Ghost VR and press **Reinstall VR** (or **Update VR**).

Ghost VR puts in everything from the mod's guide: UE4SS, the mod and its UEVR profile, set up for PS VR2. The
game's page then says the mod is in. The cockpit then has the instruments, so the flat HUD's panels hide there.
With this mod you always fly on the Expert controls, and online matches crash the game. Don't add Konan's
cockpit patch beside it.

**Radio subtitles.** Switch them on in the game's options. With Kosnag's mod they show in the cockpit, and
Ghost VR adds strayer's fix that shows them in first and third person too. Without the mod they can be
missing. We're still finding out why, so a report sent after a mission with radio talk helps.

Flat2VR packs and other VR mods are in the list too. Ghost VR installs some of those mods itself, and the
game's page says so. For the rest, add the game with the mod already in its folder.


## Picture, comfort and buttons

Every game's page has its settings in panels: **Picture**, **Playing** and **This copy**. They work the same for PS4, PC
and Quest games. Everything starts as the game made it, and a changed row shows in the game's colour.

Cross gives the next choice, L1 and R1 go back and forward, **Reset** puts a window back.

### Change them in the headset

Press **L1 + R1 + touchpad**. With the Sense controllers, squeeze both grips and click both sticks. A menu opens in front
of you with the same settings, and a change shows at once. When you close it you choose whether to keep them. Say nothing for 15
seconds and the old ones come back, so a picture too dark to read fixes itself.

A game that needs those buttons itself: turn **Headset menu** off on its page.

### If a game stops starting

New settings are on trial at first. If the game crashes right after you changed something, it starts without your settings
next time, and the window says so. Change one to try again.

### Picture settings

| Setting | What it does |
|---|---|
| **Sharpen, Smooth edges, Upscaling** | Clearer detail, softer stair steps, and how a smaller picture is made big. Catmull-Rom is a good first try |
| **Sharp area** | Sharpening only where you look, or only in the middle. Costs about half. Needs eye tracking on in the PS5's settings |
| **Brightness, Contrast, Mid tones, Saturation, Warmth** | The colours |
| **Lift dark areas, Black level** | Dark scenes you can see into |
| **Highlights, Dither, Colour depth** (PC) | Softer bright spots and smoother skies |
| **Compare** | Your settings on the right half only |

### Graphics

What the game's own engine draws. It's there for PS4 games made with Unreal 4 or Unity, for flat games with UEVR, and for
PC VR games made with Unreal.

- **Presets**: faster, fastest or nicer, in one press.
- **Shadows, Shadow distance, Ambient shadows, Reflections, Lumen light**: the usual first things to lower.
- **Far detail, Texture filter, Picture size**: how clear things are far away and close up.
- **Glow, Fog and light rays, Lens effects**: motion blur and blurry backgrounds are part of Lens effects.
- **Clean-up pauses**: Unreal tidies its memory about once a minute, and you may feel it. This makes it rarer.

PS4 games change while you play. PC games take them at their next start. Start a PS4 game once and the window shows only what its
engine has.

### Frame rate

| Setting | What it does |
|---|---|
| **Game frames** (PS4) | 90 or 120 frames from the game itself instead of 60. A heavy game stays at half. If the world runs too fast, set it back |
| **Console speed** (PS4) | **Higher** runs the console's graphics at 2200 MHz, not 1800, and every processor core at 3200 MHz: more frames. **As it is** leaves the clocks a PS4 game usually gets |
| **Less delay** (PS4) | A newer head position, for a game with time to spare |
| **Frame generation** | Pictures made between the game's own. PC: auto, 2x, 3x or 4x. PS4: 2x. A slow PC game (20 to 40 frames a second) gets about one for each of its own, more when graphics memory is free |
| **Made pictures** | Between two (cleaner) or ahead (no extra delay) |
| **Eyes drawn** (UEVR, REFramework) | The game draws one eye at a time, half the work, and the other one is filled in for the same moment |
| **Turbo** (PC) | The game doesn't wait for the headset. Ghost VR switches it on once for every PC game; switch it off here and it stays off |
| **Quad views** (PC) | For games that draw a sharp middle by themselves, such as DCS World and Pavlov |

### AI upscaling

For PC games with DLSS, FSR or XeSS of their own. **Install** downloads what it needs once, about 124 MB. The game then draws fewer
pixels and the AI fills in the rest, best where you look. Your own DLSS files go in the folder the window names.

Not for games with Easy Anti-Cheat.

#### QSSR

Sony's own AI upscaler for the standard PS5, not the PS5 Pro. It's experimental and off until you pick it. It has run on a PS5 in The Lab
and in Open Brush from Quest, but not yet in a game with DLSS, FSR or XeSS of its own. Ghost VR can't include it: put `libScePsmlMfsr2b.prx` from your own copy of
a PS5 game that uses it (its `psml` folder, decrypted) in `/data/ghostvr/mods/qssr`. If you already have it in `/data/QSSR` or
`/data/VI-QSSR` for GTA VI, Ghost VR finds it there.

- **A PC game with DLSS, FSR or XeSS:** press **Install**, then set **AI upscaler** to **QSSR**. It works in DirectX 12 and DirectX 11 games. **Best there
  is** never takes it. In a DirectX 11 game it counts from the next start.
- **Any other PC VR game, UEVR, REFramework and every Quest game:** nothing to install. Open **AI upscaling** and pick **quality**,
  **balanced** or **fast**: the game draws a smaller picture and QSSR makes it big again. **Smooth edges only** keeps the size. It counts
  from the next start.
- **QSSR work:** **less, faster** takes up to 40 % of QSSR's work off the graphics chip and is a little less sharp. **Least, fastest** takes
  up to 70 % off and is softer. The smaller the game's own picture, the more it saves. It changes while you play. When the game leaves too
  little memory, QSSR goes down a step by itself.

Use it for a game that is too heavy for its picture size. A game that already runs well looks as good without it, and is faster.
PS4 and PS VR games don't have it: there it would take longer than a whole frame.

### Comfort

Four presets, or set it yourself: **turning** in steps or smoothly with the right stick, **blinders** that darken the edges while you move,
your **height**, **playing seated** in a standing game, and **look further** for when your neck doesn't turn enough.

### Buttons

- **What each button does**: give any button another job, make it stay on, or use one as a shift key for a second set.
- **Left-handed** swaps the hands, the sticks and the rumble.
- **Grips** and **Aim** can be press on, press off instead of held.
- **Sense as gamepad** makes the two Sense controllers one gamepad. **auto** does it by itself for a game that only takes a gamepad. Turn it
  **on** in a game that has motion controls but plays better with sticks. For the **D-pad**, hold **Create** and push the right stick,
  or hold **Options** and push the left one.
- **Stick on a Move** (PS4 games): the stick presses the two face buttons a Sense controller doesn't have. Choose **a stick** if it
  presses things while you push it.
- **Crouch** on a stick click, a **dead zone** for a drifting stick, and how quickly the sticks respond.

### Rumble and triggers

The game's own rumble can shake the **headset** too, and give the **adaptive triggers** a light pull, a gun's click or a bow's draw.
**Stuck rumble** ends one the game forgot to stop.

### Performance view

Frames a second, or everything: what the game draws, what was made, what the headset shows, the slowest one percent, the time each picture takes
and the temperatures. **Controller turned over** shows it only while you hold a Sense controller upside down.
**Settings > In the headset > Performance view** turns it on for every game.


## PS5 games with VR mods

Some PS5 games made for the TV get a VR mode from a community mod. Some of these mods run next to the game as a
payload, some change the game's files, and some are a game of their own. Ghost VR installs each from its maker's page and keeps it up to date.

| Game | Mod | Made by |
|---|---|---|
| **Grand Theft Auto VI** | [VIVR](https://github.com/thenayr/vivr) | thenayr |
| **Minecraft: Java Edition** | [MCVR](https://github.com/Shadow1363/MCVR) | Shadow1363 |
| **The Legend of Zelda: Breath of the Wild** | [BotW VR](https://github.com/Papyszoo/botw-bettervr-ps5) | Papyszoo |
| **Resident Evil 7 Biohazard** | [RE7 VR Mode](https://vk.ru/wall-222607676_157) | SazanOFF |

New ones show up in the app's **Mods** tab as their makers add them. Made one yourself? See [Add your VR mod](https://theghostonline1.github.io/Ghost-VR/make-mods.html).

### Grand Theft Auto VI with VIVR

VIVR puts the game in your PS VR2: stereo 3D at 90 Hz, head tracking and its own menu in the game. It's
thenayr's mod, not part of Ghost VR, and it's still experimental.

It needs:

- **Firmware 13.60.**
- **The game's PPSA38500 copy, version 01.002.001.** The game's page says when the copy on your console is
  another one.
- **Payload Manager.** VIVR starts from it at every console start.

1. **Install VIVR.** Open the game's page in Ghost VR and press **Install VIVR**. Ghost VR gets its newest release, puts it in Payload Manager and starts it.
2. **Headset on.** Turn the PS VR2 on before you start the game. With it off, the game plays on the TV as usual.
3. **Start the game.** The first time, accept VIVR's notice with Cross. Hold the touchpad to open VIVR's menu, and hold Options to recentre.

Everything else is on VIVR's own page: open it from **Mods** on the game's page, or from **Catalog > Mods**. When there's a new
version it has **Update**, and **Remove** takes VIVR off again. Restart the console after that so the copy that's still
running ends. VIVR's own settings stay in /data/vivr.

> **Problems with VIVR.** A notification that says "no VR this time" means the game lost its PS VR2 mark: press **Reinstall** on VIVR's page and start the game again. For anything else, press **Report**. VIVR is thenayr's, so you can also ask on [its page](https://github.com/thenayr/vivr/issues) or its Discord.

### Minecraft: Java Edition with MCVR

MCVR is Minecraft's Java Edition on the PS5, in your PS VR2 or on the TV, alone, online or with friends on the same
screen. It isn't a mod for a game you have: it's an app of its own, with its own tile on your Home screen. It's
Shadow1363's, not part of Ghost VR.

It needs your own Minecraft: Java Edition account. You sign in to it in MCVR.

1. **Install MCVR.** Open Minecraft: Java Edition in Ghost VR, or MCVR in Catalog > Mods, and press **Install MCVR**. Ghost VR gets its newest release and puts it on your Home screen. If it isn't there yet, it shows up once Ghost VR closes.
2. **Headset on.** Turn the PS VR2 and both Sense controllers on before you start MCVR.
3. **Play in VR.** Sign in, then add an instance with the Fabric MCVR loader. Press Square until it says PS VR2, then Play. In Minecraft, choose PS VR2 (MCVR) and turn VR on.

MCVR's page has **Play**, **Update** when there's a new version, and **Remove**. Your worlds are in
/data/MCVR, and an update or Remove leaves them there. Back them up before a big update anyway, as its maker asks.

> **Problems with MCVR.** If MCVR stops while it's starting, press L3 + R3 in it, then Play. For anything else, press **Report a problem** on its page, or ask on [MCVR's page](https://github.com/Shadow1363/MCVR/issues).

### Breath of the Wild with BotW VR

BotW VR plays Breath of the Wild in your PS VR2, in first or third person, with your own hands as Link's. It runs
BetterVR, Crementif's VR mod, on the console itself. Like MCVR it's an app of its own, with its own tile on your Home
screen. It's Papyszoo's, not part of Ghost VR.

It needs your own copy of the game, dumped from your disc or Wii U: the **Wii U version** with **update v208**. The Switch
version doesn't work. Neither BotW VR nor Ghost VR has any of the game in it.

1. **Install BotW VR.** Open The Legend of Zelda: Breath of the Wild in Ghost VR, or BotW VR in Catalog > Mods, and press **Install BotW VR**. If it isn't on your Home screen yet, it shows up once Ghost VR closes.
2. **Copy your game over.** Put it in /data/botwvr/cemu/games, over FTP or from a USB drive. One .wua file with update v208 in it is the simplest. For the other formats, see [BotW VR's guide](https://github.com/Papyszoo/botw-bettervr-ps5/blob/main/docs/bettervr-ps5/INSTALL.md).
3. **With etaHEN, allow it.** Add PPSA98720 to etaHEN's app jailbreak list. Without that the game runs far too slowly.
4. **Play in VR.** Turn the PS VR2 and both Sense controllers on, start BotW VR and choose **Play in VR**.

Hold Options to recentre the view. BotW VR's page has **Play**, **Update** when there's a new version, and
**Remove**. BotW VR can also update itself. Your saves and settings are in /data/botwvr, and an update or Remove leaves
them there.

> **Problems with BotW VR.** VR works on firmware up to 13.60. On 14.00 and newer it doesn't start yet. If the game isn't listed, open Settings, Game files, then Look for games now. If it stops at the title screen, check that the game's update is v208. For anything else, press **Report a problem** on its page, or ask on [BotW VR's page](https://github.com/Papyszoo/botw-bettervr-ps5/issues).

### Resident Evil 7 with RE7 VR Mode

RE7 VR Mode brings the VR mode of the PS VR version to the PS5 game, on your PS VR2: 60 frames a second, shown at 120 Hz, with
the headset rumbling when you're hit. The main DLC plays in VR too. You play with the DualSense, as on PS VR. It's SazanOFF's
mod, not part of Ghost VR, and he gave his OK for it to be here.

It needs:

- **The Gold Edition, PPSA04405, version 01.000.004.** The mod's page says when the copy on your console is another one.
- **The game as a folder or an image in ShadowMount.** An installed package doesn't take it.
- **About 1.6 GB free** while it goes in.

1. **Install RE7 VR Mode.** Open Resident Evil 7 in Ghost VR and press **Install RE7 VR Mode**. Ghost VR downloads it from SazanOFF's own link and lays it over the game. Your game's files aren't changed.
2. **Want Russian voices?** Open the mod's page and press **Install with Russian voices**. You can add them or take them out later.
3. **Headset on.** Turn the PS VR2 on before you start the game.
4. **Play.** Press **Play** in Ghost VR.

The PC version of the game still plays in VR through Ghost VR as before. SazanOFF's Telegram, VK, YouTube and Boosty are on the
game's page and on the mod's: press one to get a code for your phone.

> **Problems with RE7 VR Mode.** If the game stays on the TV, close it and start it with **Play** in Ghost VR, with the headset on. If Ghost VR says there's a newer version it hasn't checked yet, wait for it to show up. For anything else, ask SazanOFF on his Telegram or VK.

### Mods that change the game's files

You need your own copy of the game, in the version the mod's page names. Press **Install** on the mod's page: Ghost VR gets
the mod and puts its files together with your copy's. ShadowMount+ lays them over the game while it runs, so your game's own
files are never changed. **Remove** takes out what the mod put in and nothing else.

- **The game is a folder or an image in ShadowMount.** An installed package only takes mods that add files. The mod's page says
  which one yours is and whether it can go in.
- **The game is in an image?** An image only opens with nothing running, so Ghost VR closes while the mod goes in and opens
  again when it's done.
- **You have a backport for the game already?** The mod goes in beside it. If both change the same file, Ghost VR leaves your
  backport as it is and says so.
- **The game got an update?** Take the mod out, or update it when its maker has a version for the new one. The mod's page tells you.


## Nexus Mods

Ghost VR puts mods from Nexus Mods in your PC games: weapons, maps, fixes and VR improvements. You sign in with your
own Nexus Mods account, free or Premium. Ghost VR downloads each mod on the console and puts it in the game. No PC.

You find them in three places:

- **Catalog > Mods > Nexus Mods**, with every game Ghost VR does this for.
- **A game's page**, in the row **VR mods on Nexus Mods**.
- **Settings > PC games > Games with Nexus mods.**

The list has 118 games. For a game made for VR it shows all of its mods. For a flat game you play in VR (UEVR or
REFramework) it shows the mods made for VR. Haptics mods (bHaptics, OWO and the like) aren't listed: their vests and
guns don't work on a PS5.

### Signing in

You sign in with your own **Personal API Key** from Nexus Mods. Your phone sends it to the PS5, so you never type it.

1. **Open the sign-in.** Settings > Accounts > **Sign in to Nexus Mods**. A mod's page has the same button.
2. **Scan the code** with your phone. The phone must be on the same Wi-Fi as the PS5.
3. **Tap Open my API keys page** on the page that opens. Sign in to Nexus Mods there if it asks.
4. **Copy your Personal API Key** at the bottom of that page, paste it on Ghost VR's page and tap **Send to my PS5**.

The phone says **Signed in** and the PS5 shows who you're signed in as. If the key was cut short, both say so: copy
it again and send it again.

The key goes straight from your phone to your PS5 over your home network, and stays on the PS5. Ghost VR never sees
your password. To sign out, press the same row in Settings.

> **No phone?.** Put the key in a text file at `/data/ghostvr/nexus/key.txt` (FTP works), then press **Use key.txt** in the sign-in. Ghost VR deletes the file once it has signed in.

### Installing a mod

Open a mod and press **Install**. With Premium the download starts at once. With a free account the file's page opens
in the console's browser: press **Slow download** there, then come back with the PS button. Ghost VR takes it from
there.

Before you download, the mod's page says what will happen when Nexus Mods lists the files: how many go in the game,
and which loader comes with them. Ghost VR also:

- **Brings the loader a mod needs**: BepInEx, MelonLoader, UE4SS or Unity Mod Manager, from its makers' own release.
  The loader goes when the last mod that needs it goes.
- **Asks you to pick** when a mod holds several versions, or has an installer with choices (FOMOD).
- **Keeps the game's own files.** A mod that replaces one sets the original aside. **Remove** puts it back.
- **Writes the plugin list** for Skyrim VR and Fallout 4 VR, so the game loads the mod's plugins.
- **Shows Update** when the mod has a newer file. The older one comes out first.
- **Keeps your mods through a game update.** Ghost VR sets them aside while Steam updates the game, then puts them back.

A mod that can't go in says why on its page. Cheat Engine tables, mods for the old QModManager and mods for
32-bit games are some of them.

> **Problems with a mod.** A mod is its maker's. If it doesn't work in the game, ask on its Nexus Mods page (**Its page** shows the address as a code for your phone). If Ghost VR doesn't install it right, press **Report** on the game's page.


## Quest games

Ghost VR can run Meta Quest games. A Quest game is an Android app, so Ghost VR runs it in
**Venture**, the Quest emulator, and Venture talks to PS VR2 the way a PC game does.

Meta's Quest store games are in the **Catalog**, under **Quest**, over 6,500 of them.

> **How Quest games run so far.** Open Brush, the free painting app, runs at about 54 frames a second once it has warmed up. Players have got Batman: Arkham Shadow and GORN 2 going, both with some stutter in the headset. Tell me how yours goes with **Report** or **It works**.

1. **Get your own copy** of the game: its `.apk` and, for bigger games, its `.obb` files. They come
   from your own Quest (developer mode, then copy them off) or your own Meta library.
2. **Put them in one folder** on the console, an M.2 drive or a USB drive. Either keep the OBB files
   beside the APK, or keep them the way a Quest and most releases do: the APK next to a folder named
   after the game's package (for example `com.camouflaj.manta` for Arkham Shadow) holding the OBB and
   asset files. Ghost VR moves the APK in next to them, and Remove puts it back.
3. **Sign in to Meta** for a store game (Settings > Accounts, or the button on the game's page).
4. **Find the game** in Ghost VR (Catalog > Quest) and use **Add from a folder**.
5. **Close Ghost VR** so its tile appears on Home, then start it from the tile.

### Files a game looks for on the headset

Some Quest games read files from the headset's own storage, like the `Download` folder. Put that folder next to the
game's APK, with the name the game wants, and the game finds it there. Port0r's arcade games, for example, look for the
zip of the original game in `Download`. Use your own copy of the original.

### The menu button

Quest games have their menu on the left controller, which is **Create** on PS VR2. **Options** on the right one opens it
too. Hold either for a second to recentre.

### Hands at the wrong angle

The page of a Quest game has **Hand angle** and **Hand turn**, like a PC game's. Hand angle turns the hands and the
pointer up or down, Hand turn turns them left or right, in 4° steps. Set it, then start the game. **as it is** goes back
to Ghost VR's own.

### Signing in to Meta

The sign-in doesn't download games. Ghost VR can't take them from Meta's store, so you always add your
own APK. It's there because store games start Meta's platform, the part that knows who you are, and in Venture that needs a Meta
account. Without one, Batman: Arkham Shadow stopped at its terms page with no Accept button. Free apps
like Open Brush don't need it.

1. **Settings > Accounts > Sign in to Meta**, then **Open Meta's page**.
2. Meta's page opens in the PS5's browser. **Sign in, or make an account** there, and press
   **Continue**.
3. The browser then says **"This data isn't supported by the PS5."** That's the sign-in arriving. Press
   **OK**, close the browser and **go back to Ghost VR**. After a few seconds it says you're signed in.

If it still says it's waiting after a minute, send a report from a Quest game's page: since 0.9.15 the
app's log says what Ghost VR found in the browser, which is what's needed to fix it.

One sign-in covers every Quest game and stays on the console. A game your account doesn't own may
still stop at Meta's ownership check, as it would on a Quest. Sign out from the same Settings line.

> **Why not a QR code.** Meta finishes a sign-in by sending the browser to an address only a Quest or PC app can open. Ghost VR picks that address up from the PS5's own browser. A phone can't pass it on, and Meta's code-based login doesn't accept Venture, so the sign-in has to happen in the PS5's browser.

> **The first start takes a while.** The first time, the game's Java is turned into a form the PS5 can run, and Venture translates the game's code as it goes, so it starts slowly and speeds up after a minute or two. Big games used to copy all their data first, too. Since 1.4.2 they use the files where they are, once you've opened Ghost VR after adding or updating the game. The first Quest game also downloads Venture (about 70 MB) and, if it isn't there yet, the Wine runtime Quest games use.

### If a game goes back to Home

The game's page says why it closed when the emulator's log has the reason: your Meta account doesn't own it, you
aren't signed in, it wants proof of a real Quest, or a file next to its APK is missing.

If it's slow or stops when it runs out of memory, set **Picture size** lower on its page.

Otherwise send a report from there. A Quest game's report carries the emulator's own log, which says what
the game asked for and didn't get, with your Meta account's name and sign-in taken out.

### If apps stop opening after a Quest game

If Ghost VR or another folder app won't open after a long Quest session ("m_is_pkg" in the error),
load ShadowMount+ again from Payload Manager. No restart needed. Ghost VR already avoids the cause it
found (see [The PC track](pc-track.html#quest-games-venture)), so this should be rare.


## Stream to headset (Quest)

A PC VR game can play on a **Meta Quest** instead of PS VR2. The PS5 runs the game as usual and sends
the picture and sound over your home network to **Ghost VR Wireless**, an app on the Quest. The Quest
sends its head and controller movement back. No PC and no PS VR2 are needed.

Ghost VR Wireless is the headset app of [WiVRn](https://github.com/WiVRn/WiVRn), the open source
wireless VR streamer, changed to take the one picture the PS5 can send. Its source is in the Ghost VR
repo under `remote/`.

> **New in 0.9.17, fixed in 0.9.18.** Streaming came in 0.9.17. It works with PC VR games that have their own tile (the ones that start from Home). PS4 PS VR games and Quest games don't stream yet. 0.9.18 streams on TVs below 4K, opens the app on a Quest 1, and stops the "Gameplay recording paused" messages from repeating. Tell me how it goes with **Report** on the game's page.

### What you need

[[chips]] A Meta Quest (tested on Quest 3), Developer mode on the Quest, PS5 and Quest on the same network, A PC VR game installed in Ghost VR, Payload Manager running on the PS5 [[/chips]]

The PS5 on a cable and the Quest on 5 GHz Wi-Fi near the router works best. The PS5's video encoder
runs in a small helper that the game starts through Payload Manager, so Payload Manager has to be
running (other payload managers can't start it).

### Set it up once

1. **Turn on developer mode** on the Quest (Meta Horizon app on your phone > Devices > your headset >
   Headset settings > Developer mode).
2. **Install Ghost VR Wireless.** The file is `GhostVR-Wireless-26.9-gv2.apk` on the Ghost VR release
   page. Install it with SideQuest or Meta Quest Developer Hub, or from a computer with the headset
   plugged in: `adb install -r GhostVR-Wireless-26.9-gv2.apk`. It installs over the 0.9.17 one and sits
   next to WiVRn if you have that too. **On a Quest 1** use `GhostVR-Wireless-26.9-gv2-quest1.apk`
   instead: the Quest 1 doesn't open an app that names the Quest 3.
3. **In Ghost VR on the PS5**, open the game's page and turn **Stream to headset** on, under Playing.
   Turn it off to go back to PS VR2.

### Play

1. **Start the game from its tile** on Home. It waits for the headset.
2. **On the Quest, open Ghost VR Wireless** (Library > Unknown sources). It finds the PS5 by itself and
   shows it as **Ghost VR**. Pick it. If the list stays empty, press **Add server** and type the PS5's
   address. The TV shows it in the "waiting for your headset" message.
3. **The first time only**, type the 6-digit PIN. You find it in Ghost VR under **Settings > Streaming >
   Stream to a headset**. After that the headset connects without it.
4. **Play.** Take the headset off or close the app and the game waits for it again. Close the game from
   the PS5 as usual.

### Pairing

The first headset pairs with the PIN. After that only paired headsets can connect, so a second Quest
needs **Settings > Streaming > Stream to a headset > Pair another headset**, which opens pairing for 30 minutes.
**New PIN** makes a new one, and the paired headsets list lets you remove one. Five wrong PINs close
pairing until the game starts again.

### What to expect

- The PS5 sends one picture with both eyes side by side, 1920x2160 per eye on a 4K TV, at 60 frames a
  second (the Quest runs at 120 Hz and shows each frame twice). The PS5's own video encoder makes it,
  the same one Ghost Stream uses. It can't capture more than the TV shows, so a 1440p TV streams
  1280x1440 per eye and a 1080p TV 960x1080. A Quest 1 gets 1280x1440 per eye on a 4K TV too, since it
  renders 1728x1909 and a bigger stream only makes it decode more.
- The PS5 can show **Gameplay recording paused** and **resumed** as a headset connects and leaves. The
  stream uses the video encoder that records gameplay, and it only runs while a headset is connected.
- The TV shows that side-by-side picture while a game streams. That's the picture the PS5 sends.
- The game's sound plays on the Quest. The PS5 keeps its sound on the TV too.
- A heavy game can run below 60. On my console Google Earth VR holds 30 frames a second while it
  streams, and the Quest keeps the view steady between frames.

### If it doesn't connect

- **The Quest doesn't list the PS5:** check both are on the same network, start the game first, and
  wait for it to get to the point where it waits for the headset. Still nothing: press **Add server** in
  Ghost VR Wireless and type the address from the TV's "waiting for your headset" message. Some routers
  don't pass the Quest's search on between Wi-Fi and a cable.
- **"the PS5's screen capture didn't start"** on the TV: the PS5 refused its video encoder three times
  and stopped trying until the headset connects again. Send **Report** from the game's page,
  the report carries the reason.
- **"something else is using the PS5's screen recorder"** on the TV: stop Remote Play, Ghost Stream,
  Share Screen, a broadcast or a recording. The picture starts by itself.
- **"typed a wrong PIN" or "isn't paired"** on the TV: check the PIN under Settings > Streaming > Stream to a headset,
  or open **Pair another headset** for a second Quest.
- **"no picture yet ... needs Payload Manager"** on the TV: load Payload Manager. The picture starts by
  itself once it runs.
- **"runs another version"** on the TV: the headset app and Ghost VR come as a pair. Install the APK
  from the same release as your Ghost VR.
- Anything else: **Report** on the game's page. The report carries the stream's own log
  lines (connection, pairing, frames sent and lost), so nobody needs the Quest's logs.


## Stream from PC (PS VR2 as a PC headset)

This is the other way round from streaming to a Quest. A **PC** runs the VR game and sends the picture
and sound over your home network to the PS5, which shows it in **PS VR2**. Your head, the Sense
controllers and your eyes go back to the PC.

The PC side is [WiVRn](https://github.com/WiVRn/WiVRn)'s server, the open source wireless VR streamer.
The PS5 side is WiVRn's own headset app, built for the PS5 as **Ghost VR Stream from PC**. Ghost VR
installs it for you the first time. Its source is in the Ghost VR repo under `remote/client/`.

> **Tell me how it goes with your PC.** I made it against a server that speaks WiVRn's protocol on my Mac. If it doesn't connect to your PC or drops out, send **Report** right after. Hand tracking isn't sent to the PC.

### What you need

[[chips]] PS VR2 and its Sense controllers, A PC running WiVRn's server v26.9, PS5 and PC on the same network [[/chips]]

WiVRn's server runs on **Linux** (Windows isn't supported by WiVRn). The PC needs **v26.9**, the same
version the PS5 side is built from, or they won't talk to each other. Put the PC on a **cable** if you
can: with my test PC on Wi-Fi the sound broke up and fast head turns showed black edges, because its
Wi-Fi held packets back for up to 200 ms.

### Play

1. **On the PC, start WiVRn's server** and note the PC's address on your network (in its network
   settings, something like `192.168.1.20`).
2. **In Ghost VR on the PS5**, go to **Settings > Streaming > Stream from PC**. The first time it asks for
   the PC's address. Type it and confirm. Ghost VR installs Ghost VR Stream from PC (once), closes and
   starts it.
3. **Put PS VR2 on.** It connects to the PC by itself.
4. **The first time only**, WiVRn on the PC shows a PIN and the headset asks for it. Point at the keys
   and pull the trigger once per digit.
5. **Start a VR game on the PC** as you would with any WiVRn headset.

Change the address any time under **Settings > Streaming > PC to stream from**. Leave it empty and the
headset lists the WiVRn servers it finds on the network instead.

### What to expect

- Each eye comes as its own video stream, decoded by the PS5's own hardware video decoder.
- PS VR2's eye tracking goes to the PC, which WiVRn uses to send the sharpest picture where you look.
- The Sense controllers show up on the PC as Touch controllers, with the same pointing angle Ghost VR
  uses for PC games on PS VR2.
- The sound plays from the PS5, so on the TV or in your PS VR2 earphones, like the console's own sound.

### If it doesn't connect

- **It sits in WiVRn's lobby:** check the address under **PC to stream from**, that WiVRn's server is
  running, and that both are on the same network.
- **"Incompatible WiVRn server protocol":** the PC runs another WiVRn version. Use v26.9.
- **The PIN keeps failing:** use the one WiVRn shows on the PC for this pairing, one trigger pull per
  digit.
- Anything else: Ghost VR Stream from PC keeps its log in `/data/ghostvr/sfpc/wivrn.log`. Send it to me
  on Discord in a private thread.


## The app

![Home: the game you're on up top, one-press buttons, then your rows](https://theghostonline1.github.io/Ghost-VR/shots/home.webp)

- **Home**: Rows of games and mods, and a bar of buttons for everything else.
- **Catalog**: Every game Ghost VR knows and every mod it installs, with filters.
- **Library**: What's on this PS5, and your favourites.
- **Downloads**: What's installing, what's waiting, what's done, and your drives.
- **Settings**: How Ghost VR looks, sounds and plays. See [Settings](https://theghostonline1.github.io/Ghost-VR/settings.html).
- **A game's page**: Play it, change how it plays, say whether it works.

### Buttons

They do the same thing everywhere. The line at the bottom of the screen says what they do right now.

| Button | What it does |
|---|---|
| **Cross** | Opens or presses what you're on |
| **Circle** | Goes back |
| **Triangle**, or the **touchpad** | Search |
| **Square** | Options for the game or mod you're on. Favourite is first, so Square and then Cross marks it. While you type, Square deletes a letter |
| **L1 / R1** | The tab before or after. On a game's page, the previous or next game of the list you came from |
| **L2 / R2** | A page up or down in a long list, or the next letter when it's in A to Z |
| **Options** | Downloads |
| **R3** | Surprise me |

Every tab, page and row remembers where you were. The **Sense controllers** work in the app too.

### Home

The game you're on fills the top: its art, what kind of VR it is, whether it works and what it needs. Under it is a bar of
buttons: **Search**, **Surprise me**, **What's new**, **Mods**, **Free games**, **Add a game**, **Streaming** and **Check this PS5**.

The rows mix games and mods: your favourites and what's on this console, what players are saying works this week, new games and
mods, what the last releases fixed, free games, genres and more. The last tile of a row opens the whole list.

**Customize Home** (Settings > Look) shows or hides a row with Cross. Square picks one up, and up and down move it.

### Catalog

![The Catalog, with the kinds of games across the top](https://theghostonline1.github.io/Ghost-VR/shots/catalog.webp)

Pick a kind across the top: **PC VR**, **PS VR**, **PS VR2**, **Flat to VR**, **Quest**, **Mods** or **Free**.

**Sort and Filter** narrows it by platform, VR type, genre, controllers, whether it works, mods, multiplayer or free, and can hide
what you already have. What's on shows as chips you can take off again.

### Library

What's on this PS5, and your favourites. Look at it as **covers**, **wide pictures**, a **list** or through the **lens**: the game
you're on is large in the middle and the others curve away.

![The Library through the lens](https://theghostonline1.github.io/Ghost-VR/shots/lens.webp)

### Searching and typing

![Search: keys on the left, what they find on the right](https://theghostonline1.github.io/Ghost-VR/shots/search.webp)

Results show up as you type. Move right to go over to them and left to come back to your key, or let **Triangle** do both. Before
you type anything you get your last searches, genres and popular games.

| Button | While typing |
|---|---|
| **Square** | Deletes a letter. Hold it for more, faster and faster |
| **R2** | Space |
| **L2** | Capitals, then symbols |
| **L1 / R1** | Moves the caret |
| **Triangle** | To the text or the results, and back to your key |
| **Options** | Done, or over to the results |

The letters go from A to Z. **Settings > Look > Keyboard** changes them to QWERTY.

### A game's page

![A game's page](https://theghostonline1.github.io/Ghost-VR/shots/game.webp)

- **Install** or **Play** for the version you pick.
- **It works** tells everyone the game runs for you. The number beside it is how many players have said so.
- **Report** sends what Ghost VR logged about the game's last run. See [Sending a report](https://theghostonline1.github.io/Ghost-VR/reports.html).
- **About** and **Screenshots**, and who made it: their name opens their other games.
- **How to play** opens the steps for that kind of game and what to do if it doesn't start.
- Its settings: sharpness and colours, graphics, frame rate, comfort, buttons and rumble. See
  [Picture, comfort and buttons](https://theghostonline1.github.io/Ghost-VR/game-settings.html).
- **Picture size** (PC and Quest games) is Ghost VR's pick until you set a smaller size per eye for a heavy
  game. A Quest game gets the size a Quest 3 gives it, and a light one can go up to 125%. It takes effect from the
  game's next start.
- **Picture width** (PC games) lines up a crosshair or HUD that sits beside its place. See
  [Picture width](pc-games.html#picture-width).
- **Mods** and **Fixes from players** list what others made for this game. Each opens its own page.
- **Share my fix** shows up when you changed something that got the game going. See [Share a fix](https://theghostonline1.github.io/Ghost-VR/app.html#share-a-fix).
- **Last time it ended** (PC games) says why the last run stopped, in plain words, when there was a
  reason: out of memory, a missing file, Wine stopped it, or Steam's DRM.
- **More like this** at the bottom.

### Mods

**Catalog > Mods** has every VR mod Ghost VR can install, and a game's page has the ones for that game. A mod's page has:

- what it does, screenshots, the game versions and firmware it's for, and what players on each firmware said,
- **Install** or **Play**, **Update** when its maker has a new version, **Reinstall** and **Remove**,
- the maker's name, which opens everything they made,
- their Discord, donation page and source, each as a code for your phone.

Downloads lists the mods with a newer version. A game takes one mod at a time. Pick another one and Ghost VR takes the
first one out before it puts the new one in.

### Downloads

![Downloads](https://theghostonline1.github.io/Ghost-VR/shots/downloads.webp)

What's installing with its speed, what waits, what failed and can be tried again, and what finished lately. Square stops or clears
the line you're on. Beside them are your drives with their free space: press one and new games go there. The number on the
tab is how many are installing or waiting.

### More screens

- **Surprise me** picks a game: from this console, from the ones players say work, or from all of them. R3 picks another.
- **What's new** has what each version changed.
- **Check this PS5** goes through what VR needs from your console, with a button for what's missing. It can't see
  whether the headset is plugged in.

### Share a fix

Got a game going by changing something on its page? Press **Share my fix**. You see exactly what would be sent, and it's only
settings: launch arguments, the program, the Steam version, the picture size, the hand angle, what you changed in UEVR or a
PS4 game's options. Never a file or a log.

Say what it puts right, then press **Share it**. Someone checks it first. After that everyone with the game sees it under
**Fixes from players**: **Use this fix** sets it and **Undo** brings back what they had. You can take yours off the list whenever
you want.

It says "by a player" unless you link your Discord, in [Settings](https://theghostonline1.github.io/Ghost-VR/settings.html) or right there. Then it has your name on it.


## Settings

The groups are down the left, each with a word on how it stands. Pick one and its settings show beside it, with a card that explains
the one you're on.

![Settings > Sound and feel](https://theghostonline1.github.io/Ghost-VR/shots/settings.webp)

### Look

| Setting | What it does |
|---|---|
| **Theme** | The colours of the app. **Black** is true black, for OLED screens |
| **Accent** | The top bar's colour. It can follow the game you're on |
| **Interface size** | Small, Medium or Large. Smaller fits more on the screen |
| **Customize Home** | Which rows Home has, and their order |
| **Start on** | The tab Ghost VR opens with: Home, Catalog or Library |
| **Game art behind the screens** | Off leaves only the game's colours |
| **Motion** | Fades and slides between screens |
| **Keyboard** | A to Z, or QWERTY |

### Sound and feel

| Setting | What it does |
|---|---|
| **Menu music** | On and quiet by default. It fades out when a game starts |
| **Interface sounds** | A sound for each thing you do |
| **Music volume, Sounds volume** | Left and right change them |
| **Vibration** | A short tick as you move and press |
| **Controller light** | The colour of the game you're on |

### Accounts

| Setting | What it does |
|---|---|
| **Sign in to Steam** | With the Steam app on your phone: games from your Steam library then install from the game's page. Press it again to sign out |
| **Sign in to Meta** | Store games like Batman: Arkham Shadow need a Meta account to start. Meta's page opens in the PS5's browser; one sign-in covers every Quest game. Press it again to sign out |
| **Sign in to Nexus Mods** | Mods for your PC games. See [Nexus Mods](https://theghostonline1.github.io/Ghost-VR/nexus-mods.html) |
| **Link your Discord name** | Shows a code. Type `/link` and the code on theghostonline's [Discord](https://discord.gg/PU9Er858Qp), and the fixes you share have your name on them. Nothing else changes, and you never need it to install or play. Press it again to unlink |

### PC games

| Setting | What it does |
|---|---|
| **Add a game that isn't listed** | Your own entry for a game the list doesn't have |
| **Games with Nexus mods** | Every game Ghost VR puts Nexus mods in |
| **Game sound on the TV too** | PC games play on the TV and in the headset. Off: the headset only (or the controller, with nothing plugged into the headset) |
| **Steam online** | Three choices for games that run beside the Steam client: sign in from the PS5's Home screen too, say who's signed in as a game starts, and appear offline to friends |

### PS VR games

| Setting | What it does |
|---|---|
| **Start TGOVR with the console** | On by default: Payload Manager loads TGOVR once at every console start. Off: you load it by hand |
| **Hand tracking** | Off by default. For games that followed the DualShock 4's light bar: the headset's cameras follow your hands instead. A few games crash the console with it on |

### Streaming

| Setting | What it does |
|---|---|
| **Stream to a headset** | Plays PC games on a Quest over your network instead of PS VR2: the PIN a Quest types once, pairing another headset, the paired headsets and the last stream. See [Stream to a Quest](https://theghostonline1.github.io/Ghost-VR/stream-to-headset.html) |
| **Stream from PC** | Plays a VR game from a PC running WiVRn's server in PS VR2. Asks for the PC's address the first time. See [Stream from a PC](https://theghostonline1.github.io/Ghost-VR/stream-from-pc.html) |
| **PC to stream from** | The PC's address Stream from PC connects to. Empty: the headset lists the WiVRn servers it finds |

### In the headset

| Setting | What it does |
|---|---|
| **Performance view** | Frames a second, or everything: sizes, times and temperatures, in front of you in every game. One game only: on its page. See [Picture, comfort and buttons](game-settings.html#performance-view) |
| **Rumble in games** | How strong the Sense controllers rumble in games: 100%, 75%, 50%, 25% or off. Some PS4 games rumble harder than you'd like next to PS VR2 games, so turn it down here. PS4 games take it from their next start |

**VR view** puts Ghost VR itself in PS VR2. **Twilight Loft**, by JohninNL, is a loft in the evening with your library in it. It's
off by default:

1. Pick **Twilight Loft** and press **Restart Ghost VR** at the bottom right.
2. Put the headset on. Point with a Sense controller and pull the trigger. Hold OPTIONS to face the room again.

Set it to **Off** to get the TV app back. If the room doesn't open twice in a row, Ghost VR switches it off by itself. With it off,
nothing of it is loaded.

### Storage, your fixes and about

| Setting | What it does |
|---|---|
| **Storage** | Where new games go: the console's storage or an M.2 drive, with the free space of each |
| **Your fixes** | Each fix you shared and where it stands: being checked, in the app, or not taken |
| **What's new** | What each version changed |
| **Check this PS5** | Whether everything VR needs is on this console |
| **Guide** | How each kind of game gets on this PS5. A shorter one shows once, on the app's first start |


## When something goes wrong

| What you see | What to do |
|---|---|
| A PS4 game runs flat on the TV | TGOVR isn't running. Load it (or turn on autoload and restart) and start the game again |
| "TGOVR came too late" | Close the game and start it again with TGOVR already running |
| "The TGOVR that's running isn't the one that came with this Ghost VR" | Restart the console so Payload Manager loads the new TGOVR. If you load it another way, use the tgovr.elf from the newest release |
| A PC game's first start stays black, then a message says it ran out of graphics memory | Close it and start it again. Ghost VR learns a size that fits for that game |
| A PC game made with Unreal uses up the console's memory while it loads | Open Ghost VR, then start the game again. After such a run Ghost VR gives the game less memory for its textures, and less again after a second one |
| A PC game closes right away and its page says Steam's DRM | That copy needs the Steam client, which can't run beside the game. A copy from your own Steam account through the app works |
| A PC game says something in a PS5 notification and waits | That's the game's own message box. **L3 + R3** answers it, and one that only says something goes away by itself after 20 seconds |
| A PC game can't hear you | Check your microphone isn't muted on the console (the mute button on PS VR2), then start the game again |
| A heavily modded PC game goes white or says it has too many files open | Open Ghost VR once so it updates the runtime, then start the game again |
| A notice says PS VR2 didn't start, with a code | Check the headset is connected and turned on, then start the game again. If the notice says to, send a report from the game's page |
| "Not enough memory to extract" while a game is added | Update to 1.5.3 or newer. If it still comes up, close Ghost VR, open it again and add the game once more |
| A game says your play area is 0 by 0, or puts you in the wrong place | Update to 1.5.3 or newer and draw your play area in the PS5's PS VR2 settings. Without one, games get 1 x 1 m |
| A Quest game closes itself soon after the start | A message says why when it's Meta's check: nobody is signed in, or the account doesn't own the game. See **Signing in to Meta** under Quest games |
| A tile you just added isn't on Home | Close Ghost VR. The console installs tiles when no app is open |
| A game with Easy Anti-Cheat | It's marked in the list and never started. Its anti-cheat can't run here |
| No sound from a PC game on the TV | Turn on **Settings > PC games > Game sound on the TV too** |
| Every PC game stops at once with "Something went wrong" or `mount flag / attribute error` on `ntdll.prx` | Update to 0.9.12 or newer and open the app once. 0.9.10 and 0.9.11 unpacked the shared Wine files without the permission a game needs to load them, and the app now fixes that when it starts |
| A PC game's page says the console refused to open another file for it | Send a report from that game's page. The page says how many files the console let it open, which is what I need to see |
| Blood & Truth stays on the square screen after the calibration | **Tap** Options on the right Sense controller: press it and let go right away, in under a second. Holding it doesn't count |
| A PS4 game ends and you don't know why | Send a report from its page right away. TGOVR now keeps what the console itself said about the game's end (a crash, the game quitting, or the console closing it) |

> **Cracked copies.** If a game is cracked, the crack may be why it doesn't work. A legit copy may work.

Nothing here helps? [Send a report](https://theghostonline1.github.io/Ghost-VR/reports.html). Most fixes in Ghost VR started as one.


## Sending a report

1. **Play the game** until the problem happens. If you can, press **Create** to take a screenshot or save a
   clip of it, then close the game.
2. **Open its page** in Ghost VR, pick **Report** and the kind of problem.
3. **Say exactly what happened.** The keyboard opens by itself: what you did, what you saw and when. The
   report can't be sent without it, because a log alone rarely says what the problem looked like.
4. **Pick your screenshots or a clip.** The game's own captures show up under the logs, newest first: up to 4
   screenshots and one clip. A press picks one, another press takes it out.
5. **Check the logs.** Each log says what it holds. Leave any of them out with a press.
6. **Send.** You get a report number back. A clip keeps sending in the background.

> **Your logs and captures stay private.** Logs, screenshots and clips sent with a report are only visible to the Ghost VR account, never on the public list or Discord. You can delete your own report later from the same page, and they go with it.

> **Your game's settings go with it.** A PC or Quest game's report includes what its page saved (Picture size, Performance view, buttons, Hand angle) and whether Performance view is on for every game from Settings > In the headset, so a setting that didn't reach the game shows up. A PS4 game's report goes even when TGOVR's log doesn't have that game's run, with a note of what was looked for, so a run that went missing can be found.

### When the game has a mod

If the game runs with a mod whose maker can be reached, Ghost VR asks whether they may have the report too. It asks every
time, and No is as good an answer as Yes: the report goes to theghostonline either way.

With a yes, the maker gets the mod's own log, what you wrote, your firmware and the versions, in private on Discord. They never
get the app's log, your games, or your screenshots and clips.

### What works

The public list at [theghostonline.dev/gvr](https://theghostonline.dev/gvr) shows what works and what
needs fixing. When a release fixes a game, its reports there say so.

### "Did it work?"

When a release fixes a game, Ghost VR notices the next time you open it after playing that game, and the
game's page asks **Did it work?** Press **It works** and the fix counts as working for everyone on the
public list. **Still broken** opens **Report**, so that run's log gets looked at.
**Not now** asks again with the next release.

A fix from another player asks the same thing once you've played with it. Your answer shows the next player whether it works.


## Add your VR mod

Made a VR mod for a PS5, PS4 or PC game? Put it in Ghost VR and players install it with one press. It stays
your mod: your repository, your releases, your name, your links.

- **One press to install**: Ghost VR gets your release, puts every file where it goes and takes it out again.
- **Updates reach players**: Publish a release on GitHub as you always do. Ghost VR shows your players there's a new version.
- **Your name on it**: "by you" everywhere, your own page in the app, and codes to your Discord, donation page and source.
- **Players who tell you**: What works on which firmware, and your mod's log with a report when the player agrees.

### How it goes

1. **Put a file called `ghostvr.json` in your repository**, next to your README. It says which game the mod is for
   and where the files go. There's one for each kind of mod below.
2. **Send the repository in** at [theghostonline.dev/gvr/mods/submit](https://theghostonline.dev/gvr/mods/submit), or
   with **Add a mod** in #make-mods on Discord. With no file yet, it writes you one to begin with.
3. **It's checked at once.** Anything to put right is listed, with the line it's about. Change it and send it in again.
4. **A reviewer looks at it**, then it's in the app for everyone.

Your repository has to be on GitHub and public, with the mod's files attached to a release.

> **Is your mod in Ghost VR already?.** Some mods were added before this existed. Send your repository in all the same: you get a `ghostvr.json` that says what Ghost VR does now, and once it's in your repository the entry is yours to change.

### A PC VR mod

Files that go beside the game's program. Ghost VR puts them there when a player adds the game.

```json
{
  "schema": 1,
  "name": "Example VR",
  "author": "you",
  "discord": "yourname",
  "summary": "Full VR with motion controls and a holster on your hip.",
  "games": ["1465360"],
  "kind": "pcfiles",
  "install": {
    "exe": "SnowRunner.exe",
    "vr": "openxr",
    "overrides": ["dxgi"],
    "log": "ExampleVR/log.txt",
    "downloads": [{ "asset": "ExampleVR-*.zip", "keep": ["ExampleVR/settings.ini"] }]
  },
  "banner": "media/banner.jpg",
  "links": { "discord": "https://discord.gg/example", "donate": "https://ko-fi.com/example" },
  "license": "MIT"
}
```

| In `install` | What it is |
|---|---|
| `exe` | The game's program, like `Game.exe`. Your files go in its folder |
| `vr` | What your mod talks to: `openxr` or `openvr` |
| `downloads` | The release files to put there, in order. See [Downloads](https://theghostonline1.github.io/Ghost-VR/make-mods.html#downloads) |
| `overrides` | DLLs of yours the game has to load instead of Windows' own, without `.dll`: `["dxgi"]`, `["winhttp"]` |
| `args` | Launch arguments the game needs |
| `log` | The log your mod writes in the game's folder. It goes with a report, see [Reports from players](https://theghostonline1.github.io/Ghost-VR/make-mods.html#reports-from-players) |

### A UEVR profile

```json
{
  "schema": 1,
  "name": "Example first person",
  "author": "you",
  "summary": "First person with your own hands, and menus that stay put.",
  "games": ["1013140"],
  "kind": "uevr",
  "install": { "profile": "Example-*.zip" }
}
```

| In `install` | What it is |
|---|---|
| `profile` | The release file with the profile, as UEVR exports it. Scripts and plugins can be in it |
| `uevr` | Only when the profile needs one certain UEVR build: `{"repo": "praydog/UEVR-nightly", "tag": "...", "asset": "uevr.zip"}`. Left out, it gets the newest |
| `says` | One line for the game's page on what the setup does |
| `downloads` | More files that go in the profile's folder. See [Downloads](https://theghostonline1.github.io/Ghost-VR/make-mods.html#downloads) |

An update replaces your scripts and plugins. UEVR settings the player changed themselves stay, the others follow your new
version. What your scripts save in `data/` stays too.

### A PS4 PS VR game's files

Files that take the place of the game's own while it plays: models, textures, sounds. The game itself isn't changed,
and the player can turn your mod off.

```json
{
  "schema": 1,
  "name": "Example skins",
  "author": "you",
  "summary": "New colours for the whole crew.",
  "games": ["CUSA12431"],
  "kind": "ps4files",
  "install": { "asset": "example-skins-*.zip", "label": "Skins" }
}
```

| In `install` | What it is |
|---|---|
| `asset` | The zip in your release. The folders in it are the ones in the game, from the top (beside `eboot.bin`), with only the files you made |
| `label` | What its switch is called, up to 40 letters. Left out, it's the mod's name |

List every region your files fit in `games`: the ids can differ, and so can the files.

### A PS5 game's files

A mod that changes or adds files of a PS5 game. Players keep their own copy of the game, and your mod is only what you made:
never put the game, or a repack of it, on a release.

[gvmod.py](https://github.com/theghostonline1/Ghost-VR/blob/main/tools/gvmod.py) makes the zip for your
release on Windows, Mac or Linux. It needs Python 3.8 or newer and nothing else:

```
python3 gvmod.py make "the game's folder" "your modded folder" Example-1.0.zip
python3 gvmod.py try Example-1.0.zip "the game's folder" "a new folder"
```

The modded folder can be a whole copy of the game or only the files you changed and added. gvmod.py looks for pieces of the
game in your files. Your new data goes in the zip, and the rest is a list of what to take from the player's copy. `try`
puts the files together the way the console does, so you can see they come out right.

```json
{
  "schema": 1,
  "name": "Example PS5 files",
  "author": "you",
  "summary": "Native PS VR2 with Sense controls.",
  "games": ["PPSA04405"],
  "gameName": "Example Game",
  "gameVersions": ["01.000.000"],
  "kind": "ps5files",
  "install": { "asset": "Example-*.zip" }
}
```

`asset` is the zip gvmod.py made. It writes a first `ghostvr.json` beside it too, with the title and version filled in.

Good to know:

- It goes in with the game version you made it from, and with the same files. Another region or version that has the same
  files can be added: `--title PPSA12345`, `--version 01.002.000`.
- A mod can change and add files. It can't take one away.
- A changed `eboot.bin` is fine as a change to the player's own. A whole new one isn't taken.
- Programs for the console, changed or yours, are looked at by theghostonline as well.
- Mods that change files need the game as a folder or an image in ShadowMount. One that only adds files works with an
  installed package too, up to 256 of them.

### A PS5 payload mod

A payload that runs beside a PS5 game. Ghost VR puts it in Payload Manager, starts it now and with every console start,
and knows from its log whether that worked.

```json
{
  "schema": 1,
  "name": "Example PS5 VR",
  "author": "you",
  "summary": "Stereo 3D at 90 Hz with head tracking.",
  "games": ["PPSA38500"],
  "gameVersions": ["01.002.001"],
  "firmware": ["13.60"],
  "kind": "payload",
  "install": {
    "once": {
      "asset": "example-setup.elf",
      "log": "/data/example/setup.txt",
      "undo": "/data/example/setup-undo",
      "done": ["setup finished", "setup failed"],
      "ok": ["setup finished"]
    },
    "resident": {
      "asset": "example-vr.elf",
      "log": "/data/example/vr.txt",
      "ready": "waiting for the game",
      "stop": "/data/example/stop",
      "lock": "/data/example/vr.pid",
      "closed": "the game closed"
    },
    "play": ["Turn the PS VR2 on before you start the game."],
    "fix": ["The game stays flat: start it again with the headset already on."]
  }
}
```

| In `resident` | What it is |
|---|---|
| `asset` | The payload that stays running beside the game |
| `log` | The log it writes. Ghost VR deletes the last one before it starts the payload |
| `ready` | Text in that log that says it's up. With no `log` and `ready`, Ghost VR starts it and can't tell whether it worked |
| `stop`, `lock` | How it's told to end when the player removes the mod: Ghost VR makes the `stop` file and deletes the `lock` file your payload keeps while it runs. It needs both |
| `closed` | Text in the log for the end of a game, so the mod's page can say how the last one went |

| In `once` | What it is |
|---|---|
| `asset` | A payload that runs one time with the game closed, when yours needs it. Leave `once` out if it doesn't |
| `log` | The log it writes |
| `done` | Any of these in the log means it finished, well or not |
| `ok` | Any of these in the log means it worked |
| `undo` | A file Ghost VR makes before running it again to undo the step, when the player removes the mod |

`play` is how to play, a line each, and `fix` is what to do when it doesn't work. Both are on the game's page.

The [Ghost VR kit](https://github.com/theghostonline1/Ghost-VR-Kit) has Ghost VR's own PS VR2 code and the places it needs
in each firmware, a small sample that also runs on your computer, and a log writer whose lines fit `ready` and `closed`. New
firmwares come to it with each Ghost VR version, so you don't have to find them yourself.

Every path has to sit in one folder of your own, like `/data/example/`. Fill in `firmware` as well: a player on another one
is told before they install.

### Every other line

| Line | What it is |
|---|---|
| `schema` | Always `1` |
| `name` | The mod's name, up to 60 letters |
| `author` | Your name as you want it shown |
| `summary` | One line on what it does for the player, up to 140 letters |
| `games` | The title id (`PPSA12345`, `CUSA12345`) or the number in the game's Steam page's address. Up to 12 games |
| `kind` | `pcfiles`, `uevr`, `ps4files`, `ps5files` or `payload` |
| `id` | The mod's address, like `example-vr`. Left out, it's made from the name |
| `discord` | Your Discord username. You get your own thread for questions, your players' logs and the VR Creator role |
| `gameVersions` | The game versions it works with, shown on the mod's page. A payload mod names one |
| `firmware` | The firmwares it was tested on, like `13.60` |
| `gameName` | Only for a PS5 game Ghost VR doesn't have yet: what it's called |
| `banner` | A wide picture in your repository, 16:9, 1280x720 or bigger. It fills the top of Home when a player is on your mod, and of its page, so a shot from the game without text looks best |
| `card` | A picture for the small card, 16:9. Left out, it's the banner |
| `shots` | Up to 6 screenshots for the mod's page |
| `links` | `source`, `discord`, `donate` and `page`, each an https address. Players get them as a code for their phone |
| `credits` | People who helped: `{"name": "...", "for": "...", "url": "..."}` |
| `license` | Your licence, like `GPL-3.0-or-later` |

Pictures are JPEG, PNG or WebP, up to 8 MB each.

### Downloads

Each one is a file of a release. `*` stands for the part of its name that changes, so a new version still fits.

| Line | What it is |
|---|---|
| `asset` | The file's name in the release, like `ExampleVR-*.zip`. A zip is unpacked, any other file is placed as it is |
| `from` | Only this folder of the zip: what's in it goes in, without the folder itself |
| `only` | Only these files or folders of it |
| `keep` | Files a player changes, like your settings. An update leaves them as they are. Not for a UEVR profile |
| `repo`, `tag` | A file from someone else's repository, like BepInEx, with the release you tested |

For a PC VR mod, a zip with everything in one folder is opened as that folder.

### Check it on your own PC

With Python 3.8 or newer and nothing else to install, [gvr_recipes.py](https://github.com/theghostonline1/Ghost-VR/blob/main/tools/gvr_recipes.py)
does the same checks as the site. For a PS5 game's files, keep gvmod.py beside it:

```
python3 gvr_recipes.py --start you/your-mod            a ghostvr.json to begin with
python3 gvr_recipes.py you/your-mod my/ghostvr.json    checks a file that isn't in the repository yet
python3 gvr_recipes.py you/your-mod                    checks the one that is
```

### When you release

Publish a release on GitHub as usual. Ghost VR looks every 10 minutes and checks the new files the same way. Then the mod shows
a new version to everyone who has it, and one press installs it.

A reviewer looks first when:

- files changed under a release tag that was already out,
- the mod installs in another way than before,
- it has code that runs on the console itself, until theghostonline trusts your updates.

Until then, players keep getting the version that's live. Players install the exact files that were checked, never
something that changed afterwards.

### Reports from players

When something goes wrong, the player can send a report from the game's page. Ghost VR asks them, every time, whether you may
have it too. With a yes, your thread on Discord gets your mod's own log, what they wrote, their firmware and the versions.
Nothing else goes to you.

For this, put your username in `discord`, and say where the mod's log is (`log`). A UEVR profile needs no `log`: UEVR
writes its own. Without `log`, a PC mod's report takes the logs named as your mod's files are, and those in the folder with
its settings.

### Taking it down

Your thread on Discord has **Take it off the list**. It works at once and needs nobody's yes. Players who have the mod see
what you write there and keep it until they remove it. Deleting your repository or the `ghostvr.json` does the same a day later.

### What can't go in

- A full game, or files that are the game's own.
- A game's program. A PS5 game's files are the one exception: there the zip has your changes to it, never the program.
- Keys, licence files, firmware files and the console's own libraries.
- Someone else's mod without their OK, or a licence that allows it.

### No repository?

If you only changed a game's settings to make it work, press **Share my fix** on the game's page in the app. See
[The app](https://theghostonline1.github.io/Ghost-VR/app.html).

Just starting on a mod? Ask in #workshop on [Discord](https://discord.gg/PU9Er858Qp). People there can help and test it.


## Two tracks

Ghost VR is not a port of one game, and it isn't a setting somewhere on the console. The PS5 has no
support at all for PS VR games on PS VR2, and none for Windows games. Everything in these pages had to
be built, measured on the console and fixed one game at a time.


| | PS4 PS VR games | PC VR games |
|---|---|---|
| **Runs in** | The PS4 game itself | Wine, inside a PS5 app made for each game |
| **What Ghost VR adds** | **TGOVR**: a payload that gets into the game and translates PS VR into PS VR2 | **PS5XR** (a VR runtime for PS VR2), the bridge into Wine, and the tools each kind of game needs |
| **The game sees** | A PS VR on a PS4 | A Windows PC with a SteamVR or OpenXR headset |

- **The PS4 track**: How TGOVR gets into a game and translates the headset.
- **Tracking without lights**: Rebuilding the PS Camera's light-based tracking from PS VR2.
- **The PC track**: Windows, PS5XR and the tools for each kind of PC game.
- **Resolution**: Getting more detail out of old games.


## The PS4 track: TGOVR

### Getting into the game

A PS4 game is its own sealed process. TGOVR runs beside it as a payload and watches every game that
starts. When it sees a PS VR game (the game's program imports the PS VR library, or loads it later
from a menu) it does this:


1. **Attach and stop.** TGOVR stops the game at its very first instruction, before it can ask for a
   headset. If the game is already past that point, TGOVR points a few of the game's frequent calls
   at addresses that don't exist, so the next one stops the game at a safe spot in its own code.
2. **Move in.** It maps its agent into the game's memory and starts it there.
3. **Rewire.** A PS4 game calls the system through a table of addresses. TGOVR points the entries for
   over 500 functions (headset, tracker, controllers, video, audio, memory, system) at its own code.
4. **Stay rewired.** Games load and unload system modules while they run, and each load binds fresh
   addresses. TGOVR rewires every time. (Unity games reload the PS VR setup screen, and before 0.9.10
   that switched VR off in SUPERHOT, Job Simulator and VR Karts.)
5. **Become a PS VR2 app.** The system only lets a PS VR2 app switch the output to the headset, so
   TGOVR marks the game as one in the console's own record of it.

> **One profile per firmware.** Every firmware moves things around inside the kernel and the system libraries. TGOVR carries a profile for each of 33 firmware versions, built from that firmware's own files. On 14.42, and on the 14.xx firmwares without a profile, it looks up what it needs in the console's own files, and stops if anything doesn't match. The libraries it builds from them, hand tracking's too, are tied to the firmware they came from, so after a firmware update TGOVR builds them again by itself.

### Translating the headset

PS VR and PS VR2 are different headsets, with different libraries, lenses, screens and refresh rates.
TGOVR loads the PS VR2 libraries into the PS4 game and translates:

| | What TGOVR does |
|---|---|
| **The picture** | Composes the game's PS VR eye pictures into PS VR2's eye layout on the GPU, with its own shader, written for the PS4's GPU with a small assembler made for it. It handles every way PS4 games deliver frames: plain eyes, overlays, the "wide and near" pairs some shooters use, multilayer frames, and 2D games shown on a screen |
| **The timing** | 90 and 120 Hz, 60 fps games shown at 120, and the frame and vblank events games wait on. Unreal games stuck at 30 fps because of how they counted vblanks now reach 60 |
| **The view** | Field of view, eye distance, your seat, and PS VR's "reset view" event, sent once the tracker has settled |
| **System state** | The PS5 tells a PS4 game in VR that it's in the background, and games pause on that. TGOVR shows the game what a PS4 with PS VR would |
| **Sound** | The game's ports for the earphones and for the TV go where PS VR2 expects them |

### Memory

PS VR2's libraries need memory, and many PS4 games take all of theirs at start-up. For three weeks the
"hidden 512 MB" behind each game looked unusable, until it turned out it had been asked for at the
wrong address. TGOVR now keeps what PS VR2 needs there, and when one of the game's own allocations would
fail, it hands memory back, so the game never runs short.

### Games that load VR later

Some games start flat and enter VR from a menu. TGOVR keeps an eye on every PS4 game, and goes in the
moment one loads the PS VR library (Minecraft's Enter VR).


## Tracking without lights

PS VR tracked everything with the **PS Camera and lights**: the headset's lights, the glowing sphere on
each Move, the DualShock 4's light bar, the Aim's sphere. PS VR2 has no PS Camera. It tracks with
cameras on the headset instead.


So every light-based device had to be rebuilt from what PS VR2 sees.

| PS VR device | Rebuilt from |
|---|---|
| **Move controllers** | The Sense controllers. The tracked point moves to where a Move's sphere would be, and the motion sensors are turned into the Move's own axes (measured on the console) |
| **Move speed** | PS VR2's tracker gives the Sense controllers no speed at all, so TGOVR works it out from their positions. That's why Iron Man's punches didn't land at first |
| **Aim controller** | Both Sense controllers, as one gun: the right hand is the trigger grip, the left the front grip, and the barrel runs between them |
| **DualShock 4 light bar** | Hand tracking from the headset's cameras (Settings > PS VR games > Hand tracking, off by default: a few games crash the console with it). Firmware 10.60, 12.20 and 8.60 and older have no hand tracking yet, 9.00 to 11.40 need Ghost VR 1.0.28 or newer, and 11.60 needs 1.4.11 or newer. The cameras can't follow hands and Sense controllers at once: while you use the Sense controllers they follow those, and your hands again a few seconds after you put them down |
| **The PS Camera itself** | Games that read the camera's pictures to find the Moves (Dreams) get a camera that draws lit spheres where your Sense controllers are |
| **Buttons, rumble, triggers** | The Sense controllers. Rumble is only allowed from a PS5 process, so TGOVR sends it as one |


## The PC track

### Windows on a PS5

PC games run in **prospero-win**, a port of Wine to the PS5. Ghost VR builds on it:

| | |
|---|---|
| **A tile per game** | ShadowMount+ installs each PC game as its own app on Home. Every tile shares one shell, and since 0.9.10 one copy of Wine too, instead of 414 MB each |
| **A Steam emulator** | Games start without the Steam client, which can't run beside a game here. Ghost VR also knows each game's Steam launch options for over 1,100 VR games |
| **Fixes in Wine** | Like Google Earth VR's crash in Wine's internet code, and many in the shell: file limits, memory, sound on the TV, controller input |
| **The newest prospero-win** | The runtime is built from the newest prospero-win and Playden's runtime kit (Quest games stay on an older one until the new one is checked with them), with Wine, DXVK and vkd3d-proton from the kit. A newer one reaches your games by itself: the app downloads it in the background and moves each game over |

### PS5XR

The headset side is **PS5XR**, an OpenXR runtime written for PS VR2. A PC VR game talks OpenXR (or
SteamVR, see below) as it would on Windows, and PS5XR answers with PS VR2's own libraries: tracking,
controllers, frames and the TV mirror. A bridge carries OpenXR from the Windows side of Wine to the
PS5 side.


### Sixty frames, shown at 120

Ghost VR runs PS VR2 at 120 Hz in every PC and Quest game. Hardly any of them can draw that many pictures on a PS5,
so the goal is **60 a second**, each one shown twice. The second time it's turned to where your head is by then, so
looking around stays at 120. Many of PS VR2's own games do it that way. A PC game that's fast enough can still go higher.

A game that can't hold 60 is shown at a steady 40 instead of jumping between the two. **Performance view** on the
game's page shows which one you're getting.

The console gives a game its full graphics clock (2230 MHz) while it starts and takes it down to 1800 MHz once the game
is in the headset. Ghost VR asks for the full one again, so a PC game has a fifth more to draw with. Your graphics
settings and the picture size stay as you set them.

### SteamVR games: OpenComposite

Most PC VR games use SteamVR's API rather than OpenXR. **OpenComposite** turns SteamVR calls into
OpenXR, so PS5XR can run them. Ghost VR's copy has its own fixes: Unity games' upside-down frames,
empty textures from SteamVR's skybox calls, function calls across two compilers, and a bridge for
OpenGL games like Google Earth VR.

### Flat games: UEVR and REFramework

- **UEVR** is normally injected by a second program, and Wine on the PS5 can't start one. Ghost VR
  loads it through its own small loader that the game picks up by itself.
  UEVR games start with r.OneFrameThreadLag at 0, which stops the world shaking with small head
  movements. If a game runs slower with it, set it back to 1 in UEVR's CVars tab and Ghost VR leaves it.
- **REFramework** runs Resident Evil games in VR. On the PS5 its normal stereo mode lost Leon's body in
  RE2's right eye (only his head was drawn there), so RE2 draws one eye per frame, and RE2 and RE3
  start in REFramework's first-person mode. To play one in its own third-person view, turn
  **Comfort > First person** off on the game's page; it counts from the next start.
- **REFramework's menu** only opens with a hand gesture under OpenVR, and here REFramework runs on OpenXR
  and draws its menu into a window nobody sees. So Ghost VR's own menu (page More) has a line **REFramework's
  menu**: it opens it on a panel in front of you. Point with either hand, the trigger clicks, the right stick
  scrolls, Circle closes it.

### Quest games: Venture

Quest games are Android apps for an ARM chip. **Venture** (by Villagers654) runs them on a PC: it
translates their ARM code as it goes, runs their Java, and speaks OpenXR, so on the console it runs in
Wine like a PC game and PS5XR answers. Getting it to run on a PS5 took a layer of its own:

| | |
|---|---|
| **Translated code in one pool** | Venture asks for 1 GB of memory for every thread it translates. On the PS5 that ran out after a dozen threads, so Ghost VR hands translated code out of one shared pool instead |
| **A guest memory area that fits** | Venture wants 1 TB for the game's memory, more than a PS5 title can reserve. Up to Venture 0.2.5.1 Ghost VR sized it to the largest gap Wine leaves (384 GB). Since 0.3.2.3 Venture looks for a smaller area below 512 GB by itself, inside that gap. 0.3.2.4 (Ghost VR 1.4.13) also picks how it uploads compressed textures by their kind, a fix for crashes on AMD GPUs |
| **Java on the console** | Venture converts a game's Java with a second program, which Wine on the PS5 can't start. Ghost VR does the conversion inside the game's own Java machine |
| **All of Android's classes** | Venture has its own copy of the parts of Android its tested games use, about a fifth of it. A game that only mentioned another part stopped with "NoClassDefFoundError", as The Thrill of the Fight 2 did over a camera listener. Ghost VR adds the other 3,700 from Android's own published API: they do nothing and answer as on a device without that feature, and Venture's log names each one a game calls |
| **Writing into itself** | Venture writes the game's signal frames through a call that fails in the PS5's single-process Wine, so Ghost VR copies them directly |
| **Apps keep opening** | Venture's code cache filled the console's file cache and pushed out the page where ShadowMount+ keeps its app-launch hook. With the cache off, folder apps keep opening, at the same frame rate |
| **A Quest 3's eye size** | Venture hands a game the headset's recommended size, which on PS VR2 is 2.6 times a Quest 3's pixels. Ghost VR gives Quest games a Quest 3's 2064x2208 per eye, which they were made for (Open Brush went from 40 to about 54 frames a second) |
| **Your Meta account in every game** | Store games need Meta's platform signed in. Ghost VR reads Meta's sign-in from the PS5's browser and puts it in each Quest game's Venture data as it starts |
| **No copy of the data** | The PS5 can't link files, so Venture copied a game's data files before the first start, 27 GB for Arkham Shadow. Ghost VR shows it the files where they are instead, for whichever account is in use. Only small files are still copied |


## Resolution

### PS4 games

A PS4 game draws its eyes at a size its engine picks, which is low by PS VR2 standards. Nothing in the
PS VR API sets it, so TGOVR finds where the two most common engines keep it:


| Engine | Known PS VR games | What TGOVR does |
|---|---|---|
| **Unity** | 73 | Asks for 1.5x through the game's own render-scale function: Beat Saber goes from 1344x1512 to 2016x2268 an eye. The first start runs at the game's own size while TGOVR looks at how it draws; games that draw each eye into its own picture get the sharper size from the second start, the others keep their own, because it made them crash |
| **Unreal Engine 4** | 67 | Can keep the game's screen percentage up, but Unreal doesn't check memory first and Moss ran out of it, so you pick it yourself: Graphics > Picture size on the game's page. If the game crashes with it, it's off at the next start |

### PC games

PS5XR does two things for every PC game:

1. **Learns the render size.** It tries the most detail the headset can show. If the game runs out of
   graphics memory, it remembers and tries less next time, until it finds the largest size that fits.
   Fallout 4 VR settles at 2000x2040 an eye, where RE Engine games such as Resident Evil 7 and 2 start. A game
   that runs on past its share of the memory keeps its size.
2. **Warps the output.** It puts more of the picture's pixels in the middle of the lens, where you
   look, the way PS VR2's own games do.

### See it yourself

**Performance view** on a game's page, set to everything, puts the numbers in front of you: the size the game draws each eye at,
what goes to the headset, the frame rate and the refresh.


## Behind the app

The app is built with PS5 React. Behind it:

| | |
|---|---|
| **A catalog of 10,369 VR games** | From a census of PS4, PS5, Steam, Meta, Viveport and Quest, with each game's versions, controllers and art |
| **Installs** | Steam downloads from your own account, folders, links and mods, all set up for the console |
| **Reports and It works** | What Ghost VR logged about a run goes to the report server in one press, and fixes come out from there. A report finds the right run even when a tile was reused or the console restarted in between |

### In numbers

- **130** problem reports, every one read
- **21** firmware versions for PS4 games
- **500+** system functions translated for PS4 games
- **10,369** games in the catalog
- **1,107** Steam VR games with their launch options

Most of the fixes in this manual started as one of those reports. Thank you to everyone who sent one.
