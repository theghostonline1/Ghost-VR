# Adding to Ghost VR

Whatever you add keeps your name on it. Here's how, from the quickest to the biggest.

## Share a fix from the app

Got a game working by changing something? Open its page and pick **Share my fix**. The app shows exactly what it
sends, and once a reviewer has looked at it, other players get it as **Fix by you**. When three other consoles
confirm it, it can become the default. No code needed.

## Send in your mod

Your mod stays in your own repository, with your own releases, Discord and donation link. Ghost VR installs it with one
press, keeps it up to date and shows who made it.

Put a `ghostvr.json` in your repository and send the link in. The
[guide for makers](https://theghostonline.dev/manual/ghost-vr/make-mods.html) has an example for every kind of mod, and
you can check yours on your own PC first:

    python3 tools/gvr_recipes.py you/your-mod

If your mod is in the app already, adding that file to your repository makes the page yours.

## Open a pull request

For Ghost VR itself. Small is good: one fix per pull request is the quickest to merge.

- `app/ghost-vr/`: the app. What a single game needs is data, in `app/ghost-vr/src/data/`
- `ps4/`: TGOVR, which puts PS4 PS VR games on PS VR2
- `pc/`: the runtime for PC games. `pc/ps5xr/` is the OpenXR runtime for PS VR2
- `quest/` and `remote/`: Quest games and streaming
- `tools/`: the server behind mods, fixes and reports
- `docs/` isn't here: the manual is [on the website](https://theghostonline.dev/manual/ghost-vr/), suggest changes to it
  in an issue

`tests/run.sh` runs on a Mac and needs no console. A test that fails without your change helps a lot, and so does saying
which firmware you tried it on and what the log said before and after. "Not tried on a console" is fine too, just say so.

Every release is one commit here, with a `Co-authored-by` line for everyone whose work is in it, so it counts on your
profile. Commit with your `name@noreply.theghostonline.dev` address if you'd rather not show your own. You're also named
in the release notes and in [CONTRIBUTORS.md](CONTRIBUTORS.md), under the name you pick. Put `Discord: yourname` in the
pull request and you get the Contributor role once it's merged.

## Send a report

**Report a problem** on a game's page sends that run's log, and that's what most fixes start from. **It works** helps
just as much.

## What can't go in

Full games, a game's own program or files, keys, firmware files, or someone else's mod without their OK or a licence
that allows it. Mods for games you own are what this is for.

By adding something you agree it's shared under Ghost VR's licence, [GPL-3.0-or-later](LICENSE). Your own mod keeps its
own licence.
