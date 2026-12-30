// Changes nothing in the game. Its one script lets pace_x64.dll, beside the addons folder, set Pace up at the first start.
class CfgPatches {
    class pace_workshop {
        name = "Pace";
        author = "Venix";
        url = "https://github.com/Venix-0/pace";
        requiredVersion = 2.0;
        requiredAddons[] = {"A3_Functions_F"};
        units[] = {};
        weapons[] = {};
    };
};
class CfgFunctions {
    class pace {
        class workshop {
            file = "pace_workshop";
            class start { preStart = 1; };
        };
    };
};
