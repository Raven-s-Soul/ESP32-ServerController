#include "proxmox.h"
#include "config.h"
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>

int proxmoxAction(int id, const char* kind, const char* action) {
  if (WiFi.status() != WL_CONNECTED) return 0;
  const char* api = (!strcmp(kind, "lxc")) ? "lxc" : "qemu";
  WiFiClientSecure client;
  client.setInsecure();   // Proxmox uses a self-signed cert; fine on the LAN
  HTTPClient http;
  String url = String("https://") + PROXMOX_HOST + ":" + PROXMOX_PORT +
               "/api2/json/nodes/" + PROXMOX_NODE + "/" + api + "/" + id + "/status/" + action;
  if (!http.begin(client, url)) return 0;
  http.addHeader("Authorization", PROXMOX_API_TOKEN);
  http.addHeader("Content-Type", "application/json");
  http.setTimeout(10000);
  int code = http.POST("{}");
  String body = http.getString();
  http.end();
  Serial.printf("[PVE] %s %s %d -> HTTP %d\n", api, action, id, code);
  if (code != 200 && code != 201 && body.length()) Serial.println(body);
  return code;
}
