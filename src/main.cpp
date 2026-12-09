#include <Arduino.h>
#include <WiFi.h>
#include <WiFiMulti.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <TJpg_Decoder.h>
#include <TFT_eSPI.h>
#include <Preferences.h>

// -------------------------------------------------------------
// SPOTIFY DECK - STANDALONE BAG CHARM EDITION
// Connects directly to Phone Hotspot / Wi-Fi
// Downloads song metadata & real album art from Spotify Web API
// -------------------------------------------------------------

TFT_eSPI tft = TFT_eSPI();
WiFiMulti wifiMulti;
WiFiClientSecure secureClient;
Preferences prefs;

// Hardware Push Button Pins
#define PIN_BOOT_BTN   0   // On-board BOOT button: Play / Pause toggle
#define PIN_BTN_NEXT   13  // Next track
#define PIN_BTN_PREV   14  // Prev track

// Apple / iOS Dark Palette (RGB565)
#define COLOR_BG            0x2124  // #202024 Deep Charcoal / Slate
#define COLOR_CARD_BG       0x2945  // #2C2C30 Card
#define COLOR_TEXT_WHITE    0xFFFF  // Crisp White
#define COLOR_TEXT_MUTED    0x8C71  // #8E8E93 iOS Secondary Grey
#define COLOR_BAR_BG        0x39E7  // #3A3A3C Progress bar background
#define COLOR_BAR_FILL      0xE71C  // #E5E5EA Bright Silver / White
#define COLOR_SPOTIFY_GREEN 0x1DB9  // Spotify Accent Green

// Layout (Landscape 320 x 240) for the 2.4-inch ST7789 TFT
#define SCREEN_W 320
#define SCREEN_H 240

// Album artwork on the left
#define ART_SIZE 156
#define ART_X 16
#define ART_Y 42
#define ART_RADIUS 8

// Track information and controls on the right
#define RIGHT_X 190
#define RIGHT_W (SCREEN_W - RIGHT_X - 12)
#define RIGHT_CX (RIGHT_X + RIGHT_W / 2)

// Status line (shown between the controls and the progress bar)
#define STATUS_Y 158

// Track State
struct TrackState {
  String title = "Not Playing";
  String artist = "Waiting";
  String album = "";
  String artUrl = "";
  int durationSec = 240;
  int progressSec = 0;
  bool isPlaying = false;
  bool hasArt = false;
  uint8_t artJpgScale = 2;
  uint32_t lastLocalTick = 0;
} track;

// Button debounce
unsigned long lastBootPress = 0;
unsigned long lastNextPress = 0;
unsigned long lastPrevPress = 0;
const unsigned long DEBOUNCE_MS = 400;

// Marquee scroll
int titleScrollOffset = 0;
unsigned long lastScrollTime = 0;
int scrollPauseCount = 0;
const int TITLE_WINDOW_CHARS = 14;

// Spotify API State
String accessToken = "";
unsigned long tokenExpiresAt = 0;
const unsigned long POLL_INTERVAL_MS = 2000; // Poll Spotify every 2 seconds
unsigned long nextPollAt = 0;                // Scheduled time for the next poll
unsigned long artRetryAt = 0;                // Earliest time to retry a failed artwork download
bool noDevice = false;                       // True when Spotify reports no active device
bool wifiWasUp = false;                      // Tracks Wi-Fi state changes

// TJpg_Decoder output callback
bool tft_output(int16_t x, int16_t y, uint16_t w, uint16_t h, uint16_t* bitmap) {
  if (y >= tft.height()) return 0;
  tft.pushImage(x, y, w, h, bitmap);
  return 1;
}

// Clip the 4 corners of the album art to make it smoothly rounded
void roundArtworkCorners() {
  int x = ART_X;
  int y = ART_Y;
  int s = ART_SIZE;
  int r = ART_RADIUS;

  tft.fillRect(x, y, r, 1, COLOR_BG);
  tft.fillRect(x, y + 1, r - 1, 1, COLOR_BG);
  tft.fillRect(x, y + 2, r - 2, 1, COLOR_BG);
  tft.fillRect(x, y + 3, r - 3, 1, COLOR_BG);

  tft.fillRect(x + s - r, y, r, 1, COLOR_BG);
  tft.fillRect(x + s - r + 1, y + 1, r - 1, 1, COLOR_BG);
  tft.fillRect(x + s - r + 2, y + 2, r - 2, 1, COLOR_BG);
  tft.fillRect(x + s - r + 3, y + 3, r - 3, 1, COLOR_BG);

  tft.fillRect(x, y + s - 1, r, 1, COLOR_BG);
  tft.fillRect(x, y + s - 2, r - 1, 1, COLOR_BG);
  tft.fillRect(x, y + s - 3, r - 2, 1, COLOR_BG);
  tft.fillRect(x, y + s - 4, r - 3, 1, COLOR_BG);

  tft.fillRect(x + s - r, y + s - 1, r, 1, COLOR_BG);
  tft.fillRect(x + s - r + 1, y + s - 2, r - 1, 1, COLOR_BG);
  tft.fillRect(x + s - r + 2, y + s - 3, r - 2, 1, COLOR_BG);
  tft.fillRect(x + s - r + 3, y + s - 4, r - 3, 1, COLOR_BG);
}

// Draw default sleek placeholder art (vinyl record)
void drawDefaultArtwork() {
  tft.fillRoundRect(ART_X, ART_Y, ART_SIZE, ART_SIZE, ART_RADIUS, COLOR_CARD_BG);

  int cx = ART_X + ART_SIZE / 2;
  int cy = ART_Y + ART_SIZE / 2;
  tft.fillCircle(cx, cy, 48, 0x18C3);
  tft.drawCircle(cx, cy, 48, 0x31E7);
  tft.drawCircle(cx, cy, 30, 0x2124);
  tft.fillCircle(cx, cy, 12, 0x8C71);
  tft.fillCircle(cx, cy, 4, TFT_BLACK);
}

// Draw top icons (Subtle speaker & Wi-Fi indicator)
void drawTopIcons() {
  tft.fillRect(RIGHT_X, 8, RIGHT_W + 4, 24, COLOR_BG);
  tft.setTextColor(COLOR_TEXT_MUTED, COLOR_BG);
  tft.drawString("NOW PLAYING", RIGHT_X, 14, 1);

  // Speaker icon
  int sx = 276;
  int sy = 14;
  tft.fillRect(sx, sy + 2, 3, 4, COLOR_TEXT_MUTED);
  tft.fillTriangle(sx + 3, sy + 2, sx + 3, sy + 5,
                   sx + 6, sy + 1, COLOR_TEXT_MUTED);
  tft.fillTriangle(sx + 3, sy + 5, sx + 6, sy + 1,
                   sx + 6, sy + 6, COLOR_TEXT_MUTED);
  tft.drawPixel(sx + 8, sy + 2, COLOR_TEXT_MUTED);
  tft.drawPixel(sx + 8, sy + 3, COLOR_TEXT_MUTED);
  tft.drawPixel(sx + 8, sy + 4, COLOR_TEXT_MUTED);
  tft.drawPixel(sx + 8, sy + 5, COLOR_TEXT_MUTED);

  // Wi-Fi indicator
  int wx = 298;
  int wy = 14;
  uint16_t wifiCol = (WiFi.status() == WL_CONNECTED)
                       ? COLOR_SPOTIFY_GREEN
                       : COLOR_TEXT_MUTED;
  tft.fillCircle(wx + 2, wy + 5, 2, wifiCol);
  tft.drawCircle(wx + 2, wy + 5, 4, wifiCol);
}

// Draw a string centred in the right-hand column
void drawCenteredLine(const String& s, int y, uint8_t font) {
  int tw = tft.textWidth(s, font);
  int tx = RIGHT_CX - (tw / 2);
  if (tx < RIGHT_X) tx = RIGHT_X;
  tft.drawString(s, tx, y, font);
}

// Draw Song Title (clean, centered, with marquee scrolling if long)
void drawTrackTitle() {
  String fullTitle = track.title;
  String displayTitle = fullTitle;

  if (fullTitle.length() > TITLE_WINDOW_CHARS) {
    int maxOffset = fullTitle.length() - TITLE_WINDOW_CHARS;
    int curOffset = min(titleScrollOffset, maxOffset);
    displayTitle = fullTitle.substring(curOffset,
                                       curOffset + TITLE_WINDOW_CHARS);
  }

  // Keep the title inside the right-hand column, even for wide characters.
  while (displayTitle.length() > 1 &&
         tft.textWidth(displayTitle, 2) > RIGHT_W - 8) {
    displayTitle.remove(displayTitle.length() - 1);
  }

  tft.fillRect(RIGHT_X, 44, RIGHT_W + 4, 30, COLOR_BG);
  tft.setTextColor(COLOR_TEXT_WHITE, COLOR_BG);
  drawCenteredLine(displayTitle, 50, 2);
}

// Draw Artist Name (clean, centered, muted grey)
void drawArtist() {
  tft.fillRect(RIGHT_X, 78, RIGHT_W + 4, 24, COLOR_BG);
  tft.setTextColor(COLOR_TEXT_MUTED, COLOR_BG);

  String displayArtist = track.artist;
  while (displayArtist.length() > 1 &&
         tft.textWidth(displayArtist, 2) > RIGHT_W - 8) {
    displayArtist.remove(displayArtist.length() - 1);
  }
  drawCenteredLine(displayArtist, 82, 2);
}

// Draw Media Controls: <<  || (or >)  >>
void drawControls() {
  const int cy = 139;
  tft.fillRect(RIGHT_X, cy - 16, RIGHT_W + 4, 32, COLOR_BG);

  // Previous track
  const int px = RIGHT_X + 14;
  tft.fillTriangle(px + 4, cy - 6, px + 4, cy + 6,
                   px, cy, COLOR_TEXT_WHITE);
  tft.fillTriangle(px + 10, cy - 6, px + 10, cy + 6,
                   px + 6, cy, COLOR_TEXT_WHITE);

  // Play / pause
  const int cx = RIGHT_CX;
  if (track.isPlaying) {
    tft.fillRoundRect(cx - 6, cy - 10, 4, 20, 1, COLOR_TEXT_WHITE);
    tft.fillRoundRect(cx + 3, cy - 10, 4, 20, 1, COLOR_TEXT_WHITE);
  } else {
    tft.fillTriangle(cx - 5, cy - 10, cx - 5, cy + 10,
                     cx + 10, cy, COLOR_TEXT_WHITE);
  }

  // Next track
  const int nx = RIGHT_X + RIGHT_W - 20;
  tft.fillTriangle(nx, cy - 6, nx, cy + 6,
                   nx + 5, cy, COLOR_TEXT_WHITE);
  tft.fillTriangle(nx + 6, cy - 6, nx + 6, cy + 6,
                   nx + 11, cy, COLOR_TEXT_WHITE);
}

// Format seconds into M:SS or -M:SS
String formatTime(int sec, bool negative = false) {
  if (sec < 0) sec = 0;
  int m = sec / 60;
  int s = sec % 60;
  char buf[10];
  if (negative) {
    snprintf(buf, sizeof(buf), "-%d:%02d", m, s);
  } else {
    snprintf(buf, sizeof(buf), "%d:%02d", m, s);
  }
  return String(buf);
}

// Draw Progress Bar and Timers (Elapsed & -Remaining)
void drawProgress() {
  const int barX = RIGHT_X + 5;
  const int barY = 184;
  const int barW = RIGHT_W - 10;
  const int barH = 5;

  tft.fillRoundRect(barX, barY, barW, barH, 2, COLOR_BAR_BG);

  if (track.durationSec > 0) {
    int fillW = (track.progressSec * barW) / track.durationSec;
    if (fillW > barW) fillW = barW;
    if (fillW > 0) {
      tft.fillRoundRect(barX, barY, fillW, barH, 2, COLOR_BAR_FILL);
    }
  }

  tft.fillRect(barX - 2, 194, barW + 6, 18, COLOR_BG);
  tft.setTextColor(COLOR_TEXT_MUTED, COLOR_BG);
  tft.drawString(formatTime(track.progressSec), barX, 197, 1);

  int remainSec = track.durationSec - track.progressSec;
  if (remainSec < 0) remainSec = 0;

  String remStr = formatTime(remainSec, true);
  int rw = tft.textWidth(remStr, 1);
  tft.drawString(remStr, barX + barW - rw, 197, 1);
}

// Draw the "No device connected / Searching..." status line
void drawStatus() {
  tft.fillRect(RIGHT_X, STATUS_Y, RIGHT_W + 4, 22, COLOR_BG);
  if (!noDevice) return;

  tft.setTextColor(COLOR_TEXT_MUTED, COLOR_BG);
  drawCenteredLine("No device connected", STATUS_Y, 1);
  drawCenteredLine("Searching...", STATUS_Y + 11, 1);
}

// Turn the no-device state on or off, redrawing only when it changes
void setNoDevice(bool value) {
  if (noDevice == value) return;
  noDevice = value;
  drawStatus();
}

// Render complete standby / player UI
void renderFullUI() {
  tft.fillScreen(COLOR_BG);
  if (!track.hasArt) {
    drawDefaultArtwork();
  }
  drawTopIcons();
  titleScrollOffset = 0;
  scrollPauseCount = 0;
  drawTrackTitle();
  drawArtist();
  drawControls();
  drawStatus();
  drawProgress();
}

// Download JPEG album art from URL and draw on screen.
// Returns true on success. On failure the placeholder is drawn.
bool downloadAndDrawArtwork(const String& url) {
  if (url.length() == 0) {
    track.hasArt = false;
    drawDefaultArtwork();
    return true;
  }

  Serial.println("[Art] Downloading JPEG: " + url);
  HTTPClient http;
  http.setTimeout(8000);
  http.setUserAgent("ESP32-SpotifyDeck/1.0");
  http.begin(secureClient, url);
  int httpCode = http.GET();

  bool ok = false;

  if (httpCode == 200) {
    int len = http.getSize();
    if (len > 0 && len < 48000) {
      uint8_t* buf = (uint8_t*)malloc(len);
      if (buf) {
        WiFiClient* stream = http.getStreamPtr();
        int bytesRead = 0;
        unsigned long startWait = millis();
        while (bytesRead < len && (millis() - startWait < 4000)) {
          if (stream->available()) {
            int r = stream->readBytes((char*)(buf + bytesRead), len - bytesRead);
            if (r > 0) bytesRead += r;
          } else {
            delay(5);
          }
        }

        if (bytesRead >= len) {
          tft.fillRoundRect(ART_X, ART_Y, ART_SIZE, ART_SIZE, ART_RADIUS, COLOR_CARD_BG);
          TJpgDec.setJpgScale(track.artJpgScale);
          TJpgDec.drawJpg(ART_X + 3, ART_Y + 3, buf, len);
          roundArtworkCorners();
          ok = true;
          Serial.println("[Art] Successfully rendered album cover!");
        } else {
          Serial.printf("[Art] Incomplete read: %d of %d bytes\n", bytesRead, len);
        }
        free(buf);
      }
    } else {
      Serial.printf("[Art] Unsupported size: %d bytes\n", len);
    }
  } else {
    Serial.printf("[Art] Failed, HTTP: %d\n", httpCode);
  }
  http.end();

  track.hasArt = ok;
  if (!ok) drawDefaultArtwork();
  return ok;
}

// Load stored bearer token from NVS flash (no hardcoded credentials)
bool loadStoredToken() {
  prefs.begin("charm", true);
  String tok = prefs.getString("tok", "");
  prefs.end();
  if (tok.length() > 0) {
    accessToken = tok;
    return true;
  }
  return false;
}

// Poll Spotify currently playing endpoint
void pollSpotify() {
  if (WiFi.status() != WL_CONNECTED) return;

  if (accessToken.length() == 0 && !loadStoredToken()) {
    return;
  }

  HTTPClient http;
  http.setTimeout(8000);
  http.setUserAgent("ESP32-SpotifyDeck/1.0");
  http.begin(secureClient, "https://api.spotify.com/v1/me/player");
  http.addHeader("Authorization", "Bearer " + accessToken);

  int httpCode = http.GET();

  if (httpCode == 204) {
    // Nothing currently playing
    http.end();
    if (track.title != "Not Playing") {
      track.title = "Not Playing";
      track.artist = "Waiting";
      track.isPlaying = false;
      track.hasArt = false;
      track.artUrl = "";
      renderFullUI();
    }
    return;
  }

  if (httpCode == 200) {
    WiFiClient* stream = http.getStreamPtr();
    JsonDocument doc;
    JsonDocument filter;
    filter["is_playing"] = true;
    filter["progress_ms"] = true;
    filter["item"]["name"] = true;
    filter["item"]["duration_ms"] = true;
    filter["item"]["artists"][0]["name"] = true;
    filter["item"]["album"]["name"] = true;
    filter["item"]["album"]["images"][2]["url"] = true;
    filter["item"]["album"]["images"][1]["url"] = true;
    filter["item"]["album"]["images"][0]["url"] = true;

    DeserializationError err = deserializeJson(doc, *stream, DeserializationOption::Filter(filter));

    // Release the shared TLS connection before any artwork download
    http.end();

    if (!err) {
      setNoDevice(false);

      String newTitle = doc["item"]["name"] | "Unknown Track";
      String newArtist = doc["item"]["artists"][0]["name"] | "Unknown Artist";
      String newAlbum = doc["item"]["album"]["name"] | "";
      int newDuration = (doc["item"]["duration_ms"] | 240000) / 1000;
      int newProgress = (doc["progress_ms"] | 0) / 1000;
      bool newIsPlaying = doc["is_playing"] | false;

      // Prefer Spotify's 300x300 image and decode it to about 150x150.
      // Fall back to 640x640 (scale 4) or 64x64 (scale 1) when needed.
      String newArtUrl = "";
      uint8_t newArtScale = 2;

      if (doc["item"]["album"]["images"][1]["url"]) {
        newArtUrl = doc["item"]["album"]["images"][1]["url"].as<String>();
        newArtScale = 2;
      } else if (doc["item"]["album"]["images"][0]["url"]) {
        newArtUrl = doc["item"]["album"]["images"][0]["url"].as<String>();
        newArtScale = 4;
      } else if (doc["item"]["album"]["images"][2]["url"]) {
        newArtUrl = doc["item"]["album"]["images"][2]["url"].as<String>();
        newArtScale = 1;
      }

      bool trackChanged = (newTitle != track.title || newArtist != track.artist);
      bool artChanged = (newArtUrl != track.artUrl);
      bool stateChanged = (newIsPlaying != track.isPlaying);

      track.title = newTitle;
      track.artist = newArtist;
      track.album = newAlbum;
      track.durationSec = newDuration;
      track.progressSec = newProgress;
      track.isPlaying = newIsPlaying;
      track.lastLocalTick = millis();

      if (trackChanged) {
        Serial.printf("[Track] '%s' - %s\n", track.title.c_str(), track.artist.c_str());
        titleScrollOffset = 0;
        scrollPauseCount = 0;
        drawTrackTitle();
        drawArtist();
        drawControls();
        drawProgress();
      } else {
        if (stateChanged) drawControls();
        drawProgress();
      }

      // Artwork is handled separately from the text so a failed download
      // is retried on a later poll (after a short delay), not dropped.
      if (artChanged && millis() >= artRetryAt) {
        track.artUrl = newArtUrl;
        track.artJpgScale = newArtScale;
        if (!downloadAndDrawArtwork(newArtUrl)) {
          track.artUrl = "";            // Forces a retry on the next poll
          artRetryAt = millis() + 5000; // Wait 5 s before retrying
        }
      }
    }
    return;
  }

  // Any other status: close the connection, then handle the error
  http.end();

  if (httpCode == 401) {
    Serial.println("[Spotify] 401 unauthorized");
  } else {
    Serial.printf("[Spotify] Poll response: %d\n", httpCode);
  }
}

// Send a playback command once and return the HTTP status
int doSpotifyRequest(const char* method, const String& url) {
  HTTPClient http;
  http.setTimeout(5000);
  http.setUserAgent("ESP32-SpotifyDeck/1.0");
  http.begin(secureClient, url);
  http.addHeader("Authorization", "Bearer " + accessToken);
  http.addHeader("Content-Length", "0"); // Spotify rejects bodiless PUT/POST without it

  int code = (strcmp(method, "PUT") == 0) ? http.PUT("") : http.POST("");
  http.end();
  return code;
}

// Send playback command to Spotify (play, pause, next, previous).
int sendSpotifyCommand(const char* endpoint, const char* method) {
  if (WiFi.status() != WL_CONNECTED || accessToken.length() == 0) return -1;

  String url = String("https://api.spotify.com/v1/me/player/") + endpoint;
  int code = doSpotifyRequest(method, url);

  Serial.printf("[Cmd] %s -> %d\n", endpoint, code);
  return code;
}

// After a command, poll soon so the screen catches up without blocking
void handleCommandResult(int code) {
  if (code == 404) setNoDevice(true); // Spotify: no active device
  nextPollAt = millis() + 400;
}

// Check push buttons (BOOT button on GPIO 0 toggles Play/Pause)
void checkButtons() {
  unsigned long now = millis();

  // 1. BOOT Button (GPIO 0, active LOW) -> Play/Pause
  if (digitalRead(PIN_BOOT_BTN) == LOW && now - lastBootPress > DEBOUNCE_MS) {
    lastBootPress = now;
    bool wantPlay = !track.isPlaying;
    int code = sendSpotifyCommand(wantPlay ? "play" : "pause", "PUT");
    if (code == 200 || code == 204) {
      track.isPlaying = wantPlay;
      drawControls();
    }
    handleCommandResult(code);
  }

  // 2. Next Button (GPIO 13, active LOW)
  if (digitalRead(PIN_BTN_NEXT) == LOW && now - lastNextPress > DEBOUNCE_MS) {
    lastNextPress = now;
    handleCommandResult(sendSpotifyCommand("next", "POST"));
  }

  // 3. Prev Button (GPIO 14, active LOW)
  if (digitalRead(PIN_BTN_PREV) == LOW && now - lastPrevPress > DEBOUNCE_MS) {
    lastPrevPress = now;
    handleCommandResult(sendSpotifyCommand("previous", "POST"));
  }
}

void setup() {
  Serial.begin(115200);

  // Configure button pins with internal pullups
  pinMode(PIN_BOOT_BTN, INPUT_PULLUP);
  pinMode(PIN_BTN_NEXT, INPUT_PULLUP);
  pinMode(PIN_BTN_PREV, INPUT_PULLUP);

  // Initialize display
  tft.init();
  tft.invertDisplay(false);
  tft.setRotation(1);  // Landscape: 320 x 240 on a 240 x 320 ST7789 panel
  tft.fillScreen(COLOR_BG);

  // Initialize TJpg_Decoder
  TJpgDec.setJpgScale(2);
  TJpgDec.setSwapBytes(true);
  TJpgDec.setCallback(tft_output);

  // Render clean Now Playing standby layout immediately
  renderFullUI();

  // Configure Wi-Fi networks from NVS storage
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false); // CRITICAL: Disable modem sleep to keep 3.3V voltage completely stable
  WiFi.setTxPower(WIFI_POWER_8_5dBm); // CRITICAL: Cap TX power to eliminate current spikes that crash TFT charge pump!
  prefs.begin("charm", true);
  String s1 = prefs.getString("s1", "");
  String p1 = prefs.getString("p1", "");
  String s2 = prefs.getString("s2", "");
  String p2 = prefs.getString("p2", "");
  prefs.end();
  if (s1.length() > 0) wifiMulti.addAP(s1.c_str(), p1.c_str());
  if (s2.length() > 0) wifiMulti.addAP(s2.c_str(), p2.c_str());
  loadStoredToken();

  // SSL Client configuration
  secureClient.setInsecure();
  secureClient.setTimeout(15);

  Serial.println("[Wi-Fi] Connecting...");
  int attempts = 0;
  while (wifiMulti.run() != WL_CONNECTED && attempts < 20) {
    delay(500);
    Serial.print(".");
    attempts++;
  }

  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("\n[Wi-Fi] Connected! IP: " + WiFi.localIP().toString());
    wifiWasUp = true;
    drawTopIcons(); // Updates Wi-Fi dot to green
    pollSpotify();
    nextPollAt = millis() + POLL_INTERVAL_MS;
  } else {
    Serial.println("\n[Wi-Fi] Still connecting in background...");
  }
}

void loop() {
  // Wi-Fi is down: freeze playback (no progress ticks, no marquee) and
  // keep retrying the connection without spamming the radio.
  if (WiFi.status() != WL_CONNECTED) {
    wifiWasUp = false;
    static unsigned long lastWifiCheck = 0;
    if (millis() - lastWifiCheck > 4000) {
      lastWifiCheck = millis();
      wifiMulti.run();
      drawTopIcons();
    }
    delay(50);
    return;
  }

  // Wi-Fi just came back: resync the timeline and poll right away
  if (!wifiWasUp) {
    wifiWasUp = true;
    track.lastLocalTick = millis();
    nextPollAt = millis();
    drawTopIcons();
  }

  unsigned long now = millis();

  // 1. Check hardware buttons
  checkButtons();

  // 2. Poll Spotify (every 2 s, or sooner after a command)
  if ((long)(now - nextPollAt) >= 0) {
    nextPollAt = now + POLL_INTERVAL_MS;
    pollSpotify();
  }

  // 3. Smooth Marquee scrolling for long titles
  if (track.isPlaying && track.title.length() > TITLE_WINDOW_CHARS) {
    if (now - lastScrollTime >= 350) {
      lastScrollTime = now;
      int maxOffset = track.title.length() - TITLE_WINDOW_CHARS;

      if (titleScrollOffset == 0 && scrollPauseCount < 4) {
        scrollPauseCount++;
      } else if (titleScrollOffset >= maxOffset && scrollPauseCount < 8) {
        scrollPauseCount++;
      } else {
        titleScrollOffset++;
        if (titleScrollOffset > maxOffset) {
          titleScrollOffset = 0;
          scrollPauseCount = 0;
        }
        drawTrackTitle();
      }
    }
  }

  // 4. Local timeline interpolation (ticks progress every 1s when playing)
  if (track.isPlaying) {
    if (now - track.lastLocalTick >= 1000) {
      track.lastLocalTick = now;
      if (track.progressSec < track.durationSec) {
        track.progressSec++;
        drawProgress();
      }
    }
  }

  delay(20);
}
