# StreetsOnline — a multiplayer mod for Triad Wars (beta)

StreetsOnline turns the shipped Triad Wars beta client (build 1.6.0.0) into a
multiplayer game. One machine hosts the server; every player logs in with a
username and gets a real account with a real turf. **Each of the seven world-map
turf sites can be owned by a real player**, and every player is visible to every
other player as a raidable rival — the way the original game's asynchronous
raiding worked, except the turfs you raid belong to actual people.

It is built on the community LocalServer fix pack: the game client talks to
`https://<Environment>/<service>/api/v1/...`, and this server answers those
calls. No client files are modified beyond pointing `UserOptions.dat` at the
server.

---

## Quick start

### Hosting (the machine that runs the server)

Requirements: Windows (or Linux/macOS with Python 3.9+), the Triad Wars beta
client, and Python on PATH.

1. Copy the whole `LocalServer` folder next to `TriadWars.exe` (as the original
   fix pack does).
2. **Local only:** double-click `start.ps1`
   (`powershell -ExecutionPolicy Bypass -File start.ps1`).
   **Hosting for friends:** `powershell -ExecutionPolicy Bypass -File start.ps1 -Public`
   — it binds `0.0.0.0:443`, offers to open the firewall, and tells you which
   address to give your friends.
3. Friends on the same LAN / internet run their own copy of the client with
   their own `LocalServer` folder **not needed** — they only point their
   `UserOptions.dat` at your server:

   ```
   python useroptions.py set Environment <your-address>
   ```

   `<your-address>` is `localhost` for the host machine, a LAN IP like
   `192.168.1.20` for friends, or `your.ddns.net:8443` if you forward a
   non-standard port. The client builds `https://<Environment>/...`, so a
   `host:port` value works.
4. Start the game. The login screen accepts **any username** (there is no
   password — see *Trust model* below). That username **is** the account: same
   name, same character, same turf, across sessions.

On Linux/macOS: `TW_DATA_DIR=/path/to/data python3 server.py --host 0.0.0.0`
(port defaults to 443; use a port above 1024 or run as root otherwise).

### Playing

- **Pick your turf.** During the intro flow you choose which world site your
  turf occupies (sites 1–7). Sites are exclusive: if a site is already owned by
  another player, the server moves you to the first free site. You can move
  later with the same in-game choice (`turf/location`).
- **Raid players.** The world map shows every site. Sites owned by real players
  show *their* name, face, XP and turf — raid one and you take a share of its
  rackets' worth of dirty money plus the standard raid payout, exactly like
  raiding an AI rival. Free sites keep the generated AI rivals (Big Smile Lee
  and crew), so a server with few players still feels full.
- **Get raided.** When someone takes your turf, you lose 25% of their take out
  of your dirty money, the site goes on a server-wide raid cooldown (everyone
  sees the same countdown), and you get a private message telling you who hit
  you. You keep playing while offline — your turf stays on the map and raidable,
  like the original game's asynchronous defense.
- **Friends.** `playerdata/addfriendbyplayername` makes an instant mutual
  friendship; the friends list shows who is online.
- **Triads.** Player clans: create one (`triads/triad`), invite by account id,
  search, join from the joinable list, see members.
- **Leaderboards.** Face, raid wins and XP boards now rank every account on the
  server.
- **Notices.** The host posts server-wide announcements with
  `tools/post_notice.py "Title" "Body"` — they appear in the game's notice
  channel, live, without a restart.

---

## How it works

```
LocalServer/
  server.py     HTTPS + WebSocket endpoint, session cookies, live pushes
  handlers.py   the 112 client endpoints (unchanged single-player behaviour)
  world.py      NEW: the multiplayer layer
  state.py      per-account profile storage (one State file per username)
  accounts/     one JSON profile per account (created on first login)
  world.json    shared world: sessions, site ownership cooldowns, clans,
                messages, notices, id counters
```

- **Accounts.** A login (`login/api/v1/acceptcredentials`, body
  `{"username": "..."}`) mints a session token bound to a username. The token
  comes back as the client's `connect.sid` cookie and is presented on every
  later request; the server then serves *that account's* profile file for the
  request. Requests without a session (the original single-player flow and the
  offline test suite) keep working against the plain local State exactly as
  before.
- **World map.** On every logged-in request the server rebuilds the requester's
  opponent list: each of the seven sites is either the real account that owns
  it (served live — name, face, XP, currency, turfs, favours) or a generated AI
  rival. Raid results are settled on the attacker's profile by the original
  raid code; `world.py` adds the defender's loss, the global site cooldown and
  the notification.
- **Presence.** Clients heartbeat; an account seen in the last two minutes is
  online (shown in the friends list). Logged-in websocket connections receive
  live frames (private messages, and the plumbing for raid/friend events).
- **Ids.** Real accounts get PlayerDataIDs from 300001 up (the built-in player
  is 1001, AI rivals 2001+), so ids never collide.

### Trust model

The original server authenticated through Facebook; this one authenticates by
username only, because that is all the 2015 client sends. Anyone who knows (or
guesses) a username can log in as that player. This matches the original
LocalServer's "any username works" behaviour and is fine for a friend group —
do not put an untrusted public server on the open internet without a reverse
proxy that adds real authentication.

### Data directory

All mutable state lives in one directory: `TW_DATA_DIR` (environment variable)
or the `LocalServer` folder itself. Back it up to back up the whole world.
Deleting `accounts/<name>.json` resets that player; editing `world.json` while
the server runs is picked up automatically (that is how `post_notice.py` works)
— but a concurrent server write can overwrite manual edits, last writer wins.

---

## Testing

From `LocalServer/tools`:

```
python test_multiplayer.py    # boots a real server, drives 3 clients end-to-end
python test_raids.py          # the original single-player raid tests (must still pass)
python smoke_test.py          # read-only checks against a running server
```

`test_multiplayer.py` covers: logins and id allocation, exclusive turf sites,
mutual world maps, a raid between two players (payout, defender loss, global
cooldown), the defender's notification, mutual friends, live profiles,
leaderboards, private messages, triad create/join/invite/accept, and session
isolation for anonymous clients.

---

## Known limits (by design, for v1)

- **No in-world presence.** Players are *visible and raidable* on the world
  map, in friends lists, profiles, leaderboards and messages — but you will not
  see other players' characters walking around the open world. The client's
  real-time netcode (`netcodeSL`/bombd) was never shipped by UFG and the
  dedicated-server protocol was never published; the async raid model above is
  exactly how the shipped game worked, and it is what this mod extends.
- Police/heat/pedestrian behaviour remains client-side, as in single player.
- Username-only identity (see trust model).
- One server = one world. Running several instances means several data
  directories and several client `Environment` values.

## Lineage

Built on the community **Triad Wars LocalServer fix pack** (see
`LocalServer/README.md` for the endpoint-by-endpoint documentation of the
single-player server) and the reverse-engineering notes in the Triad Wars
revival workspace (`research/MODDING_AND_MULTIPLAYER_RESEARCH.md`).