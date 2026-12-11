#include "telegram_bot.h"
#include "config.h"
#include "ca_roots.h"
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <UniversalTelegramBot.h>

static WiFiClientSecure tgClient;
static UniversalTelegramBot bot(TELEGRAM_BOT_TOKEN, tgClient);

void TelegramCtl::begin() {
#if TG_VERIFY_TLS
  tgClient.setCACert(CA_ROOTS_PEM);  // api.telegram.org chain roots are in the bundle
#else
  tgClient.setInsecure();
#endif
}

void TelegramCtl::poll() {
  unsigned long now = millis();
  if (now - _lastPoll < TG_POLL_MS) return;
  _lastPoll = now;
  if (WiFi.status() != WL_CONNECTED) return;

  int n = bot.getUpdates(bot.last_message_received + 1);
  for (int i = 0; i < n; i++) {
    telegramMessage& m = bot.messages[i];
    if (_handler) _handler(m.chat_id, m.text, m.from_name);
  }
}

bool TelegramCtl::sendTo(const String& chatId, const String& msg) {
  if (WiFi.status() != WL_CONNECTED) return false;
  return bot.sendMessage(chatId, msg);
}
