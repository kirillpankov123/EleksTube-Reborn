#ifndef CRASH_REPORT_H
#define CRASH_REPORT_H

/*
 * esp32-guard: crash report over WiFi + boot-loop guard + hang watchdog for ESP32 (Arduino-ESP32 2.x / IDF 4.4).
 * Reusable module (first used in the EleksTube PR1 clock, 16.11.2026). See README.md.
 *
 * Report (plain text, needs the token):  http://<device>:<port>/?k=<token>
 *   reset reason, firmware, heap, app sections, summary of the stored core dump (task, PC, cause, backtrace),
 *   the last 16 breadcrumbs of the previous boot and of this one (RTC memory: survive a crash, not a power cut).
 *   GET /coredump (ELF), POST /clear (erase dump), POST /panic (deliberate crash), POST /hang (deliberate loop() hang).
 * Needs a "coredump" partition and CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH (Arduino-ESP32 2.x has it on).
 * Protection: every page needs the token; Host header must be the device (IP or <hostname>.local). No token = no server.
 *
 * Boot-loop guard: crash resets (panic / watchdogs) in a row are counted in RTC memory, a stable minute clears it.
 *   2 in a row -> safeMode(): the app must NOT restore its saved state (start a minimal, known-good mode instead);
 *   4 in a row -> safeModeBlank(): start nothing optional at all. WiFi + OTA + this report must keep working.
 * Hang watchdog: begin() starts it with a 3 min limit for setup(); armWatchdog() at the end of setup switches to
 *   loop() must beat every 2 min. A hang -> deliberate crash, so it is counted
 *   too. pause(true/false) around known long blocking jobs (OTA upload, config portal).
 *
 * Integration (see README for the full checklist):
 *   setup():  CrashReport::begin();  ... CrashReport::setAccess(TOKEN, hostname, 8080);
 *             if (CrashReport::safeMode()) { minimal mode } else { restore saved state }
 *             CrashReport::armWatchdog();
 *   loop():   CrashReport::loop();     (also feeds the hang watchdog)
 *   OTA:      onStart -> CrashReport::pause(true); onError -> CrashReport::pause(false)
 */

#include <Arduino.h>

class WebServer;

namespace CrashReport
{
  void begin();                // first thing in setup(): reset reason, crash streak, core dump, previous breadcrumbs
  void setAccess(const char *token, const char *hostname, uint16_t port = 8080); // token must stay valid (static)
  void setTitle(const char *title);                // first line of the report
  void addSection(void (*fn)(String &out));        // app specific report lines (up to 4)
  void note(const char *what);                     // breadcrumb (cheap, no flash writes)
  void loop();                                     // every loop(): heap sample, watchdog beat, HTTP when WiFi is up
  void addHandler(const char *uri, void (*fn)(WebServer &server)); // extra pages behind the token (up to 8)

  bool safeMode();      // 2+ crash resets in a row: don't restore the saved state
  bool safeModeBlank(); // 4+ in a row: start nothing optional
  uint8_t crashStreak();
  void armWatchdog();   // end of setup(): from now on a silent loop() (2 min) ends in a crash reset
  void pause(bool on);  // around long blocking jobs (OTA upload, config portal)
}

#endif // CRASH_REPORT_H
