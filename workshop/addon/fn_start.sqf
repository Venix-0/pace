// Once, when the game has loaded its addons, before the main menu. pace_x64.dll (source\workshop\pace_start.c) does the rest.
if (!hasInterface) exitWith {};
private _said = "pace" callExtension "start";
diag_log text ("Pace: " + ([_said, "pace_x64.dll was not loaded. Is BattlEye on?"] select (_said isEqualTo "")));
// BattlEye keeps the DLL out, so only this script can say why nothing happens. Said once
if (_said isEqualTo "" && {!(profileNamespace getVariable ["pace_told", false])}) then {
    [] spawn {
        disableSerialization;
        waitUntil {!isNull findDisplay 0};
        ["Pace could not load, most likely because BattlEye is on. To use Pace, close the game, turn BattlEye off in the Arma 3 Launcher and start again. Servers that need BattlEye cannot be joined with Pace.", "Pace", true, false, findDisplay 0] call (uiNamespace getVariable "BIS_fnc_guiMessage");
        profileNamespace setVariable ["pace_told", true];
        saveProfileNamespace;
    };
};
