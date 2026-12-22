# GOG motion controls

This branch builds on W2VR 1.1.8. The motion controls were developed for
The Witcher 2 Enhanced Edition on GOG (3.5.0.26g) and Quest over OpenXR.

- Touch controllers map to the game's standard gamepad controls. The left Menu
  button maps to Start when the OpenXR runtime exposes it.
- The GOG head anchor keeps the view at eye height through combat. First-person
  body hiding keeps Geralt's stock model out of the camera.
- Geralt's tracked hands render independently. The right hand grips the drawn
  melee weapon, and both hands stay visible when the weapon is sheathed.
- Hold right grip and swing. Only a contact with the model's striking span can
  deliver a tracked hit. Campaign and Arena use the same contact check.

## Build and install

Build the game DLL and OpenXR host as described in the [README](../README.md).
Generate the equipment meshes and patched script archive from your installed
GOG game. Run these commands from the source directory with Python 3.

```powershell
$Cooked = 'D:/Games/The Witcher 2/CookedPC'
python scripts/build_vr_assets.py $Cooked build/W2VRAssets
python scripts/build_blade_dzip.py "$Cooked/base_scripts.dzip" build/base_scripts.dzip build/W2VRAssets/catalog.tsv
```

Back up the original DLL, host, and script archive. Install
`build/xinput1_3_stripped.dll` as `bin/xinput1_3.dll`, and copy
`build/XrBridgeHost.exe`, `build/W2VRAssets`, and
`build/base_scripts.dzip` to `bin`, `bin`, and `CookedPC` respectively.
Use the game DLL and host from the same build. Enable **First person**,
**Geralt head anchor**, **Hide Geralt in first person**, and **Touch swing attack**.

## Contact and testing

The GOG game script reads the equipped right-hand item and provides nearby
enemy positions. The host resolves the matching mesh and publishes its striking
span. The DLL transforms the tracked grip into game space, checks the span
between samples, and reports a single hit per swing to the game's damage path.

The model catalogue covers 146 stock melee weapon models and 14 hand models.
Asset generation leaves the installed archives untouched. The supported input is
right-hand melee. Render and swept-contact geometry checks passed locally.
Campaign damage still needs verification across the story's scripted encounters.
