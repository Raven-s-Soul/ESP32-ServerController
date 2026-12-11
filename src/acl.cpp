#include "acl.h"
#include "config.h"
#include <LittleFS.h>
#include <ArduinoJson.h>

static const char* ACL_FILE = "/acl.json";

bool Acl::load() {
  File f = LittleFS.open(ACL_FILE, "r");
  if (!f) return false;
  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, f);
  f.close();
  if (err) { Serial.printf("[ACL] corrupt (%s)\n", err.c_str()); return false; }
  _entries.clear();
  for (JsonObject o : doc["users"].as<JsonArray>())
    _entries.push_back({o["id"] | "", o["perms"] | 0});
  if (doc["notify"].is<bool>()) _notify = doc["notify"].as<bool>();
  return true;
}

bool Acl::save() {
  JsonDocument doc;
  doc["notify"] = _notify;
  for (const auto& e : _entries) {
    JsonObject o = doc["users"].add<JsonObject>();
    o["id"] = e.id;
    o["perms"] = e.perms;
  }
  File f = LittleFS.open(ACL_FILE, "w");
  if (!f) { Serial.println("[ACL] cannot write file"); return false; }
  serializeJson(doc, f);
  f.close();
  return true;
}

void Acl::init() {
  if (!LittleFS.begin(true)) {
    Serial.println("[ACL] LittleFS mount FAILED — using RAM-only fallback");
  }
  if (!load()) {
    _notify = (TG_NOTIFY_UNKNOWN != 0);   // first boot: seed from config.h
    for (const auto& u : TG_USERS) _entries.push_back({u.chatId, u.perms});
    save();
    Serial.printf("[ACL] seeded from config.h (%d users)\n", (int)_entries.size());
  } else {
    Serial.printf("[ACL] loaded from flash (%d users, notify %s)\n",
                  (int)_entries.size(), _notify ? "on" : "off");
  }
}

bool Acl::setNotify(bool on) {
  _notify = on;
  return save();
}

int Acl::permsFor(const String& id) const {
  for (const auto& e : _entries) if (e.id == id) return e.perms;
  return 0;
}

bool Acl::addOrUpdate(const String& id, int perms) {
  for (auto& e : _entries) if (e.id == id) { e.perms = perms; return save(); }
  _entries.push_back({id, perms});
  return save();
}

bool Acl::remove(const String& id) {
  for (size_t i = 0; i < _entries.size(); i++) {
    if (_entries[i].id == id) { _entries.erase(_entries.begin() + i); return save(); }
  }
  return false;
}

String Acl::permsText(int perms) {
  String s;
  if (perms & PERM_STATUS) s += "status ";
  if (perms & PERM_WOL)    s += "wake ";
  if (perms & PERM_VM)     s += "vm ";
  if (s.length() == 0) s = "(none)";
  return s;
}

String Acl::listText() const {
  String s = String("ACL (chat id -> perms):\n") + ADMIN_CHAT_ID + " : ADMIN (fixed)\n";
  for (const auto& e : _entries)
    s += "- " + e.id + " : " + permsText(e.perms) + "\n";
  return s;
}
