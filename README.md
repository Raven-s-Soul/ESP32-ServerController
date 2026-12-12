# ESP32-ServerController — Proxmox controller on a single ESP32 (Telegram + Discord)

One firmware, one ESP32-S3: same brain, two front-ends.
Licensed under PolyForm Noncommercial 1.0.0 — © 2026 Sario (Raven's Soul).

```
Telegram (getUpdates polling)  ─┐
                                ├─► shared actions: wake / status / ping / machine start-stop
Discord (gateway WebSocket)    ─┘         │
                                   WakeOn-LAN (LAN) + Proxmox API (LAN)
```

Telegram commands: `/wake`, `/status`, `/ping`, `/on <name|id>`,
`/off <name|id>`, `/listmachines`, `/home`, `/id`; admin: `/allow` `/deny` `/list` `/acl` `/notify` `/temp`.
(`/home` returns the LAN homepage link — Telegram-only, never shown on Discord.)
Discord commands: `/wake`, `/status`, `/ping` (plus `/vm` only if
`DISCORD_ALLOW_VM 1`, using the same MACHINES map).

Why an ESP32? It is the only always-on box on the LAN: WoL magic packets
must be sent from inside the network, so the microcontroller that never
sleeps is the one that wakes the server. Everything else is just reach
(Telegram/Discord) on top of that.

---

## 0. Golden rule

`include/secrets.h` **and** `include/config.h` (chat IDs, MAC, IPs, roles)
**must never go into git** (they are in `.gitignore`): only
`config.example.h` lands in the repo, so the code is shareable without any
personal data. Before the first commit: rotate the Telegram token
(BotFather → `/revoke`) and create a limited Proxmox token (section 3).

## 1. IDE / toolchain (PlatformIO)

- **VS Code**: "PlatformIO IDE" extension → open the project folder →
  Build (✓) / Upload (→) / Serial Monitor.
- **CLI**: `pio run` (build), `pio run -t upload` (flash),
  `pio device monitor` (serial log, 115200 baud).

The board is preconfigured for ESP32-S3 **N16R8** in `platformio.ini`
(16 MB flash, PSRAM qio_opi, huge_app partition).

## 2. Secrets

```
copy include\secrets.example.h include\secrets.h
```

Fill in: WiFi SSID/password, Telegram bot token, Proxmox API token,
Discord bot token and Discord Application ID. An unfilled copy refuses to
compile on purpose (`#error` guard).

## 3. Proxmox: limited user (DO THIS BEFORE ANY GIT/EXPOSURE)

Do not reuse a root-level token. On the Proxmox host shell:

```
pveum user add espbot@pve --password '<choose-a-strong-password>'
pveum role add BotPowerVM -privs "VM.Audit VM.PowerVM"
pveum aclmod / -user espbot@pve -role BotPowerVM
pveum user token add espbot@pve espctl --privsep 0
```

Put `PVEAPIToken=espbot@pve!espctl=<UUID>` into secrets.h.
To restrict which VMs the token itself can touch, scope the ACL to
pools/VMIDs instead of `/`.

## 4. Discord: one-time setup

1. https://discord.com/developers/applications → **New Application**.
2. **Bot** → Reset Token → paste into `DISCORD_BOT_TOKEN`.
   (This is the 3-segment ~70-char string — NOT the 32-char Client
   Secret.) Slash commands need no privileged intents; change nothing else.
3. **General Information** → copy the **Application ID** →
   `DISCORD_APP_ID` in secrets.h.
4. **OAuth2 → OAuth2 URL Generator**: tick `bot` + `applications.commands`;
   bot permissions: **View Channels** + **Send Messages** only. Open the
   generated URL to invite the bot to YOUR server.
5. In the Discord client: Settings → Advanced → **Developer Mode ON**.
   Right-click → Copy ID:
   - server name → `DISCORD_GUILD_ID` (config.h)
   - the one control channel (e.g. #server-control) → `DISCORD_CONTROL_CHANNEL`
   - the roles you will hand out:
     - `DISCORD_ROLE_WAKE` = who may use `/wake` (e.g. a "Server Access"
       role given to 2-3 trusted friends)
     - `DISCORD_ROLE_VM`   = who may use `/vm`
     - `DISCORD_ROLE_ADMIN`= you, bypasses everything
6. Permission logic (deliberately simple): a command works only if
   **guild = DISCORD_GUILD_ID** and **channel = DISCORD_CONTROL_CHANNEL**;
   `/wake` and `/vm` additionally require the matching role.
   `/status` and `/ping` work for anyone in that channel.

## 4b. Telegram permissions (runtime-managed, no re-flash)

The user list lives in the ESP32 **flash** (`/acl.json`, LittleFS): it
survives power cuts and reboots. On first boot it is seeded from the
`TG_USERS` table in `config.h` (which stays your fallback/safety copy).

Typical flow to enable a friend:
1. They send the bot anything (or `/id`): depending on `TG_SILENT_DENY`
   they get their chat id back, and — with the entry bell on
   (`/notify on`, see below) — you get a notification with the
   ready-made command.
2. You reply, e.g.: `/allow 1234567890 wake status`
   (tokens: `status`, `wake`, `vm`, `all`; default when omitted: wake+status).
3. `/list` to review, `/deny <id>` to remove. `<id>` may be `me`.

`ADMIN_CHAT_ID` is a fixed admin: never stored in the ACL, cannot be
denied — lockout is impossible.

config.h flags: `TG_SILENT_DENY 1` = unauthorized users never get any
reply (the bot looks dead). The admin notification about strangers is
runtime-switchable with `/notify on|off` (saved to flash): deduplicated once
per id per 24h, max 10/hour — keep it on while you expect someone, off
otherwise. `TG_NOTIFY_UNKNOWN` in config.h is only the first-boot default.
The dedup table is in RAM: after a reboot one known id may re-notify once.

On Discord permissions are NOT in flash: they are server ROLES, managed in
the Discord UI by granting/revoking roles.

## 4c. Mapped machines (VMs and LXCs) — MACHINES in config.h

The bot can only power on/off what is listed in the `MACHINES` table
(explicit whitelist):

```cpp
static const Machine MACHINES[] = {
  {100, "qemu", "serv1", true, false},  // VM 100: may only be turned on
  {115, "lxc",  "npm",   true, true },  // container 115: on + graceful off
};
```

- `kind`: `"qemu"` = VM, `"lxc"` = container — the Proxmox API uses
  different endpoints (`/qemu/` vs `/lxc/`); the bot picks automatically.
- `alias`: short name used in commands (`/on npm`, `/off npm`); the raw
  number works too (`/on 115`). Case-insensitive.
- `allowStart` / `allowStop`: two separate flags per machine.
  `/off` is a **graceful** shutdown, never a force-stop.
- Telegram users need the `vm` permission (`/allow <id> vm`).
- `/listmachines` shows the current map.
- Adding a machine = one line + rebuild (30 s).

## 4d. OTA — updating over WiFi (no cable, no buttons)

The firmware contains an update server (enabled by defining `OTA_PASSWORD`
in config.h). After ONE last USB flash (which also installs the new
dual-slot partition table `partitions_ota.csv`), every future update is:

```
pio run -t upload --upload-port <ESP32-IP>
```

— or `--upload-port serverctl.local` (mDNS). The password from config.h
gates who may push firmware. One command does build + push + password
prompt: `powershell -File scripts\ota.ps1 <ESP32-IP>` (builds, finds our
LAN IP, prompts for the password, pushes).

How it works: the new firmware is written into the *other* 4 MB slot and
the bootloader switches to it only after a full image check (truncated or
corrupt uploads are rejected and the current firmware keeps booting).
That is why the workflow matters: **build → flash the bench board → use
it for a day → only then OTA the production board**. A bad OTA is always
recoverable with one USB flash (worst case = back to buttons once).

Notes:
- The IP changes whenever DHCP re-assigns it: add a **static lease /
  DHCP reservation** for the ESP32 in your router (one-time, 1 minute).
  The boot log also prints the current IP; the Telegram boot message means
  you always know it is alive after an update.
- Switching to the dual-slot table **wipes flash storage on that first
  USB flash**: `acl.json` is gone and reseeds from `TG_USERS` in config.h.
  Run `/list` before, re-add any runtime-only friends after.
- OTA is LAN-only (no port forwarding, no cloud). Comment out
  `OTA_PASSWORD` to disable the server entirely.

## 5. Build and flash (bench board first)

1. Connect the **spare** ESP32-S3 to the PC.
2. `pio run -t upload` (if no port shows up: `pio device list`; a
   charge-only cable is the usual culprit).
3. `pio device monitor` — you want to see: `[WiFi] connected`, then
   `[ACL] seeded from config.h`, `[Discord] READY as @...` and
   `slash commands registered`.
4. Test on Discord: `/ping` → `/status` → `/wake` (with the server off).
5. Only after everything passes: flash the same build onto the production
   board.

WoL note: the magic packet is sent from the ESP32's LAN — remote users
command the ESP32, the ESP32 wakes the machine.

## 6. Important files

| file | role |
|---|---|
| `include/config.h` | MAC/IP, machine map, Telegram seed, Discord IDs/roles, feature flags |
| `include/secrets.h` | credentials (never in git) |
| `include/config.example.h` | template that IS in git |
| `include/ca_roots.h` | root CA bundle for TLS verification (regenerate only if a CA rotation breaks handshakes) |
| `src/main.cpp` | command wiring + permission gates |
| `src/actions.cpp` | wake/status/ping/machines + non-blocking boot tracker |
| `src/acl.cpp` | flash-backed Telegram ACL (`/acl.json`) |
| `src/discord_gateway.cpp` | hand-rolled Discord gateway client (WebSocket + REST) |
| `src/telegram_bot.cpp` | Telegram polling (UniversalTelegramBot) |
| `lib/` | vendored libraries, pinned versions for reproducible builds |
| `partitions_ota.csv` | 16 MB flash layout: two 4 MB app slots + storage (OTA) |
| `test/main.py` | optional PC harness that replays the Discord flow (see `test/README.md`) |

## 7. Troubleshooting

- `NOT CONFIGURED` at boot → Discord IDs/token missing in config.h or secrets.h.
- `no READY after IDENTIFY (attempt N)` ×5 → wrong bot token or the bot is
  not a member of the server; you get a Telegram alert and the ESP32
  auto-reboots after 5 minutes (Telegram keeps serving in the meantime).
- `/on ...` fails with HTTP 401/403 → Proxmox token lacks the ACL (section 3).
- TLS error on Discord/Telegram (`-0x2700`) → CA rotation: regenerate
  `ca_roots.h` (last resort: `DISCORD_REST_INSECURE` / `TG_VERIFY_TLS 0`).
- Server does not wake → check WoL in BIOS/NIC of the physical host.
- Machine responds on Telegram but `/on` says HTTP 404 → `kind` is wrong
  in MACHINES (`qemu` vs `lxc`).

## 8. Things worth knowing (summary)

**Security / permissions**
- Default-deny everywhere: users not in the ACL can run NOTHING; on
  Discord it is right-server + right-channel + right-role, nothing else.
- `ADMIN_CHAT_ID` = fixed admin, never removable: no lockout possible.
- Telegram ACL = `/acl.json` in flash: survives power cuts, written only
  when you change permissions; corrupted/missing → reseeded from
  `TG_USERS` in config.h.
- Machines: whitelist map + limited `espbot@pve` token, never root.
- `secrets.h` and `config.h` are gitignored: personal IDs and keys never
  enter the repo. Rotate legacy tokens BEFORE committing anything.

**Behavior**
- WoL must run on the ESP32 (it is the always-on LAN device).
- The boot tracker is non-blocking: after `/wake` the bot keeps answering
  and announces success (or the 180 s timeout).
- Discord replies never contain LAN IPs or internal URLs (friends can see
  the channel). The homepage link lives behind Telegram-only `/home`.
- Slow Discord commands use the defer-then-edit flow: the bot answers
  instantly with "working…", then patches that same message with the
  result (webhook `@original` endpoint). Every REST call retries once
  silently: home links intermittently drop fresh TLS sockets.
- config.h flags are compile-time: change = rebuild + upload. Exception:
  the Telegram ACL and `/notify` are runtime, saved to flash.
- Telegram messages are kept to short lines (~40 chars) because the chat
  wraps early; `/allow ...` commands sit on their own line so Telegram
  makes them tap-to-copy.
- TLS is strict by default: Discord gateway, Discord REST and Telegram
  are verified against `ca_roots.h` (Go Daddy G2 included — Telegram is a
  GoDaddy chain). Only the LAN Proxmox endpoint skips verification
  (self-signed cert).
- The vendored `UniversalTelegramBot` snapshot exposes the older
  `bot.messages[]` API regardless of its version string — `lib/` is the
  source of truth.

## 9. License

PolyForm Noncommercial 1.0.0 (see `LICENSE`) — free to use, study and
share for **noncommercial** purposes only.

© 2026 Sario (Raven's Soul)
