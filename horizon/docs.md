# 100% TMX

Plugin id `tmx100`, version 0.1.0. ESWC, Sunrise, Original, TMNF and TMUF, online-ok, live toggle. For the project of [100tmx.com](https://100tmx.com): every map on the exchanges finished once. The standalone mod for TMNF and TMUF is [100-TMX-Bingo-Plugin](https://github.com/cheatoskar/100-TMX-Bingo-Plugin).

## Map

- Needs an account on 100tmx.com. **Connect** shows a code for `100tmx.com/link`. The key is the one the Bingo plugin uses, so connecting once is enough for both and for all games; **Disconnect** also disconnects Bingo.
- When a map is loaded in solo the plugin asks the site for it (`POST /api/game/now-playing`, by the map's uid) and again once a minute. The page and the widget show one of: open and its points, finished by whom and when, excluded, not in the list, not on TMX.
- "Also here" names the others who drive the map right now. The site only knows players who share, in this plugin or in the standalone mod. A toast says when somebody comes, and when the map is finished by somebody while you drive it.
- **Share** (off at first) lets others see that you drive the map. Without it the request says `track: false` and the site notes nothing. In the menu, on another map or with Share switched off the mark is taken back at once; the site forgets it after four minutes anyway. The site lists unfinished maps only: on a finished one, or one that is not on TMX (Nadeo's A01), nobody sees you, and the page says so.
- After a finish on an open map the widget says so, and **Upload** opens the map's upload page on TMX. The plugin uploads nothing itself; the TM Horizon launcher can do that with autosaves.
- **Autosave upload** (tab Settings, also below the map): the project counts replays on TMX, and there are two ways to get the autosaves there. One is enough.
  - *TM Horizon*: the page says whether the launcher uploads the autosaves of this game. If not, **Activate** switches it on after a question, for this game only and only for replays from then on. Off again: the [TMX Upload](https://github.com/cheatoskar/horizon-client/blob/main/docs/plugins/tmx-upload.md) plugin in the game, or TM Horizon. Needs a TM Horizon with `/v1/upload/enable` ([client-bridge.md](https://github.com/cheatoskar/horizon-client/blob/main/docs/client-bridge.md)); with an older one the page only says "Connected".
  - *Browser extension* ([TMX Universal Track Downloader](https://github.com/cheatoskar/TMX-Downloader)): **Activate** switches the TMX Upload module on, which the extension talks to. It connects by itself; the page says when it waits and when it is connected.

## Settings

- **Map window**: the widget with the map's status while you drive. **Other drivers** adds the names of those on the same map.
- **Somebody joins** and **Map finished**: the two messages, each with its own switch.
- Autosave upload, Share and the connection.

## Weekly bingo

The current weekly board of 100tmx.com, if you are on it. Pick a tile, then **Play** starts the map as in the [TMX Browser](https://github.com/cheatoskar/horizon-client/blob/main/docs/plugins/tmx-browser.md), **Check** lets the site look for your replay on TMX, **Upload** opens the map's upload page. A tile of another game says where it plays. The weekly board counts TMX replays only, so the plugin never sends a time. Boards with friends are in the Bingo plugin.

## Rules

- Solo only: on a server nothing is asked and nothing is sent.
- The plugin sends the map's uid, the game's exchange, "driving" or "menu", and whether you share.

## Tests

`plugins\tmx100\tests`: the logic (`tmx100_test`) and the DLL in the fake host with a fake 100tmx.com in all five games (`tmx100_fakehost`). Not tried in the real games yet.
