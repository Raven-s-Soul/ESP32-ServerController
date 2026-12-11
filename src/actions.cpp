#include "actions.h"
#include "config.h"
#include "proxmox.h"
#include <WiFi.h>
#include <WiFiUdp.h>
#include <WakeOnLan.h>
#include <ESP32Ping.h>

SenderFn sendTelegram;
SenderFn sendDiscord;

static bool bootPending = false;
static unsigned long bootStart = 0, lastPingCheck = 0;
static std::vector<Requester> bootWaiters;

static void replyTo(const Requester& r, const String& msg) {
  if (r.reply) { r.reply(msg); return; }
  if (r.transport == 0) sendTelegram(r.dest, msg);
  else if (r.transport == 1) sendDiscord(r.dest, msg);
}

void actStatus(const Requester& r) {
  bool on = Ping.ping(TARGET_IP, 1);
  String s = on ? String("🟢 Server: ONLINE\nIP: ") + TARGET_IP + "\n" + HOMEPAGE_URL
                : String("🔴 Server: OFFLINE");
  replyTo(r, s);
}

void actPing(const Requester& r) {
  replyTo(r, String("🏓 Pong! Controller alive.\nheap ") +
            String(ESP.getFreeHeap() / 1024) + " kB | WiFi " + String(WiFi.RSSI()) + " dBm");
}

void actWake(const Requester& r) {
  if (bootPending) { replyTo(r, "⏳ Wake already in progress\nI'll report here."); return; }
  if (Ping.ping(TARGET_IP, 1)) {
    replyTo(r, String("Already online 🙂\n") + HOMEPAGE_URL);
    return;
  }
  WiFiUDP udp;
  WakeOnLan wol(udp);
  wol.calculateBroadcastAddress(WiFi.localIP(), WiFi.subnetMask());
  bool ok = wol.sendMagicPacket(String(TARGET_MAC));
  if (!ok) { replyTo(r, "❌ Magic packet send failed\n(check MAC in config.h)"); return; }
  replyTo(r, "📤 Magic packet sent\nBoot takes up to a few minutes\nI'll report here.");
  bootPending = true;
  bootStart = millis();
  lastPingCheck = millis();
  bootWaiters.push_back(r);
}

String machineListText() {
  String s = "Mapped machines:";
  for (const auto& m : MACHINES) {
    s += "\n" + String(m.alias) + " · " + m.id + " " + m.kind + " [";
    if (m.allowStart) s += "on";
    if (m.allowStart && m.allowStop) s += "/";
    if (m.allowStop) s += "off";
    s += "]";
  }
  return s;
}

void actVm(const Requester& r, int id, bool start) {
  const Machine* m = findMachine(id);
  if (!m) { replyTo(r, String("ID ") + id + " is not mapped.\nSee /listmachines"); return; }
  if (start ? !m->allowStart : !m->allowStop) {
    replyTo(r, String(m->alias) + " (" + m->id + "):\n" + (start ? "start" : "stop") + " is not allowed.");
    return;
  }
  int code = proxmoxAction(m->id, m->kind, start ? "start" : "shutdown");
  if (code == 200 || code == 201) {
    replyTo(r, (start ? String("🚀 ") : String("🛑 ")) + m->alias +
               " (" + m->kind + " " + m->id + ")\n" + (start ? "start requested." : "shutdown requested."));
  } else if (code == 0) {
    replyTo(r, "❌ Proxmox API unreachable\n(server offline? token set?)");
  } else {
    replyTo(r, String("❌ Proxmox refused\nHTTP ") + code + " (see serial log)");
  }
}

static void announceBoot(bool success, unsigned long now) {
  String msg = success
      ? String("🟢 Server ONLINE\n(took ") + (now - bootStart) / 1000 + "s)\n" + HOMEPAGE_URL
      : String("⚠️ Server NOT online\nafter ") + BOOT_TIMEOUT_MS / 1000 + "s.\n"
        "Check WoL/BIOS, then try /status or /wake again.";
  bool adminDone = false, dcDone = false;
  for (auto& r : bootWaiters) {
    if (r.transport == 0) {
      sendTelegram(r.dest, msg);
      if (r.dest == String(ADMIN_CHAT_ID)) adminDone = true;
    } else if (r.transport == 1) {
      sendDiscord(r.dest, msg);
      if (r.dest == String(DISCORD_CONTROL_CHANNEL)) dcDone = true;
    }
  }
  bootWaiters.clear();
  if (!adminDone) sendTelegram(ADMIN_CHAT_ID, msg);
  if (!dcDone && strlen(DISCORD_CONTROL_CHANNEL) > 5) sendDiscord(DISCORD_CONTROL_CHANNEL, msg);
}

void bootTrackerTick() {
  if (!bootPending) return;
  unsigned long now = millis();
  if (now - lastPingCheck < PING_CHECK_MS) return;
  lastPingCheck = now;
  if (Ping.ping(TARGET_IP, 1)) {
    bootPending = false;
    announceBoot(true, now);
  } else if (now - bootStart >= BOOT_TIMEOUT_MS) {
    bootPending = false;
    announceBoot(false, now);
  }
}
