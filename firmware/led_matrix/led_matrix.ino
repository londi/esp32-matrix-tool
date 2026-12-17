// LED-Matrix Animator – Firmware für Waveshare ESP32-S3-Matrix (8x8 WS2812B an GPIO14)
//
// - Verbindet sich per WiFiManager mit dem WLAN (Einrichtungs-Hotspot "LED-Matrix-Setup")
// - Liefert die Web-App unter http://matrix.local aus
// - Spielt Animationen (LittleFS), berechnete Effekte und Playlists ab
// - Live-Vorschau aus dem Editor, Nachtmodus per NTP-Zeit
// - BOOT-Taste 5 s halten: WLAN-Zugangsdaten löschen und neu starten
//
// Animationsformat (.bin, little endian):
//   0  "LMA1"          Magic
//   4  uint8  fps      1..60
//   5  uint8  reserved
//   6  uint16 frames   1..MAX_FRAMES
//   8  char[32] name   UTF-8, mit 0 aufgefüllt
//   40 frames * 64 * RGB, zeilenweise von oben links
//
// Wiedergabe-Eintrag (eine Textzeile, auch Zeilenformat der Playlist):
//   a <animations-id> [sekunden]
//   e <effekt> <rrggbb> <tempo 1-10> [sekunden]

#include <WiFi.h>
#include <WebServer.h>
#include <ESPmDNS.h>
#include <LittleFS.h>
#include <Preferences.h>
#include <WiFiManager.h>
#include <Adafruit_NeoPixel.h>
#include <time.h>
#include "types.h"
#include "web_index.h"

constexpr uint8_t LED_PIN = 14;
constexpr uint8_t BOOT_BUTTON = 0;
constexpr uint16_t NUM_LEDS = 64;
// Waveshare warnt: zu hohe Helligkeit überhitzt das Board. Harte Obergrenze.
constexpr uint8_t MAX_BRIGHTNESS = 40;
constexpr uint8_t DEFAULT_BRIGHTNESS = 15;
constexpr uint16_t MAX_FRAMES = 600;
constexpr size_t FRAME_BYTES = NUM_LEDS * 3;
constexpr size_t HEADER_BYTES = 40;
constexpr size_t MAX_FILE_BYTES = HEADER_BYTES + MAX_FRAMES * FRAME_BYTES;
constexpr uint8_t MAX_PLAYLIST = 32;
constexpr uint16_t MAX_ITEM_SECONDS = 3600;
constexpr uint32_t EFFECT_INTERVAL_MS = 33;
constexpr uint32_t LIVE_TIMEOUT_MS = 15000;
constexpr uint32_t WIFI_RESET_HOLD_MS = 5000;
constexpr const char* HOSTNAME = "matrix";
constexpr const char* SETUP_AP = "LED-Matrix-Setup";
constexpr const char* ANIM_DIR = "/a";
constexpr const char* UPLOAD_TMP = "/upload.tmp";
constexpr const char* PLAYLIST_FILE = "/playlist.txt";
// Mitteleuropäische Zeit inkl. Sommerzeit
constexpr const char* TIMEZONE = "CET-1CEST,M3.5.0,M10.5.0/3";

// Waveshare-Board ist RGB-geordnet (nicht GRB wie üblich bei WS2812B).
Adafruit_NeoPixel strip(NUM_LEDS, LED_PIN, NEO_RGB + NEO_KHZ800);
WebServer server(80);
Preferences prefs;

// ---------- LEDs ----------

// Bildpixel → LED. Die Grundausrichtung (90° im Uhrzeigersinn, LEDs zeilenweise verdrahtet) passt
// zum Board; dazu kommt die in der Web-App gewählte Drehung (0–3 × 90° im Uhrzeigersinn).
uint8_t rotation = 0;
uint8_t ledMap[NUM_LEDS];

void updateLedMap() {
  for (uint8_t i = 0; i < NUM_LEDS; i++) {
    uint8_t x = i % 8, y = i / 8;
    for (uint8_t r = 0; r < rotation; r++) {
      uint8_t t = x;
      x = 7 - y;
      y = t;
    }
    ledMap[i] = x * 8 + (7 - y);
  }
}

uint16_t ledIndex(uint16_t i) { return ledMap[i]; }

void showFrame(const uint8_t* rgb) {
  for (uint16_t i = 0; i < NUM_LEDS; i++) {
    const uint8_t* p = rgb + i * 3;
    strip.setPixelColor(ledIndex(i), strip.gamma32(strip.Color(p[0], p[1], p[2])));
  }
  strip.show();
}

void showStatus(uint32_t color) {
  strip.clear();
  for (uint8_t y = 3; y <= 4; y++)
    for (uint8_t x = 3; x <= 4; x++) strip.setPixelColor(ledIndex(y * 8 + x), color);
  strip.show();
}

void showBlank() {
  strip.clear();
  strip.show();
}

// ---------- Wiedergabe-Einträge ----------

const char* const EFFECTS[] = {"fire", "plasma", "life", "twinkle", "rain", "breathe"};
constexpr uint8_t EFFECT_COUNT = sizeof(EFFECTS) / sizeof(EFFECTS[0]);
enum Effect : uint8_t { FIRE, PLASMA, LIFE, TWINKLE, RAIN, BREATHE };

bool validId(const String& id) {
  if (id.length() < 1 || id.length() > 24) return false;
  for (char c : id)
    if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_')) return false;
  return true;
}

bool isHexColor(const String& s) {
  if (s.length() != 6) return false;
  for (char c : s)
    if (!isxdigit((unsigned char)c)) return false;
  return true;
}

int effectIndex(const String& name) {
  for (uint8_t i = 0; i < EFFECT_COUNT; i++)
    if (name == EFFECTS[i]) return i;
  return -1;
}

bool parseItem(String line, Item& it) {
  line.trim();
  String tok[6];
  uint8_t n = 0;
  for (int pos = 0; pos < (int)line.length();) {
    int sp = line.indexOf(' ', pos);
    if (sp < 0) sp = line.length();
    if (sp > pos) {
      if (n == 6) return false;
      tok[n++] = line.substring(pos, sp);
    }
    pos = sp + 1;
  }
  it = Item();
  if (n >= 2 && n <= 3 && tok[0] == "a" && validId(tok[1])) {
    it.kind = Kind::Anim;
    it.anim = tok[1];
    if (n == 3) it.seconds = tok[2].toInt();
    return true;
  }
  if (n >= 4 && n <= 5 && tok[0] == "e") {
    int e = effectIndex(tok[1]);
    if (e < 0 || !isHexColor(tok[2])) return false;
    it.kind = Kind::Effect;
    it.effect = e;
    it.color = strtoul(tok[2].c_str(), nullptr, 16);
    it.speed = constrain(tok[3].toInt(), 1, 10);
    if (n == 5) it.seconds = tok[4].toInt();
    return true;
  }
  return false;
}

String itemLine(const Item& it) {
  if (it.kind == Kind::Anim) return "a " + it.anim;
  if (it.kind != Kind::Effect) return "";
  char buf[48];
  snprintf(buf, sizeof(buf), "e %s %06lx %u", EFFECTS[it.effect], (unsigned long)it.color, it.speed);
  return buf;
}

// ---------- Animationsdateien ----------

String animPath(const String& id) { return String(ANIM_DIR) + "/" + id + ".bin"; }

bool readHeader(File& f, AnimHeader& h) {
  uint8_t buf[HEADER_BYTES];
  if (f.read(buf, HEADER_BYTES) != HEADER_BYTES) return false;
  if (memcmp(buf, "LMA1", 4) != 0) return false;
  h.fps = buf[4];
  h.frameCount = buf[6] | (buf[7] << 8);
  memcpy(h.name, buf + 8, 32);
  h.name[32] = 0;
  if (h.fps < 1 || h.fps > 60 || h.frameCount < 1 || h.frameCount > MAX_FRAMES) return false;
  return f.size() == HEADER_BYTES + (size_t)h.frameCount * FRAME_BYTES;
}

// ---------- Wiedergabe ----------

struct {
  uint8_t fps = 0;
  uint16_t frameCount = 0;
  uint8_t* frames = nullptr;
  uint16_t pos = 0;
} anim;

Item current;                  // was gerade läuft (Kind::None = aus)
uint8_t fb[FRAME_BYTES];       // Framebuffer der Effekte
uint32_t lastTickMs = 0;       // 0 = sofort neu zeichnen
uint32_t liveUntil = 0;        // Live-Vorschau aktiv bis (0 = aus)

Item playlist[MAX_PLAYLIST];
uint8_t playlistLen = 0, playlistPos = 0;
bool playlistActive = false;
uint32_t itemStartMs = 0;

void freeAnim() {
  free(anim.frames);
  anim.frames = nullptr;
  anim.frameCount = 0;
}

bool loadAnimation(const String& id) {
  if (!validId(id)) return false;
  File f = LittleFS.open(animPath(id), "r");
  if (!f) return false;
  AnimHeader h;
  if (!readHeader(f, h)) return false;
  size_t bytes = (size_t)h.frameCount * FRAME_BYTES;
  uint8_t* frames = (uint8_t*)malloc(bytes);
  if (!frames) return false;
  if (f.read(frames, bytes) != bytes) {
    free(frames);
    return false;
  }
  freeAnim();
  anim.fps = h.fps;
  anim.frameCount = h.frameCount;
  anim.frames = frames;
  anim.pos = 0;
  return true;
}

void effectReset();

bool startItem(const Item& it) {
  if (it.kind == Kind::Anim) {
    if (!loadAnimation(it.anim)) return false;
  } else if (it.kind == Kind::Effect) {
    freeAnim();
    effectReset();
  } else {
    return false;
  }
  current = it;
  lastTickMs = 0;
  return true;
}

void stopAll() {
  playlistActive = false;
  freeAnim();
  current = Item();
  showBlank();
}

bool startPlaylistAt(uint8_t from) {
  for (uint8_t i = 0; i < playlistLen; i++) {
    uint8_t p = (from + i) % playlistLen;
    if (startItem(playlist[p])) {
      playlistPos = p;
      playlistActive = true;
      itemStartMs = millis();
      return true;
    }
  }
  stopAll();
  return false;
}

// Zeigt den aktuellen Zustand erneut an, ohne weiterzuschalten (z. B. nach Helligkeitswechsel).
void redraw() {
  if (liveUntil) return;
  if (current.kind == Kind::Anim) showFrame(anim.frames + (size_t)anim.pos * FRAME_BYTES);
  else if (current.kind == Kind::Effect) showFrame(fb);
  else showBlank();
}

// ---------- Effekte ----------

uint32_t effTick = 0;
uint8_t heat[NUM_LEDS];
uint64_t lifeCells = 0, lifePrev = 0;
uint16_t lifeGen = 0;
int8_t dropY[8];

void setPx(uint8_t i, uint32_t c) {
  fb[i * 3] = c >> 16;
  fb[i * 3 + 1] = c >> 8;
  fb[i * 3 + 2] = c;
}

uint32_t scaleColor(uint32_t c, uint8_t v) {
  return (((c >> 16 & 255) * v / 255) << 16) | (((c >> 8 & 255) * v / 255) << 8) | ((c & 255) * v / 255);
}

void fadeAll(uint8_t keep) {
  for (size_t i = 0; i < FRAME_BYTES; i++) fb[i] = fb[i] * keep >> 8;
}

uint64_t random64() { return (uint64_t)esp_random() << 32 | esp_random(); }

void lifeSeed() {
  lifeCells = random64() & (random64() | random64());  // ca. 37 % lebende Zellen
  lifePrev = 0;
  lifeGen = 0;
}

void lifeStep() {
  uint64_t next = 0;
  for (uint8_t i = 0; i < NUM_LEDS; i++) {
    int8_t x = i % 8, y = i / 8, n = 0;
    for (int8_t dy = -1; dy <= 1; dy++)
      for (int8_t dx = -1; dx <= 1; dx++)
        if ((dx || dy) && (lifeCells >> (((y + dy + 8) % 8) * 8 + (x + dx + 8) % 8) & 1)) n++;
    bool alive = lifeCells >> i & 1;
    if (n == 3 || (alive && n == 2)) next |= 1ULL << i;
  }
  // Ausgestorben, erstarrt, pendelnd oder zu alt: neu starten
  if (!next || next == lifeCells || next == lifePrev || ++lifeGen > 150) return lifeSeed();
  lifePrev = lifeCells;
  lifeCells = next;
}

void effectReset() {
  effTick = 0;
  memset(fb, 0, sizeof(fb));
  memset(heat, 0, sizeof(heat));
  for (int8_t& y : dropY) y = -(int8_t)random(0, 12);
  lifeSeed();
}

uint32_t heatColor(uint8_t t) {
  if (t < 85) return (uint32_t)(t * 3) << 16;
  if (t < 170) return 0xff0000 | (uint32_t)((t - 85) * 3) << 8;
  return 0xffff00 | (uint32_t)((t - 170) * 3);
}

void renderEffect() {
  const uint8_t s = current.speed;
  const uint32_t c = current.color;
  const bool step = effTick % (11 - s) == 0;  // Tempo 10: jeder Tick, Tempo 1: jeder 10.
  effTick++;
  switch (current.effect) {
    case FIRE:
      if (!step) break;
      for (uint8_t x = 0; x < 8; x++) {
        for (uint8_t y = 0; y < 8; y++) heat[y * 8 + x] = max(0, heat[y * 8 + x] - (int)random(0, 50));
        for (uint8_t y = 0; y < 7; y++) heat[y * 8 + x] = (heat[(y + 1) * 8 + x] * 2 + heat[min(y + 2, 7) * 8 + x]) / 3;
        heat[56 + x] = random(120, 256);
      }
      for (uint8_t i = 0; i < NUM_LEDS; i++) setPx(i, heatColor(heat[i]));
      break;
    case PLASMA: {
      float t = effTick * s * 0.006f;
      for (uint8_t i = 0; i < NUM_LEDS; i++) {
        float x = i % 8, y = i / 8;
        float v = sinf(x * 0.6f + t) + sinf(y * 0.5f - t * 1.3f) + sinf((x + y) * 0.4f + t * 0.7f);
        setPx(i, Adafruit_NeoPixel::ColorHSV((uint16_t)((v + 3) / 6 * 65535), 255, 255));
      }
      break;
    }
    case LIFE:
      if (effTick % ((11 - s) * 3) == 1) lifeStep();
      for (uint8_t i = 0; i < NUM_LEDS; i++) setPx(i, lifeCells >> i & 1 ? c : 0);
      break;
    case TWINKLE:
      fadeAll(235);
      if (random(100) < s * 3) setPx(random(NUM_LEDS), c);
      break;
    case RAIN:
      if (!step) break;
      fadeAll(150);
      for (uint8_t x = 0; x < 8; x++) {
        if (++dropY[x] > 7 + (int8_t)random(0, 3)) dropY[x] = -(int8_t)random(0, 8);
        if (dropY[x] >= 0 && dropY[x] < 8) setPx(dropY[x] * 8 + x, c);
      }
      break;
    case BREATHE: {
      float v = (sinf(effTick * s * 0.008f) + 1) / 2;
      uint32_t col = scaleColor(c, 20 + 235 * v * v);
      for (uint8_t i = 0; i < NUM_LEDS; i++) setPx(i, col);
      break;
    }
  }
}

void tick() {
  uint32_t now = millis();
  if (liveUntil) {
    if ((int32_t)(now - liveUntil) < 0) return;
    liveUntil = 0;
    lastTickMs = 0;
    if (current.kind == Kind::None) showBlank();
  }
  if (playlistActive && now - itemStartMs >= playlist[playlistPos].seconds * 1000UL)
    startPlaylistAt((playlistPos + 1) % playlistLen);

  if (current.kind == Kind::Anim) {
    if (lastTickMs) {
      if (now - lastTickMs < 1000u / anim.fps) return;
      anim.pos = (anim.pos + 1) % anim.frameCount;
    }
    lastTickMs = now ? now : 1;
    showFrame(anim.frames + (size_t)anim.pos * FRAME_BYTES);
  } else if (current.kind == Kind::Effect) {
    if (lastTickMs && now - lastTickMs < EFFECT_INTERVAL_MS) return;
    lastTickMs = now ? now : 1;
    renderEffect();
    showFrame(fb);
  }
}

// ---------- Nachtmodus & Helligkeit ----------

struct {
  bool enabled = false;
  uint16_t start = 22 * 60, end = 7 * 60;  // Minuten seit Mitternacht
  uint8_t brightness = 2;
} night;
uint8_t userBrightness = DEFAULT_BRIGHTNESS;

bool localTime(tm& t) { return getLocalTime(&t, 0); }

bool isNight() {
  tm t;
  if (!night.enabled || !localTime(t)) return false;
  uint16_t m = t.tm_hour * 60 + t.tm_min;
  return night.start < night.end ? (m >= night.start && m < night.end) : (m >= night.start || m < night.end);
}

void applyBrightness() {
  uint8_t target = isNight() ? night.brightness : userBrightness;
  if (strip.getBrightness() == target) return;
  strip.setBrightness(target);
  redraw();
}

// ---------- Persistenz ----------

void rememberMode(const String& mode) {
  if (mode.length()) prefs.putString("mode", mode);
  else prefs.remove("mode");
}

bool parsePlaylist(const String& text, Item* out, uint8_t& len) {
  len = 0;
  for (int pos = 0; pos < (int)text.length();) {
    int nl = text.indexOf('\n', pos);
    if (nl < 0) nl = text.length();
    String line = text.substring(pos, nl);
    pos = nl + 1;
    line.trim();
    if (!line.length()) continue;
    Item it;
    if (len >= MAX_PLAYLIST || !parseItem(line, it) || it.seconds < 1 || it.seconds > MAX_ITEM_SECONDS) return false;
    out[len++] = it;
  }
  return len > 0;
}

String readPlaylistFile() {
  File f = LittleFS.open(PLAYLIST_FILE, "r");
  return f ? f.readString() : String();
}

// ---------- HTTP ----------

String jsonEscape(const char* s) {
  String out;
  for (; *s; s++) {
    char c = *s;
    if (c == '"' || c == '\\') {
      out += '\\';
      out += c;
    } else if ((uint8_t)c < 0x20) {
      char buf[7];
      snprintf(buf, sizeof(buf), "\\u%04x", c);
      out += buf;
    } else {
      out += c;
    }
  }
  return out;
}

void sendError(int code, const char* msg) { server.send(code, "text/plain; charset=utf-8", msg); }
void sendOk() { server.send(200, "text/plain", "ok"); }

void handleState() {
  tm t;
  char timeBuf[8] = "";
  if (localTime(t)) strftime(timeBuf, sizeof(timeBuf), "%H:%M", &t);
  char colorBuf[8];
  snprintf(colorBuf, sizeof(colorBuf), "%06lx", (unsigned long)current.color);

  String json = "{\"brightness\":" + String(userBrightness) +
                ",\"maxBrightness\":" + String(MAX_BRIGHTNESS) +
                ",\"maxFrames\":" + String(MAX_FRAMES) +
                ",\"freeBytes\":" + String(LittleFS.totalBytes() - LittleFS.usedBytes()) +
                ",\"playing\":\"" + (current.kind == Kind::Anim ? current.anim : String()) + "\"" +
                ",\"effect\":\"" + (current.kind == Kind::Effect ? EFFECTS[current.effect] : "") + "\"" +
                ",\"effectColor\":\"" + colorBuf + "\",\"effectSpeed\":" + String(current.speed) +
                ",\"playlistActive\":" + (playlistActive ? "true" : "false") +
                ",\"playlistPos\":" + String(playlistPos) +
                ",\"live\":" + (liveUntil ? "true" : "false") +
                ",\"rotation\":" + String(rotation * 90) +
                ",\"time\":\"" + timeBuf + "\"" +
                ",\"night\":{\"enabled\":" + (night.enabled ? "true" : "false") +
                ",\"start\":" + String(night.start) + ",\"end\":" + String(night.end) +
                ",\"brightness\":" + String(night.brightness) + ",\"active\":" + (isNight() ? "true" : "false") + "}" +
                ",\"anims\":[";
  File dir = LittleFS.open(ANIM_DIR);
  bool first = true;
  for (File f = dir.openNextFile(); f; f = dir.openNextFile()) {
    String file = f.name();
    if (!file.endsWith(".bin")) continue;
    String id = file.substring(0, file.length() - 4);
    AnimHeader h;
    if (!validId(id) || !readHeader(f, h)) continue;
    if (!first) json += ',';
    first = false;
    json += "{\"id\":\"" + id + "\",\"name\":\"" + jsonEscape(h.name) + "\",\"fps\":" + String(h.fps) +
            ",\"frames\":" + String(h.frameCount) + "}";
  }
  json += "]}";
  server.send(200, "application/json", json);
}

void handleGetAnim() {
  String id = server.arg("id");
  if (!validId(id)) return sendError(400, "Ungültige ID");
  File f = LittleFS.open(animPath(id), "r");
  if (!f) return sendError(404, "Animation nicht gefunden");
  server.streamFile(f, "application/octet-stream");
}

File uploadFile;
size_t uploadBytes = 0;
bool uploadFailed = false;

void handleUploadChunk() {
  HTTPUpload& up = server.upload();
  switch (up.status) {
    case UPLOAD_FILE_START:
      uploadBytes = 0;
      uploadFile = LittleFS.open(UPLOAD_TMP, "w");
      uploadFailed = !uploadFile;
      break;
    case UPLOAD_FILE_WRITE:
      if (uploadFailed) break;
      uploadBytes += up.currentSize;
      if (uploadBytes > MAX_FILE_BYTES || uploadFile.write(up.buf, up.currentSize) != up.currentSize)
        uploadFailed = true;
      break;
    case UPLOAD_FILE_END:
    case UPLOAD_FILE_ABORTED:
      if (uploadFile) uploadFile.close();
      if (up.status == UPLOAD_FILE_ABORTED) uploadFailed = true;
      break;
  }
}

void handleUploadDone() {
  String id = server.arg("id");
  if (uploadFailed) {
    LittleFS.remove(UPLOAD_TMP);
    return sendError(507, "Upload fehlgeschlagen (zu gross oder Speicher voll)");
  }
  if (!validId(id)) {
    LittleFS.remove(UPLOAD_TMP);
    return sendError(400, "Ungültige ID");
  }
  File f = LittleFS.open(UPLOAD_TMP, "r");
  AnimHeader h;
  bool valid = f && readHeader(f, h);
  f.close();
  if (!valid) {
    LittleFS.remove(UPLOAD_TMP);
    return sendError(400, "Ungültiges Animationsformat");
  }
  String path = animPath(id);
  if (!LittleFS.rename(UPLOAD_TMP, path)) {
    LittleFS.remove(path);
    if (!LittleFS.rename(UPLOAD_TMP, path)) {
      LittleFS.remove(UPLOAD_TMP);
      return sendError(500, "Speichern fehlgeschlagen");
    }
  }
  if (current.kind == Kind::Anim && current.anim == id) startItem(current);
  sendOk();
}

// Startet einen einzelnen Eintrag (beendet eine laufende Playlist) und merkt ihn sich.
void playSingle(const Item& it) {
  playlistActive = false;
  liveUntil = 0;
  if (!startItem(it)) return sendError(404, "Animation nicht gefunden oder zu gross");
  rememberMode(itemLine(it));
  sendOk();
}

void handlePlay() {
  Item it;
  if (!parseItem("a " + server.arg("id"), it)) return sendError(400, "Ungültige ID");
  playSingle(it);
}

void handleEffect() {
  Item it;
  String line = "e " + server.arg("name") + " " + server.arg("color") + " " + server.arg("speed");
  if (!parseItem(line, it) || it.kind != Kind::Effect) return sendError(400, "Ungültiger Effekt");
  playSingle(it);
}

void handleStop() {
  liveUntil = 0;
  stopAll();
  rememberMode("");
  sendOk();
}

void handleDelete() {
  String id = server.arg("id");
  if (!validId(id)) return sendError(400, "Ungültige ID");
  if (!LittleFS.remove(animPath(id))) return sendError(404, "Animation nicht gefunden");
  if (current.kind == Kind::Anim && current.anim == id) {
    if (playlistActive) {
      startPlaylistAt((playlistPos + 1) % playlistLen);
    } else {
      stopAll();
      rememberMode("");
    }
  }
  sendOk();
}

void handleBrightness() {
  if (!server.hasArg("value")) return sendError(400, "value fehlt");
  userBrightness = constrain(server.arg("value").toInt(), 0, MAX_BRIGHTNESS);
  prefs.putUChar("bright", userBrightness);
  applyBrightness();
  sendOk();
}

void handleLive() {
  if (server.hasArg("end")) {
    if (liveUntil) {
      liveUntil = 0;
      lastTickMs = 0;
      redraw();
    }
    return sendOk();
  }
  String data = server.arg("data");
  if (data.length() != FRAME_BYTES * 2) return sendError(400, "Ungültiger Frame");
  uint8_t frame[FRAME_BYTES];
  for (size_t i = 0; i < FRAME_BYTES; i++) {
    char pair[3] = {data[i * 2], data[i * 2 + 1], 0};
    if (!isxdigit((unsigned char)pair[0]) || !isxdigit((unsigned char)pair[1])) return sendError(400, "Ungültiger Frame");
    frame[i] = strtoul(pair, nullptr, 16);
  }
  showFrame(frame);
  liveUntil = millis() + LIVE_TIMEOUT_MS;
  if (!liveUntil) liveUntil = 1;
  sendOk();
}

void handleGetPlaylist() { server.send(200, "text/plain; charset=utf-8", readPlaylistFile()); }

void handleSetPlaylist() {
  static Item parsed[MAX_PLAYLIST];
  uint8_t len;
  String text = server.arg("data");
  if (!parsePlaylist(text, parsed, len)) return sendError(400, "Ungültige Playlist");
  File f = LittleFS.open(PLAYLIST_FILE, "w");
  if (!f || f.print(text) != text.length()) return sendError(500, "Speichern fehlgeschlagen");
  f.close();
  for (uint8_t i = 0; i < len; i++) playlist[i] = parsed[i];
  playlistLen = len;
  liveUntil = 0;
  if (!startPlaylistAt(0)) return sendError(404, "Kein Eintrag der Playlist ist abspielbar");
  rememberMode("p");
  sendOk();
}

void handleRotation() {
  int deg = server.arg("value").toInt();
  if (!server.hasArg("value") || deg < 0 || deg > 270 || deg % 90) return sendError(400, "Drehung muss 0, 90, 180 oder 270 sein");
  rotation = deg / 90;
  prefs.putUChar("rot", rotation);
  updateLedMap();
  redraw();
  sendOk();
}

void handleNight() {
  night.enabled = server.arg("enabled") == "1";
  night.start = constrain(server.arg("start").toInt(), 0, 1439);
  night.end = constrain(server.arg("end").toInt(), 0, 1439);
  night.brightness = constrain(server.arg("brightness").toInt(), 0, MAX_BRIGHTNESS);
  prefs.putBool("nOn", night.enabled);
  prefs.putUShort("nStart", night.start);
  prefs.putUShort("nEnd", night.end);
  prefs.putUChar("nBright", night.brightness);
  applyBrightness();
  sendOk();
}

// ---------- Setup / Loop ----------

void checkWifiReset() {
  static uint32_t pressedSince = 0;
  if (digitalRead(BOOT_BUTTON) != LOW) {
    pressedSince = 0;
    return;
  }
  if (!pressedSince) pressedSince = millis();
  if (millis() - pressedSince < WIFI_RESET_HOLD_MS) return;
  showStatus(strip.Color(255, 0, 0));
  WiFiManager().resetSettings();
  delay(500);
  ESP.restart();
}

void restoreMode() {
  String mode = prefs.isKey("mode") ? prefs.getString("mode") : String();
  if (!mode.length() && prefs.isKey("current")) mode = "a " + prefs.getString("current");  // Format aus Phase 1
  if (mode == "p") {
    if (parsePlaylist(readPlaylistFile(), playlist, playlistLen) && startPlaylistAt(0)) return;
  } else {
    Item it;
    if (parseItem(mode, it) && startItem(it)) return;
  }
  showBlank();
}

void setup() {
  Serial.begin(115200);
  pinMode(BOOT_BUTTON, INPUT_PULLUP);
  prefs.begin("matrix", false);
  userBrightness = min(prefs.getUChar("bright", DEFAULT_BRIGHTNESS), MAX_BRIGHTNESS);
  rotation = prefs.getUChar("rot", 0) % 4;
  updateLedMap();
  night.enabled = prefs.getBool("nOn", night.enabled);
  night.start = prefs.getUShort("nStart", night.start);
  night.end = prefs.getUShort("nEnd", night.end);
  night.brightness = prefs.getUChar("nBright", night.brightness);
  strip.begin();
  strip.setBrightness(userBrightness);

  if (!LittleFS.begin(true)) Serial.println("LittleFS konnte nicht eingebunden werden");
  if (!LittleFS.exists(ANIM_DIR)) LittleFS.mkdir(ANIM_DIR);
  LittleFS.remove(UPLOAD_TMP);

  showStatus(strip.Color(0, 0, 255));  // blau: verbinde mit WLAN
  WiFiManager wm;
  wm.setHostname(HOSTNAME);
  wm.setAPCallback([](WiFiManager*) { showStatus(strip.Color(160, 0, 255)); });  // lila: Einrichtung
  wm.autoConnect(SETUP_AP);

  configTzTime(TIMEZONE, "pool.ntp.org", "time.google.com");
  MDNS.begin(HOSTNAME);
  MDNS.addService("http", "tcp", 80);

  server.on("/", HTTP_GET, [] { server.send(200, "text/html; charset=utf-8", INDEX_HTML); });
  server.on("/api/state", HTTP_GET, handleState);
  server.on("/api/anim", HTTP_GET, handleGetAnim);
  server.on("/api/anim", HTTP_POST, handleUploadDone, handleUploadChunk);
  server.on("/api/play", HTTP_POST, handlePlay);
  server.on("/api/effect", HTTP_POST, handleEffect);
  server.on("/api/stop", HTTP_POST, handleStop);
  server.on("/api/delete", HTTP_POST, handleDelete);
  server.on("/api/brightness", HTTP_POST, handleBrightness);
  server.on("/api/live", HTTP_POST, handleLive);
  server.on("/api/playlist", HTTP_GET, handleGetPlaylist);
  server.on("/api/playlist", HTTP_POST, handleSetPlaylist);
  server.on("/api/night", HTTP_POST, handleNight);
  server.on("/api/rotation", HTTP_POST, handleRotation);
  server.onNotFound([] { sendError(404, "Nicht gefunden"); });
  server.begin();

  Serial.printf("Bereit: http://%s.local  (%s)\n", HOSTNAME, WiFi.localIP().toString().c_str());
  showStatus(strip.Color(0, 255, 0));  // grün: verbunden
  delay(800);
  restoreMode();
}

void loop() {
  server.handleClient();
  tick();
  checkWifiReset();
  static uint32_t lastNightCheck = 0;
  if (millis() - lastNightCheck > 5000) {
    lastNightCheck = millis();
    applyBrightness();
  }
}
