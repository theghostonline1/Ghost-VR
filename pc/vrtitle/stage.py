#!/usr/bin/env python3
"""Stage a PS VR2 prospero-win game app and its /data part.

  stage.py --title-id PPSA99196 --name "PS5XR Wine Test" --label "XR|TEST" \
           --profile xrtest --eboot EBOOT --lapy LAPY.ELF --out STAGE \
           [--game-dir DIR --exe NAME --args "..."] [--d3d12]

STAGE/app/<ID>/          the app: prospero-win v0.2.0's package with this
                         title's eboot, Lapy helper and sce_sys, and the
                         wineopenxr builtin (PE + Unix) in its Wine runtime
STAGE/data/prospero-win/ profiles/<profile>.profile and prefixes/<profile>/:
                         PC5's template prefix (DXVK 2.6.2-prospero2,
                         VKD3D-Proton 2.14.1) + wineopenxr in system32, its
                         manifest, the OpenXR ActiveRuntime key, the game.
"""
import argparse, json, os, shutil, subprocess, sys, time

PCVR = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
RELEASE = os.path.join(PCVR, 'dl', 'pw020', 'PPSA99995')
PC5_PREFIX = os.path.join(PCVR, 'dl', 'pc5', 'PPSA11018', 'pc5')
WXR = os.path.join(PCVR, 'wineopenxr')
TOOL = os.path.join(PCVR, 'refs', 'boilerplate-3059751', 'build', 'host', 'ps5-native-tool')
MAKE_TITLE = os.path.join(PCVR, 'ps5xr' if os.path.isdir(os.path.join(PCVR, 'ps5xr')) else '../ps5xr', 'tools', 'make_title.py')

MANIFEST = {"file_format_version": "1.0.0",
            "runtime": {"name": "PS5XR (prospero-win)", "library_path": "C:\\windows\\system32\\wineopenxr.dll"}}

def copytree(src, dst):
    shutil.copytree(src, dst, symlinks=False, dirs_exist_ok=True)

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--title-id', required=True)
    ap.add_argument('--name', required=True)
    ap.add_argument('--label', required=True)
    ap.add_argument('--profile', required=True)
    ap.add_argument('--eboot', required=True)
    ap.add_argument('--lapy', required=True)
    ap.add_argument('--out', required=True)
    ap.add_argument('--icon')
    ap.add_argument('--game-dir', help='files for C:\\Games\\<profile>')
    ap.add_argument('--exe', default='xrtest.exe')
    ap.add_argument('--exe-path', help='a Windows path to the program, when it is not in C:\\Games\\<profile>')
    ap.add_argument('--cwd', help='its working directory (default: the folder of --exe-path)')
    ap.add_argument('--args', default='')
    ap.add_argument('--overrides', default='d3d8,d3d9,d3d10core,d3d11,d3d12,d3d12core,dxgi=n')
    ap.add_argument('--no-prefix', action='store_true', help='leave the prefix out (already on the console)')
    ap.add_argument('--extra-profile', default='', help='more profile lines (sections and keys), \\n for newlines')
    # A release tile: everything goes in app0/pcvr and the title sets the console up (tile_setup).
    ap.add_argument('--tile-exe', help='release tile: the game program the title looks for (re7.exe)')
    ap.add_argument('--mod', action='append', default=[], help='file or folder put beside the game (kept in step)')
    ap.add_argument('--default', action='append', default=[], help='SRC:NAME put beside the game when missing')
    ap.add_argument('--runtime', help="a Wine runtime (its lib/ and share/) in place of prospero-win v0.2.0's")
    ap.add_argument('--settings', help='"<file> KEY=VALUE" lines the title sets in the game folder on every start')
    ap.add_argument('--steam', help='folder with the Steam API emulator (steam_api64.dll, LICENSE) for app0/pcvr/steam')
    ap.add_argument('--addon', help='folder with the rules and files for a mod the player adds (app0/pcvr/addon)')
    ap.add_argument('--ini', default=os.path.join(os.path.dirname(os.path.abspath(__file__)), 'ps5xr.ini'))
    a = ap.parse_args()
    if a.tile_exe:
        a.exe_path = '@GAMEDIR@\\' + a.tile_exe
        a.cwd = '@GAMEDIR@'

    app = os.path.join(a.out, 'app', a.title_id)
    data = os.path.join(a.out, 'data', 'prospero-win')
    shutil.rmtree(os.path.join(a.out, 'app'), ignore_errors=True)
    shutil.rmtree(os.path.join(a.out, 'data'), ignore_errors=True)

    # The app.
    copytree(RELEASE, app)
    if a.runtime:
        for d in ('lib', 'share'):
            shutil.rmtree(os.path.join(app, 'win', 'wine', d))
            copytree(os.path.join(a.runtime, d), os.path.join(app, 'win', 'wine', d))
    shutil.copy(a.eboot, os.path.join(app, 'eboot.bin'))
    shutil.copy(a.lapy, os.path.join(app, 'lapy.elf'))
    sce = os.path.join(app, 'sce_sys')
    subprocess.run([sys.executable, MAKE_TITLE, sce, a.title_id, a.name, a.label], check=True)
    if a.icon:
        shutil.copy(a.icon, os.path.join(sce, 'icon0.png'))
    param = json.load(open(os.path.join(RELEASE, 'sce_sys', 'param.json')))
    param.update({
        'titleId': a.title_id, 'conceptId': a.title_id[4:],
        'contentId': 'UP9000-%s_00-%s' % (a.title_id, (''.join(c for c in a.name.upper() if c.isalnum()) + '0' * 16)[:16]),
        # As PS5XR's titles (taken from a PS VR2 game): with prospero-win's own
        # attribute 0 and attribute3 0x80c40, Hmd2 reported the headset not worn
        # and never consumed a frame (queue full from the 8th, 2026-10-23).
        'attribute': 0x62000000,
        'attribute3': 0x4080c40,
        'localizedParameters': {'defaultLanguage': 'en-US', 'en-US': {'titleName': a.name}},
    })
    json.dump(param, open(os.path.join(sce, 'param.json'), 'w'), indent=2)
    lib = os.path.join(app, 'win', 'wine', 'lib', 'wine')
    # IsBadReadPtr/IsBadWritePtr must not touch execute-only memory (patch_kernel32.py).
    subprocess.run([sys.executable, os.path.join(os.path.dirname(os.path.abspath(__file__)), 'patch_kernel32.py'),
                    os.path.join(lib, 'x86_64-windows', 'kernel32.dll')], check=True)
    shutil.copy(os.path.join(WXR, 'out-pe', 'wineopenxr.dll'), os.path.join(lib, 'x86_64-windows', 'wineopenxr.dll'))
    shutil.copy(os.path.join(WXR, 'out-unix', 'wineopenxr.prx'), os.path.join(lib, 'x86_64-unix', 'wineopenxr.prx'))
    if a.runtime:
        # A direct-memory run table that a large game does not fill (patch_ntdll_runs.py).
        subprocess.run([sys.executable, os.path.join(os.path.dirname(os.path.abspath(__file__)), 'patch_ntdll_runs.py'),
                        os.path.join(lib, 'x86_64-unix', 'ntdll.prx'), TOOL], check=True)

    # The profile.
    os.makedirs(os.path.join(data, 'profiles'), exist_ok=True)
    exe = a.exe_path or 'C:\\Games\\%s\\%s' % (a.profile, a.exe)
    cwd = a.cwd or (exe.rsplit('\\', 1)[0] if a.exe_path else 'C:\\Games\\%s' % a.profile)
    profile = (
        '; %s: a PS VR2 game through wineopenxr (PS5XR) on prospero-win.\n'
        '[application]\nid = %s\nname = %s\nexecutable = %s\nworking_directory = %s\n'
        '%sdll_overrides = %s\nprefix = %s\nruntime = wine-wow64\narchitecture = pe64\ngraphics = dxvk\n\n'
        '[display]\ndesktop = 1920x1080\nshow_fps = false\n\n[input]\nmode = xinput\n'
    ) % (a.name, a.profile, a.name, exe, cwd, ('arguments = %s\n' % a.args) if a.args else '', a.overrides,
         a.profile)
    profile += a.extra_profile.replace('\\n', '\n')
    if not profile.endswith('\n'):
        profile += '\n'
    pcvr = os.path.join(app, 'pcvr')
    if a.tile_exe:
        os.makedirs(pcvr, exist_ok=True)
        open(os.path.join(pcvr, a.profile + '.profile'), 'w', newline='\n').write(profile)
        shutil.copy(a.ini, os.path.join(pcvr, 'ps5xr.ini'))
        game = os.path.join(pcvr, 'game')
        os.makedirs(game, exist_ok=True)
        for m in a.mod:
            if m.endswith('/'):
                copytree(m, game)                    # a folder's contents
            elif os.path.isdir(m):
                copytree(m, os.path.join(game, os.path.basename(m)))
            else:
                shutil.copy(m, game)
        for d in a.default:
            src, name = d.rsplit(':', 1)
            os.makedirs(os.path.join(pcvr, 'game-defaults'), exist_ok=True)
            shutil.copy(src, os.path.join(pcvr, 'game-defaults', name))
        if a.settings:
            shutil.copy(a.settings, os.path.join(pcvr, 'game-settings'))
        if a.steam:
            copytree(a.steam, os.path.join(pcvr, 'steam'))
        if a.addon:
            copytree(a.addon, os.path.join(pcvr, 'addon'))
        upd = os.path.join(pcvr, 'prefix-update', 'drive_c', 'windows', 'system32')
        os.makedirs(upd, exist_ok=True)
        shutil.copy(os.path.join(WXR, 'out-pe', 'wineopenxr.dll'), os.path.join(upd, 'wineopenxr.dll'))
        json.dump(MANIFEST, open(os.path.join(upd, 'wineopenxr64.json'), 'w'), indent=2)
    else:
        open(os.path.join(data, 'profiles', a.profile + '.profile'), 'w', newline='\n').write(profile)

    # The prefix.
    prefix = os.path.join(pcvr, 'prefix') if a.tile_exe else os.path.join(data, 'prefixes', a.profile)
    if not a.no_prefix:
        copytree(os.path.join(PC5_PREFIX, 'prefix'), prefix)
        for line in open(os.path.join(PC5_PREFIX, 'prefix.list')):
            line = line.rstrip('\n')
            if line.endswith('/'):
                os.makedirs(os.path.join(prefix, line), exist_ok=True)
        # Saves of Steam emulators and many games: C:\\users\\Public\\Documents.
        for d in ('users/Public/Documents/Steam', 'users/prospero/AppData/Roaming', 'users/prospero/Documents'):
            os.makedirs(os.path.join(prefix, 'drive_c', d), exist_ok=True)
            open(os.path.join(prefix, 'drive_c', d, '.keep'), 'w').close()
        sys32 = os.path.join(prefix, 'drive_c', 'windows', 'system32')
        shutil.copy(os.path.join(WXR, 'out-pe', 'wineopenxr.dll'), os.path.join(sys32, 'wineopenxr.dll'))
        json.dump(MANIFEST, open(os.path.join(sys32, 'wineopenxr64.json'), 'w'), indent=2)
        reg = os.path.join(prefix, 'system.reg')
        stamp = int(time.time())
        with open(reg, 'a', newline='\n') as f:
            f.write('\n[Software\\\\Khronos\\\\OpenXR\\\\1] %d\n#time=%x\n'
                    '"ActiveRuntime"="C:\\\\windows\\\\system32\\\\wineopenxr64.json"\n' % (stamp, (stamp + 11644473600) * 10000000))
    if a.game_dir:
        copytree(a.game_dir, os.path.join(prefix, 'drive_c', 'Games', a.profile))
    print('staged', app, 'and', data)

main()
