// ============================================================
//  TEMPLATE — copy this file to  include/config.h  (config.h is
//  gitignored, so personal ids/addresses never reach the repo).
//  Discord IDs are NOT secret: Discord client > Settings > Advanced
//  > Developer Mode ON > right-click > Copy ID. See README_IT.md.
// ============================================================
#pragma once
#include <Arduino.h>
#include "secrets.h"

// ---- Physical Proxmox server (Wake-on-LAN target) ----
#define TARGET_MAC      "AA:BB:CC:DD:EE:FF"   // server NIC MAC (ethtool / ip link)
#define TARGET_IP       "192.168.1.X"         // static IP of the Proxmox host
#define HOMEPAGE_URL    "https://your-homepage.example/"

// ---- Proxmox API ----
#define PROXMOX_HOST    TARGET_IP
#define PROXMOX_PORT    8006
#define PROXMOX_NODE    "pve"

// Machines the bot may touch — WHITELIST. Only ids/aliases listed here work.
// kind: "qemu" = virtual machine, "lxc" = container (different API endpoints).
// stop = graceful shutdown. Discord /vm uses this map too (if DISCORD_ALLOW_VM).
struct Machine { int id; const char* kind; const char* alias; bool allowStart; bool allowStop; };
static const Machine MACHINES[] = {
  // {100, "qemu", "serv1", true, false},   // VM 100, on only
  // {115, "lxc",  "npm",   true, true },   // container 115, on + graceful off
};
inline const Machine* findMachine(int id) {
  for (const auto& m : MACHINES) if (m.id == id) return &m;
  return nullptr;
}
inline const Machine* findMachine(const String& alias) {   // case-insensitive
  for (const auto& m : MACHINES)
    if (!strcasecmp(alias.c_str(), m.alias)) return &m;
  return nullptr;
}

// ---- Telegram access ----
#define PERM_STATUS 1
#define PERM_WOL    2
#define PERM_VM     4
#define PERM_ADMIN  (PERM_STATUS | PERM_WOL | PERM_VM)

// TG_USERS is only the FALLBACK SEED (first boot / flash ACL lost).
// Day-to-day: manage users with Telegram admin commands /allow /deny /list.
struct TgUser { const char* chatId; int perms; const char* name; };
static const TgUser TG_USERS[] = {
  // {"123456789", PERM_STATUS|PERM_WOL, "friend-name"},
};
// The owner: admin ALWAYS, cannot be denied, not stored in the ACL.
#define ADMIN_CHAT_ID "123456789"   // your own Telegram chat id

// ---- Discord access (fill with IDs, keep empty = feature off) ----
#define DISCORD_GUILD_ID          ""   // your server (guild) ID
#define DISCORD_CONTROL_CHANNEL   ""   // the ONLY channel where commands work
// Roles (empty = nobody has it). Suggested:
#define DISCORD_ROLE_ADMIN        ""   // everything (bypass)
#define DISCORD_ROLE_WAKE         ""   // may use /wake      (e.g. "Server Access")
#define DISCORD_ROLE_VM           ""   // may use /vm
// /status and /ping: anyone inside DISCORD_CONTROL_CHANNEL.

// ---- Feature switches ----
#define TELEGRAM_ALLOW_VM  1
#define DISCORD_ALLOW_VM   0   // Discord = wake/status/ping only; VM control stays on Telegram
// 0 = tell unauthorized users their chat id (onboarding helper).
// 1 = totally silent toward unauthorized users (recommended: bot looks dead).
#define TG_SILENT_DENY     1
// Notify YOU about unauthorized attempts: ONCE per chat id per 24h,
// max 10 per hour (spam-proof). This value is only the FIRST-BOOT default —
// switch it live from Telegram with /notify on|off (persisted in acl.json).
#define TG_NOTIFY_UNKNOWN  1
// ---- OTA (WiFi updates, no cable/no buttons) ----
// Enabled by defining OTA_PASSWORD. Update with scripts\ota.ps1 or:
//   pio run -t upload --upload-port <ESP32-IP>   (or serverctl.local)
// The password gates who may push new firmware. Comment out = server off.
#define OTA_PASSWORD       "change-me"
// Die temperature that triggers the admin alert (Celsius, checked /5min).
#define TEMP_ALERT_C       65

// Verify Telegram TLS against the CA bundle (recommended). Set 0 only if a
// CA rotation ever breaks Telegram and you need a quick unblock.
#define TG_VERIFY_TLS      1

// ---- Timing ----
#define TG_POLL_MS       2000
#define PING_CHECK_MS    3000
#define BOOT_TIMEOUT_MS  180000

// Uncomment ONLY if Discord REST calls fail with TLS errors and you
// need to debug (not recommended for normal use):
// #define DISCORD_REST_INSECURE 1
