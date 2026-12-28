<img src="docs/logo/logo.svg" width="96" align="right" alt="100% TMX logo">

# 100% TMX

An overlay for TrackMania Nations Forever and United Forever, for the 100% TMX
project: a replay on every map of the TrackMania Exchange. For the map you're on
it shows

- whether it has ever been finished on TMX, and by whom,
- how many points it's worth on [100tmx.com](https://100tmx.com),
- whether somebody else is driving it right now,
- its TMX top 10.

It also shows the weekly bingo board of 100tmx.com and starts its maps, and it
can have your replays uploaded to TMX by itself.

**Looking for maps to finish?** The
[Legacy Randomizer](https://github.com/cheatoskar/legacy-randomizer) loads random
TMX maps right in the game. The two run side by side.

![The 100% TMX panel and the bingo board next to the menu, in game](images/cover.jpg)

**[Download](../../releases/latest)** · [100tmx.com](https://100tmx.com) ·
[Weekly bingo](https://100tmx.com/events/bingo)

## Quick start

1. Install the [TrackMania ModLoader](https://tomashu.dev/software/tmloader/).
2. Add the mod's update server to the ModLoader, see
   [Install with ModLoader](#install-with-modloader-recommended-auto-updates)
   (or download `100TMX.zip` from [Releases](../../releases/latest), extract it
   and run `100TMX-Installer.exe`).
3. Open the ModLoader, tick **100% TMX** and start the game.
4. Press **F9 → Connection → Connect** and approve the code on the page that
   opens.
5. Drive. The panel shows the status of every map you load.

## Installing

### Install with ModLoader (recommended, auto-updates)

The ModLoader downloads the mod itself and installs every new version on its
own. Nothing to download, nothing to run.

1. Close the ModLoader completely, including the tray icon.
2. Open `%LOCALAPPDATA%\TMLoader\config.yaml` with Notepad (paste the path into
   the Explorer address bar).
3. Add this line under `servers:`, with two spaces in front like the lines
   already there, and save:

   ```yaml
   servers:
     # ... the servers that are already there ...
     - 'https://cheatoskar.github.io/100-TMX-Bingo-Plugin/modloader/'
   ```

4. Start the ModLoader. **100% TMX** appears in its list; pick it, tick
   it in your profile and start the game.

New versions then arrive through the ModLoader's auto update (*Auto Update* in
its settings). A copy installed earlier with the installer lives in the same
folder (`products\100% TMX + Bingo\<version>`; the folder keeps the mod's old name, so
updates keep arriving); the ModLoader keeps it and adds
newer versions next to it. Old versions can be removed in the ModLoader.

### With the installer or by hand

The zip contains the installer, a `README.txt` (English and German) and the
`100% TMX + Bingo` folder. The installer does nothing but copy that folder into
the ModLoader.

If you'd rather not run the installer, copy the folder yourself into
`%LOCALAPPDATA%\TMLoader\database\TmForever\products` (paste that into the
Explorer address bar). If an older version is already there, let Windows merge
the folders.

**Updating:** with the update server above, nothing to do. Otherwise the mod
tells you when a new version is out (also under
**About**). Install it the same way, then close the ModLoader completely,
including the tray icon, and start it again. It only picks up new versions on
startup.

**Removing:** `100TMX-Installer.exe /uninstall`, or delete the folder.

Windows Defender sometimes complains about the installer because it isn't
code-signed. In that case copy the folder by hand. Each release lists SHA-256
hashes if you want to check the download
(`Get-FileHash .\100TMX.zip -Algorithm SHA256`).

<details>
<summary>What's in the folder</summary>

The ModLoader keeps a product database rather than a mods folder, with one
subfolder per version:

```
products\
  100% TMX + Bingo\
    description.yaml
    1.1.0\
      description.yaml
      100TMX.dll
```

The folder is built by [`install-modloader.ps1`](install-modloader.ps1), which
can also install straight from a DLL:

```powershell
powershell -ExecutionPolicy Bypass -File install-modloader.ps1 -Dll .\100TMX.dll -Version 1.1.0
```

Nothing else is touched: no registry, no game folder, no startup entry.
</details>

<details>
<summary>Without the ModLoader (ASI loader)</summary>

1. Get `100TMX.dll` from [Releases](../../releases/latest) and rename it to
   `100TMX.asi`. Get the 32-bit
   [Ultimate ASI Loader](https://github.com/ThirteenAG/Ultimate-ASI-Loader) as
   `binkw32.dll`.
2. In the TrackMania folder, rename the existing `binkw32.dll` to
   `binkw32Hooked.dll` and put the loader's `binkw32.dll` in its place.
3. Put `100TMX.asi` next to `TmForever.exe` and start the game.
</details>

## Connecting

There's no browser in TrackMania, so the mod shows a short code and you approve
it on the website instead. You do this once per PC. (The Horizon Client modules
100% TMX and Bingo share a connection of their own, see
[below](#original-sunrise-and-nations-eswc).)

![The Connection page, connected](images/ConnectionModalIngsame.png)

1. Press **F9**, go to **Connection** and press **Connect**.
2. Your browser opens [100tmx.com/link](https://100tmx.com/link) and the game
   shows a code like `ABCD-2345`.
3. Sign in with Discord, enter the code and confirm.

![Approving a machine on the website](images/LinkClientonSite.png)

Any TMX accounts you've linked on the website come along automatically. You can
disconnect from the mod or from the website at any time.

The token is kept in `Documents\100TMX\config.ini`, encrypted for your Windows
account, so copying the file to another PC doesn't work. On Windows 7 you need
update KB3140245 (TLS 1.2).

## Weekly bingo

Every week 100tmx.com draws a board of maps nobody has finished. Enter it once on
[100tmx.com/events/bingo](https://100tmx.com/events/bingo) (or just upload a
replay for one of its maps), then it shows up in the game by itself:

1. Click a tile and press **Play this map** to load it.
2. Finish it, upload the replay to TMX (see [below](#uploading-replays)).
3. The site finds the replay on its own. **Verify replay** makes it look at once.

Boards with your own rules, teams and friends are no longer part of this mod.
They are in the
[Trackmania Bingo Plugin](https://github.com/cheatoskar/trackmania-bingo).

## The 100% TMX panel

For the map you're on it shows whether it's still unfinished on TMX (and who
finished it if not), how many points it's worth, and whether it's on the
exclusion list. If someone finishes it while you're driving, you'll see that
too.

With **Share what I am playing** on, the website marks the map as being played,
so two people don't grind the same map by accident. Only maps that are still
unfinished on TMX are listed there: on a finished map, or one of Nadeo's own
tracks such as A01, nobody sees you.

## Original, Sunrise and Nations ESWC

There is a second version of this mod, a plugin for the
[Horizon Client](https://github.com/cheatoskar/horizon-client). It runs in all
five old games, Forever included, and does the same for a map: open or not, who
else is on it, the weekly bingo card. Its source and packages are in
[horizon/](horizon/docs.md). The double pack also has the
[Legacy Randomizer](https://github.com/cheatoskar/legacy-randomizer).

![The weekly bingo in the Horizon Client plugin](images/horizon-weekly.jpg)

1. Press **Insert** in the game and open **100% TMX**.
2. Tab **Map**, **Connect**, and enter the code on
   [100tmx.com/link](https://100tmx.com/link). The module **Bingo** is connected
   with it, in all five games.
3. Tab **Settings**: the window with the map's status, the messages (somebody
   joins you, somebody finishes the map before you) and the autosave upload.

   ![The Settings tab: map window, messages, autosave upload and the connection](images/horizon-settings.jpg)

## Uploading replays

TMX has no upload API, so the mod can't upload on its own. It hands your
autosaved replays to a program that is signed in to TMX as you, and never sees
that login. When the replay is up, "Replay uploaded" pops up over the game.

| | TM Horizon | Browser extension |
|---|---|---|
| What it is | my launcher for the old games | an add-on for your browser |
| Has to be open | the launcher | the browser |
| Works with this mod | yes | yes |
| Works with the Horizon Client module | yes, **Settings > TM Horizon** | yes, **Settings > Browser extension** |

One of the two is enough.

Switch on **F9 → Connection → Upload replays automatically**, then use one of:

**TM Horizon** ([launcher](https://github.com/cheatoskar/tm-horizon), needs a
version newer than 0.5.10 to connect without a question): switch on
**Settings → TMX upload** for your game there. That's all.

**The browser extension**
[TMX Universal Track Downloader](https://github.com/cheatoskar/TMX-Downloader):

1. Install the extension.
2. In game: **F9 → Connection → Upload replays automatically**.

   ![The upload switch on the Connection page](images/Step1.png)

3. Open TMX's upload page and press connect in the extension's box.

   ![The extension's box on TMX's upload page](images/Step2.png)

4. That's all: the extension connects by itself.

Replay autosaving has to be on in TrackMania's settings. The game only saves a
run that beats your own best on that map, which is also all TMX accepts.
Maps that aren't on TMX are skipped. If your replays aren't in
`Documents\TrackMania` or `Documents\TmForever`, set the folder on the
Connection page.

## In game

**F9** opens the menu (change it under **Settings → Keys**). If you also use TM
Vibrant Shaders, avoid F6-F9, F11 and F12; Ctrl+F9 stays theirs.

There are two panels, **100% TMX** and **Weekly bingo**. While you're driving, clicks
go through to the game. When you stop, pause or open the menu you can drag them
around and pull the bottom-right corner to change their width. **-** folds a
panel, **x** hides it (bring it back under **Settings**).

The menu has pages for the current map (including the TMX top 10), the weekly
bingo, the connection, settings, a **Status** page that's useful for bug
reports, and **About**.

**Settings → Theme** has the three looks of my other mods: Stadium, Exchange and
Classic.

Settings are saved in `Documents\100TMX\config.ini`. Delete it to reset
everything.

## Privacy

Nothing is sent until you connect. After that the mod sends the ID of the map
you're on and the weekly tiles you ask it to verify. Sharing what you play can be turned off. Replays go from your PC
through TM Horizon or the browser extension to TMX, never to 100tmx.com.

The mod only reads the game's memory and never changes the game or its files.
It can't give you credit in the 100% project either: that only comes from
replays on TMX.

## Troubleshooting

**"This TrackMania build is not recognised."** The mod only reads builds it
knows. Open an issue with the build ID from the **Status** page, the game
(Nations or United) and how you start it.

<details>
<summary>Adding offsets for your build yourself</summary>

`config.ini` takes an `[offsets]` section, which is checked before it's used:

```ini
[offsets]
name = my-build
app = 0x972EB8
get_id_name = 0x5357D0
challenge = 0x198
race = 0x454
challenge_uid = 0xDC
challenge_name = 0x108
race_player_info = 0x330
player_info_player = 0x238
player_sub = 0x1C
player_state = 0x314
player_time = 0x2B0
```
</details>

**I can't click the panels.** They ignore the mouse while you drive. Stop or
press **F9**.

**Anything else:** attach `Documents\100TMX\log.txt` to an
[issue](../../issues).

## Building

Visual Studio 2022 or newer (C++ workload) and CMake. 32-bit only, like the
game.

```bash
cmake -S . -B build -A Win32
cmake --build build --config Release
```

That gives you `100TMX.dll` and `100TMX-Installer.exe` in `build/Release`.
Dear ImGui is fetched by CMake. Pushing a `v*` tag builds a release with
[`RELEASE_NOTES.md`](RELEASE_NOTES.md) as its description.

### Releases and the ModLoader update server

A release carries `100TMX.zip` (installer and product folder), `100TMX.dll`
and `SHA256SUMS.txt`. After a tag's release the job `modloader-server` rebuilds
the update server on GitHub Pages (branch `gh-pages`): for every release from
1.1.0 on it takes `100TMX.dll`, packs it into the zip the ModLoader downloads
(the DLL alone, unpacked into `products\100% TMX + Bingo\<version>\`) and
serves it at `modloader/files/<version>/100TMX-ModLoader-server.zip`.
`modloader/index.json` lists the releases that aren't pre-releases,
`modloader/beta/index.json` all of them, each with the zip's SHA-256 and the
release notes as changelog. The zip is byte-identical for the same DLL, so a
rebuilt index keeps its hashes. Product name, description and dependencies
come from `install-modloader.ps1`; the icon is `images/icon.png`, served next
to the index. Running the workflow by hand rebuilds the server without a
release.

- **One-time setup:** *Settings → Pages → Build and deployment → Deploy from a
  branch → `gh-pages`, `/ (root)`* (the branch exists after the first tag
  build). Until then the server URL answers 404.
- Releases before 1.1.0 aren't listed (`MIN_VERSION` in
  `tools/modloader_server.py`).
- Check the format locally (no network):
  `python tools/modloader_server.py selftest` (uses `build/Release/100TMX.dll`
  if built; `--reference https://fullspeed.mooo.com/modloader/index.json`
  compares with a working server).

| File | |
|---|---|
| `dllmain.cpp` | starts the threads |
| `hook.cpp` | Direct3D 9 `EndScene`/`Reset` hook |
| `overlay.cpp` | panels and menu |
| `game.cpp` | reads map, race time, finish and speed from the game |
| `worker.cpp` | talks to the website, on its own thread |
| `bridge.cpp` | local connection for TM Horizon and the browser extension |
| `config.cpp`, `log.cpp` | ini and log |
| `http.cpp`, `json.h` | WinHTTP and a small JSON reader |

How the finish is detected is in [`docs/finish-marker.md`](docs/finish-marker.md).

I built this with help from [Claude Code](https://claude.com/claude-code). The
ideas, design and testing are mine. Found a bug? Open an
[issue](../../issues).

## Credits

- [Dear ImGui](https://github.com/ocornut/imgui) (MIT)
- [Twinkie](https://github.com/flownyy/Twinkie) (MIT, Ahmad Saleh), for where
  TmForever keeps the current map
- Buttons, colours and fonts of the themes from
  [Horizon Client](https://github.com/cheatoskar/horizon-client) (MIT), with
  Barlow (SIL Open Font License)
- [TMInterface](https://github.com/donadigo/TMInterfaceClientPython), for the
  layout of the player state

No code from Twinkie or TMInterface is included.

MIT licensed, see [LICENSE](LICENSE). If you add offsets for another TrackMania
build, a pull request is very welcome.

---

## How my projects fit together

[![How my TrackMania projects fit together: games, loaders, mods, OpenTMF and the launcher](https://raw.githubusercontent.com/cheatoskar/tm-horizon/main/docs/images/ecosystem.png)](https://github.com/cheatoskar/tm-horizon/blob/main/docs/ecosystem.md)

What runs where, and what runs together: [overview](https://github.com/cheatoskar/tm-horizon/blob/main/docs/ecosystem.md).
