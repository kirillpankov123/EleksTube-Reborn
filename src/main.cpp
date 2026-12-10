/*
 * Author: Aljaz Ogrin
 * Project: Alternative firmware for EleksTube IPS clock
 * Original location: https://github.com/aly-fly/EleksTubeHAX
 * Hardware: ESP32
 * Based on: https://github.com/SmittyHalibut/EleksTubeHAX
 */

#include <nvs_flash.h>
#include <Preferences.h>
#include <stdint.h>
#include <math.h>
#include <Wire.h>
#include <SPI.h>
#include "GLOBAL_DEFINES.h"
#include "Backlights.h"
#include "Ambient.h"
#include "Buttons.h"
#include "Clock.h"
#include "Menu.h"
#include "StoredConfig.h"
#include "TFTs.h"
#include "Items.h"
#include "UiState.h"
#include "MenuView.h"
#include "FrameSprite.h"
#include "CrashReport.h"
#include <ArduinoOTA.h>
#include <ArduinoJson.h>
#include "WiFi_WPS.h"
#include "SetupPortal.h"

#ifdef GEOLOCATION_ENABLED
#include "IPGeolocation_AO.h"
#endif

#if defined(MQTT_PLAIN_ENABLED) || defined(MQTT_HOME_ASSISTANT)
#include "MQTT_client_ips.h"
#endif

/************************
 *   NovelLife Clone    *
 ************************/
#ifdef HARDWARE_NOVELLIFE_CLOCK
// #include "Gestures.h"
// TODO put into class
#include <Wire.h>
#include <SparkFun_APDS9960.h>

// TODO put into class.
SparkFun_APDS9960 apds = SparkFun_APDS9960();
int volatile isr_flag = 0; // Interrupt signal for gesture sensor

extern Buttons buttons;

void GestureStart();
void HandleGestureInterupt(void);
void GestureInterruptRoutine(void);
void HandleGesture(void);

void GestureStart()
{
  // For gesture sensor APDS9660 set interrupt pin on ESP32 as input.
  pinMode(GESTURE_SENSOR_INPUT_PIN, INPUT);

  // Initialize interrupt service routine for APDS-9960 sensor.
  attachInterrupt(digitalPinToInterrupt(GESTURE_SENSOR_INPUT_PIN), GestureInterruptRoutine, FALLING);

  // Initialize gesture sensor APDS-9960 (configure I2C and initial values).
  if (apds.init())
  {
    Serial.println(F("APDS-9960 initialization complete"));

    // Set Gain to 1x, because the cheap chinese fake APDS sensor can't handle more (also remember to extend ID check in SparkFun libary to 0x3B!).
    apds.setGestureGain(GGAIN_1X);

    // Start running the APDS-9960 gesture sensor engine.
    if (apds.enableGestureSensor(true))
    {
      Serial.println(F("Gesture sensor is now running"));
    }
    else
    {
      Serial.println(F("Something went wrong during gesture sensor enablimg in the APDS-9960 library!"));
    }
  }
  else
  {
    Serial.println(F("Something went wrong during APDS-9960 init!"));
  }
}

// Handle Interrupt from gesture sensor and simulate a short button press (state down_edge) of the corresponding button, if a gesture is detected.
void HandleGestureInterupt()
{
  if (isr_flag == 1)
  {
    detachInterrupt(digitalPinToInterrupt(GESTURE_SENSOR_INPUT_PIN));
    HandleGesture();
    isr_flag = 0;
    attachInterrupt(digitalPinToInterrupt(GESTURE_SENSOR_INPUT_PIN), GestureInterruptRoutine, FALLING);
  }
  return;
}

// Mark that the Interrupt of the gesture sensor was signaled.
void GestureInterruptRoutine()
{
  isr_flag = 1;
  return;
}

// Check which gesture was detected.
void HandleGesture()
{
  // Serial.println("->main::HandleGesture()");
  if (apds.isGestureAvailable())
  {
    switch (apds.readGesture())
    {
    case DIR_UP:
      buttons.left.setDownEdgeState();
      Serial.println("Gesture detected! LEFT");
      break;
    case DIR_DOWN:
      buttons.right.setDownEdgeState();
      Serial.println("Gesture detected! RIGHT");
      break;
    case DIR_LEFT:
      buttons.power.setDownEdgeState();
      Serial.println("Gesture detected! DOWN");
      break;
    case DIR_RIGHT:
      buttons.mode.setDownEdgeState();
      Serial.println("Gesture detected! UP");
      break;
    case DIR_NEAR:
      buttons.mode.setDownEdgeState();
      Serial.println("Gesture detected! NEAR");
      break;
    case DIR_FAR:
      buttons.power.setDownEdgeState();
      Serial.println("Gesture detected! FAR");
      break;
    default:
      Serial.println("Movement detected but NO gesture detected!");
    }
  }
  return;
}
#endif // #ifdef HARDWARE_NOVELLIFE_CLOCK

char UniqueDeviceName[32]; // Enough space for <DeviceName> + 6 hex chars + null

Backlights backlights;
Ambient ambient; // backlight "ambient" layer: item colour x master level (UiState backlight / bl_level / bl_night)
Buttons buttons;
TFTs tfts;
Clock uclock;
Menu menu;
MenuView menu_view; // the menu, drawn across all six tubes while Menu is not idle
// ---- Custom UI: two modes, both drawn by code ----
//   Clock faces: show the time (Neon, ...)
//   Effects:     decorative full screen animations (Matrix, Warp, Waves, ...)
// A/C cycle through the items of the current mode, B opens the menu, D switches the displays off/on.
// Only the running item exists: it is created on the heap when started and deleted when stopped.
// Faces and effects (names, factory) live in Items.cpp, shared with the browser simulator.

DisplayEffect *current_effect = nullptr; // the running face or effect (nullptr only during start-up / OTA)
bool remote_state_dirty = true;           // remote control: publish the state on the next chance

// True while one of our faces/effects owns the displays (the stock bitmap clock code then stays silent).
bool effectActive() { return current_effect != nullptr; }

void stopCurrent()
{
  if (current_effect == nullptr)
    return;
  current_effect->stop();
  delete current_effect;
  current_effect = nullptr;
}

// (Re)start the selected item of the selected mode, e.g. after the menu or after switching the displays on.
void startCurrent()
{
  menu_view.close(); // no-op unless the menu was open
  stopCurrent();
  if (ui.face >= NUM_FACES)
    ui.face = 0;
  if (ui.effect >= NUM_EFFECTS)
    ui.effect = 0;
  uint8_t idx = (ui.mode == UI_MODE_FACES) ? ui.face : ui.effect;
  {
    char crumb[20];
    snprintf(crumb, sizeof(crumb), "start %c%u", ui.mode == UI_MODE_FACES ? 'F' : 'E', idx);
    CrashReport::note(crumb);
  }
  current_effect = createItem(ui.mode, idx);
  if (current_effect == nullptr)
  {
    Serial.println("UI: could not create item (out of memory?)");
    return;
  }
  current_effect->begin(&tfts);
  current_effect->setVariant(ui.variantOf(ui.mode, idx)); // clamped to the item's count
  current_effect->start();
  CrashReport::note(current_effect->name());
  remote_state_dirty = true;
  Serial.printf("UI: %s / %s, free heap %u\n", ui.mode == UI_MODE_FACES ? "face" : "effect",
                current_effect->name(), ESP.getFreeHeap());
}

// Night (schedule night_from..night_to, or forced): night screen level and LED night level, with or without night red.
bool uiNightActive() { return ui.nightActive(uclock.getHour24()); }

// Night red mode for the clock faces: inside the night window (if enabled) or forced for debugging. Only recolours.
bool uiNightRedActive()
{
  return ui.nightRedActive(uclock.getHour24());
}

// Screen level 0..255 for faces, effects and the menu (DisplayEffect::brightness()).
uint8_t uiScreenLevel(uint8_t day_level) { return ui.screenLevel(uclock.getHour24(), day_level); }

// A/C outside the menu: previous/next item of the current mode, wrapping around.
void stepItem(int8_t dir)
{
  if (ui.mode == UI_MODE_FACES)
    ui.face = (ui.face + NUM_FACES + dir) % NUM_FACES;
  else
    ui.effect = (ui.effect + NUM_EFFECTS + dir) % NUM_EFFECTS;
  ui.save();
  startCurrent();
}

// ---- Display test patterns over WiFi (http://<clock>:8080/test?type=black|ramp|end&bri=10..100&page=n) ----
// For judging the panels themselves: pure black at a given brightness, and bands of the darkest raw codes.
// The running face/effect is stopped while a pattern is shown; type=end (or any button) brings it back.
#include <WebServer.h>
void applyScreenBrightnessPct(int pct);
static void handleTestPattern(WebServer &srv)
{
  String type = srv.arg("type");
  if (type == "end")
  {
    tfts.dimming = (uint8_t)((ui.brightness * 255 + 50) / 100); // back to the saved brightness
    tfts.ProcessUpdatedDimming();
    startCurrent();
    srv.send(200, "text/plain", "back to the clock\n");
    return;
  }
  if (menu.getState() != Menu::idle)
  {
    menu.forceIdle();
    menu_view.close();
  }
  stopCurrent();
  uint8_t pct = ui.brightness;
  if (srv.hasArg("bri")) // only for this test: not saved (type=end restores the saved brightness)
  {
    pct = (uint8_t)constrain(srv.arg("bri").toInt(), 10, 100);
    tfts.dimming = (uint8_t)((pct * 255 + 50) / 100);
    tfts.ProcessUpdatedDimming();
  }
  tfts.chip_select.setAll();
  tfts.fillScreen(TFT_BLACK);
  String info = "pattern " + type + ", brightness " + String(pct) + " % (not saved)";
  if (type == "ramp")
  {
    // Every tube: 8 bands, raw codes k = 0..7 (R = B = k of 31, G = 2k of 63), not scaled by brightness.
    for (uint8_t t = 0; t < NUM_DIGITS; t++)
    {
      uint8_t digit = (HOURS_TENS > SECONDS_ONES) ? (HOURS_TENS - t) : (HOURS_TENS + t);
      tfts.chip_select.setDigit(digit);
      for (uint8_t k = 0; k < 8; k++)
        tfts.fillRect(0, k * 30, TFT_WIDTH, 30, (uint16_t)((k << 11) | ((2 * k) << 5) | k));
    }
    tfts.chip_select.setAll();
    info += ", bands top to bottom: code 0..7";
  }
  else
  {
    tfts.fillRect(TFT_WIDTH / 2 - 1, 4, 3, 3, TFT_WHITE); // tiny marker: the screen is on
    info += ", pure black (marker dot at the top)";
  }
  srv.send(200, "text/plain", info + "\n");
}

// ---- Shared actions (buttons/menu and remote control use the same code) ----
#ifdef DIMMING
bool isNightTime(uint8_t current_hour);
#endif

// Screen brightness in percent (10..100). Stored for the current day/night period, so the switch does not undo it.
void applyScreenBrightnessPct(int pct)
{
  pct = constrain(pct, 10, 100);
  uint8_t level = (uint8_t)((pct * 255 + 50) / 100);
  tfts.dimming = level;
  ui.brightness = pct; // remembered across restarts (UiState, NVS "pr1ui"); the night window uses ui.night_level
  ui.save();
  tfts.ProcessUpdatedDimming(); // a running face/effect notices the change and redraws itself
  remote_state_dirty = true;
}

int screenBrightnessPct() { return ui.brightness; }

// Displays (and backlight LEDs) on/off - like the D button.
void setDisplaysOn(bool on)
{
  if (on == tfts.isEnabled())
    return;
  if (!on)
  {
    stopCurrent();
    tfts.chip_select.setAll();
    tfts.fillScreen(TFT_BLACK); // blank the screens before turning off
    tfts.disableAllDisplays();
    backlights.PowerOff();
  }
  else
  {
#ifdef HARDWARE_ELEKSTUBE_CLOCK
    tfts.reinit();
#else
    tfts.enableAllDisplays();
#endif
    startCurrent();
    backlights.PowerOn();
  }
  remote_state_dirty = true;
}

// ---- Backlight LEDs, "Auto" pattern: item colour (painted or static) x master level (day / night, on / off) ----
// Master level: ui.bl_level by day, ui.bl_night inside the night window (night_from..night_to, also when night_red is
// off; the debug force counts too). Night red mode does not tint the LEDs: they only follow the night level.
void ambientLoop()
{
  if (!backlights.isAmbient())
    return;
  static uint32_t last_push_ms = 0;
  uint8_t idx = (ui.mode == UI_MODE_FACES) ? ui.face : ui.effect;
  uint32_t now = millis();
  bool changed = ambient.update(now, current_effect, ui.mode, idx, ui.variantOf(ui.mode, idx),
                                ui.backlightLevel(uclock.getHour24()), ui.backlight);
  if (changed || now - last_push_ms > 1000) // refresh now and then (a pattern switch or a glitch must not stay)
  {
    backlights.showFrame(ambient.frame(), Ambient::N);
    last_push_ms = now;
  }
  // Tell the remote what the LEDs show once a fade has settled (not for items that paint every frame: they would
  // flood the broker; the 30 s heartbeat carries those).
  static uint32_t changed_ms = 0;
  if (changed)
    changed_ms = now;
  if (changed_ms && now - changed_ms > 400)
  {
    changed_ms = 0;
    if (current_effect == nullptr || !current_effect->drivesLeds())
      remote_state_dirty = true;
  }
}

// ---- Remote control over MQTT: pr1/<device>/cmd (JSON commands) and pr1/<device>/state (retained JSON) ----
// Protocol: commands are parsed in remoteHandleCommand(), the state document is built in remotePublishState().
extern char UniqueDeviceName[32];
extern bool MQTTConnected;
bool MQTTPublish(const char *Topic, const char *Message, const bool Retain);
uint32_t remote_last_state_ms = 0;
static const char *const INFO_KEYS[INFO_NUM_KINDS] = {"off", "date", "weekday", "seconds", "week", "calendar"}; // InfoKind order

// Name (case-insensitive) or index -> index in names[], -1 if unknown.
static int8_t lookupItem(JsonVariantConst v, const char *const *names, uint8_t count)
{
  if (v.is<int>())
  {
    int i = v.as<int>();
    return (i >= 0 && i < count) ? (int8_t)i : -1;
  }
  const char *s = v.as<const char *>();
  if (s == nullptr)
    return -1;
  for (uint8_t i = 0; i < count; i++)
    if (strcasecmp(s, names[i]) == 0)
      return (int8_t)i;
  return -1;
}

void remoteOnConnected() { remote_state_dirty = true; }

void remotePublishState()
{
  JsonDocument doc;
  doc["fw"] = FIRMWARE_VERSION;
  doc["id"] = UniqueDeviceName;
  doc["ip"] = WiFi.localIP().toString();
  doc["rssi"] = WiFi.RSSI();
  doc["uptime"] = (uint32_t)(millis() / 1000);
  char hhmm[6];
  snprintf(hhmm, sizeof(hhmm), "%02u:%02u", uclock.getHour24(), uclock.getMinute());
  doc["time"] = hhmm;
  doc["mode"] = (ui.mode == UI_MODE_FACES) ? "clock" : "effects";
  doc["face"] = FACE_NAMES[ui.face < NUM_FACES ? ui.face : 0];
  doc["effect"] = EFFECT_NAMES[ui.effect < NUM_EFFECTS ? ui.effect : 0];
  JsonArray faces = doc["faces"].to<JsonArray>();
  for (uint8_t i = 0; i < NUM_FACES; i++)
    faces.add(FACE_NAMES[i]);
  JsonArray fx = doc["effects"].to<JsonArray>();
  for (uint8_t i = 0; i < NUM_EFFECTS; i++)
    fx.add(EFFECT_NAMES[i]);
  doc["brightness"] = screenBrightnessPct();
  doc["info_left"] = INFO_KEYS[ui.info_left < INFO_NUM_KINDS ? ui.info_left : 0];
  doc["info_right"] = INFO_KEYS[ui.info_right < INFO_NUM_KINDS ? ui.info_right : 0];
  doc["layout"] = ui.layout; // 0 sides, 1 left, 2 right (FaceLayout)
  JsonArray kinds = doc["info_kinds"].to<JsonArray>();
  for (uint8_t i = 0; i < INFO_NUM_KINDS; i++)
    kinds.add(INFO_KEYS[i]);
  doc["night_red"] = ui.night_red;
  doc["night_red_active"] = uiNightRedActive();
  doc["night_active"] = uiNightActive(); // night levels (screens, LEDs) apply now, with or without night red
  doc["night_from"] = ui.night_from;
  doc["night_to"] = ui.night_to;
  doc["night_level"] = ui.night_level;
  doc["night_force"] = ui.night_force;
  doc["speed"] = ui.effect_speed;
  {
    // Variant (colour theme) of the CURRENT item; the list only when it has a choice (count > 1).
    uint8_t idx = (ui.mode == UI_MODE_FACES) ? ui.face : ui.effect;
    uint8_t n = itemVariantCount(ui.mode, idx);
    doc["variant"] = ui.variantOf(ui.mode, idx);
    if (n > 1)
    {
      JsonArray vs = doc["variants"].to<JsonArray>();
      for (uint8_t i = 0; i < n; i++)
        vs.add(itemVariantName(ui.mode, idx, i));
    }
  }
  doc["pixel_hue"] = ui.pixel_hue; // Pixel Custom hue, colour wheel degrees 0..359
  doc["backlight"] = ui.backlight;
  doc["bl_level"] = ui.bl_level;
  doc["bl_night"] = ui.bl_night;
  {
    // What the LEDs show now, "#rrggbb" per tube (leftmost first): 8-bit LED values, i.e. after the master level.
    JsonArray leds = doc["leds"].to<JsonArray>();
    char hex[8];
    for (uint8_t t = 0; t < Ambient::N; t++)
    {
      snprintf(hex, sizeof(hex), "#%06x", (unsigned)ambient.led(t));
      leds.add(hex);
    }
  }
  doc["display"] = tfts.isEnabled();
  doc["twelve_hour"] = uclock.getTwelveHour();      // the web preview draws the digits the same way
  doc["blank_zero"] = uclock.getBlankHoursZero();

  char topic[64];
  snprintf(topic, sizeof(topic), "pr1/%s/state", UniqueDeviceName);
  char payload[1536]; // the MQTT client buffer is 2048
  serializeJson(doc, payload, sizeof(payload));
  MQTTPublish(topic, payload, true);
  remote_last_state_ms = millis();
  remote_state_dirty = false;
}

void remoteHandleCommand(const char *payload, unsigned int length)
{
  JsonDocument doc;
  if (deserializeJson(doc, payload, length))
  {
    Serial.println("Remote: invalid JSON command");
    remote_state_dirty = true;
    return;
  }
  Serial.print("Remote command: ");
  Serial.write((const uint8_t *)payload, min(length, 200u));
  Serial.println();

  bool restart = false; // face/effect/mode or side tubes changed -> redraw
  if (menu.getState() != Menu::idle)
  { // a remote change closes the menu on the clock and brings the face back
    menu.forceIdle();
    menu_view.close();
    restart = true;
  }

  if (doc["mode"].is<const char *>())
  {
    uint8_t m = (strcasecmp(doc["mode"].as<const char *>(), "effects") == 0) ? UI_MODE_EFFECTS : UI_MODE_FACES;
    restart |= (m != ui.mode);
    ui.mode = m;
  }
  if (!doc["face"].isNull())
  {
    int8_t i = lookupItem(doc["face"], FACE_NAMES, NUM_FACES);
    if (i >= 0)
    {
      ui.face = i;
      ui.mode = UI_MODE_FACES;
      restart = true;
    }
  }
  if (!doc["effect"].isNull())
  {
    int8_t i = lookupItem(doc["effect"], EFFECT_NAMES, NUM_EFFECTS);
    if (i >= 0)
    {
      ui.effect = i;
      ui.mode = UI_MODE_EFFECTS;
      restart = true;
    }
  }
  if (doc["next"].is<int>())
  {
    int8_t dir = doc["next"].as<int>() < 0 ? -1 : 1;
    if (ui.mode == UI_MODE_FACES)
      ui.face = (ui.face + NUM_FACES + dir) % NUM_FACES;
    else
      ui.effect = (ui.effect + NUM_EFFECTS + dir) % NUM_EFFECTS;
    restart = true;
  }
  if (!doc["variant"].isNull())
  { // variant (colour theme) of the current item (after face/effect/next above, so they can come in one command)
    uint8_t idx = (ui.mode == UI_MODE_FACES) ? ui.face : ui.effect;
    uint8_t n = itemVariantCount(ui.mode, idx);
    int v = -1;
    if (doc["variant"].is<int>())
      v = doc["variant"].as<int>();
    else if (doc["variant"].is<const char *>())
      for (uint8_t i = 0; i < n; i++)
        if (strcasecmp(doc["variant"].as<const char *>(), itemVariantName(ui.mode, idx, i)) == 0)
          v = i;
    if (v >= 0 && v < n && v != ui.variantOf(ui.mode, idx))
    {
      ui.setVariantOf(ui.mode, idx, v); // saved below, the item restarts in the new colours
      restart = true;
    }
  }
  { // Pixel Custom hue: sets it and shows Pixel in Custom (after variant above, so it wins in one command).
    // 0 is red, a real value: test the type, never the value. Integer, float (15.0) or a numeric string ("0") all work.
    JsonVariant hv = doc["pixel_hue"];
    const char *hs = hv.is<const char *>() ? hv.as<const char *>() : nullptr;
    if (hv.is<float>() || (hs && *hs && strspn(hs, "-0123456789") == strlen(hs)))
    {
      ui.setPixelHue(hs ? atoi(hs) : (int)lroundf(hv.as<float>()));
      restart = true;
    }
  }
  if (!doc["info_left"].isNull())
  {
    int8_t k = lookupItem(doc["info_left"], INFO_KEYS, INFO_NUM_KINDS);
    if (k >= 0)
    {
      ui.info_left = k;
      restart = true;
    }
  }
  if (!doc["info_right"].isNull())
  {
    int8_t k = lookupItem(doc["info_right"], INFO_KEYS, INFO_NUM_KINDS);
    if (k >= 0)
    {
      ui.info_right = k;
      restart = true;
    }
  }
  if (doc["layout"].is<int>())
  { // 0 sides, 1 left, 2 right; a running face moves its tubes on its next step (no restart)
    int l = doc["layout"].as<int>();
    if (l >= 0 && l < LAYOUT_NUM)
      ui.layout = (uint8_t)l;
  }
  if (doc["night_red"].is<bool>())
    ui.night_red = doc["night_red"].as<bool>(); // a running face notices the change itself
  if (doc["night_from"].is<int>())
    ui.night_from = constrain(doc["night_from"].as<int>(), 0, 23);
  if (doc["night_to"].is<int>())
    ui.night_to = constrain(doc["night_to"].as<int>(), 0, 23);
  if (doc["night_level"].is<int>())
    ui.night_level = constrain(doc["night_level"].as<int>(), 10, 100);
  if ((doc["backlight"].is<bool>() || doc["bl_level"].is<int>() || doc["bl_night"].is<int>()) &&
      backlights.getPattern() != Backlights::automatic)
    backlights.setPattern(Backlights::automatic); // the remote controls the ambient layer: switch to it
  if (doc["backlight"].is<bool>())
    ui.backlight = doc["backlight"].as<bool>();
  if (doc["bl_level"].is<int>())
    ui.bl_level = constrain(doc["bl_level"].as<int>(), 0, 100);
  if (doc["bl_night"].is<int>())
    ui.bl_night = constrain(doc["bl_night"].as<int>(), 0, 100);
  if (doc["night_force"].is<bool>())
    ui.night_force = doc["night_force"].as<bool>(); // debug only, not saved
  if (doc["speed"].is<int>())
    ui.effect_speed = constrain(doc["speed"].as<int>(), 25, 300); // a running effect picks it up on its next step
  if (doc["brightness"].is<int>())
    applyScreenBrightnessPct(doc["brightness"].as<int>());

  ui.save();
  if (doc["display"].is<bool>())
    setDisplaysOn(doc["display"].as<bool>());
  if (restart && tfts.isEnabled())
    startCurrent();
  remote_state_dirty = true; // always answer with the new state (also for "get")
}

void remoteLoop()
{
  if (!MQTTConnected)
    return;
  if (remote_state_dirty || millis() - remote_last_state_ms > 30000)
    remotePublishState();
}

// ---- Firmware update over WiFi (ArduinoOTA). Needs OTA_PASSWORD in _USER_DEFINES.h ----
bool ota_started = false;
void otaShowText(const char *line1, const char *line2)
{
  tfts.chip_select.setAll();
  tfts.fillScreen(TFT_BLACK);
  tfts.setTextColor(TFT_ORANGE, TFT_BLACK);
  tfts.setTextDatum(MC_DATUM);
  tfts.drawString(line1, 67, 100, 4);
  if (line2)
    tfts.drawString(line2, 67, 140, 4);
  tfts.setTextDatum(TL_DATUM);
}

void otaLoop()
{
#ifdef OTA_PASSWORD
  if (!ota_started)
  {
    if (WiFi.status() != WL_CONNECTED)
      return;
    ArduinoOTA.setHostname(UniqueDeviceName);
    ArduinoOTA.setPassword(OTA_PASSWORD);
    ArduinoOTA.onStart([]()
                       {
                         Serial.println("OTA: update started");
                         CrashReport::pause(true); // the upload blocks loop() for ~30 s
                         stopCurrent();
                         otaShowText("Update", "0%"); });
    ArduinoOTA.onProgress([](unsigned int done, unsigned int total)
                          {
                            static uint8_t last_pct = 255;
                            uint8_t pct = total ? (uint8_t)((uint64_t)done * 100 / total) : 0;
                            if (pct / 10 != last_pct / 10)
                            {
                              last_pct = pct;
                              char buf[8];
                              snprintf(buf, sizeof(buf), "%u%%", pct);
                              otaShowText("Update", buf);
                            } });
    ArduinoOTA.onEnd([]()
                     {
                       Serial.println("OTA: done, restarting");
                       otaShowText("Done", "Restart"); });
    ArduinoOTA.onError([](ota_error_t error)
                       {
                         Serial.printf("OTA: error %u\n", error);
                         otaShowText("Update", "FAILED");
                         CrashReport::pause(false);
                         delay(1500);
                         startCurrent(); });
    ArduinoOTA.begin();
    ota_started = true;
    Serial.printf("OTA ready: %s.local / %s\n", UniqueDeviceName, WiFi.localIP().toString().c_str());
  }
  ArduinoOTA.handle();
#endif
}

// True if any button was just pressed (used to leave full screen modes).
bool anyButtonDownEdge()
{
#if defined(NO_BUTTONS)
  return false;
#elif defined(ONE_BUTTON_ONLY_MENU)
  return buttons.mode.isDownEdge();
#else
  return buttons.left.isDownEdge() || buttons.mode.isDownEdge() || buttons.right.isDownEdge() || buttons.power.isDownEdge();
#endif
}

StoredConfig stored_config;

#ifdef GEOLOCATION_ENABLED
double GeoLocTZoffset = 0;
bool GetGeoLocationTimeZoneOffset();
constexpr uint8_t GEOLOC_MAX_FAILURES_PER_DAY = 4;
constexpr uint32_t GEOLOC_RETRY_BACKOFF_MS = 5UL * 60UL * 1000UL;
uint8_t GeoLocFailedAttempts = 0;
uint32_t GeoLocNextRetryMillis = 0;
uint8_t GeoLocAttemptDay = 0;
bool GeoLocNeedsUpdate = false;
void processGeoLocUpdate(void);
void checkUpdateGeoLocNeeded(void);
uint8_t GeoLocLastQueryDay = 0;    // day of month of the last geolocation query (dedupe per window slot)
uint8_t GeoLocLastQueryHour = 255; // local hour of the last geolocation query (dedupe per window slot)
#endif

#ifdef DIMMING
bool isDimmingNeeded = false;
uint8_t hour_old = 255;
#endif

uint32_t lastMQTTCommandExecuted = (uint32_t)-1;

#ifdef WEB_SETUP_PORTAL
// Called from the Home Assistant entities (MQTT_client_ips.cpp) when a dimming setting changed.
void dimmingSettingsChanged()
{
#ifdef DIMMING
  backlights.setDimmedIntensity(hax.night_backlight_level);
  hour_old = 255; // forces checkDimmingNeeded() to evaluate again
#endif
}
#endif

// Helper function, defined below.
void updateClockDisplay(TFTs::show_t show = TFTs::yes);
void menuRedraw(uint8_t tube_mask);
static void updateMenuVariants();
#ifdef DIMMING
bool isNightTime(uint8_t current_hour);
void checkDimmingNeeded(void);
#endif

//-----------------------------------------------------------------------
// Setup
//-----------------------------------------------------------------------
// Frame timings of the last effect for the diag report (http://<clock>:8080/): step, SPI push vs compute, phases.
static void effectStatsSection(String &out)
{
  const DisplayEffect::Stats &st = DisplayEffect::stats;
  if (st.name == nullptr || st.frames <= 1)
    return;
  char line[120];
  snprintf(line, sizeof(line), "Last effect: %s, step %.1f ms, %.1f fps (%lu frames)\n\n", st.name, st.step_us_avg / 1000.0,
           st.frame_us_avg ? 1e6 / st.frame_us_avg : 0.0, (unsigned long)st.frames);
  out += line;
  // Two-core effects sum the phase times of both cores, so push can exceed the step: then compute is not step - push.
  const uint32_t push = st.ph_us_avg[DisplayEffect::PH_PUSH];
  if (push <= st.step_us_avg)
    out += "  push (SPI) " + String(push / 1000.0, 1) + " ms, compute " + String((st.step_us_avg - push) / 1000.0, 1) + " ms\n";
  else
    out += "  push (SPI) " + String(push / 1000.0, 1) + " ms (CPU time summed over both cores)\n";
  for (int i = 0; i < 7; i++)
    if (st.ph_name[i])
      out += String("  phase ") + st.ph_name[i] + " " + String(st.ph_us_avg[i] / 1000.0, 2) + " ms\n";
  out += "\n";
}

void setup()
{
  Serial.begin(115200);
  CrashReport::begin(); // reset reason, last core dump, breadcrumbs of the previous boot (http://<clock>:8080/)
  CrashReport::addHandler("/test", handleTestPattern); // display test patterns
  delay(500); // Wait for serial monitor to catch up

  Serial.println("\nSystem starting...\n");
  Serial.println("EleksTubeHAX https://github.com/aly-fly/EleksTubeHAX");
  Serial.printf("Firmware version: v%s.\n", FIRMWARE_VERSION);

  // Prepare unique device name
#ifdef MQTT_CLIENT_ID_FOR_SMARTNEST
  snprintf(UniqueDeviceName, sizeof(UniqueDeviceName), "%s", MQTT_CLIENT_ID_FOR_SMARTNEST); // Use fixed ID for smartnest.cz
#else
  {
    // Generate unique ID for other cases
    // ESP.getEfuseMac() returns the 48-bit MAC address in the lower bits of the value (little-endian byte order when viewed as an integer).
    // We extract all 6 bytes and store them in the canonical MAC order (MSB first).
    uint64_t rawmac = ESP.getEfuseMac() & 0xFFFFFFFFFFFFULL; // Keep only lower 48 bits, comes in reverse order
    uint8_t mac_bytes[6];
    for (int i = 0; i < 6; i++)
    {
      mac_bytes[i] = (rawmac >> (8 * i)) & 0xFF; // LSB first
    }
    // Generate a unique device name using the last 3 bytes of the MAC address to make the name shorter but still unique enough to avoid collisions
    snprintf(UniqueDeviceName, sizeof(UniqueDeviceName), "%s-%02X%02X%02X", DEVICE_NAME,
             mac_bytes[3], mac_bytes[4], mac_bytes[5]);
  }
#endif // #ifdef MQTT_CLIENT_ID_FOR_SMARTNEST
  // Prepare lowercase variant for MQTT topic usage; replace any character that is
  // not alphanumeric or '-' with '_' to keep the name safe for MQTT client IDs and topics.
  for (size_t i = 0; i < sizeof(UniqueDeviceName); ++i)
  {
    char c = UniqueDeviceName[i];
    if (c == '\0')
      break;
    c = (char)tolower((int)c);
    if (!isalnum((unsigned char)c) && c != '-' && c != '_')
      c = '_';
    UniqueDeviceName[i] = c;
  }
  Serial.printf("Set device name: \"%s\".\n", UniqueDeviceName);
#ifdef PR1_DIAG_TOKEN
  CrashReport::setAccess(PR1_DIAG_TOKEN, UniqueDeviceName, 8080); // diag report needs the token (_USER_DEFINES.h)
#endif
  CrashReport::setTitle("EleksTube PR1 crash report");
  CrashReport::addSection(effectStatsSection);

  Serial.print("Init NVS flash partition usage...");
  esp_err_t ret = nvs_flash_init(); // Initialize NVS
  if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND)
  {
    Serial.println("");
    Serial.println("No free pages in or newer version of NVS partition found. Erasing NVS flash partition...");
    ESP_ERROR_CHECK(nvs_flash_erase());
    ret = nvs_flash_init();
  }
  ESP_ERROR_CHECK(ret);
  Serial.println("Done.");

  stored_config.begin();
  stored_config.load();

#ifdef WEB_SETUP_PORTAL
  hax.load(); // MQTT broker, strip, timezone mode, night dimming
#ifdef PR1_VPS_MQTT_HOST
  {
    // Optional one-time broker migration for clocks already in use: define PR1_VPS_MQTT_HOST/_PORT/_PASS in
    // _USER_DEFINES.h (git-ignored) to move them to another broker once. Not defined in the template: nothing happens.
    // Runs once per clock (NVS flag), so a broker set later on the setup page is never overwritten.
    Preferences mig;
    if (mig.begin("pr1mig", false))
    {
      if (!mig.getBool("vps1", false))
      {
        snprintf(hax.mqtt_host, sizeof(hax.mqtt_host), "%s", PR1_VPS_MQTT_HOST);
        hax.mqtt_port = PR1_VPS_MQTT_PORT;
        snprintf(hax.mqtt_user, sizeof(hax.mqtt_user), "%s", UniqueDeviceName); // broker login = clock id (ACL)
        snprintf(hax.mqtt_pass, sizeof(hax.mqtt_pass), "%s", PR1_VPS_MQTT_PASS);
        hax.save();
        mig.putBool("vps1", true);
        Serial.printf("MQTT: moved to %s:%u\n", hax.mqtt_host, hax.mqtt_port);
      }
      mig.end();
    }
  }
#endif
#ifdef HARDWARE_IPSTUBE_CLOCK
  backlights.updateLength(hax.strip_fitted ? HAX_STRIP_LEDS : HAX_NO_STRIP_LEDS); // front LED strip set on the setup page
#endif
  backlights.setDimmedIntensity(hax.night_backlight_level);
#endif
  backlights.begin(&stored_config.config.backlights);
#ifndef NO_BUTTONS
  buttons.begin();
#endif
  menu.begin();
  menu_view.begin(&tfts);

  // Setup the displays (TFTs) initaly and show bootup message(s).
  tfts.begin(); // ...and count number of clock faces available...
  tfts.fillScreen(TFT_BLACK);
  frameSprite(&tfts); // take the 65 KB frame for faces and menu now, before WiFi/TLS split the heap (FrameSprite.h)

  tfts.setTextColor(TFT_WHITE, TFT_BLACK);
#ifdef DISPLAY_SMALL
  tfts.setCursor(0, 0, 1); // Font 1. 8 pixel high
#else
  tfts.setCursor(0, 0, 2); // Font 2. 16 pixel high
#endif
  tfts.println("Starting Setup...");

#ifdef HARDWARE_NOVELLIFE_CLOCK
  // Init the Gesture sensor
  tfts.setTextColor(TFT_ORANGE, TFT_BLACK);
  tfts.print("Gest start...");
  Serial.print("Gesture Sensor start...");
  GestureStart(); // TODO put into class
  tfts.println("Done!");
  Serial.println("Done!");
  tfts.setTextColor(TFT_WHITE, TFT_BLACK);
#endif // #ifdef HARDWARE_NOVELLIFE_CLOCK

  // Setup WiFi connection. Must be done before setting up Clock.
  // This is done outside Clock so the network can be used for other things.
  tfts.setTextColor(TFT_GREENYELLOW, TFT_BLACK);
  tfts.println("WiFi start...");
  Serial.println("WiFi start...");
  WifiBegin();
  tfts.setTextColor(TFT_WHITE, TFT_BLACK);

  // Wait a bit (5x100ms = 0.5 sec) before querying NTP.
  for (uint8_t ndx = 0; ndx < 5; ndx++)
  {
    tfts.print(">");
    delay(100);
  }
  tfts.println("");

  // Setup the clock. It needs WiFi to be established already.
  tfts.setTextColor(TFT_MAGENTA, TFT_BLACK);
  tfts.print("Clock start...");
  Serial.println("\nClock start-up...");
  uclock.begin(&stored_config.config.uclock);
  tfts.println("Done!");
  Serial.println("\nClock start-up done!");
  tfts.setTextColor(TFT_WHITE, TFT_BLACK);

#if defined(MQTT_PLAIN_ENABLED) || defined(MQTT_HOME_ASSISTANT)
  // Setup MQTT.
  tfts.setTextColor(TFT_YELLOW, TFT_BLACK);
  tfts.print("MQTT start...");
  Serial.println("\nMQTT start...");
  MQTTStart(false);
  tfts.println("Done!");
  Serial.println("MQTT start Done!");
  tfts.setTextColor(TFT_WHITE, TFT_BLACK);
#endif

#ifdef GEOLOCATION_ENABLED
#ifdef WEB_SETUP_PORTAL
  if (hax.tz_auto)
#endif
  {
  // Do not query in setup(): a dead or blackholed provider used to block the boot for hours, before the hang
  // watchdog and OTA were up (20.11.2026). The stored offset is used meanwhile; loop() asks on its first free slot.
  GeoLocNeedsUpdate = true;
  GeoLocFailedAttempts = 0;
  GeoLocNextRetryMillis = 0;
  GeoLocAttemptDay = uclock.getDay();
  }
#endif // #ifdef GEOLOCATION_ENABLED

  if (uclock.getActiveGraphicIdx() > tfts.NumberOfClockFaces)
  {
    uclock.setActiveGraphicIdx(tfts.NumberOfClockFaces);
    Serial.println("Last selected index of clock face is larger than currently available number of image sets.");
  }
  if (uclock.getActiveGraphicIdx() < 1)
  {
    uclock.setActiveGraphicIdx(1);
    Serial.println("Last selected index of clock face is less than 1.");
  }
  tfts.current_graphic = uclock.getActiveGraphicIdx();

  tfts.setTextColor(TFT_WHITE, TFT_BLACK);
  tfts.println("Done with Setup!");
  Serial.println("\nDone with Setup!");

  // Leave bootup messages on screen for a few seconds (10x200ms = 2 sec).
  for (uint8_t ndx = 0; ndx < 10; ndx++)
  {
    tfts.print(">");
    delay(200);
  }

  // Start up our UI: the last used mode and item (first boot: the Neon clock face).
  tfts.fillScreen(TFT_BLACK);
  uclock.loop();
  ui.load();
  // Older firmware kept the brightness in the stock day/night levels: take over the one that was in use.
  uint8_t legacy_level = 255;
#if defined(WEB_SETUP_PORTAL) && defined(DIMMING)
  legacy_level = isNightTime(uclock.getHour24()) ? hax.night_screen_level : hax.day_screen_level;
#endif
  ui.migrate(((int)legacy_level * 100 + 127) / 255);
  if (!ui.bl_ambient_init)
  { // one time: the stock backlight pattern (Dark / Rainbow ...) gives way to the ambient layer ("Auto")
    backlights.setPattern(Backlights::automatic);
    ui.bl_ambient_init = true;
    ui.save();
    stored_config.save();
  }
  tfts.dimming = (uint8_t)((ui.brightness * 255 + 50) / 100);
  if (CrashReport::safeMode())
  {
    // Boot loop guard: the saved item may be what crashes, so don't restore it (RAM only, NVS keeps the old choice
    // until something is picked). WiFi, OTA and the crash report come up as usual.
    ui.mode = UI_MODE_FACES;
    ui.face = 0;
  }
  if (CrashReport::safeModeBlank())
    Serial.println("SAFE MODE: still crashing, no item started");
  else
    startCurrent();
  CrashReport::armWatchdog(); // from here on a hung loop() ends in a crash reset (boot-loop guard sees it)
  Serial.println("Starting main loop...");
}

//-----------------------------------------------------------------------
// Main loop
//-----------------------------------------------------------------------
void loop()
{
  uint32_t millis_at_top = millis();

  // Do all the maintenance work.
  const bool browsingMenu = menu.getState() != Menu::idle;
  if (!browsingMenu)
    WifiReconnect();
#ifdef WEB_SETUP_PORTAL
  hax.loop(); // delayed save of changed runtime settings
#endif

#if defined(MQTT_PLAIN_ENABLED) || defined(MQTT_HOME_ASSISTANT)
  MQTTLoopFrequently(!browsingMenu);

  bool MQTTCommandReceived =
      MQTTCommandMainPowerReceived ||
      MQTTCommandBackPowerReceived ||
      MQTTCommandStateReceived ||
      MQTTCommandBrightnessReceived ||
      MQTTCommandMainBrightnessReceived ||
      MQTTCommandBackBrightnessReceived ||
      MQTTCommandPatternReceived ||
      MQTTCommandBackPatternReceived ||
      MQTTCommandBackColorPhaseReceived ||
      MQTTCommandGraphicReceived ||
      MQTTCommandMainGraphicReceived ||
      MQTTCommandUseTwelveHoursReceived ||
      MQTTCommandBlankZeroHoursReceived ||
      MQTTCommandPulseBpmReceived ||
      MQTTCommandBreathBpmReceived ||
      MQTTCommandRainbowSecReceived;

  if (MQTTCommandMainPowerReceived)
  {
    MQTTCommandMainPowerReceived = false;
    if (MQTTCommandMainPower)
    {
      // Perform reinit, enable, redraw only if displays are actually off. HA sends ON command together with clock face change which causes flickering.
      if (!tfts.isEnabled())
      {
#ifdef HARDWARE_ELEKSTUBE_CLOCK // Original EleksTube hardware and direct clones need a reinit to wake up the displays properly
        tfts.reinit();
#else
        tfts.enableAllDisplays(); // For all other clocks, just enable the displays
#endif
        updateClockDisplay(TFTs::force); // Redraw all the clock digits; needed because the displays was blanked before turning off
      }
    }
    else
    {
      tfts.chip_select.setAll();
      tfts.fillScreen(TFT_BLACK); // Blank the screens before turning off; needed for all clocks without a real power switch circuit to "simulate" the switched-off displays
      tfts.disableAllDisplays();
    }
  }

  if (MQTTCommandBackPowerReceived)
  {
    MQTTCommandBackPowerReceived = false;
    if (MQTTCommandBackPower)
    {
      backlights.PowerOn();
    }
    else
    {
      backlights.PowerOff();
    }
  }

  if (MQTTCommandStateReceived)
  {
    MQTTCommandStateReceived = false;
    randomSeed(millis());
    uint8_t idx;
    if (MQTTCommandState >= 90)
    {
      idx = random(1, tfts.NumberOfClockFaces + 1);
    }
    else
    {
      idx = (MQTTCommandState / 5) - 1;
    } // 10..40 -> graphic 1..6
    Serial.print("Graphic change request from MQTT; command: ");
    Serial.print(MQTTCommandState);
    Serial.print(", index: ");
    Serial.println(idx);
    uclock.setClockGraphicsIdx(idx);
    tfts.current_graphic = uclock.getActiveGraphicIdx();
    updateClockDisplay(TFTs::force); // Redraw everything
  }

  if (MQTTCommandMainBrightnessReceived)
  {
    MQTTCommandMainBrightnessReceived = false;
    applyScreenBrightnessPct(((int)MQTTCommandMainBrightness * 100 + 127) / 255); // same path as menu and web remote
  }

  if (MQTTCommandBackBrightnessReceived)
  {
    MQTTCommandBackBrightnessReceived = false;
    backlights.setIntensity(uint8_t(MQTTCommandBackBrightness));
  }

  if (MQTTCommandPatternReceived)
  {
    MQTTCommandPatternReceived = false;

    for (int8_t i = 0; i < Backlights::num_patterns; i++)
    {
      Serial.print("New pattern ");
      Serial.print(MQTTCommandPattern);
      Serial.print(", check pattern ");
      Serial.println(Backlights::patterns_str[i]);
      if (strcmp(MQTTCommandPattern, (Backlights::patterns_str[i]).c_str()) == 0)
      {
        backlights.setPattern(Backlights::patterns(i));
        break;
      }
    }
  }

  if (MQTTCommandBackPatternReceived)
  {
    MQTTCommandBackPatternReceived = false;
    for (int8_t i = 0; i < Backlights::num_patterns; i++)
    {
      Serial.print("new pattern ");
      Serial.print(MQTTCommandBackPattern);
      Serial.print(", check pattern ");
      Serial.println(Backlights::patterns_str[i]);
      if (strcmp(MQTTCommandBackPattern, (Backlights::patterns_str[i]).c_str()) == 0)
      {
        backlights.setPattern(Backlights::patterns(i));
        break;
      }
    }
  }

  if (MQTTCommandBackColorPhaseReceived)
  {
    MQTTCommandBackColorPhaseReceived = false;

    backlights.setColorPhase(MQTTCommandBackColorPhase);
  }

  if (MQTTCommandGraphicReceived)
  {
    MQTTCommandGraphicReceived = false;

    uclock.setClockGraphicsIdx(MQTTCommandGraphic);
    tfts.current_graphic = uclock.getActiveGraphicIdx();
    updateClockDisplay(TFTs::force); // Redraw everything
  }

  if (MQTTCommandMainGraphicReceived)
  {
    MQTTCommandMainGraphicReceived = false;
    uclock.setClockGraphicsIdx(MQTTCommandMainGraphic);
    tfts.current_graphic = uclock.getActiveGraphicIdx();
    updateClockDisplay(TFTs::force); // Redraw everything
  }

  if (MQTTCommandUseTwelveHoursReceived)
  {
    MQTTCommandUseTwelveHoursReceived = false;
    uclock.setTwelveHour(MQTTCommandUseTwelveHours);
  }

  if (MQTTCommandBlankZeroHoursReceived)
  {
    MQTTCommandBlankZeroHoursReceived = false;
    uclock.setBlankHoursZero(MQTTCommandBlankZeroHours);
  }

  if (MQTTCommandPulseBpmReceived)
  {
    MQTTCommandPulseBpmReceived = false;
    backlights.setPulseRate(MQTTCommandPulseBpm);
  }

  if (MQTTCommandBreathBpmReceived)
  {
    MQTTCommandBreathBpmReceived = false;
    backlights.setBreathRate(MQTTCommandBreathBpm);
  }

  if (MQTTCommandRainbowSecReceived)
  {
    MQTTCommandRainbowSecReceived = false;
    backlights.setRainbowDuration(MQTTCommandRainbowSec);
  }

  MQTTStatusMainPower = tfts.isEnabled();
  MQTTStatusBackPower = backlights.getPower();
  MQTTStatusState = (uclock.getActiveGraphicIdx() + 1) * 5; // 10
  MQTTStatusBrightness = backlights.getIntensity();
  MQTTStatusMainBrightness = tfts.dimming;
  MQTTStatusBackBrightness = backlights.getEffectiveIntensity(); // report what the LEDs really show (dimmed level at night)
  strcpy(MQTTStatusPattern, backlights.getPatternStr().c_str());
  strcpy(MQTTStatusBackPattern, backlights.getPatternStr().c_str());
  backlights.getPatternStr().toCharArray(MQTTStatusBackPattern, backlights.getPatternStr().length() + 1);
  MQTTStatusBackColorPhase = backlights.getColorPhase();
  MQTTStatusGraphic = uclock.getActiveGraphicIdx();
  MQTTStatusMainGraphic = uclock.getActiveGraphicIdx();
  MQTTStatusUseTwelveHours = uclock.getTwelveHour();
  MQTTStatusBlankZeroHours = uclock.getBlankHoursZero();
  MQTTStatusPulseBpm = backlights.getPulseRate();
  MQTTStatusBreathBpm = backlights.getBreathRate();
  MQTTStatusRainbowSec = backlights.getRainbowDuration();

  if (MQTTCommandReceived)
  {
    lastMQTTCommandExecuted = millis();

    MQTTReportBackEverything(true);
  }

  if (lastMQTTCommandExecuted != -1)
  {
    if (((millis() - lastMQTTCommandExecuted) > (MQTT_SAVE_PREFERENCES_AFTER_SEC * 1000)) && menu.getState() == Menu::idle)
    { // Save the config after a while (default is 60 seconds) if no new MQTT command was received and we are not in the menu.
      lastMQTTCommandExecuted = -1;

      Serial.print("Saving config...");
      stored_config.save();
      Serial.println(" Done.");
    }
  }
#endif

#ifndef NO_BUTTONS
  buttons.loop();
#endif

#ifdef HARDWARE_NOVELLIFE_CLOCK
  HandleGestureInterupt();
#endif // #ifdef HARDWARE_NOVELLIFE_CLOCK

  otaLoop();    // firmware update over WiFi
  CrashReport::loop(); // crash report over WiFi, port 8080
  remoteLoop(); // remote control over MQTT: publish the state when needed

#if !defined(NO_BUTTONS) && !defined(ONE_BUTTON_ONLY_MENU) && !defined(CAPACITIVE_TOUCH_BUTTONS)
  // Outside the menu: B/C = previous/next item of the current mode (clock face or effect), wrapping around.
  // (A opens the menu - handled by Menu; D switches the displays - below.)
  if (menu.getState() == Menu::idle && tfts.isEnabled())
  {
    if (buttons.mode.isDownEdge())
      stepItem(-1);
    else if (buttons.right.isDownEdge())
      stepItem(+1);
  }
#endif

// if the device has one button only, no power button functionality is needed!
#ifndef ONE_BUTTON_ONLY_MENU
  // Power button: If in menu, exit menu. Else turn off displays and backlight.
  if (buttons.power.isDownEdge() && (menu.getState() == Menu::idle))
  { // Power button: displays and backlight off / on
    setDisplaysOn(!tfts.isEnabled());
  }
#endif // ONE_BUTTON_ONLY_MENU

  updateMenuVariants();
  menu.loop(buttons); // Must be called after buttons.loop()

  // The running face/effect animates only outside the menu (it is stopped while the menu is open).
  if (current_effect != nullptr && menu.getState() == Menu::idle && !menu.stateChanged())
  {
    current_effect->loop();
  }

#ifdef CAPACITIVE_TOUCH_BUTTONS
  // D-Esign: LEFT long press while idle -> toggle display and backlight power.
  if (menu.isPowerToggle())
  {
    if (tfts.isEnabled())
    {
      tfts.chip_select.setAll();
      tfts.fillScreen(TFT_BLACK); // Blank the screens before turning off
      tfts.disableAllDisplays();
      backlights.PowerOff();
    }
    else
    {
      tfts.enableAllDisplays();
      startCurrent();
      backlights.PowerOn();
    }
  }
#endif // CAPACITIVE_TOUCH_BUTTONS

  ambientLoop();
  backlights.loop();
  uclock.loop();

#ifdef DIMMING
  checkDimmingNeeded(); // Night or day time brightness change
#endif

  updateClockDisplay(); // Draw only the changed clock digits! (does nothing while an effect runs)

#ifdef GEOLOCATION_ENABLED
  checkUpdateGeoLocNeeded(); // Check if it is time to update geolocation based timezone offset (just once per day)
#endif

  static uint32_t menu_refresh_ms = 0;
  // Menu: apply the change of the current item, then draw the menu across all six tubes (MenuView).
  if (menu.stateChanged() && tfts.isEnabled())
  {
    Menu::states menu_state = menu.getState();
    int8_t menu_change = menu.getChange();

    if (menu_state == Menu::idle)
    {
      // We just left the menu: save the config and redraw the current face/effect from scratch.
      Serial.println();
      Serial.print("Saving config! Triggered from leaving menu...");
      stored_config.save();
      ui.save();
      Serial.println(" Done.");
      startCurrent(); // also frees the menu sprite
    }
    else
    {
      if (!menu_view.isOpen())
      {
        stopCurrent(); // frees the sprite of the face, the menu uses its own
        CrashReport::note("menu"); menu_view.open();
      }
      // Mode: clock faces or effects (applied when the menu closes)
      if (menu_state == Menu::ui_mode)
      {
        if (menu_change != 0)
        {
          ui.mode = (ui.mode == UI_MODE_FACES) ? UI_MODE_EFFECTS : UI_MODE_FACES;
          updateMenuVariants(); // the Palette item belongs to the item of the new mode
        }
      }
      // Palette: variant (colour theme) of the current face/effect; remembered per item, applied when the menu closes
      else if (menu_state == Menu::item_variant)
      {
        if (menu_change != 0)
        {
          uint8_t idx = (ui.mode == UI_MODE_FACES) ? ui.face : ui.effect;
          uint8_t n = itemVariantCount(ui.mode, idx);
          ui.setVariantOf(ui.mode, idx, (ui.variantOf(ui.mode, idx) + n + (menu_change > 0 ? 1 : -1)) % n);
          updateMenuVariants(); // the Hue item follows (only with Pixel Custom)
        }
      }
      // Hue of Pixel Custom (15 deg steps); the preview redraws in it at once, the face takes it when the menu closes
      else if (menu_state == Menu::pixel_hue)
      {
        if (menu_change != 0)
          ui.pixel_hue = UiState::hueStep(ui.pixel_hue, menu_change);
      }
      // Content of the leftmost / rightmost tube of the clock face
      else if (menu_state == Menu::info_left || menu_state == Menu::info_right)
      {
        uint8_t &kind = (menu_state == Menu::info_left) ? ui.info_left : ui.info_right;
        if (menu_change != 0)
          kind = (kind + INFO_NUM_KINDS + menu_change) % INFO_NUM_KINDS;
      }
      // Where the side panels sit (a running face moves them itself, ClockFaceBase::syncLayout)
      else if (menu_state == Menu::face_layout)
      {
        if (menu_change != 0)
          ui.layout = UiState::layoutStep(ui.layout, menu_change);
      }
      // Night red mode (night window)
      else if (menu_state == Menu::night_red)
      {
        if (menu_change != 0)
        { // presets: Off, 21-07, 22-07, 23-07, 00-07, 00-08 (a custom window from the remote is kept as an extra option)
          MenuValues nv;
          nv.night_red = ui.night_red;
          nv.night_from = ui.night_from;
          nv.night_to = ui.night_to;
          uint8_t n = menuNightCount(nv);
          uint8_t idx = (menuNightIndex(nv) + n + (menu_change > 0 ? 1 : -1)) % n;
          menuNightApply(idx, ui.night_red, ui.night_from, ui.night_to);
        }
      }
      // Backlight pattern
      else if (menu_state == Menu::backlight_pattern)
      {
        if (menu_change != 0)
        {
          int8_t dir = menu_change > 0 ? 1 : -1;
          backlights.setNextPattern(dir);
          if (menuPatternHidden(Backlights::patterns_str[backlights.getPattern()].c_str()))
            backlights.setNextPattern(dir); // skip the diagnostic "Test" pattern
        }
      }
      // Backlight colour
      else if (menu_state == Menu::pattern_color)
      {
        if (menu_change != 0)
          backlights.adjustColorPhase(menu_change * 16);
      }
      // Backlight intensity
      else if (menu_state == Menu::backlight_intensity)
      {
        if (menu_change != 0) // 0..7, stops at the ends (no wrap: holding the button would spin around)
          backlights.setIntensity((uint8_t)constrain((int)backlights.getIntensity() + menu_change, 0, 7));
      }
      // 12 hour or 24 hour mode
      else if (menu_state == Menu::twelve_hour)
      {
        if (menu_change != 0)
          uclock.toggleTwelveHour(); // the face shows it when the menu closes
      }
      // Blank leading zero on the hours
      else if (menu_state == Menu::blank_hours_zero)
      {
        if (menu_change != 0)
          uclock.toggleBlankHoursZero(); // the face shows it when the menu closes
      }
      // UTC offset, whole hours or 15 minutes
      else if (menu_state == Menu::utc_offset)
      {
        if (menu_change != 0)
        {
          time_t step = 900; // 15 minutes; holding B/C repeats and then moves 4 steps (1 hour) at a time
          time_t newOffset = uclock.getTimeZoneOffset() + menu_change * step;
          // Keep the offset within -12..+12 hours. Passing +12 h wraps to -12 h and vice versa
          // (with a minutes part, e.g. +11:45 + 1 h, it jumps straight to -12:00).
          bool offsetWrapAround = false;
          if (newOffset > 43200)
          { // we just "passed" +12 hours -> set to -12 hours
            newOffset = -43200;
            offsetWrapAround = true;
          }
          if (newOffset < -43200 && !offsetWrapAround)
          { // we just passed -12 hours -> set to +12 hours
            newOffset = 43200;
          }
          uclock.setTimeZoneOffset(newOffset);
          uclock.loop(); // update the local time, the menu previews it
#ifdef DIMMING
          checkDimmingNeeded(); // check if we need dimming for the night, because timezone was changed
#endif
        }
      }
      // Screen brightness (applies to the clock faces, the effects and the menu itself)
      else if (menu_state == Menu::screen_brightness)
      {
        if (menu_change != 0)
        {
          int16_t pct = screenBrightnessPct();
          pct = constrain(((pct + 5) / 10) * 10 + menu_change * 10, 10, 100); // snap to 10 % steps
          applyScreenBrightnessPct(pct);
        }
      }
#ifdef WIFI_USE_WPS //  WPS code
      // connect to WiFi using wps pushbutton mode
      else if (menu_state == Menu::start_wps)
      {
        if (menu_change < 0)
        { // left button
          Serial.println("WiFi WPS start request");
          tfts.chip_select.setAll();
          tfts.fillScreen(TFT_BLACK);
          tfts.setTextColor(TFT_WHITE, TFT_BLACK);
#ifdef DISPLAY_SMALL
          tfts.setCursor(0, 0, 2); // Font 2. 16 pixel high
#else
          tfts.setCursor(0, 0, 4); // Font 4. 26 pixel high
#endif
          WiFiStartWps();
          CrashReport::note("menu"); menu_view.open(); // the screens were drawn directly: clear them and redraw every tube
        }
      }
#endif
#ifdef WEB_SETUP_PORTAL
      // WiFi + Home Assistant MQTT setup web page
      else if (menu_state == Menu::start_setup)
      {
        if (menu_change != 0)
        { // button was pressed (long press on a one-button clock)
          Serial.println("Web setup request");
          menu_view.close();     // the portal draws its own screens and needs the RAM
          runSetupPortal(false); // restarts the clock when finished
        }
      }
#endif
      menuRedraw(MenuView::ALL_TUBES);
      menu_refresh_ms = millis(); // both previews were just rendered
    }
  } // if (menu.stateChanged())

  // While the menu is open: refresh the live previews (seconds panel, local time) and follow brightness / night red.
  if (menu_view.isOpen() && menu.getState() != Menu::idle && millis() - menu_refresh_ms > 1000)
  {
    menu_refresh_ms = millis();
    menuRedraw(MenuView::PREVIEW_TUBES);
  }

  uint32_t time_in_loop = millis() - millis_at_top;
  if (time_in_loop < 20)
  {
    // (stock: loading the next clock bitmap into a buffer here - not needed, our faces are drawn by code)

    // Do we still have extra time? -> normally not in the same loop where image loading was done, but in the next loops
    time_in_loop = millis() - millis_at_top;
    if (time_in_loop < 20)
    {
#if defined(MQTT_PLAIN_ENABLED) || defined(MQTT_HOME_ASSISTANT)
      MQTTLoopInFreeTime(); // do less time critical MQTT tasks
#endif

#ifdef GEOLOCATION_ENABLED
      if (menu.getState() == Menu::idle)
        processGeoLocUpdate();
#endif // GEOLOCATION_ENABLED
      // Sleep for up to 20ms, less if we've spent time doing stuff above.
      time_in_loop = millis() - millis_at_top;
      if (time_in_loop < 20) // loop was faster than 20ms -> unusually fast, yield some time to other tasks
      {
        delay(20 - time_in_loop);
      }
    }
  }
#ifdef DEBUG_OUTPUT
  if (time_in_loop <= 2) // if the loop time is less than 2ms, we don't need to print it in detail
    Serial.print(".");
  else
  {
    Serial.print("time spent in loop (ms): "); // print the time spent in the loop
    Serial.println(time_in_loop);
  }
#endif // DEBUG_OUTPUT
}

// ---- On-screen menu: builds the page descriptor from the clock state and lets MenuView draw it ----
static MenuPageId menuPageFor(uint8_t state)
{
#ifdef WIFI_USE_WPS
  if (state == Menu::start_wps)
    return MP_WPS;
#endif
#ifdef WEB_SETUP_PORTAL
  if (state == Menu::start_setup)
    return MP_WEB_SETUP;
#endif
  return (MenuPageId)(state - 1); // ui_mode .. utc_offset map 1:1 to MP_MODE .. MP_TIME_ZONE
}

// The Palette menu item exists only while the current face/effect has more than one variant.
static void updateMenuVariants()
{
  uint8_t idx = (ui.mode == UI_MODE_FACES) ? ui.face : ui.effect;
  menu.setVariantsAvailable(itemVariantCount(ui.mode, idx) > 1);
  menu.setHueAvailable(itemHasHue(ui.mode, idx, ui.variantOf(ui.mode, idx)));
}

void menuRedraw(uint8_t tube_mask)
{
  Menu::states s = menu.getState();
  if (s == Menu::idle || !menu_view.isOpen())
    return;
  MenuValues v;
  v.ui_mode = ui.mode;
  v.face = ui.face;
  v.effect = ui.effect;
  v.face_variant = ui.variantOf(UI_MODE_FACES, ui.face);
  v.effect_variant = ui.variantOf(UI_MODE_EFFECTS, ui.effect);
  v.pixel_hue = ui.pixel_hue;
  v.brightness_pct = screenBrightnessPct();
  v.info_left = ui.info_left;
  v.info_right = ui.info_right;
  v.layout = ui.layout;
  v.night_red = ui.night_red;
  v.night_from = ui.night_from;
  v.night_to = ui.night_to;
  v.night_active = uiNightRedActive();
  v.pattern = backlights.getPattern();
  v.num_patterns = Backlights::num_patterns;
  for (uint8_t i = 0; i < Backlights::num_patterns && i < 8; i++)
    v.pattern_names[i] = Backlights::patterns_str[i].c_str();
  v.color_phase = backlights.getColorPhase();
  v.intensity = backlights.getIntensity();
  v.twelve_hour = uclock.getTwelveHour();
  v.blank_zero = uclock.getBlankHoursZero();
  v.utc_offset_s = (int32_t)uclock.getTimeZoneOffset();
  v.hour24 = uclock.getHour24();
  v.minute = uclock.getMinute();
  v.device_name = UniqueDeviceName;

  updateMenuVariants();
  uint8_t next = (uint8_t)menu.step(s, 1);
  uint8_t prev = (uint8_t)menu.step(s, -1);
  MenuPage p;
  menuBuildPage(menuPageFor(s), menu.visibleIndex(s), menu.visibleCount(), menuPageFor(prev), menuPageFor(next),
                menu.isEditing(), v, p);
  menu_view.show(p, uiScreenLevel(tfts.dimming), uiNightRedActive(), tube_mask); // same level as the faces
}

#ifdef DIMMING
#ifdef WEB_SETUP_PORTAL
#define NIGHT_START_NOW (hax.night_start_hour)
#define DAY_START_NOW (hax.day_start_hour)
#define TFT_NIGHT_LEVEL_NOW (hax.night_screen_level)
#define TFT_DAY_LEVEL_NOW (hax.day_screen_level)
#else
#define NIGHT_START_NOW (NIGHT_TIME)
#define DAY_START_NOW (DAY_TIME)
#define TFT_NIGHT_LEVEL_NOW (TFT_DIMMED_INTENSITY)
#define TFT_DAY_LEVEL_NOW (255)
#endif

bool isNightTime(uint8_t current_hour)
{ // check the actual hour is in the defined "night time"
#ifdef WEB_SETUP_PORTAL
  if (!hax.night_enabled || NIGHT_START_NOW == DAY_START_NOW)
    return false;
#endif
  if (DAY_START_NOW < NIGHT_START_NOW)
  { // "Night" spans across midnight so it is split between two days
    return (current_hour < DAY_START_NOW) || (current_hour >= NIGHT_START_NOW);
  }
  else
  { // "Night" starts after midnight, entirely contained within the current day
    return (current_hour >= NIGHT_START_NOW) && (current_hour < DAY_START_NOW);
  }
}

void checkDimmingNeeded()
{                                             // dim the display in the defined night time
  uint8_t current_hour = uclock.getHour24();  // for internal calcs we always use 24h format
  isDimmingNeeded = current_hour != hour_old; // check, if the hour has changed since last loop (from time passing by or from timezone change)
  if (isDimmingNeeded)
  {
#ifdef WEB_SETUP_PORTAL
    // Only touch the brightness when switching between day and night (or when forced via hour_old = 255),
    // not every hour - otherwise a brightness set from Home Assistant is undone at the start of each hour.
    static int8_t lastNightMode = -1; // -1 = not applied yet
    const int8_t nightMode = isNightTime(current_hour) ? 1 : 0;
    const bool forced = (hour_old == 255);
    hour_old = current_hour;
    if (!forced && nightMode == lastNightMode)
    {
      return;
    }
    lastNightMode = nightMode;
#endif
    Serial.print("Current hour = ");
    Serial.print(current_hour);
    Serial.print(", Night Time Start = ");
    Serial.print(NIGHT_START_NOW);
    Serial.print(", Day Time Start = ");
    Serial.println(DAY_START_NOW);
    if (isNightTime(current_hour))
    { // check if it is in the defined night time
      Serial.println("Set to night time mode (dimmed backlight)!");
      // Screen brightness is NOT touched here any more: it is ui.brightness, and in the ui night window ui.night_level.
      backlights.setDimming(true);
    }
    else
    {
      Serial.println("Set to day time mode!");
      backlights.setDimming(false); // restore the configured backlight intensity
    }
    Serial.print("Backlight intensity now: ");
    Serial.println(backlights.getEffectiveIntensity());
    updateClockDisplay(TFTs::force); // Redraw everything; software dimming will be done here
    hour_old = current_hour;
  }
}
#endif // DIMMING

#ifdef GEOLOCATION_ENABLED
bool GetGeoLocationTimeZoneOffset()
{
  Serial.println("\nStarting Geolocation API query...");

#ifdef GEOLOCATION_PROVIDER_IPAPI
  // Use IP-API.com -> Free tier has a 45 requests per minute limit!
  IPGeolocation location(GEOLOCATION_API_KEY, "IPAPI");
#elif defined(GEOLOCATION_PROVIDER_IPGEOLOCATION)
  // Use ipgeolocation.io -> Free tier has 1,000 requests per month limit!
  IPGeolocation location(GEOLOCATION_API_KEY, "IPGEOLOCATION");
#elif defined(GEOLOCATION_PROVIDER_ABSTRACTAPI)
  // Use AbstractAPI.com -> Free tier has 1,000 requests AT ALL per account!
  IPGeolocation location(GEOLOCATION_API_KEY, "ABSTRACTAPI");
#else
  // No provider defined -> default to IP-API.com
  IPGeolocation location(GEOLOCATION_API_KEY, "IPAPI");
#endif

  IPGeo ipg;
  if (location.updateStatus(&ipg))
  {
    Serial.println(String("Geo Time Zone: ") + String(ipg.tz));
    Serial.println(String("Geo TZ Offset: ") + String(ipg.offset));          // primary value of interest
    Serial.println(String("Geo Current Time: ") + String(ipg.current_time)); // currently unused but handy for debugging
    const double rawOffsetHours = ipg.offset;
    const int32_t newOffsetSeconds = static_cast<int32_t>(lround(rawOffsetHours * 3600.0));

    if ((newOffsetSeconds % (15 * 60)) != 0)
    {
      Serial.print("GeoLoc rejected offset not aligned to 15 min grid (seconds): ");
      Serial.println(newOffsetSeconds);
      return false;
    }

    const bool hasValidStoredOffset = stored_config.config.uclock.is_valid == StoredConfig::valid;
    const int32_t previousOffsetSeconds = static_cast<int32_t>(stored_config.config.uclock.time_zone_offset);
    const int32_t defaultOffsetSeconds = 1 * 3600;

    if (hasValidStoredOffset && previousOffsetSeconds != 0 && previousOffsetSeconds != defaultOffsetSeconds)
    {
      int32_t diff = newOffsetSeconds - previousOffsetSeconds;
      if (diff < 0)
      {
        diff = -diff;
      }

      if (diff > (2 * 3600)) // more than 2 hours difference -> verify with retry
      {
        Serial.print("GeoLoc offset deviates by more than 2h from stored value (prev: ");
        Serial.print(previousOffsetSeconds);
        Serial.print("s, new: ");
        Serial.print(newOffsetSeconds);
        Serial.println("s). Retrying in 30s to verify...");
        delay(30000);

        if (location.updateStatus(&ipg))
        {
          const double rawOffsetHoursRetry = ipg.offset;
          const int32_t retryOffsetSeconds = static_cast<int32_t>(lround(rawOffsetHoursRetry * 3600.0));

          if ((retryOffsetSeconds % (15 * 60)) == 0)
          {
            int32_t diffRetry = retryOffsetSeconds - newOffsetSeconds;
            if (diffRetry < 0) diffRetry = -diffRetry;

            if (diffRetry <= 900)
            {
              Serial.print("GeoLoc retry confirmed new offset (");
              Serial.print(retryOffsetSeconds);
              Serial.println("s). Applying update.");
              GeoLocTZoffset = static_cast<double>(retryOffsetSeconds) / 3600.0;
              return true;
            }

            Serial.print("GeoLoc retry offset (");
            Serial.print(retryOffsetSeconds);
            Serial.print("s) differs from first attempt (");
            Serial.print(newOffsetSeconds);
            Serial.println("s). Update rejected.");
            return false;
          }

          Serial.println("GeoLoc retry returned offset not aligned to 15-min grid. Rejected.");
          return false;
        }

        Serial.println("GeoLoc retry failed. Update rejected.");
        return false;
      }
    }

    GeoLocTZoffset = static_cast<double>(newOffsetSeconds) / 3600.0;
    Serial.println(String("Geo TZ Offset (applied): ") + String(GeoLocTZoffset));
    return true;
  }

  Serial.println("Geolocation failed.");
  return false;
}
#endif

#ifdef GEOLOCATION_ENABLED
void checkUpdateGeoLocNeeded()
{
#ifdef WEB_SETUP_PORTAL
  if (!hax.tz_auto)
    return; // timezone is set manually from Home Assistant
#endif
  const uint8_t currentDay = uclock.getDay();           // Get current day of month
  const uint8_t currentHour = uclock.getHour24();       // local hour, based on the (maybe stale) stored offset
  const uint8_t currentWeekday = weekday(uclock.loop_time + uclock.getTimeZoneOffset()); // local weekday (TimeLib defines Sunday as weekday 1)
  const bool isSunday = (currentWeekday == 1);

  // Only on Sundays. `isGeoLocTimeWindow` is set to true between :00:05 and :00:59 of the hours 02, 03 and 04
  // (local time), because daylight saving time changes happen in that range.
  // While the stored offset is still the old one, the displayed hour is off by one hour
  // (ahead when switching to winter time, behind when switching to summer time). Three slots are used to
  // catch the transition in both directions: switching to summer time becomes visible at 02:00 and
  // switching to winter time at 03:00 (both in displayed local time).
  // Every slot is queried only once (see GeoLocLastQueryDay/GeoLocLastQueryHour), so a successful query in an
  // earlier slot does NOT prevent the decisive later slot from being queried - an early query can still return
  // the valid old offset, because the transition has not happened yet.
  // GeoLoc update mechanism in the main 'loop free time slot' is then triggered, because `GeoLocNeedsUpdate` is set to true here.
  const bool isGeoLocTimeWindow = (currentHour >= 2) && (currentHour <= 4) && (uclock.getMinute() == 0) && (uclock.getSecond() > 5);
  const bool slotAlreadyQueried = (GeoLocLastQueryDay == currentDay) && (GeoLocLastQueryHour == currentHour);
  const bool isGeoLocWindow = isSunday && !slotAlreadyQueried && isGeoLocTimeWindow;

  if (!GeoLocNeedsUpdate && isGeoLocWindow)
  {
    Serial.print("GeoLoc needs update! Current date (DD.MM.YYYY): ");
    Serial.print(currentDay);
    Serial.print(".");
    Serial.print(uclock.getMonth());
    Serial.print(".");
    Serial.println(uclock.getYear());

    // Set flags and counters for GeoLoc update process
    GeoLocNeedsUpdate = true;
    GeoLocFailedAttempts = 0;
    GeoLocNextRetryMillis = 0;
    GeoLocAttemptDay = currentDay;
  }
}

#ifdef WEB_SETUP_PORTAL
// Home Assistant switched "automatic timezone" on: look the timezone up again soon.
void geolocRequestUpdateNow()
{
  GeoLocNeedsUpdate = true;
  GeoLocFailedAttempts = 0;
  GeoLocNextRetryMillis = 0;
  GeoLocAttemptDay = uclock.getDay();
}
#endif

void processGeoLocUpdate()
{
#ifdef WEB_SETUP_PORTAL
  if (!hax.tz_auto)
  {
    GeoLocNeedsUpdate = false;
    return;
  }
#endif
  if (!GeoLocNeedsUpdate)
  {
    return; // no update needed
  }

  const uint32_t now = millis();
  const uint8_t today = uclock.getDay();

  if (GeoLocAttemptDay != today)
  { // New day, reset attempt counter
    GeoLocFailedAttempts = 0;
    GeoLocNextRetryMillis = 0;
    GeoLocAttemptDay = today;
  }

  if (GeoLocFailedAttempts >= GEOLOC_MAX_FAILURES_PER_DAY)
  {
    Serial.println("GeoLocation update skipped: failure limit reached for today.");
    GeoLocNeedsUpdate = false;
    return; // give up for today
  }

  if (now < GeoLocNextRetryMillis)
  {
    return; // not yet time for next retry
  }

  Serial.println("Daily update for geolocation timezone offset...");

  // Remember this window slot, so it is not queried again (this also prevents repeated queries within the
  // same minute). The later slots of the day stay available, because a DST transition may not be visible yet.
  GeoLocLastQueryDay = today;
  GeoLocLastQueryHour = uclock.getHour24();

  const int32_t GeoLocTZOffsetOld = uclock.getTimeZoneOffset() / 3600;
  Serial.print("Current TZ offset (hours): ");
  Serial.println(GeoLocTZOffsetOld);

  Serial.println("Querying GeoLocation API...");
  if (GetGeoLocationTimeZoneOffset())
  {
    // GetGeoLocationTimeZoneOffset() only fills GeoLocTZoffset (in hours), it does not touch the clock!
    // So the fetched offset has to be applied and persisted here, otherwise the clock keeps running
    // with the offset from the last boot and never follows a daylight saving time change.
    const time_t newOffsetSeconds = static_cast<time_t>(lround(GeoLocTZoffset * 3600.0));
    if (newOffsetSeconds != uclock.getTimeZoneOffset())
    {
      Serial.print("Applying new TZ offset (seconds): ");
      Serial.println(static_cast<int32_t>(newOffsetSeconds));

      uclock.setTimeZoneOffset(newOffsetSeconds); // apply the fetched offset to the running clock
      uclock.loop();                              // recompute local_time with the new offset

      if (tfts.isEnabled())
      {
        updateClockDisplay(TFTs::force); // redraw all digits with the new local time
      }
#ifdef DIMMING
      checkDimmingNeeded(); // a timezone change can move the clock into or out of night time
#endif

      Serial.println("Saving config! Triggered by timezone change...");
      stored_config.save(); // persist the new offset so it survives a reboot
    }

    const int32_t GeoLocTOffsetNew = uclock.getTimeZoneOffset() / 3600;
    Serial.print("New TZ offset (hours): ");
    Serial.println(GeoLocTOffsetNew);

    GeoLocNeedsUpdate = false;
    GeoLocFailedAttempts = 0;
    GeoLocNextRetryMillis = 0;
    return; // success for this window slot!
  }

  GeoLocFailedAttempts++;
  if (GeoLocFailedAttempts >= GEOLOC_MAX_FAILURES_PER_DAY)
  {
    Serial.println("GeoLocation update aborted after repeated failures today.");
    GeoLocNeedsUpdate = false;
    return; // give up for today
  }

  // Schedule next retry
  GeoLocNextRetryMillis = now + GEOLOC_RETRY_BACKOFF_MS;
  Serial.print("GeoLocation retry scheduled in ");
  Serial.print(GEOLOC_RETRY_BACKOFF_MS / 1000);
  Serial.println(" seconds.");
}
#endif // GEOLOCATION_ENABLED

void updateClockDisplay(TFTs::show_t show)
{
  // The stock bitmap clock is not used any more: our code-drawn clock faces show the time.
  // The function stays because the stock code calls it from many places (dimming, MQTT, ...).
  (void)show;
  return;
  // Refresh, starting with seconds.
  tfts.setDigit(SECONDS_ONES, uclock.getSecondsOnes(), show);
  tfts.setDigit(SECONDS_TENS, uclock.getSecondsTens(), show);
  tfts.setDigit(MINUTES_ONES, uclock.getMinutesOnes(), show);
  tfts.setDigit(MINUTES_TENS, uclock.getMinutesTens(), show);
  tfts.setDigit(HOURS_ONES, uclock.getHoursOnes(), show);
  tfts.setDigit(HOURS_TENS, uclock.getHoursTens(), show);
}
