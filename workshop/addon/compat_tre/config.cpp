// Only read when tre_sys_core is there: see the addon's own config.cpp
class CfgPatches {
    class pace_workshop_tre {
        name = "Pace";
        author = "Venix";
        requiredVersion = 2.02;
        requiredAddons[] = {"pace_workshop", "tre_sys_core"};
        skipWhenMissingDependencies = 1;
        units[] = {};
        weapons[] = {};
    };
};
tooltipDelay = "call compile preprocessFileLineNumbers ""pace_workshop\boot.sqf""; 0;";
