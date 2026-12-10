#include "CrashReport.h"

#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <esp_system.h>
#include <esp_partition.h>
#include <esp_core_dump.h>
#include <esp_heap_caps.h>
#include <esp_ota_ops.h>

namespace
{
  const uint32_t MAGIC = 0xC0DE5EEE; // bumped with the crash_streak field (old layout = reinitialised)
  const uint8_t RING = 16;

  struct Crumb
  {
    uint32_t ms;      // uptime when noted
    uint32_t free;    // free 8-bit heap
    uint32_t largest; // largest free block
    char what[20];
  };

  struct Crumbs
  {
    uint32_t magic;
    uint32_t boots;
    uint8_t next;
    uint8_t count;
    uint32_t min_free; // lowest free heap seen in that boot
    uint8_t crash_streak; // crash resets in a row without a stable minute in between
    Crumb ring[RING];
  };

  RTC_NOINIT_ATTR Crumbs rtc; // survives a panic / watchdog reset (not a power cut)
  Crumbs prev;                // copy of the previous boot, shown in the report
  bool prev_valid = false;
  esp_reset_reason_t reason;
  uint8_t streak = 0;     // crash_streak of this boot (kept after the RTC copy is cleared by a stable minute)
  bool safe = false;
  const uint8_t SAFE_AFTER = 2;     // crashes in a row -> safe mode
  const uint8_t BLANK_AFTER = 4;    // still crashing in safe mode -> start no item at all
  const uint32_t STABLE_MS = 60000; // this long without a crash clears the streak
  const uint32_t HANG_MS = 120000;      // loop() silent this long (not paused) -> deliberate crash, counted like any other
  const uint32_t BOOT_HANG_MS = 180000; // setup() (begin() .. armWatchdog()) longer than this -> crash too
  volatile uint32_t beat = 0;           // millis() of the last CrashReport::loop()
  volatile uint32_t hang_limit = BOOT_HANG_MS;
  bool wd_started = false;
  volatile bool paused = false;     // a known long blocking job (setup portal, OTA upload) is running
  volatile bool hang_fired = false;

  // Hang watchdog: a hung loop() resets nothing by itself (only the network stack keeps answering ping), so the
  // boot-loop guard would never see it. This task on core 0 turns a silent loop() into a crash reset.
  void push(Crumbs &c, const char *what); // defined below

  // Race-free check: `beat` is written by loop() on the other core. Read it FIRST, then millis(), and compare as a
  // signed difference: if loop() beats between the two reads, the difference is negative (= just alive), not a huge
  // unsigned number. (20.11.2026: the old order millis() - beat fired a false "hang" once in ~17 h.) Two seconds over
  // the limit in a row are required, and the values go into the breadcrumbs before the deliberate crash.
  void watchdogTask(void *)
  {
    uint8_t over = 0;
    for (;;)
    {
      vTaskDelay(pdMS_TO_TICKS(1000));
      const uint32_t b = beat;
      const int32_t silent = (int32_t)(millis() - b);
      if (paused || hang_fired || silent <= (int32_t)hang_limit)
      {
        over = 0;
        continue;
      }
      if (++over < 2)
        continue;
      hang_fired = true;
      char note[24];
      snprintf(note, sizeof(note), "wd %lus", (unsigned long)(silent / 1000));
      push(rtc, note);
      Serial.println(hang_limit == BOOT_HANG_MS ? "CrashReport: setup() hung, crashing on purpose"
                                                : "CrashReport: loop() hung, crashing on purpose");
      abort();
    }
  }

  // The watchdog task starts in begin(), so a hang inside setup() (a blocking network call before OTA and the
  // report are up) also ends in a counted crash instead of a dead clock that only answers ping (20.11.2026).
  void startWatchdogTask()
  {
    if (wd_started)
      return;
    wd_started = true;
    xTaskCreatePinnedToCore(watchdogTask, "hangwd", 2048, nullptr, 5, nullptr, 0);
  }

  bool isCrash(esp_reset_reason_t r)
  {
    return r == ESP_RST_PANIC || r == ESP_RST_INT_WDT || r == ESP_RST_TASK_WDT || r == ESP_RST_WDT;
  }

  WebServer *server = nullptr;
  const char *g_token = nullptr; // no token = no server
  String g_host;                 // mDNS name without ".local" (Host header check)
  const char *g_title = "Crash report";
  uint16_t g_port = 8080;
  void (*sections[4])(String &) = {};
  uint8_t num_sections = 0;
  struct Extra
  {
    const char *uri;
    void (*fn)(WebServer &);
  };
  Extra extras[8];
  uint8_t num_extras = 0;
  uint32_t last_sample = 0;

  const char *reasonName(esp_reset_reason_t r)
  {
    switch (r)
    {
    case ESP_RST_POWERON: return "power on";
    case ESP_RST_EXT: return "external pin";
    case ESP_RST_SW: return "software restart (esp_restart, e.g. after OTA)";
    case ESP_RST_PANIC: return "PANIC (exception / abort)";
    case ESP_RST_INT_WDT: return "INTERRUPT WATCHDOG";
    case ESP_RST_TASK_WDT: return "TASK WATCHDOG";
    case ESP_RST_WDT: return "other watchdog";
    case ESP_RST_DEEPSLEEP: return "deep sleep wake";
    case ESP_RST_BROWNOUT: return "BROWNOUT (power dip)";
    case ESP_RST_SDIO: return "SDIO";
    default: return "unknown";
    }
  }

  void sample(Crumbs &c)
  {
    uint32_t f = heap_caps_get_free_size(MALLOC_CAP_8BIT);
    if (f < c.min_free)
      c.min_free = f;
  }

  void push(Crumbs &c, const char *what)
  {
    Crumb &k = c.ring[c.next];
    k.ms = millis();
    k.free = heap_caps_get_free_size(MALLOC_CAP_8BIT);
    k.largest = heap_caps_get_largest_free_block(MALLOC_CAP_8BIT);
    strncpy(k.what, what, sizeof(k.what) - 1);
    k.what[sizeof(k.what) - 1] = '\0';
    c.next = (c.next + 1) % RING;
    if (c.count < RING)
      c.count++;
    if (k.free < c.min_free)
      c.min_free = k.free;
  }

  void printCrumbs(String &out, const Crumbs &c)
  {
    out += "  min free heap: " + String(c.min_free) + "\n";
    out += "     uptime ms    free  largest  event\n";
    for (uint8_t i = 0; i < c.count; i++)
    {
      const Crumb &k = c.ring[(c.next + RING - c.count + i) % RING];
      char line[80];
      snprintf(line, sizeof(line), "  %12lu %7lu  %7lu  %s\n", (unsigned long)k.ms, (unsigned long)k.free,
               (unsigned long)k.largest, k.what);
      out += line;
    }
  }

  // Token (constant time) and Host = the device itself (IP or <hostname>.local, stops DNS rebinding). Answers 403 itself when not allowed.
  bool allowed()
  {
    if (g_token != nullptr && g_token[0] != '\0')
    {
    const String k = server->arg("k");
    const char *t = g_token;
    size_t n = strlen(t);
    uint8_t diff = (k.length() == n) ? 0 : 1;
    for (size_t i = 0; i < n; i++)
      diff |= (uint8_t)(i < k.length() ? k[i] : 0) ^ (uint8_t)t[i];
    String host = server->hostHeader();
    int colon = host.indexOf(':');
    if (colon >= 0)
      host = host.substring(0, colon);
    bool host_ok = host == WiFi.localIP().toString() || (g_host.length() && host.equalsIgnoreCase(g_host + ".local"));
    if (diff == 0 && host_ok)
      return true;
    }
    server->send(403, "text/plain", "forbidden\n");
    return false;
  }

  void handleRoot()
  {
    if (!allowed())
      return;
    String out;
    out.reserve(3000);
    out += String(g_title) + "\n\n";
    out += "This boot: reset reason = " + String(reasonName(reason)) + " (" + String((int)reason) + ")";
    out += ", boot #" + String(rtc.boots) + ", uptime " + String(millis() / 1000) + " s\n";
    if (safe)
      out += "SAFE MODE: " + String(streak) + " crash resets in a row, the saved state was not restored" +
             String(streak >= BLANK_AFTER ? " (minimal mode)" : "") + ". Read the core dump below, flash a fix by OTA.\n";
    const esp_app_desc_t *app = esp_ota_get_app_description();
    char sha[17];
    esp_ota_get_app_elf_sha256(sha, sizeof(sha));
    out += "Running firmware: " + String(app->version) + ", ELF sha256 " + String(sha) + "...\n";
    out += "Heap now: free " + String(heap_caps_get_free_size(MALLOC_CAP_8BIT)) + ", largest block " +
           String(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT)) + ", min " + String(ESP.getMinFreeHeap()) + "\n\n";

    for (uint8_t i = 0; i < num_sections; i++)
      sections[i](out); // app specific lines (e.g. frame timings)
    out += "== Stored core dump ==\n";
    size_t addr = 0, size = 0;
    if (esp_core_dump_image_get(&addr, &size) != ESP_OK || size == 0)
    {
      out += "  none\n";
    }
    else
    {
      out += "  size " + String(size) + " bytes (download: GET /coredump, erase: POST /clear)\n";
      esp_core_dump_summary_t *s = (esp_core_dump_summary_t *)calloc(1, sizeof(esp_core_dump_summary_t));
      if (s != nullptr && esp_core_dump_get_summary(s) == ESP_OK)
      {
        char line[96];
        snprintf(line, sizeof(line), "  task %s, PC 0x%08lx, cause %lu, vaddr 0x%08lx\n", s->exc_task,
                 (unsigned long)s->exc_pc, (unsigned long)s->ex_info.exc_cause, (unsigned long)s->ex_info.exc_vaddr);
        out += line;
        out += "  crashed firmware ELF sha256: " + String((const char *)s->app_elf_sha256) + "\n";
        out += "  backtrace" + String(s->exc_bt_info.corrupted ? " (CORRUPTED)" : "") + ":";
        for (uint32_t i = 0; i < s->exc_bt_info.depth && i < 16; i++)
        {
          snprintf(line, sizeof(line), " 0x%08lx", (unsigned long)s->exc_bt_info.bt[i]);
          out += line;
        }
        out += "\n";
      }
      else
      {
        out += "  (summary not readable)\n";
      }
      free(s);
    }

    out += "\n== Previous boot: last events before the reset ==\n";
    if (prev_valid)
      printCrumbs(out, prev);
    else
      out += "  none (power cut or first boot with this firmware)\n";
    out += "\n== This boot ==\n";
    printCrumbs(out, rtc);
    server->send(200, "text/plain; charset=utf-8", out);
  }

  void handleCoredump()
  {
    if (!allowed())
      return;
    const esp_partition_t *p = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_COREDUMP, NULL);
    size_t addr = 0, size = 0;
    if (p == nullptr || esp_core_dump_image_get(&addr, &size) != ESP_OK || size == 0)
    {
      server->send(404, "text/plain", "no core dump\n");
      return;
    }
    server->setContentLength(size);
    server->send(200, "application/octet-stream", "");
    uint8_t buf[512];
    for (size_t off = 0; off < size; off += sizeof(buf))
    {
      size_t n = min(sizeof(buf), size - off);
      if (esp_partition_read(p, (addr - p->address) + off, buf, n) != ESP_OK)
        break;
      server->sendContent((const char *)buf, n);
    }
  }

  void handleClear()
  {
    if (!allowed())
      return;
    esp_err_t e = esp_core_dump_image_erase();
    server->send(200, "text/plain", e == ESP_OK ? "core dump erased\n" : "erase failed\n");
  }

  // Deliberate crash, to test the boot-loop guard end to end (two of these in a row -> safe mode).
  void handlePanic()
  {
    if (!allowed())
      return;
    server->send(200, "text/plain", "crashing now\n");
    delay(200);
    abort();
  }

  // Deliberate hang of loop() (network stays up), to test the hang watchdog: it should crash in 2 minutes.
  void handleHang()
  {
    if (!allowed())
      return;
    server->send(200, "text/plain", "hanging loop() now\n");
    for (;;)
      delay(100);
  }
}

namespace CrashReport
{
  void begin()
  {
    reason = esp_reset_reason();
    bool rtc_ok = (rtc.magic == MAGIC) && rtc.count <= RING && rtc.next < RING;
    if (rtc_ok && reason != ESP_RST_POWERON)
    {
      prev = rtc;
      prev_valid = true;
    }
    uint32_t boots = rtc_ok ? rtc.boots + 1 : 1;
    streak = isCrash(reason) ? (uint8_t)((rtc_ok ? rtc.crash_streak : 0) + 1) : 0;
    if (streak == 0xFF)
      streak = 0xFE;
    safe = streak >= SAFE_AFTER;
    memset(&rtc, 0, sizeof(rtc));
    rtc.crash_streak = streak;
    rtc.magic = MAGIC;
    rtc.boots = boots;
    rtc.min_free = UINT32_MAX;
    push(rtc, safe ? "boot SAFE" : "boot");
    Serial.printf("CrashReport: reset reason %s, boot #%lu, crash streak %u%s\n", reasonName(reason), (unsigned long)boots,
                  streak, safe ? " -> SAFE MODE" : "");
    beat = millis();
    startWatchdogTask(); // guards setup() with BOOT_HANG_MS until armWatchdog()
  }

  void armWatchdog()
  {
    beat = millis();
    hang_limit = HANG_MS; // setup() is over: from here on loop() must beat
    startWatchdogTask();
  }

  void pause(bool on)
  {
    beat = millis();
    paused = on;
    push(rtc, on ? "wd pause" : "wd resume");
  }

  bool safeMode() { return safe; }
  bool safeModeBlank() { return streak >= BLANK_AFTER; }
  uint8_t crashStreak() { return streak; }

  void setAccess(const char *token, const char *hostname, uint16_t port)
  {
    g_token = token;
    g_host = hostname ? hostname : "";
    g_port = port;
  }

  void setTitle(const char *title) { g_title = title; }

  void addSection(void (*fn)(String &out))
  {
    if (num_sections < 4)
      sections[num_sections++] = fn;
  }

  void addHandler(const char *uri, void (*fn)(WebServer &))
  {
    if (num_extras < 8)
      extras[num_extras++] = {uri, fn};
  }

  void note(const char *what)
  {
    push(rtc, what);
  }

  void loop()
  {
    uint32_t now = millis();
    beat = now;
    if (rtc.crash_streak && now > STABLE_MS)
      rtc.crash_streak = 0; // a stable minute: the next crash starts counting from 1 again
    if (now - last_sample >= 1000)
    {
      last_sample = now;
      sample(rtc);
    }
    if (g_token == nullptr || g_token[0] == '\0')
      return; // no token configured: no diagnostic server
    if (WiFi.status() != WL_CONNECTED)
      return;
    if (server == nullptr)
    {
      server = new WebServer(g_port);
      server->on("/", handleRoot);
      server->on("/coredump", handleCoredump);
      server->on("/clear", HTTP_POST, handleClear);
      server->on("/panic", HTTP_POST, handlePanic);
      server->on("/hang", HTTP_POST, handleHang);
      for (uint8_t i = 0; i < num_extras; i++)
      {
        void (*fn)(WebServer &) = extras[i].fn;
        server->on(extras[i].uri, [fn]() {
          if (allowed())
            fn(*server);
        });
      }
      server->begin();
      Serial.printf("CrashReport: http://%s:%u/\n", WiFi.localIP().toString().c_str(), g_port);
    }
    server->handleClient();
  }
}
