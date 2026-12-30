PACE - upscaling and frame generation for Arma 3

START
1. Tick Pace in the Arma 3 Launcher, turn BattlEye off and press Play.
2. The first time, Pace asks to add one small file, dinput8.dll, to Arma's folder. Say Yes: the game restarts once.
   On a Radeon it also offers NoExcuse-FG (3x to 6x frame generation), downloaded from its author. Choose 3x or more on F11 to use it.
3. Press F11 in the game for the menu.

TURN OFF   Untick Pace. The small file then only hands DirectInput on to Windows.
           To play with BattlEye ON, also delete dinput8.dll from Arma's folder: BattlEye blocks files it does not know, and the
           game may not start. Your settings stay, and Pace asks again the next time it is ticked.
UPDATE     Steam does it.
REMOVE     Run Uninstall.bat, then unsubscribe. If you only unsubscribe, dinput8.dll and the folder "Pace" (about 200 MB, with your
           settings) stay in Arma's folder. Delete them by hand, dinput8.dll at least before you play with BattlEye on.

BATTLEYE   Must be off. Pace does nothing to get around it, so servers that need it cannot be joined.
SERVERS    Pace is only for your own PC. Servers that check mod signatures refuse mods they do not know: untick Pace for those.

NOEXCUSE   NoExcuse.bat gets NoExcuse-FG later, or its newest version. RX 6000 and 7000 cards also need the setup_shaders.bat in its
           zip, run once: https://github.com/versodv/NoExcuse-FG/releases

WHAT IS IN HERE
pace_x64.dll           asks at the first start, and as dinput8.dll in Arma's folder starts Pace when it is ticked
pace_game.dll          Pace, in the game
Pace\pace_helper.exe   Pace's second program, runs while the game does
Pace\amd_*.dll         AMD FSR, unchanged and signed by AMD
Pace\libx*.dll         Intel XeSS, unchanged and signed by Intel
source                 all of Pace's source code (MIT licence)
Check.bat              builds Pace's three files from "source" on your PC and says if they are the same as the ones here.
                       It downloads a compiler (191 MB), needs 1.5 GB for that time and installs nothing.

At the start Pace copies its programs from here into the folder "Pace" in Arma's folder, where its settings are too. Pace itself has
no networking; only the scripts Check.bat and NoExcuse.bat, and the first start if you say yes to NoExcuse-FG, download something.

Source, help: https://github.com/Venix-0/pace
Not made or endorsed by Bohemia Interactive, AMD or Intel.
