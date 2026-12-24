# Extended Police Lite

Native AML plugin for GTA San Andreas Android 2.10 ARM64. The project builds one library: `libExtendedPoliceLite.so`.

## Features

### Fair police response
- Detects an NPC damaging CJ through the AML PSDK ped-damage response event.
- Nearby on-foot police are assigned the original aggressor as their combat target.
- CJ's retaliation does not replace the recorded aggressor, so assisting police do not intentionally switch to CJ.

### Stronger pursuit
- Raises the wanted-system limits to 10 cops and up to 8 police pursuit vehicles (bounded by GTA's native pursuit arrays).
- Applies higher cruise speed, speed scale, and autopilot speed multiplier to nearby police drivers, including police cars and motorcycles.
- Expands the police pursuit/interception scan radius.
- Keeps GTA's native mad-driver behavior enabled.

### Tactical vehicle stopping
- Assigns up to 6 nearby police vehicles to active interception.
- Police cars use native block-player missions to try to get ahead and block CJ.
- Other units, including police motorcycles, can use native ram-player missions to pressure and stop CJ's vehicle.
- The target vehicle pointer is explicitly set to CJ's current vehicle.
- Two blocker slots are reserved by default; remaining units are assigned to ram/intercept behavior.
- No vehicle teleportation or hand-written steering physics are used.

## Build

GitHub Actions fetches the official AML PSDK and AML template sources, then builds ARM64. Target ABI: `arm64-v8a`; NDK C++17. Output: `libs/arm64-v8a/libExtendedPoliceLite.so`.

## Configuration

The starter configuration is `configs/ExtendedPoliceLite.ini`.

- `FAIR_POLICE`: defense toggle, response window, and assistance radii.
- `PURSUIT`: pursuit unit caps, police cruise speed, speed multiplier, speed scale, interception vehicle count, blocker count, and scan radius/cooldown.

## Verification notes

- Pursuit count limits cannot exceed the game's native 10-cop pursuit array.
- The game still controls which police vehicle models spawn; the plugin increases the available pursuit vehicle limit and applies the same pursuit behavior to spawned police cars and bikes.
- Tactical mission success depends on road layout, traffic, vehicle condition, and the game's native AI.
- A successful CI build confirms compilation only. In-game behavior still needs validation on GTA SA Android 2.10 ARM64.
