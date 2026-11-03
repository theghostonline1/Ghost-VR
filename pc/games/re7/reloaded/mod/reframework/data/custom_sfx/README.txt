RE7 VR manual reload custom SFX (REAudio.dll)

Place WAV/OGG under:
  reframework/data/custom_sfx/<weapon_folder>/<file>

Weapon folders are usually the weapon GameObject name, e.g. wpXXXX or wpXXXX_media.
Assign files in re7_reload.json under weapon_sfx.by_wp[<wp>]:

  mag_drop, mag_floor, mag_grab, mag_insert,
  slide_rack_pull, slide_rack_release, dry_fire, pump_fire

Aliases accepted by play(): ammo_drop, ammo_floor, ammo_grab, ammo_insert,
weapon_pull, weapon_push.

Requires REAudio.dll in reframework/plugins/.

Physical grab (one clip for every item):
  reframework/data/custom_sfx/grab/<file.wav|ogg>
Assign in RE7 Physical Grab -> Grab SFX (REAudio).

