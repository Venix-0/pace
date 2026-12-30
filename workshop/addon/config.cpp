// Changes nothing in the game. Its script has pace_x64.dll, beside the addons folder, start Pace.
class CfgPatches {
    class pace_workshop {
        name = "Pace";
        author = "Venix";
        url = "https://github.com/Venix-0/pace";
        requiredVersion = 2.02;
        requiredAddons[] = {"A3_Functions_F"};
        units[] = {};
        weapons[] = {};
    };
};
// Arma works this number out while it starts, before it opens its window: the earliest a mod's script can run, and early enough for
// Pace. ACRE2 found this and uses it too. There is only one of it and the last addon wins, so boot.sqf also runs ACRE2's and TRE's
// script, and compat_acre and compat_tre make Pace's the last one. The number itself stays 0.
tooltipDelay = "call compile preprocessFileLineNumbers ""pace_workshop\boot.sqf""; 0;";
class CfgFunctions {
    class pace {
        class workshop {
            class check { file = "pace_workshop\check.sqf"; preStart = 1; };
        };
    };
};
