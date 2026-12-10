#include "Menu.h"

// Big ol' state machine: menu and buttons as the state, buttons as the transition triggers.

#if defined(CAPACITIVE_TOUCH_BUTTONS)
// ─────────────────────────────────────────────────────────────────────────────
// 2-button capacitive touch menu  (D-Esign: LEFT ring = GPIO32, RIGHT = GPIO33)
//
//  Both rings idle                  → nothing
//  Any short tap release (idle)     → wake menu, enter first menu item
//  LEFT  short (up_edge)            → decrement value  (change--)
//  RIGHT short (up_edge)            → increment value  (change++)
//  RIGHT long  (500 ms)             → next menu item
//  LEFT  long  (500 ms, in menu)    → exit to idle
//  LEFT  long  (500 ms, idle)       → toggle display power
//
// The menu wakes on up_edge (release), NOT on down_edge (press). This is
// intentional: it allows a LEFT long-press while idle to be captured by the
// power-toggle handler before the menu ever opens. A long press fires
// down_long_edge after 500 ms and releases via up_long_edge (not up_edge),
// so only a genuine short tap triggers the up_edge that opens the menu.
// ─────────────────────────────────────────────────────────────────────────────
void Menu::loop(Buttons &buttons)
{
  Button::state left_state = buttons.left.getState();
  Button::state right_state = buttons.right.getState();

  change = 0;
  state_changed = false;
  power_toggle = false;

  // Early out for fully idle state.
  if (state == idle && left_state == Button::idle && right_state == Button::idle)
    return;

  // Go idle on timeout (no interaction for idle_timeout_ms).
  if (state != idle && millis() - millis_last_button_press > idle_timeout_ms)
  {
    state = idle;
    state_changed = true;
    return;
  }

  // LEFT long press while idle → toggle display power.
  // Must be checked before the menu-wake handler so the menu never opens.
  if (state == idle && left_state == Button::down_long_edge)
  {
    power_toggle = true;
    return;
  }

  // Wake menu from idle on short release (up_edge).
  if (state == idle && (left_state == Button::up_edge || right_state == Button::up_edge))
  {
    state = states(1); // Start at the beginning of the menu.
    millis_last_button_press = millis();
    state_changed = true;
    return;
  }

  // LEFT long press while in menu → exit to idle.
  if (state != idle && left_state == Button::down_long_edge)
  {
    state = idle;
    state_changed = true;
    return;
  }

  // RIGHT long press → advance to next menu item.
  if (state != idle && right_state == Button::down_long_edge)
  {
    state = step(state, 1);
    millis_last_button_press = millis();
    state_changed = true;
    return;
  }

  // LEFT short release → decrement value.
  if (state != idle && left_state == Button::up_edge)
  {
    change--;
    millis_last_button_press = millis();
    state_changed = true;
    return;
  }

  // RIGHT short release → increment value.
  if (state != idle && right_state == Button::up_edge)
  {
    change++;
    millis_last_button_press = millis();
    state_changed = true;
    return;
  }
}

#elif !defined(ONE_BUTTON_ONLY_MENU)
// ─────────────────────────────────────────────────────────────────────────────
// 4-button menu, two levels (A = LEFT, B = MODE, C = RIGHT, D = POWER):
//
//  Outside the menu   A opens the menu (list level, first item); B/C switch the face/effect and
//                     D switches the displays (both in main.cpp).
//  List level         B / C  previous / next item (wraps)
//                     A      open the item (editing level); action items start right away
//                     D      close the menu (save)
//  Editing level      B / C  change the value (sliders repeat with acceleration while held)
//                     A or D back to the list
// ─────────────────────────────────────────────────────────────────────────────

// Sliders: holding B or C repeats the step, faster (and in bigger steps) the longer it is held.
static bool isSlider(Menu::states s)
{
  return s == Menu::screen_brightness || s == Menu::pixel_hue || s == Menu::pattern_color || s == Menu::backlight_intensity ||
         s == Menu::utc_offset;
}
static const uint32_t HOLD_FIRST_MS = 400; // first repeat after holding this long
static uint32_t holdRepeatMs(uint32_t held_ms) { return held_ms < 1500 ? 150 : (held_ms < 3000 ? 80 : 40); }
static int8_t holdStep(uint32_t held_ms) { return held_ms < 2500 ? 1 : 4; }

void Menu::loop(Buttons &buttons)
{
  Button::state a_state = buttons.left.getState();  // A: menu / open / back
  Button::state b_state = buttons.mode.getState();  // B: previous / less
  Button::state c_state = buttons.right.getState(); // C: next / more
  Button::state d_state = buttons.power.getState(); // D: back / close

  change = 0;
  state_changed = false;

  if (state == idle)
  {
    // Outside the menu only A matters here (B/C/D are handled in main.cpp).
    if (a_state == Button::down_edge)
    {
      state = states(1);
      editing = false;
      millis_last_button_press = millis();
      state_changed = true;
    }
    return;
  }

  uint32_t now = millis();
  if (now - millis_last_button_press > idle_timeout_ms)
  {
    state = idle;
    editing = false;
    state_changed = true;
    return;
  }

  if (!editing)
  {
    // ---- list level
    if (b_state == Button::down_edge || c_state == Button::down_edge)
    {
      state = step(state, (c_state == Button::down_edge) ? 1 : -1);
    }
    else if (a_state == Button::down_edge)
    {
      if (isAction(state))
        change = 1; // start it (main.cpp)
      else
        editing = true;
    }
    else if (d_state == Button::down_edge)
    {
      state = idle;
    }
    else
      return;
    millis_last_button_press = now;
    state_changed = true;
    return;
  }

  // ---- editing level
  if (a_state == Button::down_edge || d_state == Button::down_edge)
  {
    editing = false;
    millis_last_button_press = now;
    state_changed = true;
    return;
  }

  if (b_state == Button::down_edge || c_state == Button::down_edge)
  {
    change = (c_state == Button::down_edge ? 1 : 0) - (b_state == Button::down_edge ? 1 : 0);
    millis_press = now;
    millis_repeat_at = now + HOLD_FIRST_MS;
    millis_last_button_press = now;
    state_changed = true;
    return;
  }

  // Holding B or C on a slider: repeat the step with acceleration.
  bool b_held = buttons.mode.isDowny();
  bool c_held = buttons.right.isDowny();
  if (isSlider(state) && (b_held != c_held) && (int32_t)(now - millis_repeat_at) >= 0)
  {
    uint32_t held = now - millis_press;
    change = (c_held ? 1 : -1) * holdStep(held);
    millis_repeat_at = now + holdRepeatMs(held);
    millis_last_button_press = now;
    state_changed = true;
  }
}

#else  // ONE_BUTTON_ONLY_MENU
void Menu::loop(Buttons &buttons)
{
  Button::state mode_state = buttons.mode.getState(); // next menu

  // Reset the change value in every case.  We don't always change the state though.
  change = 0;
  state_changed = false;

  // Early out for idle state, which will be most of the time.
  if (state == idle && mode_state == Button::idle)
  {
    // Everything is idle. Do nothing.
    return;
  }

  // Go idle if the user hasn't pressed a button in a long time.
  if (state != idle && millis() - millis_last_button_press > idle_timeout_ms)
  {
    // Go idle.
    state = idle;
    state_changed = true;
    return;
  }

  // Menu is idle. A button is pressed, go into the menu, but don't act on the button press. It just wakes up the menu.
  if (state == idle && (mode_state == Button::up_edge))
  {
    state = states(1); // Start at the beginning of the menu.

    millis_last_button_press = millis();
    state_changed = true;
    return;
  }

  // In a menu, and button long pressed! -> simulate right button press
  /// Must be done BEFORE the next menu option
  if (state != idle && (mode_state == Button::down_long_edge))
  {
    change++;

    millis_last_button_press = millis();
    state_changed = true;
    return;
  }

  // Go to the next menu option
  if (state != idle && mode_state == Button::up_edge)
  {
    state = step(state, 1); // skips idle

    millis_last_button_press = millis();
    state_changed = true;
    return;
  }

  // Some other button state, but it doesn't trigger any change in state.  There are LOTS of states that will
  // get here, but I think they're all "just do nothing."  If there's an explicit state we want to handle,
  // add an if() block above.
}
#endif // CAPACITIVE_TOUCH_BUTTONS / ONE_BUTTON_ONLY_MENU

Menu::states Menu::step(states s, int8_t dir) const
{
  int16_t n = num_states - 1; // items without idle
  int16_t idx = (int16_t)s - 1;
  for (int16_t i = 0; i < n; i++)
  {
    idx = (idx + dir + n) % n;
    if (!isHidden(states(idx + 1)))
      break;
  }
  return states(idx + 1);
}

uint8_t Menu::visibleIndex(states s) const
{
  uint8_t pos = 0;
  for (uint8_t i = 1; i <= (uint8_t)s && i < num_states; i++)
    if (!isHidden(states(i)))
      pos++;
  return pos;
}

// menu has one more point of entry, if WPS is used
#ifndef WIFI_USE_WPS
const String Menu::state_str[Menu::num_states] = {
    "idle",
    "ui_mode",
    "item_variant",
    "pixel_hue",
    "screen_brightness",
    "info_left",
    "info_right",
    "face_layout",
    "night_red",
    "backlight_pattern",
    "pattern_color",
    "backlight_intensity",
    "twelve_hour",
    "blank_hours_zero",
    "utc_offset",
#ifdef WEB_SETUP_PORTAL
    "start_setup",
#endif
};
#else
const String Menu::state_str[Menu::num_states] = {
    "idle",
    "ui_mode",
    "item_variant",
    "pixel_hue",
    "screen_brightness",
    "info_left",
    "info_right",
    "face_layout",
    "night_red",
    "backlight_pattern",
    "pattern_color",
    "backlight_intensity",
    "twelve_hour",
    "blank_hours_zero",
    "utc_offset",
    "start_wps"};
#endif

bool Menu::isAction(states s)
{
#ifdef WEB_SETUP_PORTAL
  if (s == start_setup)
    return true;
#endif
#ifdef WIFI_USE_WPS
  if (s == start_wps)
    return true;
#endif
  return false;
}
