// ============================================================
//  COPY THIS FILE to  include/secrets.h  and fill the values.
//  secrets.h is in .gitignore: it must NEVER be committed.
//  (If you see this file compiled with SECRETS_PLACEHOLDER
//   still defined, the copy/fill step was not done.)
// ============================================================
#pragma once
#define SECRETS_PLACEHOLDER 1   // remove this line ONLY after filling everything

// ---- WiFi ----
#define WIFI_SSID     ""        // <-- your network name
#define WIFI_PASSWORD ""        // <-- WiFi password

// ---- Telegram ----
#define TELEGRAM_BOT_TOKEN ""   // <-- from @BotFather

// ---- Proxmox API ----
// Use a LIMITED user token (espbot@pve), NOT root.
// Format: PVEAPIToken=user@realm!tokenname=UUID
// See README_IT.md, section "Proxmox: utente limitato".
#define PROXMOX_API_TOKEN ""    // <-- PVEAPIToken=...

// ---- Discord ----
// Developer portal -> your application -> Bot -> Token
#define DISCORD_BOT_TOKEN ""    // <-- bot token
// Developer portal -> General Information -> Application ID
#define DISCORD_APP_ID ""       // <-- numeric application id
