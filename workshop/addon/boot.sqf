// While Arma reads the configs, before its window: see config.cpp. pace_x64.dll (source\workshop\pace_start.c) does the rest.
if (!hasInterface) exitWith {};
private _said = "pace" callExtension "boot";
diag_log text ("Pace: " + ([_said, "pace_x64.dll was not loaded. Is BattlEye on?"] select (_said isEqualTo "")));
// the scripts of the mods that start the same way, which Pace's entry stands in for
{
    if (fileExists _x) then { call compile preprocessFileLineNumbers _x };
} forEach ["idi\acre\addons\sys_core\steam_boot.sqf", "z\tre\addons\sys_core\steam_boot.sqf"];
