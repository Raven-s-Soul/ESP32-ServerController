Copyright © 2026 Sario (Raven's Soul) — PolyForm Noncommercial 1.0.0 (vedi LICENSE)

# server-ctl — Controller Proxmox su ESP32 (Telegram + Discord)

Un solo firmware, un solo ESP32-S3: stesso cervello, due front-end.

```
Telegram (polling getUpdates)  ─┐
                                ├─► azioni comuni: wake / status / ping / vm start-stop
Discord (gateway WebSocket)    ─┘         │
                                   WakeOnLan (LAN) + API Proxmox (LAN)
```

Comandi Telegram: `/wake`, `/status`, `/ping`, `/on <nome|id>`,
`/off <nome|id>`, `/listmachines`, `/id`; admin: `/allow` `/deny` `/list`.
Comandi Discord: `/wake`, `/status`, `/ping` (e `/vm` solo se
`DISCORD_ALLOW_VM 1`, usa la stessa mappa MACHINES).

---

## 0. Regola d'oro

`include/secrets.h` **e** `include/config.h` (chat ID, MAC, IP, ruoli)
**non vanno mai su git** (gia nel `.gitignore`): nel repo finisce solo
`config.example.h`. Cosi il codice e condivisibile senza dati personali.
Prima di inizializzare git: ruota il token Telegram (BotFather → `/revoke`)
e crea un token Proxmox limitato (punto 3).

## 1. IDE / toolchain (PlatformIO)

Installato: PlatformIO Core 6.2.0 (venv: `%TEMP%\piovenv`).

- **VS Code**: estensione "PlatformIO IDE" → apri la cartella `server-ctl` →
  Build (✓) / Upload (→) / Monitor (plug-in serial).
- **CLI**: `pio run` (compila), `pio run -t upload` (flasha),
  `pio device monitor` (log seriale, 115200 baud).

La board e' gia configurata per ESP32-S3 **N16R8** in `platformio.ini`
(16MB flash, PSRAM qio_opi, partizione huge_app).

## 2. Secrets

```
copy include\secrets.example.h include\secrets.h
```
Poi riempi: WiFi, token Telegram, token Proxmox, token Discord, Discord App ID.
(Nota: adesso `secrets.h` contiene valori finti di test per la compilazione:
sostituiscili con i tuoi, o ricopia dal file di esempio.)

## 3. Proxmox: utente limitato (FARE PRIMA DI METTERE IN GIT!)

Il token vecchio era di livello root: non usarlo piu.
Sul server Proxmox (shell):

```
pveum user add espbot@pve --password 'UnaPasswordCasuale'
pveum role add BotPowerVM -privs "VM.Audit VM.PowerVM"
pveum aclmod / -user espbot@pve -role BotPowerVM
pveum user token add espbot@pve espctl --privsep 0
```

Copia `espbot@pve!espctl=<UUID>` nel formato
`PVEAPIToken=espbot@pve!espctl=<UUID>` dentro secrets.h.
Se vuoi limitare anche le VM, metti l'ACL sulle pool/VM specifiche
invece che su `/`.

## 4. Discord: setup (una volta sola)

1. https://discord.com/developers/applications → **New Application** (nome:
   `server-ctl` o quello che vuoi).
2. **Bot** → Reset Token → copialo in secrets.h (`DISCORD_BOT_TOKEN`).
   Nulla delle impostazioni bot va cambiato: gli slash command non richiedono
   intent privilegiati.
3. **General Information** → copia l'**Application ID** in secrets.h
   (`DISCORD_APP_ID`).
4. **OAuth2 → OAuth2 URL Generator**: spunta `bot` + `applications.commands`;
   permessi: solo **View Channels** + **Send Messages**. Copia l'URL generato
   e aprilo: invita il bot nel TUO server.
5. Nel client Discord: Impostazioni → Avanzate → **Modalita sviluppatore ON**.
   Tasto destro:
   - sul nome del server → Copia ID → `DISCORD_GUILD_ID` (config.h)
   - sul canale di comando (es. #server-control) → Copia ID →
     `DISCORD_CONTROL_CHANNEL` (config.h)
   - sui ruoli che vuoi abilitare → Copia ID:
     - `DISCORD_ROLE_WAKE` = chi puo `/wake` (es. ruolo "Server Access" dato
       ai 2-3 amici)
     - `DISCORD_ROLE_VM`   = chi puo `/vm`
     - `DISCORD_ROLE_ADMIN`= tu, puo tutto
6. Logica permessi (semplice, come richiesto): il comando vale solo se
   **server = DISCORD_GUILD_ID** e **canale = DISCORD_CONTROL_CHANNEL**;
   poi per /wake e /vm serve il ruolo giusto. `/status` e `/ping` sono per
   chiunque nel canale.

## 4b. Permessi Telegram (gestione a runtime, senza ri-flash)

La lista utenti sta nella **flash** dell'ESP32 (`/acl.json`): sopravvive a
spegnimenti e reboot. Al primo avvio viene creata dalla tabella `TG_USERS`
di `config.h` (che resta il tuo fallback/copia di sicurezza).

Flusso tipico per abilitare un amico:
1. Lui scrive un messaggio qualsiasi al bot (o `/id`): il bot gli risponde
   con il suo chat id e **manda a te una notifica** con il comando pronto.
2. Tu rispondi, es: `/allow 1234567890 wake status`
   (token: `status`, `wake`, `vm`, `all`; default se ometti i token: wake+status).
3. `/list` per vedere la situazione, `/deny <id>` per rimuovere.
   `<id>` può essere anche `me`.

Il tuo `ADMIN_CHAT_ID` è admin fisso: non è nella ACL e non può essere
rimosso — impossibile restare fuori.

Flag in config.h: `TG_SILENT_DENY 1` = il bot non risponde mai a chi non è
abilitato (sembra morto). `TG_NOTIFY_UNKNOWN` accende/spegne le notifiche a
te sugli sconosciuti (arrivano 1 volta per id ogni 24h, max 6/ora): tienilo
a 1 quando aspetti qualcuno, 0 quando no.

Su Discord i permessi NON stanno nella flash: sono i RUOLI del server
(ruolo WAKE per `/wake`, ruolo VM per `/vm` se riattivi `DISCORD_ALLOW_VM`),
quindi li gestisci dalla grafica di Discord assegnando/togliendo ruoli.

## 4c. Macchine mappate (VM e LXC) — MACHINES in config.h

Il bot può accendere/spegnere **solo** quello che sta nella tabella
`MACHINES` di `config.h` (whitelist esplicita):

```cpp
static const Machine MACHINES[] = {
  {100, "qemu", "serv1", true, false},  // VM 100: pu solo accendersi
  {115, "lxc",  "npm",   true, true },  // container 115: on + spegnimento dolce
};
```

- `kind`: `"qemu"` = VM, `"lxc"` = container — l'API Proxmox usa endpoint
  diversi (`/qemu/` vs `/lxc/`), il bot sceglie da solo.
- `alias`: nome corto che usi nei comandi (`/on npm`, `/off npm`);
  funziona anche il numero (`/on 115`). Case-insensitive.
- `allowStart` / `allowStop`: due permessi separati per macchina.
  `off` = shutdown **graceful** (non force-stop).
- Utente Telegram: serve il permesso `vm` (`/allow <id> vm`).
- `/listmachines` mostra la lista attuale.
- Aggiungi una macchina = una riga + ricompila (30 s).

## 5. Compilare e flashare (banco di prova = board 2)

1. Collega la **seconda** ESP32-S3 (quella non in produzione) al PC.
2. `pio run -t upload` (se non trova la porta: `pio device list`).
3. `pio device monitor` → devi vedere:
   `[WiFi] connected`, poi `[Discord] READY as @...` e
   `slash commands registered`.
4. Su Discord prova `/ping` → `/status` → `/wake` (col server spento).
5. Solo DOPO che tutto funziona: flasha la stessa build sulla board in
   produzione. (Per ora la board 1 continua con lo sketch V3.)

Nota WoL: la magic packet parte dalla LAN dell'ESP32 → funziona perche
l'ESP32 e sempre acceso in casa. Da Telegram/Discord remotato, il comando
arriva all'ESP32 che lo esegue in locale.

## 6. File importanti

| file | ruolo |
|---|---|
| `include/config.h` | MAC/IP, VM permesse, utenti Telegram, ID server/canale/ruoli Discord |
| `include/secrets.h` | credenziali (non in git) |
| `include/ca_roots.h` | radici CA per TLS Discord (generato; da rigenerare solo se Discord cambia CA) |
| `src/main.cpp` | cablaggio comandi e gate permessi |
| `src/actions.cpp` | wake/status/ping/vm + boot-tracker |
| `src/discord_gateway.cpp` | client gateway Discord scritto a mano (WS + REST) |
| `src/telegram_bot.cpp` | polling Telegram (libreria UniversalTelegramBot) |
| `lib/` | librerie vendored (versioni identiche a quelle gia usate) |

## 7. Troubleshooting

- `NOT CONFIGURED` all'avvio Discord → ID/ruoli mancanti in config.h.
- `no READY after IDENTIFY (attempt N)` x5 → token bot sbagliato o bot non
  membro del server; il gateway si mette in pausa (Telegram continua).
- `/vm` fallisce con HTTP 401/403 → token Proxmox senza ACL (punto 3).
- TLS Discord REST errore -0x2700 → CA ruotate: rigenerare ca_roots.h
  (ultima resort: `#define DISCORD_REST_INSECURE 1` in config.h).
- Server non si sveglia → verifica WoL nel BIOS/NIC del physical server
  (stesso test gia funzionante con lo sketch V3).

## 8. Cose importanti da sapere (riassunto)

**Sicurezza / permessi**
- Default-deny ovunque: chi non è in ACL non può eseguire NULLA; su Discord
  vale solo server giusto + canale giusto + ruolo giusto.
- `TG_SILENT_DENY 1`: gli sconosciuti non ricevono mai risposta (il bot
  sembra morto). `TG_NOTIFY_UNKNOWN 1/0`: campanello (per te) sugli
  sconosciuti, deduplicato 1x/24h per id + max 6/ora — accendilo solo
  quando aspetti qualcuno. La deduplica è in RAM: dopo un riavvio un id
  già visto può ripresentarsi una volta.
- `ADMIN_CHAT_ID` (config.h) = admin fisso, mai nella ACL, non rimovibile:
  nessun lockout possibile.
- ACL Telegram = `/acl.json` nella flash (LittleFS): **sopravvive a
  spegnimenti e reboot**; si scrive solo quando cambi permessi. Se corrotto
  o assente → seed dalla tabella `TG_USERS` di config.h (fallback).
- VM/LXC: whitelist `MACHINES` (id+tipo+alias+start/stop) e token Proxmox
  limitato `espbot@pve`, mai root. `off` = shutdown graceful.
- `secrets.h` e `config.h` sono in `.gitignore`: ID personali e chiavi non
  entrano mai nel repo. Ruota i token vecchi PRIMA del primo `git init`.

**Funzionamento**
- Il WoL deve partire dall'ESP32 (è in LAN ed è sempre acceso): da remoto
  comandi l'ESP32, l'ESP32 sveglia il server.
- Il boot-tracker è non-blocking: dopo `/wake` il bot continua a rispondere
  e avvisa quando il server è su (o al timeout di 180 s).
- I flag in config.h sono a compile-time: cambio flag = `pio run -t upload`.
- Messaggi Telegram: tenuti su righe corte (~40 caratteri) perché la chat
  va a capo presto; i comandi `/allow ...` vanno su riga propria così in
  Telegram si copiano con un tap.
- TLS Discord: gateway verificato contro `include/ca_roots.h` (radici CA).
  Se Discord ruota CA e il gateway rompe l'handshake → rigenerare il file.
  Telegram: verificato anche lui contro lo stesso bundle (`TG_VERIFY_TLS 1`)
  — api.telegram.org usa GoDaddy, la radice Go Daddy G2 è inclusa nel bundle.
  Proxmox LAN: certificato self-signed, verifica disattivata lì (ok in LAN).
- `UniversalTelegramBot` vendored usa l'API vecchia (`bot.messages[]`):
  non fidarti del numero di versione, la fonte è `lib/`.
- Board 2 = banco di prova: flash/valida lì, produzione (V3) tocca solo a
  test end-to-end superato.
