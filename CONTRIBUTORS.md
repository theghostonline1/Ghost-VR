# Contributors

Everyone whose code or files are in Ghost VR. Makers of the mods in the Mods tab are credited on their own mod's page,
and the projects Ghost VR is built on are in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

## Code

- **F4b11**: Half-Life: Alyx: the current Steam version draws again, left-handed play, and the City 17 loading screen
- **asylumexp**: Sense controller rumble in PC games
- **[mtp](https://github.com/mtp-24)**: firmware 12.40 with hand tracking, and Astro Bot's sharper picture, 120 fps, DualSense triggers and headset rumble; eye tracking inside PS4 games and the smoothing that follows the eyes (SummerLessonVR2), how Unreal's PS VR plugin is switched to 90 and 120 frames a second, the shortcut of the menu in the headset, and how small Sony's QSSR upscaler may work and what that saves (qssr-bridge; `pc/upscale/qssr/qssr.c`, `core/qssr_ask.h` and "QSSR work" in `core/vrset.h`)
- **yamahadx7**: DiRT Rally VR no longer asking to recalibrate the camera
- **milpugeda**: Sense trigger effects on firmware 12.40
- **playsamay4**: firmware 11.60 and Astro Bot's black levels
- **ivmreg**: firmware 9.05, and the notice that says why PS VR2 didn't start
- **[grinard0](https://github.com/grinard0)**: Titanfall 2 VR and EA games on the PS5: how Playden's signed-in copy runs in Ghost VR, the first campaign played on a PS5 Pro, and the guide it follows
- **JohninNL**: Twilight Loft, Ghost VR as a room on PS VR2: the room, its picture in the headset and pointing with the Sense controllers; Sony's QSSR upscaler on the standard PS5, in PC and Quest games: how it is called (`pc/upscale/qssr/qssr.c`, `core/qssr_ask.h`), how it runs beside a game's own graphics without disturbing them (`qssr.c`, `pc/upscale/qssr/qssr_os.h`), and its pictures and times on a real console, which our tests are held to (`tests/qssr/console.c`, `tests/qssr/test_qssr.c`); firmware 14.42

Open code inside the features every game has:

- **AMD FidelityFX CAS** (MIT): sharpening, in every game
- **AMD FidelityFX FSR 1 (EASU)** (MIT): upscaling, in every game
- **AMD FidelityFX SDK** (MIT): the interface our upscaler speaks, in PC games with AI upscaling
- **FXAA 3.11 by Timothy Lottes, NVIDIA** (BSD 3-clause): smoothing edges, in every game
- **Inter by Rasmus Andersson** (SIL Open Font License 1.1): the letters of the menu in the headset
- **ps5-hwinfo by drakmor and ps5upload by phantomptr** (GPL-3.0): how the console's sensors are read, in the performance view
- **DriveClub Recomp by OverkillLabs3 and its contributors** (GPL-2.0-or-later): DRIVECLUB's VR follows its VR mode: the cameras, the seat, the horizon lock and the forces from the tyres
- **NeoEnabler by gasb07, with TheaCriminal** (GPL-3.0): the console's higher clocks, in every PS4 game
- **tf2lzham by pg9182, with Rich Geldreich's LZHAM** (MIT): reading Titanfall 2's archives
- **bzip2 by Julian Seward** (bzip2 (BSD style)): the patches Titanfall 2 VR comes with
- **Ghostlight by JohninNL** (GPL-3.0): Twilight Loft: how the headset's picture is drawn and follows your eyes, and the keyboard in the air
- **PS5_QSSRProbe by JohninNL** (MIT): how Sony's QSSR upscaler is called and fed, in PC and Quest games
- **VIVR by thenayr** (GPL-3.0-or-later): a racing wheel's forces over USB, in DRIVECLUB

## Firmware

A firmware only works because someone sent its files from their own console.

| Firmware | Files from |
|---|---|
| 14.42 | JohninNL, rombo |
| 14.00 | Angelo Franco |
| 13.42 | js |
| 13.40 | damimimi, jarmster |
| 13.20 | Izzysin, Gitlizard2 |
| 13.00 | deadhead, fwadfthy, Dmullen96 |
| 12.70 | Charley, Dark, H1Vltg3 |
| 12.60 | My2centsURwelcome |
| 12.40 | mtp |
| 12.20 | Und3adShr3d, mschifino |
| 12.02 | Vince559 |
| 12.00 | sagacity |
| 11.60 | playsamay4, jimicaoo |
| 11.40 | scrdcow, impurfect |
| 11.00 | Cosmo099 |
| 10.60 | Micael Azevedo, hsv2049cs |
| 10.40 | astrobot, ytc44, rombo |
| 10.20 | GametimeUK, PerfectKiki |
| 10.01 | starman, S4m1n9 |
| 10.00 | hu601 |
| 9.60 | marrinerwolverine, BrivsMekis |
| 9.40 | salshaikh |
| 9.20 | ps5retroagogo |
| 9.05 | ivmreg |
| 9.00 | HAKIM, vnall |
| 8.60 | Slim Jack |
| 8.40 | Vorenu5 |
| 7.61 | tvk-source (TVK) |
| 7.40 | PRINC3 ALI |
| 7.20 | Vincenzo, tertiumndatur |
| 5.50 | HeadsetHero5.50, rmznoky |

Want a different name here, a link, or to be taken off? Say so on [Discord](https://discord.gg/PU9Er858Qp) or open an
issue. How to get on this list is in [CONTRIBUTING.md](CONTRIBUTING.md).
