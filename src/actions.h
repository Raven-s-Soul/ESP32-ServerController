#pragma once
#include <Arduino.h>
#include <functional>
#include <vector>

// A command request coming from any transport (Telegram/Discord).
struct Requester {
  uint8_t transport = 2;          // 0=Telegram, 1=Discord, 2=internal
  String  dest;                   // long-term destination: chat id / channel id
  std::function<bool(const String&)> reply;  // immediate reply path (may use interaction token)
};

// Long-term senders, wired by main.cpp at setup:
using SenderFn = std::function<bool(const String& dest, const String& msg)>;
extern SenderFn sendTelegram;
extern SenderFn sendDiscord;

void actWake(const Requester& r);
void actStatus(const Requester& r);
void actPing(const Requester& r);
void actVm(const Requester& r, int id, bool start);   // id must be in MACHINES
String machineListText();

// Non-blocking boot tracker, call from loop():
void bootTrackerTick();
