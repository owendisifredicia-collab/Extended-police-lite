# Extended Police Lite

Native AML plugin for GTA San Andreas Android 2.10 ARM64. Target output: one library, `libExtendedPoliceLite.so`.

## Features

### Fair police response
- Detects NPC damage to CJ through the AML PSDK ped-damage response event.
- Nearby on-foot police within the configured radius are ordered to attack the NPC that initiated the attack.
- CJ's retaliation is intentionally ignored by the incident detector, so assisting police keep the original aggressor as their target.
- The defense window and detection radii are configurable.

### Aggressive pursuit
- During a wanted-level pursuit, nearby police drivers in vehicles receive GTA's native `bMadDriver` flag, encouraging more aggressive driving while preserving the game's existing pursuit task.
- The native wanted-system roadblock chance is raised during pursuit and restored when the wanted level returns to zero.
- No custom vehicle steering or teleportation is used.

## Build

The project uses the official AML PSDK and AML mod template as Git submodules.

```sh
git clone --recurse-submodules https://github.com/owendisifredicia-collab/Extended-police-lite.git
cd Extended-police-lite
ndk-build NDK_PROJECT_PATH=. APP_BUILD_SCRIPT=Android.mk NDK_APPLICATION_MK=Application.mk
```

Target ABI: `arm64-v8a`; NDK C++17. Output: `libs/arm64-v8a/libExtendedPoliceLite.so`.

GitHub Actions builds on every push to `main` and uploads the ARM64 library as the `ExtendedPoliceLite-ARM64` artifact.

## Configuration

The starter configuration is in `configs/ExtendedPoliceLite.ini`. The plugin config name is `ExtendedPoliceLite`.

## Runtime limits and verification

- Fair-defense support currently assigns assistance to nearby on-foot police. Police already driving in a vehicle are not ordered to exit and join the fight.
- The native mad-driver flag and roadblock chance improve pursuit pressure, but do not guarantee a deliberate tactical lane-cutoff maneuver. A dedicated interception controller would require a separate, verified vehicle-task implementation.
- A successful CI compile does not prove in-game behavior. Test on GTA SA Android 2.10 ARM64 and inspect the AML log before treating the build as stable.
