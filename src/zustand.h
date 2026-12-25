// Gemeinsamer Zustand. Die Steuerung (Task in main.cpp) schreibt die Buswerte,
// Web und MQTT (Task in netz.cpp) lesen nur und schicken Wünsche über befehl_*().
#pragma once
#include <Arduino.h>
#include <math.h>
#include <stdint.h>

struct Dauer {  // gilt die Bedingung schon ms lang ununterbrochen? (einzelne Frames kommen auch mal falsch an)
  uint32_t seit = 0;
  bool laeuft = false;
  bool pruefen(bool bed, uint32_t ms) {
    if (!bed) return laeuft = false;
    if (!laeuft) laeuft = true, seit = millis();
    return millis() - seit >= ms;
  }
};

enum Modus : uint8_t { AUS, HEIZEN, LUEFTEN };
// Campingmodus: Heizung an, Gebläse per Diagnose-Stellgliedtest 0165 leise halten
enum Camp : uint8_t { CAMP_AUS, CAMP_STARTET, CAMP_WARTET, CAMP_HAELT, CAMP_ENDET };
enum Wunsch : uint8_t { W_KEINER, W_HEIZEN, W_CAMPING, W_AUS };

// Bordcomputer: Reichweite und Langzeit rechnet das Auto selbst, "seit Reset" wird aus den Fahrten gezählt.
// Liegt als ein Block im NVS und überdauert Neustarts. Nur die Steuerung zählt, das Netz setzt nur null*.
struct Verbrauch {
  uint16_t reichweite = 0xFFFF;                // 0x629, km, 0xFFFF = noch nicht gesehen
  uint16_t langzeit = 0xFFFF, langzeitKm = 0;  // 0x62D, 0,1 l/100 km und km, ab 0xFFE ungültig
  uint16_t fahrtKm = 0;                        // 0x62B, letzter Stand der laufenden Fahrt
  uint32_t fahrtMin = 0, fahrtMl = 0;
  uint32_t km = 0, ml = 0;                     // alle Fahrten zusammen
  uint32_t nullKm = 0, nullMl = 0;             // Stand beim letzten Reset

  // 0x62B "seit Start". Gezählt wird der Unterschied zum letzten Stand, ein Neustart mitten in der Fahrt kostet also nichts.
  void fahrt(const uint8_t *d) {
    uint32_t v = (d[0] | d[1] << 8) & 0xFFF, k = (d[2] | d[3] << 8) & 0x3FFF, m = (d[4] | d[5] << 8) & 0x3FFF;
    if (k >= 0x3FFE || m >= 0x3FFE || (k && v >= 0xFFE)) return;
    if (k < fahrtKm || m < fahrtMin) fahrtKm = fahrtMl = 0;  // neue Fahrt
    km += k - fahrtKm;
    ml += v * k - fahrtMl;  // 0,1 l/100 km mal km = ml
    fahrtKm = k, fahrtMin = m, fahrtMl = v * k;
  }
  float seitReset() const {  // l/100 km, NAN vor dem ersten Kilometer
    return km > nullKm ? fmaxf(0, (int32_t)(ml - nullMl) / 10.0f / (km - nullKm)) : NAN;
  }
};

struct Zustand {
  // vom Bus (NAN = noch kein Wert)
  Modus modus = AUS;          // 3E5
  uint8_t heizBits = 0;       // 3E5 D2: 02 angefordert, 08 Pumpe, 01 Heizgerät aktiv
  bool brenner = false, pumpe = false, geblaese = false;
  float kuehlwasser = NAN, bordspannung = NAN, aussen = NAN, drehzahl = NAN, tempo = NAN, tank = NAN;
  float motorWasser = NAN, oel = NAN;  // 0x35B D4 und 0x555 D8, gelten nur bei Zündung an
  int32_t breite = 0, laenge = 0;      // 0x486, GPS in 1/1.000.000 Grad, 0 = noch keine Position
  int16_t licht = -1;                  // 0x531 D1 (01 Standlicht, 02 Abblendlicht), -1 = noch nicht gesehen
  uint8_t kombi = 0, bsg = 0, bsg2 = 0;  // 0x320 D1 (Tankwarnung aus D3 mit in Bit 6), 0x470 D1 und D2: Kontrollleuchten
  uint8_t warnungen = 0;               // Bit = Platz in WARNUNG
  float ruheSpannung = NAN;   // letzte Bordspannung ohne Heizung, für den Batterieschutz
  uint32_t km = 0;     // 0x629, 0 = noch nicht gesehen
  Verbrauch verbrauch;
  int16_t tueren = -1;    // 0x470 D2 (01 Fahrer, 02 Beifahrer, 04/08 Schiebetür l/r, 60 Heckklappe), -1 = noch nicht gesehen
  int16_t fenster[2] = {-1, -1};  // 0x381/0x3B5 D3 Fahrer/Beifahrer: 00 zu … C1 ganz offen, -1 = noch nicht gesehen
  int8_t verriegelt = -1; // 0x591 D2 != 00 (01 innen, 02 Schlüssel), -1 = noch nicht gesehen
  uint8_t dachuhr = 0;        // 5D3 D1, 02 = Dachuhr fordert Heizen an
  uint8_t klemme = 0;         // 575 D1, 87 = Zündung an
  bool klemmeGesehen = false;
  uint8_t geblaeseIst = 0;    // 3E1 D5, Gebläse-Sollwert der Climatronic (Stufe 1 = 0D)
  bool busWach = false, wlan = false;
  uint32_t canFrames = 0;
  uint32_t anSeitMs = 0;      // seit wann die Heizung laut Bus läuft

  // eigene Steuerung
  uint8_t wunsch = W_KEINER;  // Web/MQTT -> Steuerung (atomar tauschen)
  bool startet = false, stoppt = false;
  bool eigenerStart = false;  // dann gilt die eigene Laufzeit als harte Grenze
  uint32_t startMs = 0;
  uint16_t laufzeitMin = 30;
  Camp camp = CAMP_AUS;
  uint8_t campStufe = 1;      // 1..5, Werte in CAMP_WERT (main.cpp)
  uint8_t campWert = 0;       // gerade gesetzter Stellgliedwert, 0 = keiner
  uint32_t campGesetztMs = 0;
  uint16_t campErneuert = 0, campNeu = 0;
  bool sitzung = false;       // Diagnosesitzung an der Climatronic offen

  // Diagnose
  uint32_t txOk = 0, txFehler = 0;
  uint8_t abtast = 1;         // 0 normal, 1 dreifach (Standard, siehe main.cpp), 2 Raster 1 us
  bool txModus = false;       // false = nur mithören
  char antwort[24] = "";      // letzte Antwort der Climatronic (nur Anzeige)
  const char *meldung = nullptr;
  uint16_t meldungNr = 0;
  uint32_t meldungMs = 0;

  // Netz (netz.cpp)
  bool ap = false, mqtt = false;  // z.wlan = im WLAN (zu Hause oder Handy-Hotspot)
  int8_t rssi = 0;

  // Einstellungen
  float wlanAusUnter = 12.2f, heizSperreUnter = 11.8f;
  bool ortAn = false;        // Standort an Home Assistant schicken, erst nach Einschalten im Setup
  uint8_t tankGroesse = 70;  // Liter: 70 = Serie, 80 = großer Tank (Extra)
  struct {  // Zeitsteuerung, liegt als ein Block im NVS
    bool an = false, tempAn = true;
    uint8_t tage = 0x1F;          // Bit 0 = Mo … Bit 6 = So
    uint16_t min = 6 * 60 + 30;   // Startzeit, Minuten ab Mitternacht
    float temp = 6.0f;            // mit Temperaturcheck nur starten, wenn es draußen kälter ist
  } zeit;
};

#define ZEITZONE "CET-1CEST,M3.5.0,M10.5.0/3"

extern Zustand z;
extern const uint8_t CAMP_WERT[6];
#define WARNUNGEN 7
extern const char *const WARNUNG[WARNUNGEN];

void canFrame(uint32_t id, const uint8_t *d, uint8_t n);
void befehl_modus(Modus m);
void befehl_camping(bool an);
uint32_t restSek();  // Restzeit eines eigenen Starts, 0 sonst
bool zuendungAn();   // echte Zündung laut 0x575
const char *heizText();  // "Heizt", "Nachlauf", ... wie im Ring
const char *campText();  // Zustand des Campingmodus

void netz_init();   // Einstellungen laden
void netz_start();  // WLAN, AP, Web, MQTT, OTA, Bus-Zugang übers WLAN und Status-LED als eigene Task

extern Print &aus;  // Ausgabe an USB und an den Bus-Zugang übers WLAN (netz.cpp)
int wlanLesen();    // nächstes Zeichen vom Bus-Zugang übers WLAN, -1 = keins
