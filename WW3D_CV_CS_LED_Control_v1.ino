/*
  West Worx 3D
  Dual Output NeoPixel Controller
  ESP32-C3

  ============================================================
  HARDWARE
  ============================================================

  GPIO 4 = CenterVent NeoPixel DATA
  GPIO 7 = CoinSlot NeoPixel DATA

  GPIO 5 = UART RX
  GPIO 6 = UART TX

  CenterVent:
    32 LEDs
    8 rows x 4 columns
    Serpentine
    First LED = top-left

     0   1   2   3
     7   6   5   4
     8   9  10  11
    15  14  13  12
    16  17  18  19
    23  22  21  20
    24  25  26  27
    31  30  29  28

  CoinSlot:
    6 LEDs
    LED 0 = first LED
    LED 5 = last LED


  ============================================================
  COMMAND TARGETS
  ============================================================

  CV = CenterVent
  CS = CoinSlot
  A = All / Both


  ============================================================
  EXAMPLES
  ============================================================

  CV03B
    CenterVent blue breathing

  CS08RS8L4
    CoinSlot red scanner
    Speed 8
    Brightness 4

  A04XS6L5
    Both outputs rainbow cycle

  CV03(125,0,255)S8L4
    CenterVent custom RGB breathing

  CS05(0,180,255)L7
    CoinSlot custom RGB sparkle


  ============================================================
  SPEED
  ============================================================

  S1 = Slowest
  S5 = Default
  S9 = Fastest


  ============================================================
  BRIGHTNESS
  ============================================================

  L1 = 5%
  L2 = 10%
  L3 = 18%
  L4 = 28%
  L5 = Default
  L6 = 55%
  L7 = 70%
  L8 = 85%
  L9 = 100%


  ============================================================
  OTHER COMMANDS
  ============================================================

  CV00 = CenterVent off
  CS00 = CoinSlot off
  A00 = Both off

  HELP = Command list
  STATUS = Current settings
  VER = Firmware version
  TEST = LED diagnostics
  RESET = Erase saved settings
*/


#include <Adafruit_NeoPixel.h>
#include <Preferences.h>


// ============================================================
// HARDWARE CONFIGURATION
// ============================================================

#define MATRIX_PIN      4
#define COLUMN_PIN      7

#define UART_RX_PIN     5
#define UART_TX_PIN     6

#define MATRIX_COUNT    32
#define COLUMN_COUNT    6

#define ROWS            8
#define COLS            4

#define USB_BAUD        9600
#define UART_BAUD       9600

#define FIRMWARE_VERSION "2.0.0"


Adafruit_NeoPixel matrixPixels(
  MATRIX_COUNT,
  MATRIX_PIN,
  NEO_GRB + NEO_KHZ800
);


Adafruit_NeoPixel columnPixels(
  COLUMN_COUNT,
  COLUMN_PIN,
  NEO_GRB + NEO_KHZ800
);


HardwareSerial ControlSerial(1);
Preferences preferences;

// Forward declaration for Arduino's automatic function prototypes.
struct SavedZoneSettings;


// ============================================================
// ZONE STATE
// ============================================================

struct ZoneState
{
  uint8_t effect;

  char colorCode;

  bool customRGB;

  uint8_t namedColor;

  uint8_t red;
  uint8_t green;
  uint8_t blue;

  uint8_t speed;
  uint8_t brightness;

  uint8_t layer;

  unsigned long lastUpdate;

  int step;
  int direction;

  int breath;
  int breathDirection;

  uint16_t rainbowOffset;

  bool strobeState;

  unsigned long layerLastUpdate;
  int layerPhase;
  int layerDirection;
};


ZoneState matrixZone;
ZoneState columnZone;


const uint16_t DEFAULT_POWER_LIMIT_MA = 1500;
const unsigned long TRANSITION_DURATION_MS = 300;

uint16_t maxTotalMilliamps = DEFAULT_POWER_LIMIT_MA;
bool startupAnimationEnabled = true;

uint8_t matrixSparkleLayer[MATRIX_COUNT];
uint8_t columnSparkleLayer[COLUMN_COUNT];

bool matrixTransitionActive = false;
bool columnTransitionActive = false;
unsigned long matrixTransitionStart = 0;
unsigned long columnTransitionStart = 0;
unsigned long lastTransitionRefresh = 0;
uint32_t matrixTransitionFrom[MATRIX_COUNT];
uint32_t columnTransitionFrom[COLUMN_COUNT];

bool diagnosticActive = false;
uint8_t diagnosticPhase = 0;
int diagnosticStep = 0;
unsigned long diagnosticLastUpdate = 0;
Stream *diagnosticPort = nullptr;

bool startupAnimationActive = false;
int startupStep = 0;
unsigned long startupLastUpdate = 0;


// ============================================================
// SERIAL BUFFERS
// ============================================================

String usbBuffer = "";
String uartBuffer = "";


// ============================================================
// MATRIX MAPPING
// ============================================================

int XY(int row, int col)
{
  if (
    row < 0 ||
    row >= ROWS ||
    col < 0 ||
    col >= COLS
  )
  {
    return -1;
  }


  if ((row % 2) == 0)
  {
    return row * COLS + col;
  }


  return
    row * COLS +
    (COLS - 1 - col);
}


// ============================================================
// INITIALIZE ZONE
// ============================================================

void initializeZone(ZoneState &zone)
{
  zone.effect = 0;

  zone.colorCode = 'R';

  zone.customRGB = false;
  zone.namedColor = 0;

  zone.red = 255;
  zone.green = 0;
  zone.blue = 0;

  zone.speed = 5;
  zone.brightness = 5;

  zone.layer = 0;

  zone.lastUpdate = 0;

  zone.step = 0;
  zone.direction = 1;

  zone.breath = 0;
  zone.breathDirection = 1;

  zone.rainbowOffset = 0;

  zone.strobeState = false;

  zone.layerLastUpdate = 0;
  zone.layerPhase = 255;
  zone.layerDirection = -1;
}


// ============================================================
// RESET ZONE ANIMATION
// ============================================================

void resetZoneState(ZoneState &zone)
{
  zone.lastUpdate = 0;

  zone.step = 0;
  zone.direction = 1;

  zone.breath = 0;
  zone.breathDirection = 1;

  zone.rainbowOffset = 0;

  zone.strobeState = false;

  zone.layerLastUpdate = 0;
  zone.layerPhase = 255;
  zone.layerDirection = -1;
}


// ============================================================
// PERSISTENT SETTINGS
// ============================================================

const uint32_t CONFIG_MAGIC = 0x57473344;
const uint16_t CONFIG_SCHEMA_VERSION = 2;

#pragma pack(push, 1)
struct SavedZoneSettings
{
  uint8_t effect;
  char colorCode;
  uint8_t customRGB;
  uint8_t namedColor;
  uint8_t red;
  uint8_t green;
  uint8_t blue;
  uint8_t speed;
  uint8_t brightness;
  uint8_t layer;
};


struct SavedConfigRecord
{
  uint32_t magic;
  uint16_t schemaVersion;
  uint16_t maxMilliamps;
  uint8_t startupAnimation;
  SavedZoneSettings centerVent;
  SavedZoneSettings coinSlot;
  uint32_t crc;
};
#pragma pack(pop)


uint32_t calculateCRC32(
  const uint8_t *data,
  size_t length
)
{
  uint32_t crc = 0xFFFFFFFF;

  for (size_t i = 0; i < length; i++)
  {
    crc ^= data[i];

    for (uint8_t bit = 0; bit < 8; bit++)
    {
      crc =
        (crc >> 1) ^
        (0xEDB88320 & (-(int32_t)(crc & 1)));
    }
  }

  return ~crc;
}


void copyZoneToSaved(
  ZoneState &zone,
  SavedZoneSettings &saved
)
{
  saved.effect = zone.effect;
  saved.colorCode = zone.colorCode;
  saved.customRGB = zone.customRGB ? 1 : 0;
  saved.namedColor = zone.namedColor;
  saved.red = zone.red;
  saved.green = zone.green;
  saved.blue = zone.blue;
  saved.speed = zone.speed;
  saved.brightness = zone.brightness;
  saved.layer = zone.layer;
}


void copySavedToZone(
  SavedZoneSettings &saved,
  ZoneState &zone
)
{
  zone.effect = saved.effect <= 15 ? saved.effect : 0;
  zone.colorCode = saved.colorCode;
  zone.customRGB = saved.customRGB != 0;
  zone.namedColor = saved.namedColor <= 5 ? saved.namedColor : 0;
  zone.red = saved.red;
  zone.green = saved.green;
  zone.blue = saved.blue;
  zone.speed =
    saved.speed >= 1 && saved.speed <= 9 ?
    saved.speed : 5;
  zone.brightness =
    saved.brightness >= 1 && saved.brightness <= 9 ?
    saved.brightness : 5;
  zone.layer = saved.layer <= 2 ? saved.layer : 0;

  resetZoneState(zone);
}


void saveAllSettings()
{
  SavedConfigRecord record = {};

  record.magic = CONFIG_MAGIC;
  record.schemaVersion = CONFIG_SCHEMA_VERSION;
  record.maxMilliamps = maxTotalMilliamps;
  record.startupAnimation =
    startupAnimationEnabled ? 1 : 0;

  copyZoneToSaved(matrixZone, record.centerVent);
  copyZoneToSaved(columnZone, record.coinSlot);

  record.crc = calculateCRC32(
    (const uint8_t *)&record,
    sizeof(record) - sizeof(record.crc)
  );

  preferences.putBytes(
    "config",
    &record,
    sizeof(record)
  );
}


void saveZoneSettings(
  const char *prefix,
  ZoneState &zone
)
{
  // Settings are intentionally stored as one atomic, versioned record.
  (void)prefix;
  (void)zone;
  saveAllSettings();
}

String settingKey(
  const char *prefix,
  const char *field
)
{
  return String(prefix) + field;
}


bool loadLegacyZoneSettings(
  const char *prefix,
  ZoneState &zone
)
{
  String effectKey =
    settingKey(prefix, "effect");

  if (!preferences.isKey(effectKey.c_str()))
  {
    return false;
  }

  uint8_t effect =
    preferences.getUChar(
      effectKey.c_str(),
      0
    );

  uint8_t speed =
    preferences.getUChar(
      settingKey(prefix, "speed").c_str(),
      5
    );

  uint8_t level =
    preferences.getUChar(
      settingKey(prefix, "level").c_str(),
      5
    );

  if (effect > 15)
  {
    effect = 0;
  }

  if (speed < 1 || speed > 9)
  {
    speed = 5;
  }

  if (level < 1 || level > 9)
  {
    level = 5;
  }

  zone.effect = effect;
  zone.colorCode =
    preferences.getChar(
      settingKey(prefix, "color").c_str(),
      'R'
    );

  zone.customRGB =
    preferences.getBool(
      settingKey(prefix, "custom").c_str(),
      false
    );

  zone.namedColor = 0;

  zone.red =
    preferences.getUChar(
      settingKey(prefix, "red").c_str(),
      255
    );

  zone.green =
    preferences.getUChar(
      settingKey(prefix, "green").c_str(),
      0
    );

  zone.blue =
    preferences.getUChar(
      settingKey(prefix, "blue").c_str(),
      0
    );

  zone.speed = speed;
  zone.brightness = level;
  zone.layer = 0;

  resetZoneState(zone);

  return true;
}


bool loadAllSettings()
{
  SavedConfigRecord record = {};

  if (
    preferences.getBytesLength("config") == sizeof(record) &&
    preferences.getBytes(
      "config",
      &record,
      sizeof(record)
    ) == sizeof(record)
  )
  {
    uint32_t expectedCRC = calculateCRC32(
      (const uint8_t *)&record,
      sizeof(record) - sizeof(record.crc)
    );

    if (
      record.magic == CONFIG_MAGIC &&
      record.schemaVersion == CONFIG_SCHEMA_VERSION &&
      record.crc == expectedCRC
    )
    {
      copySavedToZone(record.centerVent, matrixZone);
      copySavedToZone(record.coinSlot, columnZone);

      maxTotalMilliamps =
        record.maxMilliamps >= 250 &&
        record.maxMilliamps <= 5000 ?
        record.maxMilliamps :
        DEFAULT_POWER_LIMIT_MA;

      startupAnimationEnabled =
        record.startupAnimation != 0;

      return true;
    }
  }

  bool restoredCenterVent =
    loadLegacyZoneSettings("cv", matrixZone);

  bool restoredCoinSlot =
    loadLegacyZoneSettings("cs", columnZone);

  if (restoredCenterVent || restoredCoinSlot)
  {
    preferences.clear();
    saveAllSettings();
    return true;
  }

  return false;
}


// ============================================================
// COLOR WHEEL
// ============================================================

uint32_t wheel(
  Adafruit_NeoPixel &strip,
  byte position
)
{
  position = 255 - position;


  if (position < 85)
  {
    return strip.Color(
      255 - position * 3,
      0,
      position * 3
    );
  }


  if (position < 170)
  {
    position -= 85;

    return strip.Color(
      0,
      position * 3,
      255 - position * 3
    );
  }


  position -= 170;


  return strip.Color(
    position * 3,
    255 - position * 3,
    0
  );
}


// ============================================================
// PRESET COLOR
// ============================================================

uint32_t presetColor(
  Adafruit_NeoPixel &strip,
  char code
)
{
  switch (code)
  {
    case 'R':
      return strip.Color(255, 0, 0);

    case 'G':
      return strip.Color(0, 255, 0);

    case 'B':
      return strip.Color(0, 0, 255);

    case 'Y':
      return strip.Color(255, 180, 0);

    case 'O':
      return strip.Color(255, 60, 0);

    case 'P':
      return strip.Color(180, 0, 255);

    case 'C':
      return strip.Color(0, 255, 255);

    case 'W':
      return strip.Color(255, 255, 255);

    default:
      return strip.Color(255, 0, 0);
  }
}


// ============================================================
// SELECTED COLOR
// ============================================================

uint32_t selectedColor(
  Adafruit_NeoPixel &strip,
  ZoneState &zone
)
{
  if (zone.customRGB)
  {
    return strip.Color(
      zone.red,
      zone.green,
      zone.blue
    );
  }


  return presetColor(
    strip,
    zone.colorCode
  );
}


// ============================================================
// SCALE COLOR
// ============================================================

uint32_t scaleColor(
  Adafruit_NeoPixel &strip,
  uint32_t color,
  uint8_t scale
)
{
  uint8_t r =
    (color >> 16) & 0xFF;

  uint8_t g =
    (color >> 8) & 0xFF;

  uint8_t b =
    color & 0xFF;


  r =
    ((uint16_t)r * scale) / 255;

  g =
    ((uint16_t)g * scale) / 255;

  b =
    ((uint16_t)b * scale) / 255;


  return strip.Color(r, g, b);
}


// ============================================================
// BRIGHTNESS LEVEL
// ============================================================

uint8_t brightnessScale(uint8_t level)
{
  switch (level)
  {
    case 1:
      return 13;

    case 2:
      return 26;

    case 3:
      return 46;

    case 4:
      return 71;

    case 5:
      return 102;

    case 6:
      return 140;

    case 7:
      return 179;

    case 8:
      return 217;

    case 9:
      return 255;

    default:
      return 150;
  }
}


// ============================================================
// GAMMA CORRECTION
// ============================================================

uint32_t gammaCorrectColor(
  Adafruit_NeoPixel &strip,
  uint32_t color
)
{
  uint8_t r =
    Adafruit_NeoPixel::gamma8(
      (color >> 16) & 0xFF
    );

  uint8_t g =
    Adafruit_NeoPixel::gamma8(
      (color >> 8) & 0xFF
    );

  uint8_t b =
    Adafruit_NeoPixel::gamma8(
      color & 0xFF
    );

  return strip.Color(r, g, b);
}


// ============================================================
// APPLY BRIGHTNESS
// ============================================================

uint32_t applyBrightness(
  Adafruit_NeoPixel &strip,
  ZoneState &zone,
  uint32_t color
)
{
  return gammaCorrectColor(
    strip,
    scaleColor(
      strip,
      color,
      brightnessScale(zone.brightness)
    )
  );
}


// ============================================================
// SPEED CONTROL
// ============================================================

unsigned long speedDelay(
  ZoneState &zone,
  unsigned long defaultDelay
)
{
  switch (zone.speed)
  {
    case 1:
      return defaultDelay * 250 / 100;

    case 2:
      return defaultDelay * 200 / 100;

    case 3:
      return defaultDelay * 160 / 100;

    case 4:
      return defaultDelay * 130 / 100;

    case 5:
      return defaultDelay;

    case 6:
      return defaultDelay * 80 / 100;

    case 7:
      return defaultDelay * 65 / 100;

    case 8:
      return defaultDelay * 50 / 100;

    case 9:
      return defaultDelay * 35 / 100;

    default:
      return defaultDelay;
  }
}


// ============================================================
// EFFECT COLOR
// ============================================================

uint32_t effectColor(
  Adafruit_NeoPixel &strip,
  ZoneState &zone,
  int rainbowPosition
)
{
  uint32_t color;


  if (
    !zone.customRGB &&
    zone.colorCode == 'X'
  )
  {
    color =
      wheel(
        strip,
        (
          rainbowPosition +
          zone.rainbowOffset
        )
        & 255
      );
  }
  else
  {
    color =
      selectedColor(
        strip,
        zone
      );
  }


  return applyBrightness(
    strip,
    zone,
    color
  );
}


// ============================================================
// SAFE OUTPUT, TRANSITIONS, AND LAYERS
// ============================================================

uint32_t blendColor(
  Adafruit_NeoPixel &strip,
  uint32_t from,
  uint32_t to,
  uint8_t amount
)
{
  uint8_t inverse = 255 - amount;

  uint8_t r =
    (((from >> 16) & 0xFF) * inverse +
    ((to >> 16) & 0xFF) * amount) / 255;

  uint8_t g =
    (((from >> 8) & 0xFF) * inverse +
    ((to >> 8) & 0xFF) * amount) / 255;

  uint8_t b =
    ((from & 0xFF) * inverse +
    (to & 0xFF) * amount) / 255;

  return strip.Color(r, g, b);
}


uint32_t addSparkleLayer(
  Adafruit_NeoPixel &strip,
  uint32_t color,
  uint8_t sparkle
)
{
  uint16_t r = ((color >> 16) & 0xFF) + sparkle;
  uint16_t g = ((color >> 8) & 0xFF) + sparkle;
  uint16_t b = (color & 0xFF) + sparkle;

  return strip.Color(
    r > 255 ? 255 : r,
    g > 255 ? 255 : g,
    b > 255 ? 255 : b
  );
}


uint32_t renderZonePixel(
  Adafruit_NeoPixel &strip,
  ZoneState &zone,
  uint32_t logicalColor,
  uint32_t transitionColor,
  bool transitionActive,
  unsigned long transitionStart,
  uint8_t sparkle,
  bool includeLayers,
  bool includeTransitions
)
{
  uint32_t color = logicalColor;

  if (includeTransitions && transitionActive)
  {
    unsigned long elapsed =
      millis() - transitionStart;

    uint8_t amount =
      elapsed >= TRANSITION_DURATION_MS ?
      255 :
      (uint8_t)(
        elapsed * 255 /
        TRANSITION_DURATION_MS
      );

    color = blendColor(
      strip,
      transitionColor,
      logicalColor,
      amount
    );
  }

  if (includeLayers)
  {
    if (zone.layer == 1)
    {
      color = addSparkleLayer(
        strip,
        color,
        sparkle
      );
    }
    else if (zone.layer == 2)
    {
      color = scaleColor(
        strip,
        color,
        zone.layerPhase
      );
    }
  }

  return color;
}


void safeShowAll(
  bool includeLayers = true,
  bool includeTransitions = true
)
{
  uint32_t matrixLogical[MATRIX_COUNT];
  uint32_t columnLogical[COLUMN_COUNT];
  uint32_t matrixOutput[MATRIX_COUNT];
  uint32_t columnOutput[COLUMN_COUNT];

  uint32_t channelTotal = 0;

  for (int i = 0; i < MATRIX_COUNT; i++)
  {
    matrixLogical[i] =
      matrixPixels.getPixelColor(i);

    matrixOutput[i] = renderZonePixel(
      matrixPixels,
      matrixZone,
      matrixLogical[i],
      matrixTransitionFrom[i],
      matrixTransitionActive,
      matrixTransitionStart,
      matrixSparkleLayer[i],
      includeLayers,
      includeTransitions
    );

    channelTotal +=
      ((matrixOutput[i] >> 16) & 0xFF) +
      ((matrixOutput[i] >> 8) & 0xFF) +
      (matrixOutput[i] & 0xFF);
  }

  for (int i = 0; i < COLUMN_COUNT; i++)
  {
    columnLogical[i] =
      columnPixels.getPixelColor(i);

    columnOutput[i] = renderZonePixel(
      columnPixels,
      columnZone,
      columnLogical[i],
      columnTransitionFrom[i],
      columnTransitionActive,
      columnTransitionStart,
      columnSparkleLayer[i],
      includeLayers,
      includeTransitions
    );

    channelTotal +=
      ((columnOutput[i] >> 16) & 0xFF) +
      ((columnOutput[i] >> 8) & 0xFF) +
      (columnOutput[i] & 0xFF);
  }

  uint32_t estimatedMilliamps =
    MATRIX_COUNT + COLUMN_COUNT +
    channelTotal * 20UL / 255UL;

  uint8_t powerScale = 255;

  if (estimatedMilliamps > maxTotalMilliamps)
  {
    powerScale =
      (uint32_t)maxTotalMilliamps * 255UL /
      estimatedMilliamps;
  }

  for (int i = 0; i < MATRIX_COUNT; i++)
  {
    matrixPixels.setPixelColor(
      i,
      powerScale == 255 ?
      matrixOutput[i] :
      scaleColor(
        matrixPixels,
        matrixOutput[i],
        powerScale
      )
    );
  }

  for (int i = 0; i < COLUMN_COUNT; i++)
  {
    columnPixels.setPixelColor(
      i,
      powerScale == 255 ?
      columnOutput[i] :
      scaleColor(
        columnPixels,
        columnOutput[i],
        powerScale
      )
    );
  }

  matrixPixels.show();
  columnPixels.show();

  for (int i = 0; i < MATRIX_COUNT; i++)
  {
    matrixPixels.setPixelColor(i, matrixLogical[i]);
  }

  for (int i = 0; i < COLUMN_COUNT; i++)
  {
    columnPixels.setPixelColor(i, columnLogical[i]);
  }

  if (
    matrixTransitionActive &&
    millis() - matrixTransitionStart >= TRANSITION_DURATION_MS
  )
  {
    matrixTransitionActive = false;
  }

  if (
    columnTransitionActive &&
    millis() - columnTransitionStart >= TRANSITION_DURATION_MS
  )
  {
    columnTransitionActive = false;
  }
}


void beginZoneTransition(
  bool centerVent,
  bool coinSlot
)
{
  unsigned long now = millis();

  if (centerVent)
  {
    for (int i = 0; i < MATRIX_COUNT; i++)
    {
      matrixTransitionFrom[i] =
        matrixPixels.getPixelColor(i);
    }

    matrixTransitionStart = now;
    matrixTransitionActive = true;
  }

  if (coinSlot)
  {
    for (int i = 0; i < COLUMN_COUNT; i++)
    {
      columnTransitionFrom[i] =
        columnPixels.getPixelColor(i);
    }

    columnTransitionStart = now;
    columnTransitionActive = true;
  }
}


void refreshTransitions()
{
  if (
    !matrixTransitionActive &&
    !columnTransitionActive
  )
  {
    return;
  }

  if (millis() - lastTransitionRefresh >= 15)
  {
    lastTransitionRefresh = millis();
    safeShowAll();
  }
}


bool updateLayerState(
  ZoneState &zone,
  uint8_t *sparkles,
  int count
)
{
  if (zone.layer == 0)
  {
    return false;
  }

  unsigned long interval =
    zone.layer == 1 ?
    speedDelay(zone, 65) :
    speedDelay(zone, 20);

  if (millis() - zone.layerLastUpdate < interval)
  {
    return false;
  }

  zone.layerLastUpdate = millis();

  if (zone.layer == 1)
  {
    for (int i = 0; i < count; i++)
    {
      sparkles[i] =
        ((uint16_t)sparkles[i] * 170) / 255;
    }

    sparkles[random(count)] = 180;
  }
  else
  {
    zone.layerPhase +=
      zone.layerDirection * 3;

    if (zone.layerPhase <= 90)
    {
      zone.layerPhase = 90;
      zone.layerDirection = 1;
    }
    else if (zone.layerPhase >= 255)
    {
      zone.layerPhase = 255;
      zone.layerDirection = -1;
    }
  }

  return true;
}


void updateLayers()
{
  bool changed = false;

  changed |= updateLayerState(
    matrixZone,
    matrixSparkleLayer,
    MATRIX_COUNT
  );

  changed |= updateLayerState(
    columnZone,
    columnSparkleLayer,
    COLUMN_COUNT
  );

  if (changed)
  {
    safeShowAll();
  }
}


// ============================================================
// CLEAR STRIP
// ============================================================

void clearStrip(
  Adafruit_NeoPixel &strip
)
{
  strip.clear();
}


// ============================================================
// FADE STRIP
// ============================================================

void fadeStrip(
  Adafruit_NeoPixel &strip,
  int count,
  uint8_t amount
)
{
  for (int i = 0; i < count; i++)
  {
    uint32_t color =
      strip.getPixelColor(i);


    strip.setPixelColor(
      i,
      scaleColor(
        strip,
        color,
        amount
      )
    );
  }
}


// ============================================================
// COLOR VALIDATION
// ============================================================

bool validPresetColor(char color)
{
  return (
    color == 'R' ||
    color == 'G' ||
    color == 'B' ||
    color == 'Y' ||
    color == 'O' ||
    color == 'P' ||
    color == 'C' ||
    color == 'W' ||
    color == 'X'
  );
}


// ============================================================
// PARSE SPEED
// ============================================================

void parseSpeed(
  String command,
  ZoneState &zone
)
{
  zone.speed = 5;

  for (
    int position = command.length() - 2;
    position >= 3;
    position--
  )
  {
    if (
      command.charAt(position) == 'S' &&
      command.charAt(position + 1) >= '1' &&
      command.charAt(position + 1) <= '9'
    )
    {
      zone.speed =
        command.charAt(position + 1) - '0';

      return;
    }
  }
}


// ============================================================
// PARSE BRIGHTNESS
// ============================================================

void parseBrightness(
  String command,
  ZoneState &zone
)
{
  zone.brightness = 5;

  for (
    int position = command.length() - 2;
    position >= 3;
    position--
  )
  {
    if (
      command.charAt(position) == 'L' &&
      command.charAt(position + 1) >= '1' &&
      command.charAt(position + 1) <= '9'
    )
    {
      zone.brightness =
        command.charAt(position + 1) - '0';

      return;
    }
  }
}


// ============================================================
// PARSE CUSTOM RGB
// ============================================================

bool parseCustomRGB(
  String command,
  ZoneState &zone
)
{
  int openParen =
    command.indexOf('(');

  int closeParen =
    command.indexOf(')');


  if (
    openParen < 0 ||
    closeParen < 0 ||
    closeParen <= openParen
  )
  {
    return false;
  }


  String rgb =
    command.substring(
      openParen + 1,
      closeParen
    );


  int comma1 =
    rgb.indexOf(',');

  int comma2 =
    rgb.indexOf(
      ',',
      comma1 + 1
    );


  if (
    comma1 < 0 ||
    comma2 < 0
  )
  {
    return false;
  }


  if (
    rgb.indexOf(
      ',',
      comma2 + 1
    ) >= 0
  )
  {
    return false;
  }


  String rText =
    rgb.substring(0, comma1);

  String gText =
    rgb.substring(
      comma1 + 1,
      comma2
    );

  String bText =
    rgb.substring(comma2 + 1);


  rText.trim();
  gText.trim();
  bText.trim();


  if (
    rText.length() == 0 ||
    gText.length() == 0 ||
    bText.length() == 0
  )
  {
    return false;
  }


  for (int i = 0; i < rText.length(); i++)
  {
    if (!isDigit(rText.charAt(i)))
    {
      return false;
    }
  }

  for (int i = 0; i < gText.length(); i++)
  {
    if (!isDigit(gText.charAt(i)))
    {
      return false;
    }
  }

  for (int i = 0; i < bText.length(); i++)
  {
    if (!isDigit(bText.charAt(i)))
    {
      return false;
    }
  }


  int r = rText.toInt();
  int g = gText.toInt();
  int b = bText.toInt();


  if (
    r < 0 || r > 255 ||
    g < 0 || g > 255 ||
    b < 0 || b > 255
  )
  {
    return false;
  }


  zone.red = r;
  zone.green = g;
  zone.blue = b;

  zone.customRGB = true;
  zone.namedColor = 0;


  return true;
}


// ============================================================
// NAMED COLORS
// ============================================================

bool setNamedColor(
  String name,
  ZoneState &zone
)
{
  if (name == "AMBER")
  {
    zone.namedColor = 1;
    zone.red = 255;
    zone.green = 110;
    zone.blue = 15;
  }
  else if (name == "ICEBLUE")
  {
    zone.namedColor = 2;
    zone.red = 70;
    zone.green = 190;
    zone.blue = 255;
  }
  else if (name == "JEDI")
  {
    zone.namedColor = 3;
    zone.red = 0;
    zone.green = 255;
    zone.blue = 70;
  }
  else if (name == "SITH")
  {
    zone.namedColor = 4;
    zone.red = 255;
    zone.green = 0;
    zone.blue = 8;
  }
  else if (name == "R2BLUE")
  {
    zone.namedColor = 5;
    zone.red = 0;
    zone.green = 80;
    zone.blue = 255;
  }
  else
  {
    return false;
  }

  zone.customRGB = true;
  return true;
}


const char *namedColorName(uint8_t namedColor)
{
  switch (namedColor)
  {
    case 1:
      return "AMBER";

    case 2:
      return "ICEBLUE";

    case 3:
      return "JEDI";

    case 4:
      return "SITH";

    case 5:
      return "R2BLUE";

    default:
      return "";
  }
}


bool parseNamedColor(
  String command,
  int colorPosition,
  ZoneState &zone
)
{
  const char *names[] =
  {
    "AMBER",
    "ICEBLUE",
    "JEDI",
    "SITH",
    "R2BLUE"
  };

  for (int i = 0; i < 5; i++)
  {
    if (command.startsWith(names[i], colorPosition))
    {
      return setNamedColor(names[i], zone);
    }
  }

  return false;
}


// ============================================================
// HELP MENU
// ============================================================

void printHelpTo(Stream &port)
{
  port.println();
  port.println("========================================");
  port.println(" WEST WORX 3D LED CONTROLLER");
  port.println("========================================");
  port.println();


  port.println("OUTPUTS:");
  port.println("  CV  CenterVent - GPIO 4");
  port.println("  CS  CoinSlot - GPIO 7");
  port.println("  A  Both Outputs");
  port.println();


  port.println("EFFECTS:");
  port.println("  00  Off");
  port.println("  01  Solid");
  port.println("  02  Color Wipe");
  port.println("  03  Breathing Pulse");
  port.println("  04  Rainbow Cycle");
  port.println("  05  Sparkle");
  port.println("  06  Forward Sweep");
  port.println("  07  Reverse Sweep");
  port.println("  08  Scanner");
  port.println("  09  Random Flicker");
  port.println("  10  Chase");
  port.println("  11  Alternating Groups");
  port.println("  12  Sweep");
  port.println("  13  Strobe");
  port.println("  14  Meteor");
  port.println("  15  Random Field");
  port.println();


  port.println("COLORS:");
  port.println("  R  Red");
  port.println("  G  Green");
  port.println("  B  Blue");
  port.println("  Y  Yellow");
  port.println("  O  Orange");
  port.println("  P  Purple");
  port.println("  C  Cyan");
  port.println("  W  White");
  port.println("  X  Rainbow / Multicolor");
  port.println();


  port.println("CUSTOM RGB:");
  port.println("  Values = 0 to 255");
  port.println("  CV03(125,0,255)");
  port.println("  CS05(0,180,255)");
  port.println();


  port.println("NAMED COLORS:");
  port.println("  AMBER  ICEBLUE  JEDI  SITH  R2BLUE");
  port.println("  CV03R2BLUES6L7");
  port.println();


  port.println("SPEED:");
  port.println("  S1  Slowest");
  port.println("  S2");
  port.println("  S3");
  port.println("  S4");
  port.println("  S5  Default");
  port.println("  S6");
  port.println("  S7");
  port.println("  S8");
  port.println("  S9  Fastest");
  port.println();


  port.println("BRIGHTNESS:");
  port.println("  L1  5%");
  port.println("  L2  10%");
  port.println("  L3  18%");
  port.println("  L4  28%");
  port.println("  L5  40% - Default");
  port.println("  L6  55%");
  port.println("  L7  70%");
  port.println("  L8  85%");
  port.println("  L9  100%");
  port.println();


  port.println("EXAMPLES:");
  port.println("  CV03B");
  port.println("  CS08RS8L4");
  port.println("  A04XS6L5");
  port.println("  CV03(125,0,255)S8L4");
  port.println("  CS05(0,180,255)L7");
  port.println("  :CV,E03,CB,S8,L5");
  port.println("  :CS,E05,RGB(0,180,255),L7");
  port.println();


  port.println("CHANGE WITHOUT RESTARTING EFFECT:");
  port.println("  CV S8          Change speed");
  port.println("  CS L4          Change brightness");
  port.println("  CV CB          Change color");
  port.println("  CV R2BLUE      Use named color");
  port.println("  :CV,S8,L5      Readable format");
  port.println();


  port.println("LAYERS:");
  port.println("  CV LAYER SPARKLE");
  port.println("  CS LAYER BREATH");
  port.println("  A LAYER OFF");
  port.println("  :CV,LAYER=SPARKLE");
  port.println();


  port.println("OFF:");
  port.println("  CV00  CenterVent Off");
  port.println("  CS00  CoinSlot Off");
  port.println("  A00  Both Off");
  port.println();


  port.println("CONTROLLER COMMANDS:");
  port.println("  STATUS  Show current settings");
  port.println("  VER     Show firmware version");
  port.println("  TEST    Run LED diagnostics");
  port.println("  CANCEL  Stop TEST or startup animation");
  port.println("  RESET   Erase saved settings");
  port.println("  SC01-SC04  Run and save a scene");
  port.println("  POWER 1500  Set 250-5000 mA limit");
  port.println("  POWER       Show current limit");
  port.println("  STARTUP ON/OFF");
  port.println("  Replies use OK,... or ERR,...");
  port.println("  Settings save automatically");
  port.println();

  port.println("========================================");
  port.println();
}


// ============================================================
// CONFIGURE ONE ZONE
// ============================================================

bool configureZone(
  String command,
  int targetLength,
  ZoneState &zone,
  Stream &source
)
{
  if (command.length() < targetLength + 2)
  {
    sendError(source, "INVALID_COMMAND");
    return false;
  }


  int effect =
    command.substring(
      targetLength,
      targetLength + 2
    ).toInt();


  if (
    effect < 1 ||
    effect > 15
  )
  {
    sendError(source, "INVALID_EFFECT");
    return false;
  }


  parseSpeed(command, zone);

  parseBrightness(command, zone);


  zone.customRGB = false;
  zone.namedColor = 0;


  if (command.indexOf('(') >= 0)
  {
    if (!parseCustomRGB(command, zone))
    {
      sendError(source, "INVALID_RGB");

      return false;
    }
  }
  else
  {
    if (command.length() < targetLength + 3)
    {
      sendError(source, "MISSING_COLOR");
      return false;
    }


    int colorPosition =
      targetLength + 2;


    if (parseNamedColor(
      command,
      colorPosition,
      zone
    ))
    {
      // Named color was converted to custom RGB.
    }
    else
    {
      char color =
        command.charAt(colorPosition);


      if (!validPresetColor(color))
      {
        sendError(source, "INVALID_COLOR");
        return false;
      }


      zone.colorCode = color;
    }
  }


  zone.effect = effect;

  resetZoneState(zone);


  return true;
}


// ============================================================
// PRINT ZONE STATUS
// ============================================================

void printZoneStatus(
  const char *name,
  ZoneState &zone,
  Stream &source
)
{
  source.print(name);
  source.print(" Effect: ");

  if (zone.effect < 10)
  {
    source.print("0");
  }

  source.println(zone.effect);


  if (zone.namedColor != 0)
  {
    source.print("Color: ");
    source.println(namedColorName(zone.namedColor));
  }
  else if (zone.customRGB)
  {
    source.print("RGB: ");

    source.print(zone.red);
    source.print(",");

    source.print(zone.green);
    source.print(",");

    source.println(zone.blue);
  }
  else
  {
    source.print("Color: ");
    source.println(zone.colorCode);
  }


  source.print("Speed: S");
  source.println(zone.speed);


  source.print("Brightness: L");
  source.println(zone.brightness);


  source.print("Layer: ");

  if (zone.layer == 1)
  {
    source.println("SPARKLE");
  }
  else if (zone.layer == 2)
  {
    source.println("BREATH");
  }
  else
  {
    source.println("OFF");
  }
}


void printControllerStatus(Stream &source)
{
  source.println();
  source.println("WW3D LED Controller Status");
  source.println("--------------------------");

  source.print("Firmware: ");
  source.println(FIRMWARE_VERSION);

  source.print("Power Limit: ");
  source.print(maxTotalMilliamps);
  source.println(" mA");

  source.print("Startup Animation: ");
  source.println(
    startupAnimationEnabled ? "ON" : "OFF"
  );

  source.println();

  printZoneStatus(
    "CenterVent",
    matrixZone,
    source
  );

  source.println();

  printZoneStatus(
    "CoinSlot",
    columnZone,
    source
  );

  source.println();
}


void clearBothOutputs()
{
  matrixPixels.clear();
  columnPixels.clear();
  safeShowAll();
}


void setZonePreset(
  ZoneState &zone,
  uint8_t effect,
  char color,
  uint8_t speed,
  uint8_t brightness
)
{
  zone.effect = effect;
  zone.colorCode = color;
  zone.customRGB = false;
  zone.namedColor = 0;
  zone.speed = speed;
  zone.brightness = brightness;
  zone.layer = 0;
  resetZoneState(zone);
}


bool applyScene(
  int scene,
  Stream &source
)
{
  switch (scene)
  {
    case 1:
      setZonePreset(matrixZone, 8, 'B', 6, 7);
      setZonePreset(columnZone, 3, 'W', 4, 6);
      break;

    case 2:
      setZonePreset(matrixZone, 3, 'B', 4, 7);
      setZonePreset(columnZone, 5, 'B', 5, 6);
      break;

    case 3:
      setZonePreset(matrixZone, 1, 'O', 5, 5);
      setZonePreset(columnZone, 3, 'O', 3, 5);
      break;

    case 4:
      setZonePreset(matrixZone, 8, 'R', 8, 9);
      setZonePreset(columnZone, 13, 'R', 8, 9);
      break;

    default:
      sendError(source, "INVALID_SCENE");
      return false;
  }

  clearBothOutputs();
  saveAllSettings();

  source.print("OK,SC");
  if (scene < 10)
  {
    source.print("0");
  }
  source.println(scene);
  return true;
}


void fillDiagnosticColor(uint32_t matrixColor, uint32_t columnColor)
{
  for (int i = 0; i < MATRIX_COUNT; i++)
  {
    matrixPixels.setPixelColor(i, matrixColor);
  }

  for (int i = 0; i < COLUMN_COUNT; i++)
  {
    columnPixels.setPixelColor(i, columnColor);
  }

  safeShowAll(false, false);
}


void startDiagnostics(Stream &source)
{
  diagnosticActive = true;
  diagnosticPhase = 0;
  diagnosticStep = 0;
  diagnosticLastUpdate = 0;
  diagnosticPort = &source;

  startupAnimationActive = false;
  matrixTransitionActive = false;
  columnTransitionActive = false;

  matrixPixels.clear();
  columnPixels.clear();
  safeShowAll(false, false);

  source.println("OK,TEST_STARTED");
}


void updateDiagnostics()
{
  if (!diagnosticActive)
  {
    return;
  }

  const uint8_t colors[][3] =
  {
    {255, 0, 0},
    {0, 255, 0},
    {0, 0, 255},
    {255, 255, 255}
  };

  if (diagnosticPhase < 4)
  {
    if (
      diagnosticLastUpdate != 0 &&
      millis() - diagnosticLastUpdate < 350
    )
    {
      return;
    }

    diagnosticLastUpdate = millis();

    int c = diagnosticPhase;

    fillDiagnosticColor(
      matrixPixels.Color(
        colors[c][0] / 2,
        colors[c][1] / 2,
        colors[c][2] / 2
      ),
      columnPixels.Color(
        colors[c][0] / 2,
        colors[c][1] / 2,
        colors[c][2] / 2
      )
    );

    diagnosticPhase++;
    return;
  }

  if (diagnosticPhase == 4)
  {
    if (millis() - diagnosticLastUpdate < 15)
    {
      return;
    }

    diagnosticLastUpdate = millis();

    for (int i = 0; i < MATRIX_COUNT; i++)
    {
      matrixPixels.setPixelColor(
        i,
        scaleColor(
          matrixPixels,
          wheel(
            matrixPixels,
            (i * 8 + diagnosticStep * 4) & 255
          ),
          128
        )
      );
    }

    for (int i = 0; i < COLUMN_COUNT; i++)
    {
      columnPixels.setPixelColor(
        i,
        scaleColor(
          columnPixels,
          wheel(
            columnPixels,
            (i * 40 + diagnosticStep * 4) & 255
          ),
          128
        )
      );
    }

    safeShowAll(false, false);

    diagnosticStep++;

    if (diagnosticStep >= 64)
    {
      diagnosticPhase = 5;
      diagnosticStep = 0;
    }

    return;
  }

  if (diagnosticPhase == 5)
  {
    if (millis() - diagnosticLastUpdate < 45)
    {
      return;
    }

    diagnosticLastUpdate = millis();

    matrixPixels.clear();
    columnPixels.clear();

    if (diagnosticStep < MATRIX_COUNT)
    {
      matrixPixels.setPixelColor(
        diagnosticStep,
        matrixPixels.Color(100, 100, 100)
      );
    }

    if (diagnosticStep < COLUMN_COUNT)
    {
      columnPixels.setPixelColor(
        diagnosticStep,
        columnPixels.Color(100, 100, 100)
      );
    }

    safeShowAll(false, false);

    diagnosticStep++;

    if (diagnosticStep < MATRIX_COUNT)
    {
      return;
    }
  }

  matrixPixels.clear();
  columnPixels.clear();
  safeShowAll(false, false);

  resetZoneState(matrixZone);
  resetZoneState(columnZone);

  diagnosticActive = false;

  if (diagnosticPort != nullptr)
  {
    diagnosticPort->println("OK,TEST_COMPLETE");
  }

  diagnosticPort = nullptr;
}


void startStartupAnimation()
{
  startupAnimationActive = true;
  startupStep = 0;
  startupLastUpdate = 0;

  matrixPixels.clear();
  columnPixels.clear();
  safeShowAll(false, false);
}


void updateStartupAnimation()
{
  if (!startupAnimationActive)
  {
    return;
  }

  if (
    startupLastUpdate != 0 &&
    millis() - startupLastUpdate < 45
  )
  {
    return;
  }

  startupLastUpdate = millis();

  if (startupStep < ROWS)
  {
    for (int col = 0; col < COLS; col++)
    {
      matrixPixels.setPixelColor(
        XY(startupStep, col),
        matrixPixels.Color(0, 20, 100)
      );
    }
  }

  if (startupStep < COLUMN_COUNT)
  {
    columnPixels.setPixelColor(
      startupStep,
      columnPixels.Color(80, 80, 80)
    );
  }

  safeShowAll(false, false);
  startupStep++;

  if (startupStep >= ROWS)
  {
    matrixPixels.clear();
    columnPixels.clear();
    safeShowAll(false, false);

    resetZoneState(matrixZone);
    resetZoneState(columnZone);
    startupAnimationActive = false;
  }
}


void cancelTemporaryAnimations(Stream &source)
{
  bool hadActiveAnimation =
    diagnosticActive ||
    startupAnimationActive ||
    matrixTransitionActive ||
    columnTransitionActive;

  diagnosticActive = false;
  diagnosticPort = nullptr;
  startupAnimationActive = false;
  matrixTransitionActive = false;
  columnTransitionActive = false;

  matrixPixels.clear();
  columnPixels.clear();
  safeShowAll(false, false);

  resetZoneState(matrixZone);
  resetZoneState(columnZone);

  source.println(
    hadActiveAnimation ?
    "OK,CANCELLED" :
    "OK,NOTHING_TO_CANCEL"
  );
}


void sendError(
  Stream &source,
  const char *code
)
{
  source.print("ERR,");
  source.println(code);
}


bool setLayerByName(
  String name,
  ZoneState &zone
)
{
  if (name == "OFF")
  {
    zone.layer = 0;
  }
  else if (name == "SPARKLE")
  {
    zone.layer = 1;
  }
  else if (name == "BREATH")
  {
    zone.layer = 2;
  }
  else
  {
    return false;
  }

  zone.layerLastUpdate = 0;
  zone.layerPhase = 255;
  zone.layerDirection = -1;
  return true;
}


bool applySettingToken(
  String token,
  ZoneState &zone
)
{
  token.trim();

  if (
    token.length() == 2 &&
    token.charAt(0) == 'S' &&
    token.charAt(1) >= '1' &&
    token.charAt(1) <= '9'
  )
  {
    zone.speed = token.charAt(1) - '0';
    return true;
  }

  if (
    token.length() == 2 &&
    token.charAt(0) == 'L' &&
    token.charAt(1) >= '1' &&
    token.charAt(1) <= '9'
  )
  {
    zone.brightness = token.charAt(1) - '0';
    return true;
  }

  if (
    token.length() == 2 &&
    token.charAt(0) == 'C' &&
    validPresetColor(token.charAt(1))
  )
  {
    zone.colorCode = token.charAt(1);
    zone.customRGB = false;
    zone.namedColor = 0;
    return true;
  }

  if (
    token.startsWith("RGB(") &&
    token.endsWith(")")
  )
  {
    return parseCustomRGB(token, zone);
  }

  if (setNamedColor(token, zone))
  {
    return true;
  }

  if (token.startsWith("LAYER="))
  {
    return setLayerByName(
      token.substring(6),
      zone
    );
  }

  return false;
}


bool processSettingOnlyCommand(
  String command,
  Stream &source
)
{
  int firstSpace = command.indexOf(' ');

  if (firstSpace < 0)
  {
    return false;
  }

  String target = command.substring(0, firstSpace);

  if (
    target != "CV" &&
    target != "CS" &&
    target != "A"
  )
  {
    return false;
  }

  String settings = command.substring(firstSpace + 1);
  settings.trim();

  if (settings.startsWith("LAYER "))
  {
    settings =
      "LAYER=" + settings.substring(6);
  }

  ZoneState newMatrix = matrixZone;
  ZoneState newColumn = columnZone;
  bool changed = false;

  while (settings.length() > 0)
  {
    int space = settings.indexOf(' ');
    String token;

    if (space < 0)
    {
      token = settings;
      settings = "";
    }
    else
    {
      token = settings.substring(0, space);
      settings = settings.substring(space + 1);
      settings.trim();
    }

    bool tokenValid = true;

    if (target == "CV" || target == "A")
    {
      tokenValid =
        applySettingToken(token, newMatrix);
    }

    if (
      tokenValid &&
      (target == "CS" || target == "A")
    )
    {
      tokenValid =
        applySettingToken(token, newColumn);
    }

    if (!tokenValid)
    {
      sendError(source, "INVALID_SETTING");
      return true;
    }

    changed = true;
  }

  if (!changed)
  {
    sendError(source, "MISSING_SETTING");
    return true;
  }

  bool updateMatrix = target == "CV" || target == "A";
  bool updateColumn = target == "CS" || target == "A";

  beginZoneTransition(updateMatrix, updateColumn);

  if (updateMatrix)
  {
    matrixZone = newMatrix;
    matrixZone.lastUpdate = 0;
    memset(matrixSparkleLayer, 0, sizeof(matrixSparkleLayer));
  }

  if (updateColumn)
  {
    columnZone = newColumn;
    columnZone.lastUpdate = 0;
    memset(columnSparkleLayer, 0, sizeof(columnSparkleLayer));
  }

  saveAllSettings();

  source.print("OK,");
  source.print(target);
  source.println(",UPDATED");

  return true;
}


bool normalizeReadableCommand(
  String command,
  String &normalized,
  Stream &source
)
{
  command.remove(0, 1);

  String parts[10];
  int partCount = 0;
  int depth = 0;
  String current = "";

  for (int i = 0; i < command.length(); i++)
  {
    char c = command.charAt(i);

    if (c == '(')
    {
      depth++;
    }
    else if (c == ')' && depth > 0)
    {
      depth--;
    }

    if (c == ',' && depth == 0)
    {
      if (partCount >= 10)
      {
        sendError(source, "TOO_MANY_PARAMETERS");
        return false;
      }

      current.trim();
      parts[partCount++] = current;
      current = "";
    }
    else
    {
      current += c;
    }
  }

  current.trim();
  if (current.length() > 0 && partCount < 10)
  {
    parts[partCount++] = current;
  }

  String target = "";
  String effect = "";
  String color = "";
  String speed = "";
  String level = "";
  String layer = "";

  for (int i = 0; i < partCount; i++)
  {
    String part = parts[i];

    if (part == "CV" || part == "CS" || part == "A")
    {
      target = part;
    }
    else if (part.startsWith("E") && part.length() == 3)
    {
      effect = part.substring(1);
    }
    else if (part.startsWith("RGB(") && part.endsWith(")"))
    {
      color = part.substring(3);
    }
    else if (part.startsWith("C") && part.length() == 2)
    {
      color = part.substring(1);
    }
    else if (part.startsWith("S") && part.length() == 2)
    {
      speed = part;
    }
    else if (part.startsWith("L") && part.length() == 2)
    {
      level = part;
    }
    else if (part.startsWith("LAYER="))
    {
      layer = part;
    }
    else if (
      part == "AMBER" ||
      part == "ICEBLUE" ||
      part == "JEDI" ||
      part == "SITH" ||
      part == "R2BLUE"
    )
    {
      color = part;
    }
    else
    {
      sendError(source, "INVALID_PARAMETER");
      return false;
    }
  }

  if (target.length() == 0)
  {
    sendError(source, "MISSING_TARGET");
    return false;
  }


  if (effect.length() == 0)
  {
    color.replace(" ", "");
    normalized = target;

    if (color.length() > 0)
    {
      if (color.startsWith("("))
      {
        normalized += " RGB" + color;
      }
      else if (color.length() == 1)
      {
        normalized += " C" + color;
      }
      else
      {
        normalized += " " + color;
      }
    }

    if (speed.length() > 0)
    {
      normalized += " " + speed;
    }

    if (level.length() > 0)
    {
      normalized += " " + level;
    }

    if (layer.length() > 0)
    {
      normalized += " " + layer;
    }

    if (normalized == target)
    {
      sendError(source, "MISSING_SETTING");
      return false;
    }

    return true;
  }

  if (effect == "00")
  {
    normalized = target + "00";
    return true;
  }

  if (color.length() == 0)
  {
    sendError(source, "MISSING_COLOR");
    return false;
  }

  if (layer.length() > 0)
  {
    sendError(source, "SET_LAYER_SEPARATELY");
    return false;
  }

  color.replace(" ", "");

  normalized =
    target + effect + color + speed + level;

  return true;
}


// ============================================================
// PROCESS COMMAND
// ============================================================

void processCommand(
  String command,
  Stream &source
)
{
  command.trim();
  command.toUpperCase();

  if (command.length() == 0)
  {
    return;
  }

  if (command.startsWith(":"))
  {
    // A colon is optional for compact commands. If there is no comma,
    // strip the colon and send the remainder through the normal parser.
    // Examples: :A00, :CV03BS8L5, :STATUS
    if (command.indexOf(',') < 0)
    {
      command.remove(0, 1);
      command.trim();

      if (command.length() == 0)
      {
        sendError(source, "EMPTY_COMMAND");
      }
      else
      {
        processCommand(command, source);
      }

      return;
    }

    String normalized;

    if (normalizeReadableCommand(
      command,
      normalized,
      source
    ))
    {
      processCommand(normalized, source);
    }

    return;
  }

  if (command == "HELP")
  {
    source.println("OK,HELP");
    printHelpTo(source);
    return;
  }

  if (command == "STATUS")
  {
    source.println("OK,STATUS");
    printControllerStatus(source);
    return;
  }

  if (command == "VER")
  {
    source.print("OK,VER,");
    source.println(FIRMWARE_VERSION);
    return;
  }

  if (command == "RESET")
  {
    preferences.clear();

    maxTotalMilliamps = DEFAULT_POWER_LIMIT_MA;
    startupAnimationEnabled = true;

    initializeZone(matrixZone);
    initializeZone(columnZone);

    diagnosticActive = false;
    startupAnimationActive = false;
    matrixTransitionActive = false;
    columnTransitionActive = false;

    memset(matrixSparkleLayer, 0, sizeof(matrixSparkleLayer));
    memset(columnSparkleLayer, 0, sizeof(columnSparkleLayer));

    clearBothOutputs();

    source.println("OK,RESET");
    return;
  }

  if (command == "TEST")
  {
    if (diagnosticActive)
    {
      sendError(source, "TEST_ALREADY_RUNNING");
    }
    else
    {
      startDiagnostics(source);
    }

    return;
  }

  if (command == "CANCEL" || command == "STOP")
  {
    cancelTemporaryAnimations(source);
    return;
  }

  if (command == "POWER")
  {
    source.print("OK,POWER,");
    source.print(maxTotalMilliamps);
    source.println("MA");
    return;
  }

  if (command.startsWith("POWER "))
  {
    String valueText = command.substring(6);
    valueText.trim();

    for (int i = 0; i < valueText.length(); i++)
    {
      if (!isDigit(valueText.charAt(i)))
      {
        sendError(source, "INVALID_POWER_LIMIT");
        return;
      }
    }

    int value = valueText.toInt();

    if (value < 250 || value > 5000)
    {
      sendError(source, "POWER_RANGE_250_TO_5000_MA");
      return;
    }

    maxTotalMilliamps = value;
    saveAllSettings();
    safeShowAll();

    source.print("OK,POWER,");
    source.print(maxTotalMilliamps);
    source.println("MA");
    return;
  }

  if (command == "STARTUP ON" || command == "STARTUP OFF")
  {
    startupAnimationEnabled = command.endsWith("ON");

    if (!startupAnimationEnabled)
    {
      startupAnimationActive = false;
    }

    saveAllSettings();

    source.print("OK,STARTUP,");
    source.println(
      startupAnimationEnabled ? "ON" : "OFF"
    );
    return;
  }

  if (diagnosticActive)
  {
    sendError(source, "TEST_ACTIVE_USE_CANCEL");
    return;
  }

  if (startupAnimationActive)
  {
    startupAnimationActive = false;
    matrixPixels.clear();
    columnPixels.clear();
    safeShowAll(false, false);
  }

  if (processSettingOnlyCommand(command, source))
  {
    return;
  }

  if (
    command.startsWith("SC") &&
    command.length() == 4
  )
  {
    int scene = command.substring(2).toInt();

    beginZoneTransition(true, true);
    applyScene(scene, source);
    return;
  }

  bool targetCenterVent =
    command.startsWith("CV");

  bool targetCoinSlot =
    command.startsWith("CS");

  bool targetAll =
    command.startsWith("A");


  if (
    !targetCenterVent &&
    !targetCoinSlot &&
    !targetAll
  )
  {
    sendError(source, "INVALID_TARGET");
    return;
  }

  int targetLength =
    targetAll ? 1 : 2;


  // ----------------------------------------------------------
  // OFF COMMANDS
  // ----------------------------------------------------------

  if (
    command == "CV00" ||
    command == "CS00" ||
    command == "A00"
  )
  {
    beginZoneTransition(
      targetCenterVent || targetAll,
      targetCoinSlot || targetAll
    );

    if (
      targetCenterVent ||
      targetAll
    )
    {
      matrixZone.effect = 0;

      matrixPixels.clear();

      resetZoneState(matrixZone);
    }


    if (
      targetCoinSlot ||
      targetAll
    )
    {
      columnZone.effect = 0;

      columnPixels.clear();

      resetZoneState(columnZone);
    }


    saveAllSettings();
    safeShowAll();

    source.print("OK,");
    source.print(targetAll ? "A" : targetCenterVent ? "CV" : "CS");
    source.println(",OFF");

    return;
  }


  // ----------------------------------------------------------
  // CENTERVENT
  // ----------------------------------------------------------

  if (targetCenterVent)
  {
    ZoneState updated = matrixZone;

    if (
      configureZone(
        command,
        targetLength,
        updated,
        source
      )
    )
    {
      beginZoneTransition(true, false);
      matrixZone = updated;
      matrixPixels.clear();
      saveAllSettings();
      safeShowAll();

      source.println("OK,CV,UPDATED");
    }

    return;
  }


  // ----------------------------------------------------------
  // COINSLOT
  // ----------------------------------------------------------

  if (targetCoinSlot)
  {
    ZoneState updated = columnZone;

    if (
      configureZone(
        command,
        targetLength,
        updated,
        source
      )
    )
    {
      beginZoneTransition(false, true);
      columnZone = updated;
      columnPixels.clear();
      saveAllSettings();
      safeShowAll();

      source.println("OK,CS,UPDATED");
    }

    return;
  }


  // ----------------------------------------------------------
  // ALL
  // ----------------------------------------------------------

  if (targetAll)
  {
    ZoneState tempMatrix =
      matrixZone;

    ZoneState tempColumn =
      columnZone;


    if (
      !configureZone(
        command,
        targetLength,
        tempMatrix,
        source
      )
    )
    {
      return;
    }


    if (
      !configureZone(
        command,
        targetLength,
        tempColumn,
        source
      )
    )
    {
      return;
    }


    matrixZone = tempMatrix;
    columnZone = tempColumn;

    beginZoneTransition(true, true);
    saveAllSettings();

    matrixPixels.clear();
    columnPixels.clear();
    safeShowAll();

    source.println("OK,A,UPDATED");
  }
}


// ============================================================
// USB SERIAL INPUT
// ============================================================

void readUSBSerial()
{
  while (Serial.available())
  {
    char c =
      Serial.read();


    if (
      c == '\n' ||
      c == '\r'
    )
    {
      if (usbBuffer.length() > 0)
      {
        processCommand(
          usbBuffer,
          Serial
        );

        usbBuffer = "";
      }
    }
    else
    {
      usbBuffer += c;


      if (usbBuffer.length() > 60)
      {
        usbBuffer = "";
      }
    }
  }
}


// ============================================================
// UART INPUT
// ============================================================

void readUART()
{
  while (ControlSerial.available())
  {
    char c =
      ControlSerial.read();


    if (
      c == '\n' ||
      c == '\r'
    )
    {
      if (uartBuffer.length() > 0)
      {
        processCommand(
          uartBuffer,
          ControlSerial
        );

        uartBuffer = "";
      }
    }
    else
    {
      uartBuffer += c;


      if (uartBuffer.length() > 60)
      {
        uartBuffer = "";
      }
    }
  }
}


// ============================================================
// EFFECT 1 - SOLID
// ============================================================

void effectSolid(
  Adafruit_NeoPixel &strip,
  ZoneState &zone,
  int count
)
{
  if (zone.lastUpdate != 0)
  {
    return;
  }


  strip.clear();


  for (int i = 0; i < count; i++)
  {
    strip.setPixelColor(
      i,
      effectColor(
        strip,
        zone,
        i * 256 / count
      )
    );
  }


  safeShowAll();


  zone.lastUpdate = millis();


  if (zone.lastUpdate == 0)
  {
    zone.lastUpdate = 1;
  }
}


// ============================================================
// EFFECT 2 - COLOR WIPE
// ============================================================

void effectWipe(
  Adafruit_NeoPixel &strip,
  ZoneState &zone,
  int count
)
{
  if (
    millis() - zone.lastUpdate <
    speedDelay(zone, 80)
  )
  {
    return;
  }


  zone.lastUpdate = millis();


  strip.setPixelColor(
    zone.step,
    effectColor(
      strip,
      zone,
      zone.step * 16
    )
  );


  safeShowAll();


  zone.step++;


  if (zone.step >= count)
  {
    zone.step = 0;
    strip.clear();
  }
}


// ============================================================
// EFFECT 3 - BREATHING
// ============================================================

void effectBreathing(
  Adafruit_NeoPixel &strip,
  ZoneState &zone,
  int count
)
{
  if (
    millis() - zone.lastUpdate <
    speedDelay(zone, 20)
  )
  {
    return;
  }


  zone.lastUpdate = millis();


  for (int i = 0; i < count; i++)
  {
    uint32_t base =
      effectColor(
        strip,
        zone,
        i * 256 / count
      );


    strip.setPixelColor(
      i,
      scaleColor(
        strip,
        base,
        (uint8_t)zone.breath
      )
    );
  }


  safeShowAll();


  zone.breath +=
    zone.breathDirection * 3;


  if (zone.breath >= 252)
  {
    zone.breath = 252;
    zone.breathDirection = -1;
  }


  if (zone.breath <= 3)
  {
    zone.breath = 3;
    zone.breathDirection = 1;
  }


  zone.rainbowOffset++;
}


// ============================================================
// EFFECT 4 - RAINBOW CYCLE
// ============================================================

void effectRainbow(
  Adafruit_NeoPixel &strip,
  ZoneState &zone,
  int count
)
{
  if (
    millis() - zone.lastUpdate <
    speedDelay(zone, 30)
  )
  {
    return;
  }


  zone.lastUpdate = millis();


  for (int i = 0; i < count; i++)
  {
    uint32_t color =
      wheel(
        strip,
        (
          i * 256 / count +
          zone.rainbowOffset
        )
        & 255
      );


    strip.setPixelColor(
      i,
      applyBrightness(
        strip,
        zone,
        color
      )
    );
  }


  safeShowAll();

  zone.rainbowOffset += 2;
}


// ============================================================
// EFFECT 5 - SPARKLE
// ============================================================

void effectSparkle(
  Adafruit_NeoPixel &strip,
  ZoneState &zone,
  int count
)
{
  if (
    millis() - zone.lastUpdate <
    speedDelay(zone, 60)
  )
  {
    return;
  }


  zone.lastUpdate = millis();


  fadeStrip(
    strip,
    count,
    180
  );


  int pixel =
    random(count);


  strip.setPixelColor(
    pixel,
    effectColor(
      strip,
      zone,
      random(256)
    )
  );


  safeShowAll();

  zone.rainbowOffset += 3;
}


// ============================================================
// EFFECT 6 - FORWARD SWEEP
// ============================================================

void effectForwardSweep(
  Adafruit_NeoPixel &strip,
  ZoneState &zone,
  int count,
  bool isMatrix
)
{
  if (
    millis() - zone.lastUpdate <
    speedDelay(zone, 120)
  )
  {
    return;
  }


  zone.lastUpdate = millis();

  strip.clear();


  if (isMatrix)
  {
    int row =
      zone.step;


    for (int col = 0; col < COLS; col++)
    {
      strip.setPixelColor(
        XY(row, col),
        effectColor(
          strip,
          zone,
          row * 32 + col * 8
        )
      );
    }


    zone.step++;


    if (zone.step >= ROWS)
    {
      zone.step = 0;
    }
  }
  else
  {
    strip.setPixelColor(
      zone.step,
      effectColor(
        strip,
        zone,
        zone.step * 40
      )
    );


    zone.step++;


    if (zone.step >= count)
    {
      zone.step = 0;
    }
  }


  safeShowAll();

  zone.rainbowOffset += 4;
}


// ============================================================
// EFFECT 7 - REVERSE SWEEP
// ============================================================

void effectReverseSweep(
  Adafruit_NeoPixel &strip,
  ZoneState &zone,
  int count,
  bool isMatrix
)
{
  if (
    millis() - zone.lastUpdate <
    speedDelay(zone, 120)
  )
  {
    return;
  }


  zone.lastUpdate = millis();

  strip.clear();


  if (isMatrix)
  {
    int row =
      (ROWS - 1) -
      zone.step;


    for (int col = 0; col < COLS; col++)
    {
      strip.setPixelColor(
        XY(row, col),
        effectColor(
          strip,
          zone,
          row * 32 + col * 8
        )
      );
    }


    zone.step++;


    if (zone.step >= ROWS)
    {
      zone.step = 0;
    }
  }
  else
  {
    int pixel =
      (count - 1) -
      zone.step;


    strip.setPixelColor(
      pixel,
      effectColor(
        strip,
        zone,
        pixel * 40
      )
    );


    zone.step++;


    if (zone.step >= count)
    {
      zone.step = 0;
    }
  }


  safeShowAll();

  zone.rainbowOffset += 4;
}


// ============================================================
// EFFECT 8 - SCANNER
// ============================================================

void effectScanner(
  Adafruit_NeoPixel &strip,
  ZoneState &zone,
  int count,
  bool isMatrix
)
{
  if (
    millis() - zone.lastUpdate <
    speedDelay(zone, 80)
  )
  {
    return;
  }


  zone.lastUpdate = millis();


  fadeStrip(
    strip,
    count,
    130
  );


  if (isMatrix)
  {
    int row =
      zone.step;


    for (int col = 0; col < COLS; col++)
    {
      strip.setPixelColor(
        XY(row, col),
        effectColor(
          strip,
          zone,
          row * 32
        )
      );
    }


    zone.step +=
      zone.direction;


    if (zone.step >= ROWS - 1)
    {
      zone.step = ROWS - 1;
      zone.direction = -1;
    }


    if (zone.step <= 0)
    {
      zone.step = 0;
      zone.direction = 1;
    }
  }
  else
  {
    strip.setPixelColor(
      zone.step,
      effectColor(
        strip,
        zone,
        zone.step * 40
      )
    );


    zone.step +=
      zone.direction;


    if (zone.step >= count - 1)
    {
      zone.step = count - 1;
      zone.direction = -1;
    }


    if (zone.step <= 0)
    {
      zone.step = 0;
      zone.direction = 1;
    }
  }


  safeShowAll();

  zone.rainbowOffset += 3;
}


// ============================================================
// EFFECT 9 - RANDOM FLICKER
// ============================================================

void effectFlicker(
  Adafruit_NeoPixel &strip,
  ZoneState &zone,
  int count
)
{
  if (
    millis() - zone.lastUpdate <
    speedDelay(zone, 70)
  )
  {
    return;
  }


  zone.lastUpdate = millis();


  for (int i = 0; i < count; i++)
  {
    uint8_t randomBrightness =
      random(40, 256);


    uint32_t base;


    if (
      !zone.customRGB &&
      zone.colorCode == 'X'
    )
    {
      base =
        applyBrightness(
          strip,
          zone,
          wheel(
            strip,
            random(256)
          )
        );
    }
    else
    {
      base =
        applyBrightness(
          strip,
          zone,
          selectedColor(
            strip,
            zone
          )
        );
    }


    strip.setPixelColor(
      i,
      scaleColor(
        strip,
        base,
        randomBrightness
      )
    );
  }


  safeShowAll();
}


// ============================================================
// EFFECT 10 - CHASE
// ============================================================

void effectChase(
  Adafruit_NeoPixel &strip,
  ZoneState &zone,
  int count
)
{
  if (
    millis() - zone.lastUpdate <
    speedDelay(zone, 100)
  )
  {
    return;
  }


  zone.lastUpdate = millis();

  strip.clear();


  for (int i = 0; i < count; i++)
  {
    if (
      (i + zone.step) % 4 == 0
    )
    {
      strip.setPixelColor(
        i,
        effectColor(
          strip,
          zone,
          i * 16
        )
      );
    }
  }


  safeShowAll();


  zone.step++;


  if (zone.step >= 4)
  {
    zone.step = 0;
  }


  zone.rainbowOffset += 4;
}


// ============================================================
// EFFECT 11 - ALTERNATING
// ============================================================

void effectAlternating(
  Adafruit_NeoPixel &strip,
  ZoneState &zone,
  int count,
  bool isMatrix
)
{
  if (
    millis() - zone.lastUpdate <
    speedDelay(zone, 300)
  )
  {
    return;
  }


  zone.lastUpdate = millis();

  strip.clear();


  if (isMatrix)
  {
    for (int row = 0; row < ROWS; row++)
    {
      if (
        (row + zone.step) % 2 == 0
      )
      {
        for (
          int col = 0;
          col < COLS;
          col++
        )
        {
          strip.setPixelColor(
            XY(row, col),
            effectColor(
              strip,
              zone,
              row * 32
            )
          );
        }
      }
    }
  }
  else
  {
    for (int i = 0; i < count; i++)
    {
      if (
        (i + zone.step) % 2 == 0
      )
      {
        strip.setPixelColor(
          i,
          effectColor(
            strip,
            zone,
            i * 40
          )
        );
      }
    }
  }


  safeShowAll();


  zone.step =
    zone.step == 0 ? 1 : 0;


  zone.rainbowOffset += 8;
}


// ============================================================
// EFFECT 12 - SWEEP
// ============================================================

void effectSweep12(
  Adafruit_NeoPixel &strip,
  ZoneState &zone,
  int count,
  bool isMatrix
)
{
  if (
    millis() - zone.lastUpdate <
    speedDelay(zone, 180)
  )
  {
    return;
  }


  zone.lastUpdate = millis();

  strip.clear();


  if (isMatrix)
  {
    int col =
      zone.step;


    for (int row = 0; row < ROWS; row++)
    {
      strip.setPixelColor(
        XY(row, col),
        effectColor(
          strip,
          zone,
          row * 32
        )
      );
    }


    zone.step++;


    if (zone.step >= COLS)
    {
      zone.step = 0;
    }
  }
  else
  {
    strip.setPixelColor(
      zone.step,
      effectColor(
        strip,
        zone,
        zone.step * 40
      )
    );


    zone.step++;


    if (zone.step >= count)
    {
      zone.step = 0;
    }
  }


  safeShowAll();

  zone.rainbowOffset += 6;
}


// ============================================================
// EFFECT 13 - STROBE
// ============================================================

void effectStrobe(
  Adafruit_NeoPixel &strip,
  ZoneState &zone,
  int count
)
{
  if (
    millis() - zone.lastUpdate <
    speedDelay(zone, 100)
  )
  {
    return;
  }


  zone.lastUpdate = millis();


  zone.strobeState =
    !zone.strobeState;


  strip.clear();


  if (zone.strobeState)
  {
    for (int i = 0; i < count; i++)
    {
      strip.setPixelColor(
        i,
        effectColor(
          strip,
          zone,
          i * 16
        )
      );
    }
  }


  safeShowAll();

  zone.rainbowOffset += 10;
}


// ============================================================
// EFFECT 14 - METEOR
// ============================================================

void effectMeteor(
  Adafruit_NeoPixel &strip,
  ZoneState &zone,
  int count
)
{
  if (
    millis() - zone.lastUpdate <
    speedDelay(zone, 70)
  )
  {
    return;
  }


  zone.lastUpdate = millis();


  fadeStrip(
    strip,
    count,
    170
  );


  int head =
    zone.step;


  strip.setPixelColor(
    head,
    effectColor(
      strip,
      zone,
      head * 16
    )
  );


  if (head > 0)
  {
    uint32_t trail =
      effectColor(
        strip,
        zone,
        (head - 1) * 16
      );


    strip.setPixelColor(
      head - 1,
      scaleColor(
        strip,
        trail,
        160
      )
    );
  }


  safeShowAll();


  zone.step++;


  if (zone.step >= count)
  {
    zone.step = 0;

    strip.clear();
  }


  zone.rainbowOffset += 3;
}


// ============================================================
// EFFECT 15 - RANDOM FIELD
// ============================================================

void effectRandomField(
  Adafruit_NeoPixel &strip,
  ZoneState &zone,
  int count
)
{
  if (
    millis() - zone.lastUpdate <
    speedDelay(zone, 180)
  )
  {
    return;
  }


  zone.lastUpdate = millis();


  for (int i = 0; i < count; i++)
  {
    uint32_t color;


    if (
      !zone.customRGB &&
      zone.colorCode == 'X'
    )
    {
      color =
        applyBrightness(
          strip,
          zone,
          wheel(
            strip,
            random(256)
          )
        );
    }
    else
    {
      color =
        applyBrightness(
          strip,
          zone,
          selectedColor(
            strip,
            zone
          )
        );


      color =
        scaleColor(
          strip,
          color,
          random(50, 256)
        );
    }


    strip.setPixelColor(
      i,
      color
    );
  }


  safeShowAll();
}


// ============================================================
// RUN ONE ZONE
// ============================================================

void runZone(
  Adafruit_NeoPixel &strip,
  ZoneState &zone,
  int count,
  bool isMatrix
)
{
  switch (zone.effect)
  {
    case 0:
      break;


    case 1:
      effectSolid(
        strip,
        zone,
        count
      );
      break;


    case 2:
      effectWipe(
        strip,
        zone,
        count
      );
      break;


    case 3:
      effectBreathing(
        strip,
        zone,
        count
      );
      break;


    case 4:
      effectRainbow(
        strip,
        zone,
        count
      );
      break;


    case 5:
      effectSparkle(
        strip,
        zone,
        count
      );
      break;


    case 6:
      effectForwardSweep(
        strip,
        zone,
        count,
        isMatrix
      );
      break;


    case 7:
      effectReverseSweep(
        strip,
        zone,
        count,
        isMatrix
      );
      break;


    case 8:
      effectScanner(
        strip,
        zone,
        count,
        isMatrix
      );
      break;


    case 9:
      effectFlicker(
        strip,
        zone,
        count
      );
      break;


    case 10:
      effectChase(
        strip,
        zone,
        count
      );
      break;


    case 11:
      effectAlternating(
        strip,
        zone,
        count,
        isMatrix
      );
      break;


    case 12:
      effectSweep12(
        strip,
        zone,
        count,
        isMatrix
      );
      break;


    case 13:
      effectStrobe(
        strip,
        zone,
        count
      );
      break;


    case 14:
      effectMeteor(
        strip,
        zone,
        count
      );
      break;


    case 15:
      effectRandomField(
        strip,
        zone,
        count
      );
      break;
  }
}


// ============================================================
// SETUP
// ============================================================

void setup()
{
  Serial.begin(USB_BAUD);


  ControlSerial.begin(
    UART_BAUD,
    SERIAL_8N1,
    UART_RX_PIN,
    UART_TX_PIN
  );


  // Power stabilization

  delay(500);


  // CenterVent output

  matrixPixels.begin();
  matrixPixels.setBrightness(255);
  matrixPixels.clear();
  matrixPixels.show();


  // CoinSlot output

  columnPixels.begin();
  columnPixels.setBrightness(255);
  columnPixels.clear();
  columnPixels.show();


  initializeZone(matrixZone);
  initializeZone(columnZone);


  preferences.begin("ww3d-led", false);

  bool restoredSettings =
    loadAllSettings();


  randomSeed(micros());


  Serial.println();
  Serial.println("West Worx 3D");
  Serial.println(
    "Dual Output LED Controller Ready"
  );

  Serial.println();

  Serial.println(
    "CenterVent DATA: GPIO 4"
  );

  Serial.println(
    "CoinSlot DATA: GPIO 7"
  );

  Serial.println(
    "UART RX: GPIO 5"
  );

  Serial.println(
    "UART TX: GPIO 6"
  );

  Serial.println();

  Serial.println(
    "USB Serial: 9600 baud"
  );

  Serial.println(
    "UART: 9600 baud"
  );

  Serial.println();

  Serial.println(
    "Type HELP for command list"
  );

  Serial.print("Saved settings: ");
  Serial.println(
    restoredSettings ? "restored" : "none"
  );

  Serial.print("Power limit: ");
  Serial.print(maxTotalMilliamps);
  Serial.println(" mA");

  Serial.println();


  if (
    restoredSettings &&
    startupAnimationEnabled
  )
  {
    startStartupAnimation();
  }
}


// ============================================================
// LOOP
// ============================================================

void loop()
{
  readUSBSerial();

  readUART();


  if (diagnosticActive)
  {
    updateDiagnostics();
    return;
  }


  if (startupAnimationActive)
  {
    updateStartupAnimation();
    return;
  }


  runZone(
    matrixPixels,
    matrixZone,
    MATRIX_COUNT,
    true
  );


  runZone(
    columnPixels,
    columnZone,
    COLUMN_COUNT,
    false
  );


  updateLayers();
  refreshTransitions();
}
