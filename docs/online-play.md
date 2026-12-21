# Online play

Earthworm Jim HD's multiplayer is co-op for up to four players. The port plays it through the game's own **Xbox LIVE** menu, over **Steam** or a **direct connection**. One player hosts; the others join.

For co-op on one PC you need none of this: connect up to four controllers and use the game's Local Lobby.

## What everyone needs

- **Version 2.1.0 or newer** of this port, on Windows, Linux or Steam Deck. Everyone in a match should be on the same version.
- **Their own copy of the game**, set up in the launcher as usual.
- The same choice in the launcher's **Settings > Online > Online play**: everyone on **Steam**, or everyone on **Direct connection**.
- Optional: **Your name** in **Settings > Online** is the name the others see in the lobby. Left empty, it's your Steam name on Steam, or Player.

The two ways don't mix: a Steam player can't join a direct connection host, or the other way round.

## Steam

Steam's friends list and invites connect you. Nothing needs to be forwarded or opened on your router.

### What you need

- **Steam installed, running and signed in** on each PC, before the game starts.
- **Be friends on Steam** with the people you play with. Matches are for friends only: Quick Match and Custom Match list only your friends' matches.
- **Add the game to Steam and start it from Steam.** Use **Add to Steam** on the launcher's Home screen (if Steam is open, it closes Steam for a moment to add the game). Then start Earthworm Jim HD from your Steam library. Steam's in-game overlay, which shows the invite window, only appears in games that Steam starts. On Steam Deck and Linux it doesn't work any other way.
- **Steam's in-game overlay turned on**: in Steam, **Settings > In Game > Enable the Steam Overlay while in-game**.

### Why Steam shows "Spacewar"

The port isn't a game sold on Steam, so it has no Steam page of its own. It uses **Spacewar**, Valve's free test app that any game can use for Steam's matchmaking and invites. While you play online, your friends see you playing Spacewar. That's expected: you don't need to install or buy anything for it.

### Hosting

1. In the launcher, set **Settings > Online > Online play** to **Steam**, then play.
2. In the game's main menu, pick **Xbox LIVE**, then **Create Match**.
3. In the lobby, pick **Invite Friends** (<kbd>Y</kbd> on a controller). Steam's invite window opens: pick the friends to invite.
4. When everyone is ready, start the match as usual.

### Joining

1. Set **Online play** to **Steam** and **start the game first**. Accepting an invite while the game isn't running makes Steam try to start Spacewar itself, which isn't this game.
2. Then either:
   - accept the invite in Steam's chat or overlay (<kbd>Shift</kbd>+<kbd>Tab</kbd>), or pick **Join Game** on your friend in the Steam friends list; or
   - in the game, pick **Xbox LIVE**, then **Quick Match** or **Custom Match**, to find your friends' matches.

## Direct connection

The host's PC is the meeting point. Everyone else connects to its address over **UDP**, on port **27015** unless you change it. The players who join send everything through the host, so only the host needs any setup.

### Playing on the same network (LAN)

Nobody needs an address or port forwarding.

1. Everyone sets **Online play** to **Direct connection** and leaves **Host address** empty.
2. The host picks **Xbox LIVE > Create Match**.
3. The others pick **Xbox LIVE > Quick Match** (or **Custom Match**). The search finds the host on the local network.

The host's firewall must still let the game in (see "What the host needs" below).

### Playing over the internet

1. The host sets **Online play** to **Direct connection**, leaves **Host address** empty, and picks **Xbox LIVE > Create Match**.
2. The host tells the others their **public IP address**: the one a "what is my IP" website shows them.
3. The players joining set **Online play** to **Direct connection** and type that address in **Host address**. Examples:
   - `203.0.113.25`
   - `203.0.113.25:27016` if the host changed the **Port**
   - a host name, if the host has one that points at their connection
4. They pick **Xbox LIVE > Quick Match** (or **Custom Match**).

### What the host needs

You set these up yourself, on your own router and PC. We can't help with router or firewall settings: every router is different, so look at your router's manual or your internet provider's help pages.

- **Port forwarding on the router**: forward **UDP** port **27015** to the host PC's local IP address (often something like `192.168.x.x`). If you change **Port** in **Settings > Online**, forward that number instead. TCP isn't used. It's simplest to give the host PC a fixed local address (a "DHCP reservation" on most routers), so the forwarding keeps pointing at the right PC.
- **The firewall on the host PC** must allow incoming UDP on that port for the game:
  - **Windows**: the first time you host, Windows may ask whether to allow `earthworm_jim_hd_game.exe` on networks. Allow it. If you said no, or no question appeared, allow the program in **Windows Security > Firewall & network protection > Allow an app through firewall**, or add an inbound rule for UDP port 27015. The program is `games\earthworm_jim_hd\earthworm_jim_hd_game.exe` in your Earthworm Jim HD folder.
  - **Linux**: if a firewall is running, open the UDP port in it. For example, Fedora and Bazzite use firewalld and Ubuntu has ufw. SteamOS on the Steam Deck has no firewall running by default.
- **A public IPv4 address that reaches your router.** Some internet providers share one address between many customers ("CGNAT"). Port forwarding can't work then: the address in your router's settings is different from the one websites show you. Your provider may give you your own address if you ask. Otherwise, use Steam instead, or a virtual network tool that puts your PCs on one shared network. With such a tool, type the host's address on that network in **Host address**.

The players who join don't usually need to forward anything or change their firewall.

### Good to know

- The direct connection uses IPv4 addresses only.
- **Port** can be anything from 1024 to 65535. The host listens on it, and the players joining use it unless they write `:port` after the address.
- If something else on the host PC already uses the port, hosting fails. Pick another **Port** (and forward that one).
- A player who isn't heard from for about 10 seconds is taken out of the match.

## If you can't connect

- Check that everyone has the same version and the same **Online play** choice.
- **Steam:** make sure Steam was running before the game started, and that you're friends. If the invite window doesn't appear, check the overlay setting and that you started the game from Steam.
- **Direct connection:** try on the same network first. If that works but the internet doesn't, the problem is the port forwarding, the firewall or CGNAT on the host's side.
- The game's log, in `games\earthworm_jim_hd\logs` inside the port's folder, has lines starting with `EWJ online:`. Include them when you report a problem in an [issue](https://github.com/TekRantGaming/earthworm-jim-hd-recompiled/issues) or on the [Discord](https://discord.gg/8eakYSvBZS).
