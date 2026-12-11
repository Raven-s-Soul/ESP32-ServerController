#pragma once
#include <Arduino.h>
#include <functional>

class TelegramCtl {
public:
  using MsgFn = std::function<void(const String& chatId, const String& text, const String& fromName)>;
  void begin();
  void poll();
  bool sendTo(const String& chatId, const String& msg);
  void onMessage(MsgFn fn) { _handler = fn; }
private:
  MsgFn _handler;
  unsigned long _lastPoll = 0;
};

// Permission lookup lives in acl.h (flash-backed, runtime-editable).
