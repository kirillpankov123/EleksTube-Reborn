#ifndef MENU_H
#define MENU_H

/*
 * The menu system for the EleksTubeHAX firmware.
 * TODO This system could probably be generalized into a virtual class, but I'm starting
 * with writing it special purpose.
 */
#include <Arduino.h>
#include "Buttons.h"

class Menu
{
public:
  Menu() : state(idle), change(0), millis_last_button_press(0), state_changed(false) {}
  void begin() {}
  void loop(Buttons &buttons);

#ifndef WIFI_USE_WPS
  enum states
  {
    idle = 0,            // idle == out of menu.
    // Custom UI items come first in the menu.
    ui_mode,             // Clock faces or effects.
    item_variant,        // Variant (colour theme) of the current face/effect; hidden while it has only one.
    pixel_hue,           // Hue of the Pixel "Custom" variant (15 deg steps); only while Pixel Custom is chosen.
    screen_brightness,   // Brightness of the displays (10..100 %).
    info_left,           // Content of the leftmost tube of the clock face.
    info_right,          // Content of the rightmost tube of the clock face.
    face_layout,         // Where the two side panels sit: Left / Sides / Right (UiState::layout).
    night_red,           // Red clock faces between 00:00 and 07:00 (on/off).
    backlight_pattern,   // Change the backlight patterns.
    pattern_color,       // Change the backlight pattern color. TODO pattern speeds?
    backlight_intensity, // Change how bright the backlight LEDs are.
    twelve_hour,         // Select 12 hour or 24 hour format.
    blank_hours_zero,    // Whether to blank the leading zero in the hours column.
    utc_offset,          // Change the UTC offset in 15 minute steps (hold to move fast).
#ifdef WEB_SETUP_PORTAL
    start_setup,         // open the WiFi / MQTT web setup page (long press)
#endif
    // When there's more things to change in the menu, add them here.
    num_states
  };
#else
  enum states
  {
    idle = 0,            // idle == out of menu.
    // Custom UI items come first in the menu.
    ui_mode,             // Clock faces or effects.
    item_variant,        // Variant (colour theme) of the current face/effect; hidden while it has only one.
    pixel_hue,           // Hue of the Pixel "Custom" variant (15 deg steps); only while Pixel Custom is chosen.
    screen_brightness,   // Brightness of the displays (10..100 %).
    info_left,           // Content of the leftmost tube of the clock face.
    info_right,          // Content of the rightmost tube of the clock face.
    face_layout,         // Where the two side panels sit: Left / Sides / Right (UiState::layout).
    night_red,           // Red clock faces between 00:00 and 07:00 (on/off).
    backlight_pattern,   // Change the backlight patterns.
    pattern_color,       // Change the backlight pattern color. TODO pattern speeds?
    backlight_intensity, // Change how bright the backlight LEDs are.
    twelve_hour,         // Select 12 hour or 24 hour format.
    blank_hours_zero,    // Whether to blank the leading zero in the hours column.
    utc_offset,          // Change the UTC offset in 15 minute steps (hold to move fast).
    start_wps,           // connect to WiFi using wps pushbutton mode
    // When there's more things to change in the menu, add them here.
    num_states
  };
#endif

  const static String state_str[num_states];

  states getState() { return (state); }
  // Two levels: the list of items (B/C browse, A opens) and editing one item (B/C change, A or D back).
  bool isEditing() { return (editing); }
  // The Palette item (item_variant) is only in the list while the current face/effect has more than one variant.
  // main.cpp sets this before every loop(), from itemVariantCount() of the item the menu is about to change.
  void setVariantsAvailable(bool on) { has_variants = on; }
  // The Hue item is listed only while the current item has an adjustable hue (Items.h itemHasHue: Pixel Custom).
  void setHueAvailable(bool on) { has_hue = on; }
  bool isHidden(states s) const
  {
    return (s == item_variant && !has_variants) || (s == pixel_hue && !has_hue);
  }
  // Neighbouring visible item (wraps, skips idle and hidden items).
  states step(states s, int8_t dir) const;
  // 1-based position and total of the visible items (for "3/12").
  uint8_t visibleIndex(states s) const;
  uint8_t visibleCount() const
  {
    return (num_states - 1) - (has_variants ? 0 : 1) - (has_hue ? 0 : 1);
  }
  // Items that act as soon as A opens them (no editing level).
  static bool isAction(states s);
  int8_t getChange() { return (change); }

  String getStateStr() { return state_str[state]; }
  bool stateChanged() { return (state_changed); }
  // Leave the menu silently (no redraw/save trigger), e.g. when a full screen mode takes over.
  void forceIdle()
  {
    state = idle;
    editing = false;
    state_changed = false;
  }
#ifdef CAPACITIVE_TOUCH_BUTTONS
  bool isPowerToggle() { return (power_toggle); }
#endif

private:
  const uint32_t idle_timeout_ms = 120000; // Leave the menu after 2 minutes without a button press.

  // State variables
  states state;
  bool editing = false;
  bool has_variants = false;
  bool has_hue = false;
  int8_t change; // 0 == no action, positive == right button, negative == left button.
                 // For now, these are only +1 and -1. But we might enable acceleration or similar later.
  uint32_t millis_last_button_press;
  uint32_t millis_press = 0;     // when A or C went down (hold to repeat on sliders)
  uint32_t millis_repeat_at = 0; // next repeated step while held
  bool state_changed; // So we're not redrawing the screen every damn time, signal if the state has changed.
#ifdef CAPACITIVE_TOUCH_BUTTONS
  bool power_toggle = false; // Set for one loop when a display power-toggle gesture fires.
#endif
};

#endif // MENU_H
