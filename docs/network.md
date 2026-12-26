# Multiplayer

Up to 17 players fly in the world of one of them, or of a dedicated server. This page is about how the computers talk to
each other. The protocol is our own, it has nothing to do with the one of YSFLIGHT, and neither program can join the other.

## Play
```sh
open-ysf --host                                # others on this computer can join
open-ysf --host --bind 0.0.0.0 --name Anna     # everybody who can reach this computer can join
open-ysf --join 192.168.0.5 --name Bob         # port 7915 if there is no :port
open-ysf --dedicated --bind 0.0.0.0 --scenery SMALL_MAP    # no window, no player, until Ctrl+C
```
- `-server <name> [<scenery>]`, `-client <name> <host>` and `-netport <port>` are the options of the manual for the same.
- Nothing listens and nothing is sent unless somebody asks for it by one of these, by a menu or by the `net` command of
  `--control`. The game never contacts a server that the user didn't name.
- Without `--bind` a server listens on 127.0.0.1, where only programs of the same computer can reach it.
- The traffic isn't encrypted and there are no passwords. Play with people you know. A server on the internet needs UDP port 7915
  forwarded to it.
- F12 (`INFLTMESSAGE`) begins a line to the others, Enter sends it, Escape doesn't, and the up arrow brings the last one back.
- Who joins begins at the start position that he chose (`NetOptions::start`), or one after the other at those of the scenery. His team is
  the one that he chose, else `DEFIFFCLNT`, but in a mission or a game mode all are in the team of the host.
- Everybody needs the same scenery files. Who doesn't have an aircraft that another one flies sees a different one.
- Defaults come from `config/network.cfg`: `PORTNUMBER`, `DEFAULTUSR`, `DEFAULTHST` (what a menu offers), `DISABLCHAT`,
  `MLTCONNLMT` (players from the same address), `SHWUSRNAME` (distance to see names), `DEFIFFSRVR`, `DEFIFFCLNT`, `WELCOMEMSG` with
  the lines of `netwelcomemsg.txt`. The other keys do nothing yet.

### In a browser
```sh
python3 tools/web_serve.py --game build/bin/Debug/open-ysf --scenery HAWAII     # what is behind the game are options of the dedicated server
```
All who open the page can then join the same flight by "Network play". A page can't host, and can't join any other server.
- Browsers have no UDP. `page.js` opens a WebSocket to `/play` of the server that the page is from, each message is one packet. For each of them
  `web_serve.py` has a UDP socket to the dedicated server, which listens on 127.0.0.1 only. So the game itself doesn't know that a player is in a browser.
- It begins with the first visitor and ends a minute after the last one. A new build of the game counts from its next start on, and has to have the
  `NET_VERSION` of the page.
- A WebSocket waits for what got lost. So both ends throw away what can't leave now, or a slow connection would show others where they were
  long ago. What is important is sent again by the game anyway.
- `web_serve.py` lets 16 visitors in at once, and only from its own page (`Origin`). It hangs up on anything but whole messages of up to 1200 bytes, after
  30 s of silence, and ignores more than 300 packets a second.
- For the server all of them have the same address, so `MLTCONNLMT` has to be 0 there, as it is in the original file, and there is no way to
  send away one of them for good.
- A page that nobody looks at stands still. After 20 s it's out of the game.

## Who decides what
| What | Who |
|------|-----|
| Where an aircraft is and what it does | The computer of who flies it |
| That an aircraft crashed or broke by too many g | Same |
| What it fires, how much it has left | Same, but the server refuses what its guns can't do |
| Where missiles, rounds and bombs go, what they hit, all damage by weapons | The server |
| Aircraft of the computer, traffic, ground objects and their guns | The server |
| Scenery, realistic flight or not, weather, wind, rules (collisions, landing anywhere, overstress...) | The server |
| Chat, players, kills | The server |

The manual of YSFLIGHT says that a hit counts if either computer sees it. Here only the server counts, because two computers that
both decide need a way to agree. The price is that a shot has to hit where the server sees the target. It sees it where it is
now, not where it was, see *Clock and guesses*.

Players can cheat with the movement of their own aircraft. This is a game for fun among friends.

## Transport
UDP, IPv4. A packet has at most 1200 bytes, so no usual network splits it. All numbers are little endian. A `text` is its length in
one byte and printable ASCII. A `vec3` is 3 floats of 32 bits.

Every packet begins with the 4 bytes `OYSF` and its kind:

| Kind | From | Content |
|------|------|---------|
| 1 `HELLO` | client | u16 version, u64 salt, zeros up to 256 bytes |
| 2 `CHALLENGE` | server | u64 salt, u64 cookie |
| 3 `JOIN` | client | u64 salt, u64 cookie, text name |
| 4 `DENY` | server | u64 salt, text reason |
| 5 `DATA` | both | see below |
| 6 `BYE` | both | u64 session, text reason |

### Join
```
client                              server
HELLO     version, salt      ->
                             <-     CHALLENGE  salt, cookie      or DENY if the version isn't the same
JOIN      salt, cookie, name ->
                             <-     DATA       WELCOME, ENVIRONMENT, AIRCRAFT...      or DENY: locked, full...
```
- The client chooses the salt at random and repeats its packet each 0.5 s, for 10 s.
- The cookie is a hash (SipHash) of a secret of the server, the address of the client, the salt, and the time in units of 30 s. So the
  server remembers nothing about somebody who only says hello, and nobody can join with the address of another one, because he
  doesn't get the cookie. It is the session number of all packets after that.
- No answer to a stranger is longer than what he sent, so servers are of no use to flood others.
- `NET_VERSION` changes with everything on this page. Both sides must have the same.

### DATA
`u64 session, u32 number, f64 now, f64 echo, f64 sim_time, u32 confirmed, u32 first, u8 count`, and then messages:
`u8 kind, u16 size, content`.

- `number` grows. A packet that is overtaken by a newer one is ignored.
- `echo` is the `now` of the other side, plus the time since then. The difference to its clock is the round trip.
- The first `count` messages are reliable: they arrive once and in order. `first` is the number of the first one. **Every packet has
  all of them that the other side didn't confirm yet**, as many as fit, and `confirmed` is the last one that arrived here. So a lost packet
  costs no waiting time. There are few such messages, so it's cheap.
- The rest is sent once: states, rounds of guns, the list of players. The next one makes up for a lost one.
- Both sides send at least 20 packets a second, and at once when something happens.
- Who hears nothing for 20 s, or has 4096 messages without a confirmation, gives the other one up.
- `BYE` is sent three times, because nobody confirms it.

## Messages
R is for reliable. Ids of aircraft and shots are the ones of the server (`Aircraft::id`, `Projectile::id`). Those of a client are
called token, and tell it what of its own things a message is about. Ground objects are numbered as they are in the files of the
scenery (`GroundObj::scenery_index`), and those that came by other means from `GROUND_OBJ_NEW` on. `src/net_codec.cpp` has the exact order of all fields.

| Message | From | R | What |
|---------|------|---|------|
| `FLY` | client | x | This is my aircraft from now on: name, token, state. After each start and respawn |
| `STOP_FLYING` | client | x | I have none |
| `SELF_DAMAGE` | client | x | I crashed: points, cause |
| `STATE` | both | | Time, place, speed, acceleration, turning, attitude, controls, team, broken parts, selected weapon, where up to 8 turrets aim. 20 times a second |
| `SHOT` | both | x | Something was fired: kind, time, place, speed, target. Without R if it's a round of a gun |
| `LOADOUT` | both | x | What hangs under an aircraft, for the eyes and the radar. Once a second if it changed |
| `CHAT` | both | x | Name and text. The server fills in the name |
| `WELCOME` | server | x | Your number, time, scenery and a hash of its ground objects, if the flight is realistic, and your team if a mission or a game mode runs. Forget everything else. Again when the scenery changes |
| `ENVIRONMENT` | server | x | Weather and rules, whenever they change |
| `AIRCRAFT` | server | x | There is a new one: id, player, token, name, damage, state |
| `AIRCRAFT_GONE` | server | x | |
| `SHOT_END` | server | x | It exploded: place, and what it hit |
| `DAMAGE` | server | x | All points that something took so far, if it's destroyed, by whom |
| `PLAYERS` | server | | Name, team, ping, kills and deaths of all, once a second |
| `GROUND_POSE` | server | | Where a ship or vehicle is on its way, twice a second |
| `GROUND_OBJ` | server | x | There is one that the scenery doesn't have, of a mission or a game mode: number, name, tag, team, place |
| `GROUND_OBJ_GONE` | server | x | Its number. Also what a mission took away from the scenery |
| `CLEARINGS` | both | x | Where trees and houses had to go for something that parks, stands or flies there: a line and how far from it. The server tells everybody, new players get all |

## Clock and guesses
States and shots have the time of the server (`World::sim.time`). A client knows it from `sim_time` and half of the round trip, and
corrects its guess slowly (`Network::client.clock_offset`).

A state is old when it arrives. `net_state_at()` calculates where the aircraft is now: it goes on with its speed, and for half a second
with its turn and acceleration too. After 3 s without a new one it stops. When the next state says something else, the
difference (`NetPuppet::position_error`) isn't corrected at once but fades within about 0.3 s, so aircraft don't jump. More than 100 m
is a jump, for example a new start.

A shot starts where it was fired and is moved ahead by its age, up to 0.5 s. If something was on that part of its way, the server
lets it hit that.

## Hostile packets
Everything that arrives may come from an attacker.
- `NetStream` reads and writes with the same code. It never reads behind the end of a packet, and refuses numbers that aren't finite or out
  of range, unknown enums, quaternions without a direction, and lists that are too long. After 20 such messages the other side is given up.
- Text loses everything but printable ASCII. What the user types loses only the accents of its letters, before it's sent. Names have at most 16 letters, and nobody gets the name of another one.
- Names of aircraft and sceneries are only looked up in the lists of the files that are installed. They are never part of a path.
- Only packets from the right address and with the right session count.
- There is a budget for everything that a player can send: packets, lines of chat, aircraft, shots, crashes. His guns can't fire faster than the
  ones of his aircraft. A shot has to begin near his aircraft, and what a missile can do is what the server knows about it.
- All lists have a limit: 17 players, 512 aircraft of others, 5000 ground objects, 4096 projectiles, 4096 messages that wait.
- Sockets never block. The name of a server is looked up by another thread.

## In the code
| File | What |
|------|------|
| `src/net_codec.{h,cpp}` | Messages as bytes |
| `src/net_socket.{h,cpp}` | Sockets, names of computers, and a bad network for tests. In a browser `net_*()` of `src/web/page.js` |
| `src/net_channel.{h,cpp}` | Reliable messages over packets that get lost |
| `src/network.{h,cpp}` | The interface for all others, options, chat, names on the picture |
| `src/net_server.cpp`, `src/net_client.cpp` | Both sides |
| `src/net_world.cpp` | Between messages and the world |
| `src/net_launch.{h,cpp}` | Command line and dedicated server |
| `tools/web_serve.py` | Between the WebSockets of pages and the dedicated server |

`sys::network_receive` runs at the start of each simulation step, so what others say happens in that step like anything else.
`sys::network_update` runs after each `sim_advance`, and tells the others what is new in the world, whoever changed it.
No other code sends something. `net_may_damage()` keeps computers from deciding what isn't theirs, and `Aircraft::is_remote` keeps
physics, pilots and gunners away from aircraft that somebody else flies.

To try a bad network: `set network.loss 0.1`, `network.latency 0.1` and `network.jitter 0.05` of the control protocol. They are about what this side
sends.

## What isn't there
- IPv6, encryption, passwords, a list of servers.
- Goals, score, medals and gates of a mission or a game mode are only at the server. Everybody reads its messages and how it ended.
- Ground objects without a path of the scenery, like the ones of a mission, move in steps of a metre at the clients.
- A client can't give orders to aircraft of the server by the radio menu.
- What a client drops as a tank doesn't hurt.
- Turrets on the ground aim by themselves in every world. Where the driver of a vehicle aims is only seen by him.
- `SVRRESETTM`, `SENDBLKOUT`, `GROUNDFIRE`, `USEMISSILE` and other rules of `network.cfg`.
