// When the game has loaded its addons, before the main menu: if Pace is not there, says why. Each reason once
if (!hasInterface) exitWith {};
private _said = "pace" callExtension "check";
private _why = switch (_said) do {
    case "": {["pace_told", "Pace could not load, most likely because BattlEye is on. To use Pace, close the game, turn BattlEye off in the Arma 3 Launcher and start again. Servers that need BattlEye cannot be joined with Pace."]};
    case "late": {["pace_told_late", "Pace is off: another mod took its place while the game started. Please tell Pace's author which mods you use."]};
    default {[]};
};
if (_why isEqualTo []) exitWith {};
diag_log text ("Pace: " + (_why select 1));
if (profileNamespace getVariable [_why select 0, false]) exitWith {};
_why spawn {
    params ["_key", "_text"];
    disableSerialization;
    waitUntil {!isNull findDisplay 0};
    [_text, "Pace", true, false, findDisplay 0] call (uiNamespace getVariable "BIS_fnc_guiMessage");
    profileNamespace setVariable [_key, true];
    saveProfileNamespace;
};
