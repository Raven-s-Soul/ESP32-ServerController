// Minimal Discord gateway client for ESP32 (WebSocket + REST),
// written on top of Links2004/arduinoWebSockets.
// Supports: connect w/ cert pinning to root CAs, heartbeat, slash-command
// interactions, deferred responses, channel messages, command registration.
#pragma once
#include <Arduino.h>
#include <ArduinoJson.h>
#include <WebSocketsClient.h>
#include <vector>
#include <functional>

struct DiscordInteraction {
  String id, token, name;
  String guildId, channelId, userId, userName;
  std::vector<String> roles;
  String subName;          // subcommand name (e.g. "start")
  long   intValue = -1;    // resolved integer option (vmid)
  bool hasRole(const String& role) const;
};

class DiscordGateway {
public:
  using Handler = std::function<void(const DiscordInteraction&)>;

  void begin(Handler h);
  void poll();
  bool ready() const { return _state == ST_READY; }
  void onReady(std::function<void()> fn)  { _onReady = fn; }
  void onFatal(std::function<void()> fn)  { _onFatal = fn; }

  // REST helpers:
  bool respondText(const String& id, const String& token, const String& content, bool ephemeral);
  bool deferResponse(const String& id, const String& token);
  bool deferUpdate(const String& id, const String& token, const String& content);
  bool sendChannel(const String& channelId, const String& content);

private:
  enum State { ST_DOWN, ST_WAIT_HELLO, ST_WAIT_READY, ST_READY };
  State _state = ST_DOWN;
  WebSocketsClient _ws;
  Handler _handler;
  std::function<void()> _onReady, _onFatal;

  long _seq = -1;
  unsigned long _hbInterval = 0, _lastHb = 0, _lastIdentify = 0;
  bool _hbAcked = true, _fatal = false, _announced = false, _identifyPending = false;
  int  _failures = 0;

  void onEvent(WStype_t type, uint8_t* payload, size_t len);
  void handleText(uint8_t* payload, size_t len);
  void identify();
  void heartbeat();
  void registerCommands();
  bool rest(const char* method, const String& path, const String& body, String* out = nullptr);
  static void parseInteraction(JsonVariantConst d, DiscordInteraction& di);
};
