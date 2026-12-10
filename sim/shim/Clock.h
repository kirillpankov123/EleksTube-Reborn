// Simulator replacement of the firmware's Clock: the time is pushed in from JavaScript.
// Same getters as include/Clock.h that the faces use.
#ifndef SIM_CLOCK_H
#define SIM_CLOCK_H
#include <stdint.h>
#include "GLOBAL_DEFINES.h"
#include "TFTs.h"

class Clock
{
public:
  uint16_t year = 2026;
  uint8_t month_ = 1, day_ = 1, weekday_ = 5, hour_ = 12, minute_ = 0, second_ = 0;
  bool time_set = false; // sim_set_time was called (the real clock: NTP / RTC valid)
  bool twelve_hour = false;
  bool blank_hours_zero = false;

  uint16_t getYear() { return year; }
  uint8_t getMonth() { return month_; }
  uint8_t getDay() { return day_; }
  uint8_t getWeekday() { return weekday_; } // 1 = Sunday .. 7 = Saturday
  uint8_t getHour24() { return hour_; }
  uint8_t getHour12() { return hour_ % 12 == 0 ? 12 : hour_ % 12; }
  uint8_t getHour() { return twelve_hour ? getHour12() : getHour24(); }
  uint8_t getMinute() { return minute_; }
  uint8_t getSecond() { return second_; }
  bool getTwelveHour() { return twelve_hour; }
  bool getBlankHoursZero() { return blank_hours_zero; }
  uint8_t getHoursTens()
  {
    uint8_t t = getHour() / 10;
    return (blank_hours_zero && t == 0) ? TFTs::blanked : t;
  }
  uint8_t getHoursOnes() { return getHour() % 10; }
  uint8_t getMinutesTens() { return getMinute() / 10; }
  uint8_t getMinutesOnes() { return getMinute() % 10; }
  uint8_t getSecondsTens() { return getSecond() / 10; }
  uint8_t getSecondsOnes() { return getSecond() % 10; }
};

extern Clock uclock;
#endif
