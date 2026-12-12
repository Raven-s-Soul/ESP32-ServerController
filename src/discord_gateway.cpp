#include "discord_gateway.h"
#include "config.h"
#include "ca_roots.h"
#include <ArduinoJson.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>

bool DiscordInteraction::hasRole(const String& role) const {
  if (role.length() == 0) return false;
  for (const auto& r : roles) if (r == role) return true;
  return false;
}

void DiscordGateway::begin(Handler h) {
  _handler = h;
  _ws.onEvent([this](WStype_t type, uint8_t* payload, size_t len) { onEvent(type, payload, len); });
  _ws.setReconnectInterval(10000);
  // Strict TLS: verify gateway.discord.gg against the root CA bundle.
  _ws.beginSslWithCA("gateway.discord.gg", 443, "/?v=10&encoding=json&compress=none", CA_ROOTS_PEM);
  Serial.println("[Discord] gateway connecting…");
}

void DiscordGateway::onEvent(WStype_t type, uint8_t* payload, size_t len) {
  switch (type) {
    case WStype_CONNECTED:
      Serial.println("[Discord] TCP/TLS connected, waiting for HELLO");
      _state = ST_WAIT_HELLO;
      break;
    case WStype_DISCONNECTED:
      if (_state != ST_DOWN) Serial.println("[Discord] disconnected, will auto-reconnect");
      _state = ST_DOWN;
      _hbInterval = 0;
      break;
    case WStype_ERROR:
      Serial.println("[Discord] WS error");
      break;
    case WStype_TEXT:
      handleText(payload, len);
      break;
    default:
      break;
  }
}

void DiscordGateway::handleText(uint8_t* payload, size_t len) {
  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, payload, len);
  if (err) { Serial.printf("[Discord] JSON parse error: %s\n", err.c_str()); return; }

  const int op = doc["op"] | -1;
  if (doc["s"].is<long>()) _seq = doc["s"].as<long>();

  switch (op) {
    case 10: { // HELLO
      _hbInterval = doc["d"]["heartbeat_interval"] | 41250UL;
      _lastHb = millis();
      _hbAcked = true;
      if (_fatal) { _ws.disconnect(); return; }
      identify();
      _state = ST_WAIT_READY;
      break;
    }
    case 11: // HEARTBEAT_ACK
      _hbAcked = true;
      break;
    case 9: // INVALID_SESSION
      Serial.println("[Discord] invalid session -> reconnecting");
      _state = ST_DOWN;
      _ws.disconnect();
      break;
    case 7: // RECONNECT (server asks)
      Serial.println("[Discord] server requested reconnect");
      _ws.disconnect();
      break;
    case 0: { // DISPATCH
      const char* t = doc["t"] | "";
      if (!strcmp(t, "READY")) {
        _state = ST_READY;
        _failures = 0;
        _identifyPending = false;
        Serial.printf("[Discord] READY as @%s\n", (const char*)(doc["d"]["user"]["username"] | "?"));
        registerCommands();
        if (!_announced) { _announced = true; if (_onReady) _onReady(); }
      } else if (!strcmp(t, "RESUMED")) {
        _state = ST_READY;
        _failures = 0;
        _identifyPending = false;
        Serial.println("[Discord] session resumed");
      } else if (!strcmp(t, "INTERACTION_CREATE")) {
        DiscordInteraction di;
        parseInteraction(doc["d"], di);
        Serial.printf("[Discord] event INTERACTION_CREATE cmd=/%s id=%s\n",
                      di.name, di.id.c_str());
        if (_handler) _handler(di);
      }
      break;
    }
    default:
      break;
  }
}

void DiscordGateway::parseInteraction(JsonVariantConst d, DiscordInteraction& di) {
  di.id       = d["id"] | "";
  di.token    = d["token"] | "";
  di.name     = d["data"]["name"] | "";
  di.guildId  = d["guild_id"] | "";
  di.channelId= d["channel_id"] | "";
  di.userId   = d["member"]["user"]["id"] | "";
  di.userName = d["member"]["user"]["username"] | "";
  di.roles.clear();
  for (JsonVariantConst r : d["member"]["roles"].as<JsonArrayConst>())
    di.roles.push_back(r.as<String>());

  JsonArrayConst opts = d["data"]["options"].as<JsonArrayConst>();
  if (opts.size() > 0) {
    JsonObjectConst o0 = opts[0];
    di.subName = o0["name"] | "";
    for (JsonObjectConst io : o0["options"].as<JsonArrayConst>()) {
      if (io["value"].is<long>()) di.intValue = io["value"].as<long>();
    }
  }
}

void DiscordGateway::identify() {
  _seq = -1;
  JsonDocument d;
  d["op"] = 2;
  JsonObject dd = d["d"].to<JsonObject>();
  dd["token"] = DISCORD_BOT_TOKEN;
  dd["intents"] = 1;   // GUILDS only (slash commands need no privileged intents)
  JsonObject props = dd["properties"].to<JsonObject>();
  props["os"] = "esp32";
  props["browser"] = "server-ctl";
  props["device"] = "proxmox-ctl";
  JsonArray shard = dd["shard"].to<JsonArray>();
  shard.add(0); shard.add(1);
  String out;
  serializeJson(d, out);
  _ws.sendTXT(out);
  _lastIdentify = millis();
  _identifyPending = true;
  Serial.println("[Discord] IDENTIFY sent");
}

void DiscordGateway::heartbeat() {
  JsonDocument d;
  d["op"] = 1;
  if (_seq >= 0) d["d"] = _seq; else d["d"] = nullptr;
  String out;
  serializeJson(d, out);
  _ws.sendTXT(out);
}

void DiscordGateway::poll() {
  _ws.loop();

  if (_state == ST_WAIT_HELLO || _state == ST_WAIT_READY || _state == ST_READY) {
    unsigned long now = millis();
    if (_hbInterval && now - _lastHb >= _hbInterval) {
      if (!_hbAcked) {
        Serial.println("[Discord] heartbeat not acked -> forcing reconnect");
        _state = ST_DOWN;
        _ws.disconnect();
        return;
      }
      heartbeat();
      _hbAcked = false;
      _lastHb = now;
    }
  }

  if (_identifyPending && millis() - _lastIdentify > 20000) {
    // READY never came after IDENTIFY (bad token, not a server member, ...).
    // Works even if the gateway closed the socket in between (close 4004 etc).
    // Cap retries so the identify limit (1000/day) is never hit.
    _identifyPending = false;
    _failures++;
    Serial.printf("[Discord] no READY after IDENTIFY (attempt %d)\n", _failures);
    if (_failures >= 5) {
      _fatal = true;
      _ws.disconnect();
      Serial.println("[Discord] too many failures — gateway disabled until reboot");
      if (_onFatal) _onFatal();
    } else {
      _ws.disconnect();
    }
  }
}

// ---------------- REST (https://discord.com/api/v10) ----------------
// The TLS connection to discord.com is kept WARM (persistent keep-alive):
// a fresh handshake on a weak/congested home link can exceed Discord's
// 3-second interaction window (404 "Unknown interaction"), while a warm
// round-trip is ~100-300 ms. HTTPClient::setReuse keeps the socket open
// across end(); a dead socket is detected and rebuilt cold on next call.

bool DiscordGateway::rest(const char* method, const String& path, const String& body, String* out) {
  if (WiFi.status() != WL_CONNECTED) return false;
  static WiFiClientSecure s_client;
  static HTTPClient s_http;
  static bool s_cfg = false;
  if (!s_cfg) {
#ifdef DISCORD_REST_INSECURE
    s_client.setInsecure();
#else
    s_client.setCACert(CA_ROOTS_PEM);   // update include/ca_roots.h if a CA rotation breaks this
#endif
    s_http.setReuse(true);              // keep-alive across requests
    s_cfg = true;
  }
  int code = -1;
  String err;
  // Home connections (CGNAT) intermittently abort sockets (errno 113 /
  // mbedtls -0x50), and Cloudflare may close an idle keep-alive socket.
  // One retry with a forced cold reconnect absorbs both.
  for (int attempt = 1; attempt <= 2 && code < 0; attempt++) {
    // NOTE: api.discord.com is a retired vanity host (no A record!) —
    // the official API base is https://discord.com/api/v10/...
    s_http.begin(s_client, "https://discord.com" + path);
    s_http.addHeader("Authorization", String("Bot ") + DISCORD_BOT_TOKEN);
    s_http.addHeader("Content-Type", "application/json");
    // Discord/Cloudflare reject fingerprint-less clients (HTTP 403 code 1010);
    // a proper bot User-Agent is required by Discord's API guidelines anyway.
    s_http.addHeader("User-Agent",
                     "DiscordBot (https://github.com/Raven-s-Soul/ESP32-ServerController, 1.0)");
    s_http.setTimeout(9000);
    if      (!strcmp(method, "POST"))  code = s_http.POST(body);
    else if (!strcmp(method, "PUT"))   code = s_http.PUT(body);
    else if (!strcmp(method, "PATCH")) code = s_http.PATCH(body);
    else                               code = s_http.GET();
    if (code < 0) {
      err = s_http.errorToString(code);
      s_http.end();
      s_client.stop();          // force cold TLS on the retry
      if (attempt < 2) { delay(150); continue; }
    } else if (code != 204) {
      // ALWAYS drain the body (even on success): an unread body makes the
      // keep-alive socket unusable for the next request.
      err = s_http.getString();
      if (err.length() > 500) err = err.substring(0, 500);
    }
    s_http.end();               // reuse=true: socket stays open
  }

  bool ok = (code == 200 || code == 201 || code == 204);
  if (!ok) {
    Serial.printf("[Discord REST] %s %s -> %d\n", method, path.c_str(), code);
    if (err.length()) Serial.println(err);
    if (out) *out = err;
  }
  return ok;
}

bool DiscordGateway::respondText(const String& id, const String& token, const String& content, bool ephemeral) {
  JsonDocument d;
  d["type"] = 4;
  d["data"]["content"] = content;
  if (ephemeral) d["flags"] = 64;
  String body; serializeJson(d, body);
  return rest("POST", "/api/v10/interactions/" + id + "/" + token + "/callback", body);
}

bool DiscordGateway::deferResponse(const String& id, const String& token) {
  JsonDocument d;
  d["type"] = 5;   // DEFERRED_CHANNEL_MESSAGE_WITH_SOURCE (slash commands;
                   // type 6 is components-only and 400s here)
  String body; serializeJson(d, body);
  return rest("POST", "/api/v10/interactions/" + id + "/" + token + "/callback", body);
}

bool DiscordGateway::deferUpdate(const String& id, const String& token, const String& content) {
  (void)id;   // not needed: the webhook endpoint addresses the original response
  JsonDocument d;
  d["content"] = content;
  String body; serializeJson(d, body);
  // Docs: PATCH /webhooks/<application_id>/<interaction_token>/messages/@original
  // (/interactions/<id>/<token> does not exist on v10 -> 404)
  return rest("PATCH", "/api/v10/webhooks/" + String(DISCORD_APP_ID) + "/" +
                       token + "/messages/@original", body);
}

bool DiscordGateway::sendChannel(const String& channelId, const String& content) {
  JsonDocument d;
  d["content"] = content;
  String body; serializeJson(d, body);
  return rest("POST", "/api/v10/channels/" + channelId + "/messages", body);
}

void DiscordGateway::registerCommands() {
  if (strlen(DISCORD_GUILD_ID) < 5) return;

  JsonDocument doc;
  JsonArray cmds = doc.to<JsonArray>();

  auto simple = [&](const char* n, const char* d) {
    JsonObject c = cmds.add<JsonObject>();
    c["name"] = n; c["description"] = d;
  };
  simple("wake",   "Turn the Proxmox server on (Wake-on-LAN)");
  simple("status", "Check if the server is online");
  simple("ping",   "Check if the bot is alive");
  simple("help",   "How to use this bot");

#if DISCORD_ALLOW_VM
  JsonObject vm = cmds.add<JsonObject>();
  vm["name"] = "vm";
  vm["description"] = "Manage VMs on Proxmox";
  struct Sub { const char* name; const char* desc; bool start; };
  const Sub subs[] = {{"start", "Start a machine", true}, {"stop", "Shut down a machine", false}};
  for (const auto& s : subs) {
    JsonObject sc = vm["options"].add<JsonObject>();
    sc["name"] = s.name; sc["description"] = s.desc; sc["type"] = 1;
    JsonObject p = sc["options"].add<JsonObject>();
    p["name"] = "vmid"; p["description"] = "Which machine"; p["type"] = 4; p["required"] = true;
    for (const auto& m : MACHINES) {
      if (!(s.start ? m.allowStart : m.allowStop)) continue;
      JsonObject ch = p["choices"].add<JsonObject>();
      ch["name"] = String(m.alias) + " (" + m.id + ")";
      ch["value"] = m.id;
    }
  }
#endif

  String body; serializeJson(doc, body);
  String resp;
  if (rest("PUT", "/api/v10/applications/" + String(DISCORD_APP_ID) + "/guilds/" +
           String(DISCORD_GUILD_ID) + "/commands", body, &resp))
    Serial.println("[Discord] slash commands registered ✔");
}
