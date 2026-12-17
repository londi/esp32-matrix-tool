// Typen in eigenem Header, damit die automatisch erzeugten Arduino-Prototypen sie kennen.
#pragma once
#include <Arduino.h>

enum class Kind : uint8_t { None, Anim, Effect };

// Ein Wiedergabe-Eintrag: Animation oder Effekt (Textformat siehe led_matrix.ino)
struct Item {
  Kind kind = Kind::None;
  String anim;
  uint8_t effect = 0;
  uint32_t color = 0;
  uint8_t speed = 5;     // 1..10
  uint16_t seconds = 0;  // nur in Playlists
};

struct AnimHeader {
  uint8_t fps;
  uint16_t frameCount;
  char name[33];
};
