// Runtime-editable Telegram ACL, persisted on flash (LittleFS /acl.json).
// Seeded from TG_USERS in config.h on first boot or if the file is lost.
// ADMIN_CHAT_ID is never stored here: it is admin by definition.
#pragma once
#include <Arduino.h>
#include <vector>

struct AclEntry { String id; int perms; };

class Acl {
public:
  // mount LittleFS, load /acl.json, else seed from config.h TG_USERS
  void init();
  int  permsFor(const String& id) const;      // 0 = not allowed
  bool addOrUpdate(const String& id, int perms);
  bool remove(const String& id);
  String listText() const;
  static String permsText(int perms);
  // "unknown user" entry-bell toggle (runtime, saved to flash).
  // Default at first boot comes from TG_NOTIFY_UNKNOWN in config.h.
  bool notifyOn() const { return _notify; }
  bool setNotify(bool on);
private:
  std::vector<AclEntry> _entries;
  bool _notify = true;
  bool load();
  bool save();
};
