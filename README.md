# Extended Police Lite

Native AML plugin for GTA San Andreas Android 2.10 ARM64. The project builds one library: `libExtendedPoliceLite.so`.

## Features

### Armed crime response
- Uses AML PSDK's `weaponFireEvent`, not the damage/hit event: a shot aimed at a ped triggers the response before the victim needs to take damage.
- Detects NPC-on-NPC, NPC-on-CJ, and player-fired shots at peds. Police-fired shots are ignored.
- Detects CJ aiming a firearm at a police officer through the player's aim flag and targeted-entity pointer; this does not require firing.
- Locks the first shooter for the incident. A pause between shots does not change the target; later shooters cannot replace the original offender while the incident is active.
- Responding officers retain their native weapon inventory (no M4 grant, weapon switch, or ammo injection). They are assigned firearm-oriented combat behavior and have the ordinary flee-when-standing behavior disabled.
- Combat assignments are periodically reasserted because GTA ambient AI can replace scripted tasks with wandering.
- No arrest/cuffing behavior is added.

### Stronger pursuit
- Raises the wanted-system limits to 10 cops and up to 8 police pursuit vehicles (bounded by GTA's native pursuit arrays).
- Applies higher cruise speed, speed scale, and autopilot speed multiplier to nearby police drivers, including police cars and motorcycles.
- Expands the police pursuit/interception scan radius.
- Keeps GTA's native mad-driver behavior enabled.

### Close vehicle pursuit and tactical stopping
- `ClosePursuit` enables/disables the dedicated close-chase role.
- `ClosePursuitVehicles` controls how many police automobiles are reserved for close pursuit (bounded by `InterceptionVehicles`).
- Reserves the configured number of nearby police automobiles as dedicated close chasers while CJ is driving.
- If the normal interception quota is already filled by motorcycles, the plugin can assign an additional nearby police automobile for the configured close-pursuit role.
- Uses GTA's native RAMPLAYER_FARAWAY mission, which transitions to RAMPLAYER_CLOSE as the police car catches up to CJ.
- Reasserts the close-chase role during pursuit scans, including when GTA has already assigned police vehicles to interception missions.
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
- `PURSUIT`: pursuit unit caps, cruise speed, autopilot speed multiplier, autopilot speed scale, close-pursuit toggle/count, interception vehicle count, blocker count, and scan radius/cooldown.

## Verification notes

- Pursuit count limits cannot exceed the game's native 10-cop pursuit array.
- The game still controls which police vehicle models spawn; the plugin increases the available pursuit vehicle limit and applies the same pursuit behavior to spawned police cars and bikes.
- Tactical mission success depends on road layout, traffic, vehicle condition, and the game's native AI.
- A successful CI build confirms compilation only. In-game behavior still needs validation on GTA SA Android 2.10 ARM64.
