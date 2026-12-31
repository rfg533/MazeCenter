<div align="center">

![Maze Center](cover.jpg)

# 🌴 Maze Center

**Installs, updates and repairs the Maze mods for GTA VI**

![Version](https://img.shields.io/badge/version-1.2.5-ff4fb4)
![Windows](https://img.shields.io/badge/Windows-10_and_11-12bdbb)
![Licence](https://img.shields.io/badge/licence-MIT-ffb84d)

[📥 Download](../../releases/latest) · [🚀 How to use it](#-how-to-use-it) · [🔒 What it does on your PC](#-what-it-does-on-your-pc) · [🐞 Report a bug](../../issues)

</div>

---

No more guessing which file goes into which folder. Maze Center finds your launcher, picks the right folders and installs the mods you choose:

| Mod | What it adds |
|---|---|
| [Maze Speedworks](https://github.com/rfg533/MazeSpeedworks) | Engines, handling and armour in the workshop |
| [Maze Engines](https://github.com/rfg533/MazeEngines) | A model for every swapped engine. Needs Maze Speedworks, which comes along by itself |
| [Maze Wheels](https://github.com/rfg533/MazeWheels) | 43 new rims |
| [Maze Exhausts](https://github.com/rfg533/MazeExhausts) | 22 new exhausts |
| [Maze Dyno](https://github.com/rfg533/MazeDyno) | A dyno on your in-game phone |

![Downloading mods](images/downloading.jpg)

![Speaks your language](images/speaks-your-language.jpg)

## 🚀 How to use it

1. Download **MazeCenter.exe** from the [latest release](../../releases/latest). There is nothing to install.
2. Close the game and start Maze Center.
3. Tick the mods you want and press **Install**.

You need game build **1.0.2.1** and a launcher. The mods run on **ViceHook** or **VISE**, and Maze Engines, Wheels and Exhausts need VISE. If your launcher has neither, press **Install ViceHook or VISE** at the top first.

**Windows shows a blue warning?** The program isn't signed and is new, so SmartScreen doesn't know it yet. If you downloaded it from this page, choose **More info**, then **Run anyway**. You can also read the source here and build it yourself.

## 🧰 What else it can do

- **Update:** shows which mods have a new version and updates them together.
- **ViceHook and VISE:** installs or updates them in the versions the Maze mods were tested with. Your other mods, your menu and your settings stay.
- **Repair:** checks every file of a mod and downloads only the missing or damaged ones.
- **Wrong folder:** moves a mod that is in `mods` instead of `plugins`, or the other way round.
- **Six languages:** English, German, French, Spanish, Portuguese and Polish. A button changes the language.
- **Undo:** takes back the last change. The files from before come back.
- **Remove:** takes a mod out and keeps its settings.
- **Pack logs:** puts the logs into one ZIP on your desktop for a bug report. Your Windows user name is taken out of the paths.

If a download is cut off, it goes on from where it stopped.

## 🔒 What it does on your PC

- It downloads the mods from this GitHub account, and checks every file with SHA-256.
- Only when you ask for them, it downloads [ViceHook](https://github.com/0x000NULL/vicehook) by 0x000NULL and [VISE](https://github.com/letilav0/VISE) by letilav0 from their own GitHub pages and checks them the same way. VISE is set up by its own installer. Neither is made by me.
- It changes only files of the Maze mods, ViceHook and VISE in your launcher's folder. It never touches other mods, the game or your saves.
- It doesn't work while the game is running.
- It keeps its settings, the last backup and unfinished downloads in `%LOCALAPPDATA%\MazeCenter`. To remove Maze Center, delete that folder and the `.exe`.
- It needs no administrator rights and sends nothing about you or your game.

## 🧪 Tested with

VODKA 0.9.2 with ViceHook 0.38.1 and VISE 1.2.2. Playing on another launcher? Give it a try and tell me how it went!

If your launcher isn't found, press **Change folder** and choose the folder that contains `mods` and `plugins`.

## 🔨 Build it yourself

Open the *x64 Native Tools Command Prompt* of Visual Studio and run `build.cmd`. The program uses only what is in Windows, no other libraries.

## ❤️ Credits

By **maze179**, [MIT licence](LICENSE). Code and images made with AI (Claude). The mods run thanks to [ViceHook](https://github.com/0x000NULL/vicehook) by Ethan Aldrich and [VISE](https://github.com/letilav0/VISE) by letilav0.
