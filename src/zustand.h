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

struct Zustand {
  // vom Bus (NAN = noch kein Wert)
  Modus modus = AUS;          // 3E5
  uint8_t heizBits = 0;       // 3E5 D2: 02 angefordert, 08 Pumpe, 01 Heizgerät aktiv
  bool brenner = false, pumpe = false, geblaese = false;
  float kuehlwasser = NAN, bordspannung = NAN, aussen = NAN, drehzahl = NAN, tempo = NAN, tank = NAN;
  float ruheSpannung = NAN;   // letzte Bordspannung ohne Heizung, für den Batterieschutz
  uint32_t km = 0;     // 0x629, 0 = noch nicht gesehen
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
  bool ap = false, mqtt = false;  // z.wlan = im Heim-WLAN
  int8_t rssi = 0;

  // Einstellungen
  float wlanAusUnter = 12.2f, heizSperreUnter = 11.8f;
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
