// ============================================================
//  Proxmox server controller — one ESP32-S3, two front-ends:
//    Telegram (polling)  +  Discord (gateway WebSocket)
//  Commands: wake (WoL), status, ping, vm start/stop, help
// ============================================================
#include <Arduino.h>
#include <WiFi.h>
#include "config.h"
#ifdef OTA_PASSWORD
#include <ArduinoOTA.h>
#endif

#ifdef SECRETS_PLACEHOLDER
#error "Copy include/secrets.example.h to include/secrets.h, fill in the values and delete the SECRETS_PLACEHOLDER line. See README.md."
#endif

#include "actions.h"
#include "proxmox.h"
#include "telegram_bot.h"
#include "discord_gateway.h"
#include "acl.h"

static TelegramCtl     tg;
static DiscordGateway  dc;
static Acl             acl;

static bool discordEnabled() {
  return strlen(DISCORD_BOT_TOKEN) > 10 && strlen(DISCORD_APP_ID) > 5 &&
         strlen(DISCORD_GUILD_ID) > 5   && strlen(DISCORD_CONTROL_CHANNEL) > 5;
}

static void wifiConnect() {
  Serial.printf("[WiFi] connecting to %s", WIFI_SSID);
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print('.');
    if (millis() - start > 60000) { Serial.println("\n[WiFi] timeout, restarting"); ESP.restart(); }
  }
  Serial.printf("\n[WiFi] connected — IP %s, RSSI %d dBm\n",
                WiFi.localIP().toString().c_str(), WiFi.RSSI());
}

#ifdef OTA_PASSWORD
static void otaSetup() {
  static unsigned int nextPct = 0;
  ArduinoOTA.setHostname("serverctl");
  ArduinoOTA.setPassword(OTA_PASSWORD);
  ArduinoOTA.onStart([]() { nextPct = 0; Serial.println("[OTA] update starting"); });
  ArduinoOTA.onProgress([](unsigned int done, unsigned int total) {
    unsigned int pct = done * 100 / total;
    if (pct >= nextPct) { Serial.printf("%u%% ", pct); nextPct = pct + 10; }
  });
  ArduinoOTA.onEnd([]() { Serial.println("\n[OTA] done — rebooting into new firmware"); });
  ArduinoOTA.onError([](ota_error_t err) {
    Serial.printf("\n[OTA] error %u (auth/flash/timeout) — staying on current firmware\n", err);
    if (err == OTA_AUTH_ERROR) Serial.println("[OTA] wrong password");
  });
  ArduinoOTA.begin();
  Serial.printf("[OTA] update server up: %s.local / %s (password in config.h)\n",
                "serverctl", WiFi.localIP().toString().c_str());
}
#endif

// ---- Admin telemetry: /temp (die temp, heap, uptime) + hot alert ----
static float chipTempC() {
  return temperatureRead();   // digital temperature sensor (core >= 3.1)
}

static String telemetryText() {
  float t = chipTempC();
  unsigned long up = millis() / 1000UL;
  String s = "Chip temp: ";
  s += (t > -50 && t < 125) ? (String(t, 1) + " C") : String("n/a");
  s += "\nFree heap: " + String(ESP.getFreeHeap() / 1024) + " kB";
  s += "\nUptime: ";
  if (up >= 86400) s += String(up / 86400) + "d ";
  s += String(up / 3600 % 24) + "h " + String(up / 60 % 60) + "m";
  return s;
}

// Passive overheat alert: check every 5 min, warn once per hour max.
// TEMP_ALERT_C (config.h) = die-temp threshold; 65 C has plenty of margin
// below the 85 C part limit, and warm-box idle (~40-50 C) never trips it.
#ifndef TEMP_ALERT_C
#define TEMP_ALERT_C 70.0f
#endif
static void tempWatchTick() {
  static unsigned long nextCheck = 0, lastAlert = 0;
  unsigned long now = millis();
  if ((long)(now - nextCheck) < 0) return;
  nextCheck = now + 5UL * 60 * 1000;
  float t = chipTempC();
  if (t >= TEMP_ALERT_C && now - lastAlert > 3600000UL) {
    lastAlert = now;
    sendTelegram(ADMIN_CHAT_ID, "🌡️ Chip at " + String(t, 1) +
                 " C — check ventilation/placement.");
  }
}

// ---------------- Telegram handlers ----------------

static const char* TG_HELP =
  "🤖 Server controller:\n"
  "/wake — power on the server (WoL)\n"
  "/status — server online?\n"
  "/ping — bot alive?\n"
  "/on <name|id> — start a mapped machine\n"
  "/off <name|id> — stop a mapped machine\n"
  "/listmachines — what can I run?\n"
  "/home — homepage link\n"
  "/id — your chat id\n"
  "Admin: /allow /deny /list /acl /notify /temp";

// Shown in-chat when admin misuses ACL commands or asks for /acl.
static const char* ACL_GUIDE =
  "🔑 ACL — admin only, saved to flash\n"
  "\n"
  "/allow <id|me> [perm...]\n"
  "  perms: status wake vm all\n"
  "  e.g.  /allow 123456789 wake\n"
  "  gives wake+status to that user\n"
  "\n"
  "/deny <id|me> — remove one user\n"
  "/list — show the current ACL\n"
  "/notify on|off — entry bell when\n"
  "  a stranger writes (max 10/h,\n"
  "  one per id per 24h)\n"
  "\n"
  "Find a user's id: ask them to send\n"
  "/id to the bot.\n"
  "\n"
  "Users not in the ACL get no reply at\n"
  "all (you may get a one-time heads-up).";

static std::vector<String> splitArgs(const String& s) {
  std::vector<String> out;
  int start = 0;
  while (start < (int)s.length()) {
    int sp = s.indexOf(' ', start);
    if (sp < 0) sp = s.length();
    String tok = s.substring(start, sp);
    tok.trim();
    if (tok.length()) out.push_back(tok);
    start = sp + 1;
  }
  return out;
}

// chat ids are numeric (groups can be negative; DMs positive)
static bool isNumericId(const String& s) {
  size_t i = s.startsWith("-") ? 1 : 0;
  if (i >= s.length()) return false;
  for (; i < s.length(); i++) if (!isdigit(s[i])) return false;
  return true;
}

// "/allow me status wake" -> perms bits; also handles all/wol.
static int parsePerms(const std::vector<String>& toks, size_t from) {

  if (from >= toks.size()) return PERM_STATUS | PERM_WOL;   // default
  int p = 0;
  for (size_t i = from; i < toks.size(); i++) {
    const String& t = toks[i];
    if      (t == "status") p |= PERM_STATUS;
    else if (t == "wake" || t == "wol") p |= PERM_WOL;
    else if (t == "vm")  p |= PERM_VM;
    else if (t == "all") p |= PERM_ADMIN;
    else return -1;
  }
  return p;
}

// ---- Admin "unknown id" notifications: dedup 24h per id + 10/hour cap ----
// On/off is runtime-switchable via /notify (persisted in acl.json).
static std::vector<std::pair<String, unsigned long>> s_notified;
static unsigned long s_notifyHourStart = 0;
static int s_notifyCount = 0;

static bool shouldNotifyUnknown(const String& id) {
  if (!acl.notifyOn()) return false;
  unsigned long now = millis();
  if (now - s_notifyHourStart >= 3600000UL) { s_notifyHourStart = now; s_notifyCount = 0; }
  if (s_notifyCount >= 10) return false;
  for (auto& e : s_notified) {
    if (e.first == id) {
      if (now - e.second < 86400000UL) return false;   // already notified this id within 24h
      e.second = now;
      s_notifyCount++;
      return true;
    }
  }
  s_notified.push_back({id, now});
  s_notifyCount++;
  return true;
}

static void onTgMessage(const String& chatId, const String& text, const String& fromName) {
  String low = text;
  low.trim();
  low.toLowerCase();

  bool isAdmin = (chatId == String(ADMIN_CHAT_ID));
  int perms = isAdmin ? PERM_ADMIN : acl.permsFor(chatId);

  // /id works for everyone — it is how people discover their chat id.
  if (low == "/id" && (!TG_SILENT_DENY || isAdmin)) {
    sendTelegram(chatId, String("Your Telegram chat id: ") + chatId +
                         "\nGive it to the owner to be enabled.");
    return;
  }

  // ---- Admin: device telemetry ----
  if (isAdmin && low == "/temp") { sendTelegram(chatId, telemetryText()); return; }

  // ---- Admin-only ACL management (persisted on flash) ----
  // isAdmin-gated silently: strangers never get any reply (TG_SILENT_DENY).
  if (isAdmin && low == "/list") { sendTelegram(chatId, acl.listText()); return; }
  if (isAdmin && low == "/acl") { sendTelegram(chatId, ACL_GUIDE); return; }
  if (isAdmin && (low == "/notify" || low.startsWith("/notify "))) {
    String arg = low.substring(7); arg.trim();
    if (arg == "on")  { sendTelegram(chatId, acl.setNotify(true)  ? "✔ Entry bell ON (saved to flash)"  : "❌ Could not save"); return; }
    if (arg == "off") { sendTelegram(chatId, acl.setNotify(false) ? "✔ Entry bell OFF (saved to flash)" : "❌ Could not save"); return; }
    sendTelegram(chatId, "Entry bell is currently " + String(acl.notifyOn() ? "ON" : "OFF") +
                         "\nUse: /notify on | /notify off");
    return;
  }
  if (isAdmin && low == "/allow") { sendTelegram(chatId, ACL_GUIDE); return; }
  if (isAdmin && low == "/deny")  { sendTelegram(chatId, ACL_GUIDE); return; }
  if (isAdmin && low.startsWith("/allow") && low.length() > 6) {
    std::vector<String> a = splitArgs(low);           // [/allow, id, perms...]
    if (a.size() < 2) { sendTelegram(chatId, ACL_GUIDE); return; }
    String id = (a[1] == "me") ? chatId : a[1];
    if (!isNumericId(id)) { sendTelegram(chatId, "id must be numeric (or 'me').\n/acl for the guide."); return; }
    if (id == String(ADMIN_CHAT_ID)) { sendTelegram(chatId, "The owner is admin by default."); return; }
    int p = parsePerms(a, 2);
    if (p < 0) { sendTelegram(chatId, "Bad permission token.\n/acl for the guide."); return; }
    if (acl.addOrUpdate(id, p))
      sendTelegram(chatId, "✔ " + id + " -> " + Acl::permsText(p) + " (saved to flash)");
    else
      sendTelegram(chatId, "❌ Could not save the ACL (see serial log).");
    return;
  }
  if (isAdmin && low.startsWith("/deny") && low.length() > 5) {
    std::vector<String> a = splitArgs(low);
    if (a.size() < 2) { sendTelegram(chatId, ACL_GUIDE); return; }
    String id = (a[1] == "me") ? chatId : a[1];
    if (!isNumericId(id)) { sendTelegram(chatId, "id must be numeric (or 'me').\n/acl for the guide."); return; }
    if (id == String(ADMIN_CHAT_ID)) { sendTelegram(chatId, "The owner cannot be denied."); return; }
    sendTelegram(chatId, acl.remove(id) ? "✔ " + id + " removed (saved to flash)"
                                        : "No entry for " + id);
    return;
  }

  if (perms == 0) {
#if !TG_SILENT_DENY
    sendTelegram(chatId, "🚫 You are not authorized.\nYour chat id: " + chatId +
                         " — ask the owner to run: /allow " + chatId + " wake status");
#endif
    if (shouldNotifyUnknown(chatId))
      sendTelegram(ADMIN_CHAT_ID, "🔑 Unauthorized attempt\nname: " + fromName +
                                  "\nid: " + chatId +
                                  "\n\n/allow " + chatId + " wake status");
    return;
  }

  Requester r;
  r.transport = 0;
  r.dest = chatId;
  r.reply = [&](const String& m) { return sendTelegram(chatId, m); };

  if (low == "/start" || low == "/help") {
    sendTelegram(chatId, TG_HELP);
  } else if (low == "/wake") {
    if (!(perms & PERM_WOL)) { sendTelegram(chatId, "🚫 No permission to wake the server."); return; }
    actWake(r);
  } else if (low == "/status") {
    actStatus(r);
  } else if (low == "/ping") {
    actPing(r);
  } else if (low == "/listmachines") {
    sendTelegram(chatId, machineListText());
  } else if (low == "/home" || low == "/homepage") {
    // LAN link: Telegram-only (ACL whitelist), never shown on Discord.
    sendTelegram(chatId, HOMEPAGE_URL);
  } else if (low.startsWith("/on ") || low.startsWith("/off ")) {
    if (!TELEGRAM_ALLOW_VM) { sendTelegram(chatId, "Machine control is disabled."); return; }
    if (!(perms & PERM_VM)) { sendTelegram(chatId, "🚫 No permission for machine control."); return; }
    bool start = (low[2] == 'n');                 // "/on " vs "/off "
    String arg = low.substring(4); arg.trim();
    const Machine* m = findMachine(arg);
    if (!m) { int id = arg.toInt(); if (id > 0) m = findMachine(id); }
    if (!m) { sendTelegram(chatId, "Unknown machine.\nSee /listmachines"); return; }
    actVm(r, m->id, start);
  } else {
    sendTelegram(chatId, String("Unknown command. Try:\n") + TG_HELP);
  }
}

// ---------------- Discord handlers ----------------

static void onDcInteraction(const DiscordInteraction& di) {
  // Gate 1: only the configured server.
  if (di.guildId != String(DISCORD_GUILD_ID)) {
    dc.respondText(di.id, di.token, "❌ This bot is not enabled on this server.", true);
    return;
  }
  // Gate 2: only the configured channel.
  if (di.channelId != String(DISCORD_CONTROL_CHANNEL)) {
    dc.respondText(di.id, di.token, "⚠️ Please use the designated server-control channel for this bot.", true);
    return;
  }

  bool admin = di.hasRole(DISCORD_ROLE_ADMIN);
  String name = di.name; name.toLowerCase();

#if !DISCORD_ALLOW_VM
  if (name == "vm") {
    dc.respondText(di.id, di.token, "VM control is only available on Telegram here.", true);
    return;
  }
#endif
  if (name == "help") {
    dc.respondText(di.id, di.token,
      "Commands in this channel:\n/wake — power on the server\n/status — server online?\n/ping — bot alive?", true);
    return;
  }
  if (name == "ping") {
    Requester r; r.transport = 1; r.dest = di.channelId;
    r.reply = [&](const String& m) { return dc.respondText(di.id, di.token, m, false); };
    actPing(r);
    return;
  }

  bool needWake  = (name == "wake");
  bool isStatus  = (name == "status");
  bool needVm    = (name == "vm");
  if (!needWake && !isStatus && !needVm) {
    dc.respondText(di.id, di.token, "Unknown command here. Try /help.", true);
    return;
  }
  if (needWake && !(admin || di.hasRole(DISCORD_ROLE_WAKE))) {
    dc.respondText(di.id, di.token, "🚫 You need the server-access role to wake the server.", true);
    return;
  }
  if (needVm && !(admin || di.hasRole(DISCORD_ROLE_VM))) {
    dc.respondText(di.id, di.token, "🚫 You need the VM-control role for that.", true);
    return;
  }

  int vmid = -1;
  bool vmStart = false;
  if (needVm) {
    String sub = di.subName; sub.toLowerCase();
    if (sub != "start" && sub != "stop") {
      dc.respondText(di.id, di.token, "Usage: /vm start|stop vmid:<id>", true);
      return;
    }
    vmid = (int)di.intValue;
    vmStart = (sub == "start");
  }

  // Slow action: defer the public response, then patch it with the result.
  if (!dc.deferResponse(di.id, di.token)) return;

  Requester r;
  r.transport = 1;
  r.dest = di.channelId;
  r.reply = [&](const String& m) { return dc.deferUpdate(di.id, di.token, m); };

  if (needWake)      actWake(r);
  else if (needVm)   actVm(r, vmid, vmStart);
  else               actStatus(r);   // isStatus
}

// ---------------- main ----------------

static unsigned long fatalAt = 0;   // millis when the Discord gateway gave up (0 = never)

void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.println("\n=== server-ctl (ESP32-S3) booting ===");

  sendTelegram = [](const String& d, const String& m) { return tg.sendTo(d, m); };
  sendDiscord  = [](const String& d, const String& m) { return dc.sendChannel(d, m); };

  wifiConnect();
#ifdef OTA_PASSWORD
  otaSetup();
#endif

  acl.init();   // loads flash ACL, or seeds from TG_USERS in config.h

  tg.onMessage(onTgMessage);
  tg.begin();

  bool dcOn = discordEnabled();
  if (dcOn) {
    dc.onReady([]() {
      sendTelegram(ADMIN_CHAT_ID, "✅ Discord gateway connected.");
    });
    dc.onFatal([]() {
      sendTelegram(ADMIN_CHAT_ID,
        "⚠️ Discord failed authentication 5 times.\nAuto-reboot in 5 minutes.\n(If this keeps repeating: check bot token / server membership.)");
      fatalAt = millis();
    });
    dc.begin(onDcInteraction);
  } else {
    Serial.println("[Discord] DISABLED — fill DISCORD_* values in config.h / secrets.h (see README.md)");
  }

  sendTelegram(ADMIN_CHAT_ID,
    String("🤖 Proxmox controller online (ESP32-S3, heap ") + ESP.getFreeHeap() / 1024 + " kB)\n" +
    "Telegram: OK\nDiscord: " + (dcOn ? "connecting…" : "NOT CONFIGURED"));
}

void loop() {
  // Self-healing: a fresh boot rebuilds the gateway state machine, so even a
  // "too many failures" lockout is temporary. Telegram keeps serving during
  // the 5-minute grace window before the reboot.
  if (fatalAt && millis() - fatalAt > 5UL * 60 * 1000) {
    Serial.println("[watchdog] Discord gateway fatal — ESP.restart()");
    ESP.restart();
  }
  tg.poll();
  dc.poll();
  bootTrackerTick();
  tempWatchTick();
#ifdef OTA_PASSWORD
  ArduinoOTA.handle();
#endif
  delay(10);
}
