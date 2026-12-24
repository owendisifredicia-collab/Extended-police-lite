# Extended Police Lite

Native AML plugin for GTA San Andreas Android 2.10 ARM64. The project builds one library: `libExtendedPoliceLite.so`.

## Features

### Fair police response
- Detects an NPC damaging CJ through the AML PSDK ped-damage response event.
- Nearby on-foot police are assigned the original aggressor as their combat target.
- CJ's retaliation does not replace the recorded aggressor, so assisting police do not intentionally switch to CJ.
- Defense duration and radii are configurable.

### Aggressive pursuit and tactical interception
- Nearby police drivers use GTA's native mad-driver behavior during pursuit.
- A limited number of police cars are assigned GTA's native `MISSION_BLOCKPLAYER_FARAWAY` car mission. The game's own CarAI transitions this to `MISSION_BLOCKPLAYER_CLOSE` as the unit closes in, attempting to position itself to block CJ's route.
- Police driving style is set to `DRIVINGSTYLE_PLOUGH_THROUGH` for more assertive pursuit driving.
- The wanted-system roadblock chance is raised during pursuit and restored when the wanted level clears.
- No vehicle teleportation or hand-written steering physics are used.

## Build

GitHub Actions fetches the official AML PSDK and AML template sources during the workflow, then builds ARM64:

```sh
git clone https://github.com/owendisifredicia-collab/Extended-police-lite.git
cd Extended-police-lite
git clone --depth 1 https://github.com/AndroidModLoader/aml-psdk.git third_party/aml-psdk
git clone --depth 1 https://github.com/RusJJ/AndroidModLoader.git third_party/aml-template
ndk-build NDK_PROJECT_PATH=. APP_BUILD_SCRIPT=Android.mk NDK_APPLICATION_MK=Application.mk
```

Target ABI: `arm64-v8a`; NDK C++17. Output: `libs/arm64-v8a/libExtendedPoliceLite.so`.

GitHub Actions uploads the library as the `ExtendedPoliceLite-ARM64` artifact after a successful build.

## Configuration

The starter configuration is `configs/ExtendedPoliceLite.ini`. Runtime config name: `ExtendedPoliceLite`.

- `FAIR_POLICE`: defense toggle, response window, and assistance radii.
- `PURSUIT`: aggressive pursuit, roadblock chance, pursuit radius, interceptor count, scan cooldown, and interception radius.

## Verification notes

- Fair-defense currently assigns assistance to nearby on-foot police. Police already driving are not ordered to exit their vehicles.
- Tactical interception relies on the game's native police-car mission implementation; actual path choice and whether a unit successfully gets ahead depend on road layout, traffic, and game AI.
- A successful CI build confirms compilation only. In-game behavior still needs validation on GTA SA Android 2.10 ARM64.
