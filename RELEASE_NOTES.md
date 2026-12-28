## 100% TMX 1.2.0

The 100% TMX project status right inside **TrackMania Nations & United Forever**.

![The 100% TMX panel next to the menu, in game](https://raw.githubusercontent.com/cheatoskar/100-TMX-Bingo-Plugin/{{TAG}}/images/cover.jpg)

---

### What's new

**The mod is now about the 100% TMX project only**, and is called **100% TMX** in the ModLoader. Your settings, your ticked profiles and the updates stay as they are.

- The weekly bingo board of 100tmx.com is still here, shows up by itself and starts its maps.
- Private bingo boards moved out, into a bingo mod of their own.
- **Three themes**, as in my other mods: Stadium (new default), Exchange and Classic, the look you know. Pick one under **Settings**.
- **"Replay uploaded" pops up over the game**, also with the panels hidden.
- **TM Horizon can upload your replays** without the browser extension, and connects without a question. So does the browser extension now. Switch on **Connection → Upload replays automatically**.
- Map status, marks, the TMX top 10 and the replay upload work as before.

---

### Install

**With the ModLoader, updates itself:** close the ModLoader (also the tray icon), open `%LOCALAPPDATA%\TMLoader\config.yaml` with Notepad and add this line under `servers:`:

```yaml
  - 'https://cheatoskar.github.io/100-TMX-Bingo-Plugin/modloader/'
```

Then tick *100% TMX* in your profile. New versions arrive on their own from then on.

**With the installer:** download `100TMX.zip`, extract it and run `100TMX-Installer.exe` (or copy the folder by hand, see `README.txt`).

**Coming from 1.0.0:** install as usual, then close the ModLoader completely (including the tray icon) and start it again. 1.0.0 can't tell you about updates, 1.1.0 and later can.

In the game `F9` opens the menu, and *Connection* → *Connect* links it to your 100tmx.com account. Step by step: [README](https://github.com/cheatoskar/100-TMX-Bingo-Plugin#readme).
