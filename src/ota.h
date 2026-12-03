/*
 * ota.h
 *
 * Firmware updates:
 *   - upload a .bin from the settings page (POST /update)
 *   - check the GitHub repository's latest release and install the asset matching this
 *     build variant: truetick-<FIRMWARE_VARIANT>.bin (e.g. truetick-std.bin)
 *   - optional daily automatic check after a successful time sync
 *
 * Before restarting into new firmware the clock pauses the ULP briefly and saves the hand
 * position, so it carries on from the right place.
 *
 * Note: HTTPS connections to GitHub are encrypted but the server certificate is not
 * verified (no CA bundle in this framework build), so updates trust the network path.
 *
 * Included from espclock4.cpp.
 */

#pragma once

#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <Update.h>

#ifndef GITHUB_REPO
#define GITHUB_REPO ""
#endif

static char ota_latest[24] = "";      // latest release version seen (without leading v)
static char ota_asset_url[256] = "";  // download URL of the matching asset
static char ota_state[96] = "";       // human readable result of the last check/install

// Compare dotted versions numerically: "4.10.0" > "4.9.2". Non-numeric suffixes are ignored.
static int version_cmp(const char* a, const char* b) {
  while (*a || *b) {
    long x = strtol(a, (char**)&a, 10), y = strtol(b, (char**)&b, 10);
    if (x != y) return x < y ? -1 : 1;
    while (*a && *a != '.') a++;
    while (*b && *b != '.') b++;
    if (*a == '.') a++;
    if (*b == '.') b++;
  }
  return 0;
}

static bool valid_repo(const char* r) {
  const char* slash = strchr(r, '/');
  if (!slash || slash == r || !slash[1] || strchr(slash + 1, '/')) return false;
  for (const char* p = r; *p; p++) if (!isalnum((unsigned char)*p) && !strchr("-_./", *p)) return false;
  return strncmp(r, "your-github-name/", 17) != 0;
}

// Ask GitHub for the latest release. Returns true if a newer version with a matching asset exists.
bool ota_check(const char* repo) {
  ota_latest[0] = ota_asset_url[0] = 0;
  if (!valid_repo(repo)) { strlcpy(ota_state, "Set the GitHub repository first", sizeof(ota_state)); return false; }
  if (!WiFi.isConnected()) { strlcpy(ota_state, "No WiFi", sizeof(ota_state)); return false; }
  WiFiClientSecure client;
  client.setInsecure();
  HTTPClient http;
  String url = String("https://api.github.com/repos/") + repo + "/releases/latest";
  if (!http.begin(client, url)) { strlcpy(ota_state, "Can't reach GitHub", sizeof(ota_state)); return false; }
  http.setUserAgent("TrueTick-clock");
  http.useHTTP10(true);   // HTTP/1.1 replies arrive chunked, and the JSON parser reads the raw stream
  http.addHeader("Accept", "application/vnd.github+json");
  http.setTimeout(10000);
  int rc = http.GET();
  if (rc != 200) {
    debug("ota_check(): GET %s -> %d (%s)", url.c_str(), rc, http.errorToString(rc).c_str());
    if (rc == 404) snprintf(ota_state, sizeof(ota_state), "No releases found in %s", repo);
    else snprintf(ota_state, sizeof(ota_state), "GitHub error %d", rc);
    http.end();
    return false;
  }
  StaticJsonDocument<128> filter;
  filter["tag_name"] = true;
  filter["assets"][0]["name"] = true;
  filter["assets"][0]["browser_download_url"] = true;
  DynamicJsonDocument doc(4096);
  DeserializationError err = deserializeJson(doc, http.getStream(), DeserializationOption::Filter(filter));
  http.end();
  if (err) { snprintf(ota_state, sizeof(ota_state), "Bad reply from GitHub (%s)", err.c_str()); return false; }
  const char* tag = doc["tag_name"] | "";
  strlcpy(ota_latest, tag[0] == 'v' || tag[0] == 'V' ? tag + 1 : tag, sizeof(ota_latest));
  String want = String("truetick-") + FIRMWARE_VARIANT + ".bin";
  for (JsonObject a : doc["assets"].as<JsonArray>()) {
    if (want == (const char*)(a["name"] | "")) strlcpy(ota_asset_url, a["browser_download_url"] | "", sizeof(ota_asset_url));
  }
  if (!ota_latest[0]) { strlcpy(ota_state, "Latest release has no version tag", sizeof(ota_state)); return false; }
  if (version_cmp(ota_latest, FIRMWARE_VERSION) <= 0) {
    snprintf(ota_state, sizeof(ota_state), "Up to date (latest release is %s)", ota_latest);
    return false;
  }
  if (!ota_asset_url[0]) {
    snprintf(ota_state, sizeof(ota_state), "Release %s has no %s", ota_latest, want.c_str());
    return false;
  }
  snprintf(ota_state, sizeof(ota_state), "Version %s is available", ota_latest);
  debug("ota_check(): %s -> %s", FIRMWARE_VERSION, ota_asset_url);
  return true;
}

// Pause the hands, save their position, and restart (RTC watchdog reset: reliable ULP restart)
void restart_keeping_hands() {
  _set(VAR_PAUSE_CLOCK, 1);   // stop ticking so the saved position is exact
  delay(300);
  _set(VAR_JOG, 0);
  save_config();
  debug("restart_keeping_hands(): restarting");
  rtc_reset();
}

// Download and install the asset found by ota_check(). Restarts on success; returns false on failure.
bool ota_install() {
  if (!ota_asset_url[0]) { strlcpy(ota_state, "Check for updates first", sizeof(ota_state)); return false; }
  WiFiClientSecure client;
  client.setInsecure();
  HTTPClient http;
  if (!http.begin(client, ota_asset_url)) { strlcpy(ota_state, "Can't reach GitHub", sizeof(ota_state)); return false; }
  http.setUserAgent("TrueTick-clock");
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);   // release assets redirect to a download host
  http.setTimeout(15000);
  int rc = http.GET();
  int len = http.getSize();
  debug("ota_install(): GET -> %d, %d bytes, free heap %u", rc, len, (unsigned)ESP.getFreeHeap());
  if (rc != 200 || len <= 0) {
    snprintf(ota_state, sizeof(ota_state), "Download failed (HTTP %d)", rc);
    http.end();
    return false;
  }
  snprintf(ota_state, sizeof(ota_state), "Installing %s...", ota_latest);
  debug("ota_install(): %d bytes", len);
  if (!Update.begin(len, U_FLASH)) {
    snprintf(ota_state, sizeof(ota_state), "Not enough space for update (%d bytes)", len);
    http.end();
    return false;
  }
  // Copy by hand rather than Update.writeStream(): progress on the page, and a stalled download gives up
  // after 20 s without data instead of hanging the clock
  // WiFi modem sleep holds the download to about 2 KB/s (10 minutes for a release). Leave the CPU clock
  // alone: changing it while WiFi is connected drops the connection
  bool was_sleep = WiFi.getSleep();
  WiFi.setSleep(false);
  WiFiClient* stream = http.getStreamPtr();
  static uint8_t buf[2048];
  size_t written = 0;
  uint32_t last_data = millis();
  int last_pct = -1;
  const char* fail = nullptr;
  while (written < (size_t)len) {
    size_t avail = stream->available();
    if (avail) {
      size_t n = stream->readBytes(buf, min(avail, sizeof(buf)));
      if (n == 0) continue;
      if (Update.write(buf, n) != n) { fail = Update.errorString(); break; }
      written += n;
      last_data = millis();
      int pct = (int)(written * 100 / len);
      if (pct != last_pct && pct % 5 == 0) {
        last_pct = pct;
        snprintf(ota_state, sizeof(ota_state), "Installing %s: %d%%", ota_latest, pct);
        debug("ota_install(): %u of %d bytes", (unsigned)written, len);
      }
    } else if (!stream->connected()) {
      fail = "connection closed"; break;
    } else if (millis() - last_data > 20000) {
      fail = "download stalled"; break;
    } else {
      delay(2);
    }
  }
  http.end();
  WiFi.setSleep(was_sleep);
  if (!fail && !Update.end(true)) fail = Update.errorString();
  if (fail) {
    debug("ota_install(): failed at %u of %d bytes: %s", (unsigned)written, len, fail);
    snprintf(ota_state, sizeof(ota_state), "Update failed at %d%%: %s", (int)(written * 100 / len), fail);
    Update.abort();
    return false;
  }
  snprintf(ota_state, sizeof(ota_state), "Installed %s, restarting", ota_latest);
  restart_keeping_hands();
  return true;
}
