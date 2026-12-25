// Smart VW T6: Gateway für den Komfort-CAN im Bulli (XIAO ESP32-C6, ohne Display). Bedeutung der IDs: docs/Busprotokoll.md.
// - Hört den Komfort-CAN mit: Heizung 3E5, Climatronic 3E1, Dachuhr 5D3, Bordnetz 571/575, Uhrzeit 5A1, Außen 527, Tank 320.
//   Dazu Motor 35B/555, Licht 531, Kontrollleuchten 320/470, GPS 486.
// - Heizen/Aus: kurzer 5D3-Schub (02/00) wie die Dachuhr, bis die angesteckte Dachuhr übernimmt. Eigene Laufzeit als Grenze.
// - Zeitsteuerung: Wochentage + Startzeit, optional nur unter einer Außentemperatur (Bus dafür einmal kurz wecken).
// - Camping: Gebläse per Diagnose-Stellgliedtest 0165 der Climatronic (0x746/0x7B0) leise halten.
// - USB: jeder Frame als SLCAN-Zeile, SLCAN-Zeilen vom PC werden gesendet, s0/s1/s2 = Abtastung (mitschnitt/mitschnitt.py).
//   Eigene Sendungen kommen als "#ich <zeile> ok|FEHLER", Meldungen als "#st ...".
// Senden nur auf Knopfdruck, per Zeitsteuerung oder vom PC, nie NM-Frames. Ohne ACK nach 300 ms Abbruch, kein Dauerwiederholen.
#include <Arduino.h>
#include <sys/time.h>
#include <time.h>
#include "zustand.h"
#include "driver/twai.h"

// XIAO ESP32-C6: CAN an D4/D5. Nicht D6 (GPIO16): dort schreibt der Bootloader beim Start sein Log, das ginge auf den Bus.
#define CAN_TX 22  // D4 -> CTX am Transceiver
#define CAN_RX 23  // D5 -> CRX am Transceiver
#ifndef ANTENNE_EXTERN
#define ANTENNE_EXTERN 1
#endif

Zustand z;

// ======================= CAN =======================
// Campingstufen -> Stellgliedwert 0165 (Skala 20..7F wie Diagnose 2617).
// 39 ist der Wert des Standheizprogramms, dazwischen linear. Am Auto angehört (19.12.). Klingt eine Stufe falsch, hier nachstellen.
const uint8_t CAMP_WERT[6] = {0, 0x23, 0x29, 0x2E, 0x34, 0x39};
// Warnungen fürs Web und HA. "ungeprüft": Bit laut vw_pq.dbc, am Auto hat die Leuchte noch nie gebrannt.
const char *const WARNUNG[WARNUNGEN] = {"Licht an ohne Zündung", "Lichtmaschine lädt nicht", "Öldruck (ungeprüft)",
                                        "Kühlmittel fehlt (ungeprüft)", "Motor zu heiß (ungeprüft)", "Tank fast leer (ungeprüft)",
                                        "Bordspannung zu niedrig (ungeprüft)"};
static const uint8_t ZUENDUNG[4] = {0x87, 0x20, 0x00, 0x80};  // 0x575 "Zündung an" (gibt den Stellgliedtest frei)

static bool txModus = false;
static uint32_t letzterFrame = 0, letzteTx = 0, t575 = 0, t3E1 = 0, t527 = 0, t3E5 = 0, t5D3 = 0, t571 = 0;
static uint8_t weckgrund = 0;       // 438 D3, warum die Dachuhr zuletzt geweckt hat: 04 Taste, 01 vom Bus geweckt, 20 ihre Laufzeit ist um
static uint8_t antw[8], antwN = 0;  // letzte Antwort von 0x7B0 (bei mehrteiligen nur der Anfang)
static bool antwNeu = false, antwFF = false;
static char cmd[40];                // Befehlszeile vom PC
static uint8_t cmdLen = 0;
static bool cmdFertig = false;

static void meldung(const char *s) {  // nur feste Texte übergeben, Web und MQTT zeigen den Zeiger an
  z.meldung = s;
  z.meldungMs = millis();
  z.meldungNr++;
  aus.printf("#st %s\r", s);
}

// Tage seit 1970 für ein Datum (Howard Hinnant, days_from_civil)
static int32_t tageSeit1970(int j, int m, int t) {
  j -= m <= 2;
  int era = j / 400, yoe = j - era * 400;
  int doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + t - 1;
  return era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;
}

// Dekodierung laut docs/Busprotokoll.md
void canFrame(uint32_t id, const uint8_t *d, uint8_t n) {
  z.canFrames++;
  letzterFrame = millis();
  if (id == 0x3E5 && n >= 6) {  // Status der Heizung
    Modus m = d[1] & 0x02 ? HEIZEN : (n >= 8 && d[7] == 0x01 && d[1] & 0x01) ? LUEFTEN : AUS;
    if (m != AUS && z.modus == AUS) z.anSeitMs = millis();
    z.modus = m;
    z.heizBits = d[1];
    z.pumpe = d[1] & 0x08;
    z.brenner = d[4] != 0;             // D5 Leistung, 00 bei 0B = Regelpause
    z.kuehlwasser = d[5] * 0.75f - 48;  // D6 Kühlwasser
    t3E5 = millis();
  } else if (id == 0x3E1 && n >= 5) {
    z.geblaeseIst = d[4];              // D5 Gebläse-Sollwert, Stufe 1 = 0D
    z.geblaese = d[4] != 0;
    t3E1 = millis();
  } else if (id == 0x438 && n >= 3) {
    weckgrund = d[2];
  } else if (id == 0x5D3 && n >= 1) {
    z.dachuhr = d[0];
    t5D3 = millis();
  } else if (id == 0x575 && n >= 1) {
    z.klemme = d[0];
    z.klemmeGesehen = true;
    t575 = millis();
  } else if (id == 0x571 && n >= 1) {
    z.bordspannung = (d[0] / 2.0f + 50) / 10;
    t571 = millis();
    if (t3E5 && z.modus == AUS && !z.pumpe && z.camp == CAMP_AUS) z.ruheSpannung = z.bordspannung;
  } else if (id == 0x527 && n >= 6) {
    z.aussen = d[5] * 0.5f - 50;       // D6 wie im Kombi, kommt auch bei Zündung aus
    t527 = millis();
  } else if (id == 0x320 && n >= 3) {
    if (d[2] & 0x7F) z.tank = d[2] & 0x7F;  // Liter, nur bei Zündung an (sonst 00): letzten Wert behalten
    z.kombi = d[0] | (d[2] & 0x80) >> 1;    // D1 Kontrollleuchten. Bit 2 "Öldruck" ist keine Warnung (nach Kaltstart 2 min an)
  } else if (id == 0x35B && n >= 4) {
    z.drehzahl = (d[1] | d[2] << 8) / 4.0f;
    z.motorWasser = d[3] > 1 ? d[3] * 0.75f - 48 : NAN;
  } else if (id == 0x555 && n >= 8) {
    z.oel = d[7] > 1 ? d[7] - 60 : NAN;     // 00/01 = kein Wert
  } else if (id == 0x531 && n >= 4) {
    if (d[3] == (d[0] ^ d[1] ^ d[2])) z.licht = d[0];
  } else if (id == 0x486 && n >= 8) {
    uint64_t v = 0;
    for (int i = 0; i < 8; i++) v |= (uint64_t)d[i] << (8 * i);
    int32_t b = v & 0x7FFFFFF, l = v >> 27 & 0xFFFFFFF;
    if (d[7] & 0x80 && b <= 90000000 && l <= 180000000) {  // Bit 63 = GPS hat Empfang
      z.breite = v >> 55 & 1 ? -b : b;                     // Bit 55/56 Süd/West: vermutet, hier immer 0
      z.laenge = v >> 56 & 1 ? -l : l;
    }
  } else if (id == 0x629 && n >= 7) {
    uint32_t km = d[4] | d[5] << 8 | (d[6] & 0x0F) << 16;  // D5–D7, untere 20 Bit (wie 65D = PQ Kombi_3)
    if (km && km != 0xFFFFF) z.km = km;
    uint16_t r = (d[2] | d[3] << 8) & 0x3FFF;  // D3/D4 Reichweite, kurz nach Zündung an noch ungültig
    if (r < 0x3FFE) z.verbrauch.reichweite = r;
  } else if (id == 0x62B && n >= 6) {
    z.verbrauch.fahrt(d);
  } else if (id == 0x62D && n >= 4) {
    z.verbrauch.langzeit = (d[0] | d[1] << 8) & 0xFFF;
    z.verbrauch.langzeitKm = (d[2] | d[3] << 8) & 0x3FFF;
  } else if (id == 0x470 && n >= 2) {
    z.bsg = d[0], z.bsg2 = d[1];
    z.tueren = d[1];  // PQ BSG_Kombi D2: offene Türen, am 19.12. einzeln zugeordnet (auch "nicht ganz eingerastet" zählt als offen)
  } else if ((id == 0x381 || id == 0x3B5) && n >= 3) {
    z.fenster[id == 0x3B5] = d[2];  // Fensterposition Fahrer/Beifahrer, 00 zu … C1 offen (19.12.)
  } else if (id == 0x591 && n >= 2) {
    z.verriegelt = (d[1] & 0x03) != 0;  // D2: 00 auf, 01 innen zu (Innentaster), 02 mit dem Schlüssel zu (19.12.)
  } else if (id == 0x5A1 && n >= 5) {  // Datum und Uhrzeit, Stunde 12-h in UTC mit PM-Bit
    uint64_t v = 0;
    for (int i = 0; i < 5; i++) v |= (uint64_t)d[i] << (8 * i);
    int h = (v >> 8 & 15) % 12 + (v >> 7 & 1) * 12, mi = v >> 12 & 63, s = v >> 18 & 63;
    int j = 2000 + (v >> 24 & 127), mo = v >> 31 & 15, t = v >> 35 & 31;
    if (mo >= 1 && mo <= 12 && t >= 1 && mi < 60 && s < 60) {
      time_t utc = (time_t)tageSeit1970(j, mo, t) * 86400 + h * 3600 + mi * 60 + s;
      if (llabs((long long)(utc - time(nullptr))) > 2) {
        timeval tv = {utc, 0};
        settimeofday(&tv, nullptr);
      }
    }
  }
}

// UDS-Nutzdaten -> ISO-TP-Frames für 0x746 (Füllbyte 55). Gibt 1 oder 2 Frames zurück (bis 13 Byte).
static int isotp(const uint8_t *p, uint8_t n, uint8_t f[2][8]) {
  memset(f, 0x55, 16);
  if (n <= 7) {
    f[0][0] = n;
    memcpy(f[0] + 1, p, n);
    return 1;
  }
  f[0][0] = 0x10;
  f[0][1] = n;
  memcpy(f[0] + 2, p, 6);
  f[1][0] = 0x21;
  memcpy(f[1] + 1, p + 6, n - 6);
  return 2;
}

static void ausgeben(const char *vor, uint32_t id, bool ext, const uint8_t *d, uint8_t n, const char *nach) {
  char b[48];
  int k = snprintf(b, sizeof b, ext ? "%sT%08lX%u" : "%st%03lX%u", vor, (unsigned long)id, n);
  for (int i = 0; i < n; i++) k += snprintf(b + k, sizeof b - k, "%02X", d[i]);
  snprintf(b + k, sizeof b - k, "%s\r", nach);
  aus.print(b);
}

static void empfangen(const twai_message_t &m) {
  if (m.rtr) return;
  ausgeben("", m.identifier, m.extd, m.data, m.data_length_code, "");
  if (m.extd) return;
  canFrame(m.identifier, m.data, m.data_length_code);
  if (m.identifier == 0x7B0 && m.data_length_code >= 2) {
    uint8_t pci = m.data[0] >> 4, l = m.data[0] & 0x0F;
    if (pci == 0) {
      antwN = l > 7 ? 7 : l;
      memcpy(antw, m.data + 1, antwN);
      antwFF = false;
      antwNeu = true;
    } else if (pci == 1) {
      antwN = 6;
      memcpy(antw, m.data + 2, 6);
      antwFF = true;
      antwNeu = true;
    }
  }
}

static void befehleLesen() {
  int c;  // bewusst einfach: USB und WLAN teilen sich eine Befehlszeile, gleichzeitig von beiden tippen mischt sie
  while (!cmdFertig && ((c = Serial.read()) >= 0 || (c = wlanLesen()) >= 0)) {
    if (c == '\r' || c == '\n') {
      cmd[cmdLen] = 0;
      if (cmdLen) cmdFertig = true;
    } else if (cmdLen < sizeof cmd - 1) {
      cmd[cmdLen++] = c;
    }
  }
}

// Empfangen und ausgeben, ms lang
static void pumpen(uint32_t ms) {
  uint32_t t0 = millis();
  do {
    twai_message_t m;
    esp_err_t r = twai_receive(&m, pdMS_TO_TICKS(1));
    if (r == ESP_OK) empfangen(m);
    else if (r != ESP_ERR_TIMEOUT) vTaskDelay(1);  // Treiber nicht da
    befehleLesen();
  } while (millis() - t0 < ms);
}

static bool canStart(twai_mode_t mode) {
  twai_general_config_t g = TWAI_GENERAL_CONFIG_DEFAULT((gpio_num_t)CAN_TX, (gpio_num_t)CAN_RX, mode);
  g.rx_queue_len = 128;
  g.alerts_enabled = TWAI_ALERT_TX_SUCCESS | TWAI_ALERT_TX_FAILED | TWAI_ALERT_BUS_OFF;
  twai_timing_config_t t = TWAI_TIMING_CONFIG_100KBITS();
  // Abtastung: Standard 1 = Raster 1 us, dreimal abtasten (6/7/8 us, Mehrheit):
  // nur damit sendet der Billig-Transceiver zuverlässig (am Auto 18.12.: normal 1/30, dreifach 29/30).
  // Der TWAI des C6 läuft am 40-MHz-Quarz: 1 MHz Raster -> der Treiber nimmt brp 40.
  // 1 + 7 + 2 = 10 Quanten = 100 kbit/s, Abtastpunkt 80 %.
  if (z.abtast) {
    t.quanta_resolution_hz = 1000000;
    t.tseg_1 = 7;
    t.tseg_2 = 2;
    t.sjw = 2;
    t.triple_sampling = z.abtast == 1;
  }
  twai_filter_config_t f = TWAI_FILTER_CONFIG_ACCEPT_ALL();
  txModus = z.txModus = mode == TWAI_MODE_NORMAL;
  bool ok = twai_driver_install(&g, &t, &f) == ESP_OK && twai_start() == ESP_OK;
  gpio_pullup_en((gpio_num_t)CAN_RX);  // ohne Transceiver nicht offen in der Luft
  return ok;
}

// Umschalten bricht eine laufende Sendung ab. Vorher alles Empfangene ausgeben.
static void canNeu(twai_mode_t mode) {
  twai_message_t m;
  while (twai_receive(&m, 0) == ESP_OK) empfangen(m);
  twai_stop();
  twai_driver_uninstall();
  canStart(mode);
}

// Einen Frame senden. Ohne ACK nach 300 ms abbrechen und zurück auf nur mithören (kein Dauerwiederholen).
static bool senden(uint32_t id, const uint8_t *d, uint8_t n, bool vomPc = false) {
  if (!txModus) canNeu(TWAI_MODE_NORMAL);
  twai_message_t m = {};
  m.identifier = id;
  m.data_length_code = n;
  memcpy(m.data, d, n);
  uint32_t a = 0;
  twai_read_alerts(&a, 0);  // alte Alerts verwerfen
  bool ok = twai_transmit(&m, pdMS_TO_TICKS(20)) == ESP_OK;
  for (uint32_t t0 = millis(); ok;) {
    twai_message_t r;
    if (twai_receive(&r, pdMS_TO_TICKS(1)) == ESP_OK) empfangen(r);
    a = 0;
    twai_read_alerts(&a, 0);
    if (a & TWAI_ALERT_TX_SUCCESS) break;
    if (a & (TWAI_ALERT_TX_FAILED | TWAI_ALERT_BUS_OFF) || millis() - t0 > 300) ok = false;
  }
  letzteTx = millis();
  if (ok) z.txOk++;
  else {
    z.txFehler++;
    canNeu(TWAI_MODE_LISTEN_ONLY);
  }
  ausgeben(vomPc ? "#tx " : "#ich ", id, false, d, n, ok ? " ok" : " FEHLER");
  return ok;
}

// UDS-Anfrage an die Climatronic (0x746, Antwort 0x7B0):
// bis zu 3 Versuche (das erste Frame darf in den schlafenden Bus scheitern, 7F xx 21 = beschäftigt).
// zuendungVorFolgeframe: direkt vor dem Folgeframe noch einmal Zündung vorspielen.
// Rückgabe: Länge der Antwort in antw, 0 = keine.
static int uds(const uint8_t *p, uint8_t n, bool zuendungVorFolgeframe = false) {
  uint8_t f[2][8];
  int nf = isotp(p, n, f);
  bool da = false;
  for (int v = 0; v < 3; v++) {
    antwNeu = da = false;
    if (!senden(0x746, f[0], 8)) continue;
    if (nf == 2) {
      pumpen(50);  // die Flusskontrolle der Climatronic kommt in dieser Zeit
      if (zuendungVorFolgeframe) senden(0x575, ZUENDUNG, 4);
      senden(0x746, f[1], 8);
    }
    for (uint32_t t0 = millis(); millis() - t0 < 800;) {
      pumpen(5);
      if (!antwNeu) continue;
      antwNeu = false;
      if (antwFF) {  // mehrteilige Antwort: Flusskontrolle schicken, der Anfang reicht uns
        static const uint8_t fc[8] = {0x30, 0x00, 0x00, 0x55, 0x55, 0x55, 0x55, 0x55};
        senden(0x746, fc, 8);
      }
      da = true;
      if (!(antwN >= 3 && antw[0] == 0x7F && antw[2] == 0x78)) break;  // 78 = bitte warten
    }
    if (da && !(antwN >= 3 && antw[0] == 0x7F && antw[2] == 0x21)) break;
  }
  int k = 0;
  for (int i = 0; da && i < antwN && k < 20; i++) k += snprintf(z.antwort + k, sizeof z.antwort - k, "%02X ", antw[i]);
  if (!da) snprintf(z.antwort, sizeof z.antwort, "keine");
  return da ? antwN : 0;
}

// ======================= Steuerung =======================
static Dauer dAus, dSpannung, dAbweichung, dExtern, dZuendung;
static uint32_t campSeit = 0, naechsterTp = 0;
static uint8_t soll = 0;  // Gebläsewert der Climatronic (3E1 D5), der zur Vorgabe gehört
static const uint8_t TP[2] = {0x3E, 0x00};

// 5D3-Schub wie die Dachuhr (alle 0,5 s), bis Heizung und Dachuhr den neuen Zustand melden. Höchstens 20 Frames.
// Setzt die angesteckte Dachuhr voraus: sie übernimmt danach die Anforderung.
static bool schub(bool an) {
  const uint8_t d[2] = {(uint8_t)(an ? 0x02 : 0x00), 0x00};
  const uint32_t beginn = millis();
  int fehler = 0;
  for (int i = 0; i < 20; i++) {
    if (!senden(0x5D3, d, 2) && ++fehler >= 3) {
      meldung("Senden klappt nicht (kein ACK)");
      return false;
    }
    for (uint32_t t0 = millis(); millis() - t0 < 500;) {
      pumpen(5);
      // Nur Meldungen seit Beginn zählen: nach einem Neustart stehen sonst noch die Startwerte (aus) da.
      if ((int32_t)(t3E5 - beginn) < 0 || (int32_t)(t5D3 - beginn) < 0) continue;
      bool h = z.heizBits & 0x02, u = z.dachuhr & 0x02;
      if (an ? h && u : !h && !u) return true;
    }
  }
  return false;
}

static bool ausOffen = false;   // Aus nicht bestätigt, wird wiederholt
static uint8_t ausVersuche = 0;
static uint32_t ausMs = 0;
static uint32_t schubMs = 0;    // letzter gelungener Start, ab da zählt die Dachuhr ihre eigene Laufzeit

static bool starten() {
  ausOffen = false;
  z.startet = true;
  if (!t571 || millis() - t571 > 60000) {  // alte Spannung: Bus wecken wie beim Camping, dann kommt 571 frisch
    uds(TP, 2);
    pumpen(1500);
  }
  if (z.bordspannung < z.heizSperreUnter) {  // NAN (noch kein Wert) sperrt nicht
    z.startet = false;
    meldung("Bordspannung zu niedrig, Heizung gesperrt");
    return false;
  }
  uint16_t nr = z.meldungNr;
  bool ok = schub(true);
  z.startet = false;
  if (!ok) {
    if (z.meldungNr == nr) meldung("Heizung springt nicht an");
    return false;
  }
  z.eigenerStart = true;
  z.startMs = schubMs = millis();
  return true;
}

// Die Heizung ging ohne uns aus: War es die Laufzeit der Dachuhr (nicht Taste, Fernbedienung oder Störung)?
// Dann weckt sie den Bus mit Grund 20. War er gerade wach, fehlt der Grund: dann gelten ihre 30 min ab Werk
// (24.12.: Aus nach 29,5 min). Weniger als 10 min lassen sich an ihr nicht einstellen.
static bool dachuhrFertig(uint8_t grund, uint32_t min) {
  return grund == 0x20 ? min >= 9 : grund != 0x04 && (min == 29 || min == 30);
}

// Die Dachuhr kennt nur ihre eigene Laufzeit. Ist unsere länger, neu starten, bis unsere um ist.
static void weiterheizen() {
  uint32_t beginn = z.startMs;
  z.eigenerStart = false;
  if (!starten()) return;  // Bordspannung zu niedrig oder kein Start: Meldung kommt von dort
  z.startMs = beginn;
  meldung("Dachuhr war nach ihrer Laufzeit aus, Heizung läuft weiter");
}

// Unbestätigt: jede Minute noch einmal, höchstens 6 Versuche (siehe steuerung()).
static void stoppen(bool wieder = false) {
  if (!wieder) ausVersuche = 0;
  uint16_t nr = z.meldungNr;
  z.stoppt = true;
  bool ok = schub(false);
  z.stoppt = false;
  z.eigenerStart = false;
  ausOffen = !ok && ++ausVersuche < 6;
  ausMs = millis();
  if (!ok && (z.meldungNr == nr || !ausOffen)) meldung("Aus nicht bestätigt, bitte an der Dachuhr ausschalten");
}

// Gebläsevorgabe setzen. sitzung = false beim Erneuern: ein neues 10 03 gibt das Gebläse sofort frei.
static bool setzen(bool sitzung) {
  uint8_t wert = CAMP_WERT[z.campStufe];
  for (int v = 0; v < 3; v++) {
    if (sitzung) {
      static const uint8_t q[2] = {0x10, 0x03};
      if (uds(q, 2) < 2 || antw[0] != 0x50) {
        meldung("Keine Diagnosesitzung mit der Climatronic");
        return false;
      }
      z.sitzung = true;
    }
    // Mindestens 6x (0,3 s) Zündung vorspielen, dann direkt nach einem echten 575 (alle 200 ms) senden:
    // fällt der Befehl in die letzten ~50 ms davor, lehnt die Climatronic ab (7F 2F 22).
    // Länger als ~1,5 s vorspielen schaltet die Heizung ab, hier höchstens 13 Frames = 0,65 s.
    for (int i = 0; i < 12; i++) {
      uint32_t vorher = t575;
      senden(0x575, ZUENDUNG, 4);
      pumpen(50);
      if (i >= 5 && t575 != vorher) break;
    }
    senden(0x575, ZUENDUNG, 4);
    pumpen(50);
    const uint8_t q[8] = {0x2F, 0x01, 0x65, 0x03, 0x80, 0x00, 0x00, wert};
    if (uds(q, 8, true) && antw[0] == 0x6F) {
      z.campWert = wert;
      z.campGesetztMs = millis();
      return true;
    }
    pumpen(2000);
  }
  return false;
}

// Gebläse an die Climatronic zurückgeben, Sitzung schließen
static void zurueckgeben() {
  if (!z.sitzung) return;
  static const uint8_t frei[4] = {0x2F, 0x01, 0x65, 0x00}, normal[2] = {0x10, 0x01};
  uds(frei, 4);
  uds(normal, 2);
  z.sitzung = false;
  z.campWert = 0;
}

static void campEnde(bool heizungAus) {
  z.camp = CAMP_ENDET;
  zurueckgeben();
  if (heizungAus && z.heizBits & 0x02) stoppen();
  z.eigenerStart = false;
  z.camp = CAMP_AUS;
}

static void campingStart() {
  if (z.camp != CAMP_AUS) return;
  z.camp = CAMP_STARTET;
  z.campErneuert = z.campNeu = 0;
  uds(TP, 2);  // weckt den Bus, danach Klemme und Spannung frisch
  pumpen(1500);
  if (millis() - t575 > 2000) {
    meldung("Kein Klemmenstatus (575) vom Bus");
  } else if (z.klemme & 0x86) {
    meldung("Camping geht nur bei Zündung aus");
  } else if (z.bordspannung < z.heizSperreUnter) {
    meldung("Bordspannung zu niedrig, Heizung gesperrt");
  } else if (z.heizBits & 0x02 || starten()) {
    // Auch wenn die Dachuhr gestartet hat, gilt jetzt die eigene Laufzeit:
    // jedes Vorspielen setzt die Dachuhr auf 10 min, ohne eigene Grenze liefe die Heizung endlos.
    z.eigenerStart = true;
    z.startMs = millis();
    z.camp = CAMP_WARTET;
    campSeit = millis();
    dAus = dSpannung = dAbweichung = dZuendung = Dauer();
    return;
  }
  z.camp = CAMP_AUS;
}

static void neuSetzen() {
  if (++z.campNeu > 5) {
    meldung("Vorgabe geht immer wieder verloren, Camping beendet");
    campEnde(true);
  } else if (setzen(true)) {
    pumpen(1000);
    soll = z.geblaeseIst;
    dAbweichung = Dauer();
  }
}

static void campingSchritt() {
  bool aus = dAus.pruefen(!(z.heizBits & 0x02), 1500);
  // Echte Zündung (Motor an): Gebläse zurück an die Climatronic, sonst bleibt es beim Fahren fest
  // (Scheiben!). Die Heizung läuft unter der Dachuhr weiter. Am Auto 19.12.: ohne das hielt die Vorgabe.
  if (z.camp >= CAMP_WARTET && dZuendung.pruefen(millis() - t575 < 1000 && z.klemme & 0x86, 2000)) {
    meldung("Zündung an, Camping beendet");
    campEnde(false);
    return;
  }
  if (z.camp == CAMP_WARTET) {
    if (aus) {
      meldung("Heizung ist aus, Camping beendet");
      campEnde(false);
    } else if (z.heizBits & 0x01 && z.geblaeseIst && millis() - t3E1 < 1000) {
      pumpen(3000);  // das Programm erst anlaufen lassen
      if (setzen(true)) {
        pumpen(1000);
        soll = z.geblaeseIst;
        z.camp = CAMP_HAELT;
        naechsterTp = millis() + 2000;
        dAbweichung = Dauer();
      } else {
        meldung("Climatronic lehnt die Vorgabe ab, Camping beendet");
        campEnde(true);
      }
    } else if (millis() - campSeit > 600000) {
      meldung("Gebläse lief nicht an, Camping beendet");
      campEnde(true);
    }
    return;
  }
  if (z.camp != CAMP_HAELT) return;
  bool stufeNeu = CAMP_WERT[z.campStufe] != z.campWert;
  bool abweichung = dAbweichung.pruefen(!stufeNeu && abs((int)z.geblaeseIst - soll) > 3, 1500);
  if (aus) {
    meldung("Heizung ist aus, Camping beendet");
    campEnde(false);
  } else if (dSpannung.pruefen(z.bordspannung < z.heizSperreUnter, 10000)) {  // kurze Einbrüche (Glühen) zählen nicht
    meldung("Bordspannung zu niedrig, Camping beendet");
    campEnde(true);
  } else if (abweichung) {
    neuSetzen();
  } else if ((int32_t)(millis() - naechsterTp) >= 0) {
    naechsterTp = millis() + 2000;  // TesterPresent hält die Sitzung (fällt sonst nach 5 s zurück)
    if (uds(TP, 2) < 1 || antw[0] != 0x7E) neuSetzen();
    else if (stufeNeu || millis() - z.campGesetztMs > 110000) {  // die Climatronic lässt die Vorgabe nach 128 s fallen
      if (setzen(false)) {
        z.campErneuert++;
        pumpen(1000);
        soll = z.geblaeseIst;
        dAbweichung = Dauer();
      } else {
        neuSetzen();
      }
    }
  }
}

// SLCAN-Zeile "tIIILDD.." vom PC -> Frame (nur 11 Bit, wie am Komfort-CAN)
static bool slcanLesen(const char *s, twai_message_t &m) {
  size_t len = strlen(s);
  if (s[0] != 't' || len < 5) return false;
  char id[4] = {s[1], s[2], s[3], 0}, *e;
  m.identifier = strtoul(id, &e, 16);
  int dlc = s[4] - '0';
  if (*e || dlc < 0 || dlc > 8 || len != (size_t)(5 + 2 * dlc) || m.identifier > 0x7FF) return false;
  m.data_length_code = dlc;
  for (int i = 0; i < dlc; i++) {
    char b[3] = {s[5 + 2 * i], s[6 + 2 * i], 0};
    m.data[i] = strtoul(b, &e, 16);
    if (*e) return false;
  }
  return true;
}

static void befehlAusfuehren() {
  if (!cmdFertig) return;
  if (cmd[0] == 's' && cmd[1] >= '0' && cmd[1] <= '2' && !cmd[2]) {
    z.abtast = cmd[1] - '0';
    canNeu(txModus ? TWAI_MODE_NORMAL : TWAI_MODE_LISTEN_ONLY);
    aus.printf("#st Abtastung %d\r", z.abtast);
  } else {
    twai_message_t m = {};
    if (slcanLesen(cmd, m)) senden(m.identifier, m.data, m.data_length_code, true);
    else aus.printf("#tx %s ungueltig\r", cmd);
  }
  cmdLen = 0;
  cmdFertig = false;
}

// Zeitsteuerung: einmal am Tag zur Startzeit. Mit Temperaturcheck den schlafenden Bus kurz wecken,
// damit 527 kommt (auch bei Zündung aus). Kommt keine Temperatur, wird im Zweifel geheizt.
static void zeitsteuerung() {
  static int erledigt = -1;  // Tag und Minute, in der schon ausgelöst wurde
  time_t t = time(nullptr);
  struct tm lt;
  localtime_r(&t, &lt);
  int minute = lt.tm_hour * 60 + lt.tm_min, stempel = lt.tm_yday * 1440 + minute;
  if (!z.zeit.an || lt.tm_year < 120 || stempel == erledigt || !(z.zeit.tage >> (lt.tm_wday + 6) % 7 & 1) ||
      minute != z.zeit.min)
    return;
  erledigt = stempel;
  if (z.modus != AUS || z.camp != CAMP_AUS || zuendungAn()) return;  // läuft schon oder Fahrt
  bool frisch = t527 && millis() - t527 < 60000;
  if (z.zeit.tempAn && !frisch) {
    static const uint8_t WECKEN[2] = {0x00, 0x00};  // derselbe Frame wie beim Ausschalten, die Heizung ist ja aus
    t527 = 0;
    senden(0x5D3, WECKEN, 2);  // weckt den Bus, auch wenn das erste Frame kein ACK bekommt
    for (uint32_t t0 = millis(); !t527 && millis() - t0 < 10000;) pumpen(20);
    frisch = t527;
  }
  if (z.zeit.tempAn && frisch && z.aussen >= z.zeit.temp) return meldung("Zeitsteuerung: draußen zu warm, nicht gestartet");
  if (starten()) meldung(z.zeit.tempAn && !frisch ? "Zeitsteuerung: gestartet (Außentemperatur unbekannt)" : "Zeitsteuerung: Heizung gestartet");
}

// Batterieschutz: Kam 6 h lang keine Spannung, den schlafenden Bus kurz wecken (TesterPresent wie beim Camping-Start),
// dann kommt 571 von selbst. Höchstens ein Versuch in 6 h. Ist die Batterie schon unter der Schwelle, bleibt der Bus in Ruhe.
static void ruheMessung() {
  const uint32_t ALLE = 6 * 3600000UL;
  static uint32_t versuch = 0;
  if (millis() - t571 < ALLE || millis() - versuch < ALLE) return;
  if (z.modus != AUS || z.camp != CAMP_AUS || z.eigenerStart || z.ruheSpannung < z.wlanAusUnter) return;
  versuch = millis();
  uds(TP, 2);
}

// Warnungen setzen. Gilt eine Prüfung gerade nicht (Zündung aus, Bus schläft), bleibt der letzte Stand:
// was unterwegs geleuchtet hat, steht dann zu Hause noch in HA.
static void warnungenPruefen() {
  static Dauer d[WARNUNGEN];
  bool zuend = zuendungAn(), motor = zuend && z.drehzahl > 500;
  auto w = [](int i, bool gilt, bool an, uint32_t ms) {
    if (d[i].pruefen(gilt && an, ms)) bitSet(z.warnungen, i);
    else if (gilt && !an) bitClear(z.warnungen, i);
  };
  w(0, z.busWach && z.licht >= 0, !zuend && z.licht & 0x03, 120000);  // Leaving Home leuchtet nur 15 s
  w(1, motor, z.bsg & 0x80, 10000);  // vor dem Motorstart ist die Leuchte normal
  w(2, motor, z.kombi & 0x08, 5000);
  w(3, zuend, z.kombi & 0x10, 5000);
  w(4, zuend, z.kombi & 0x20, 5000);
  w(5, zuend, z.kombi & 0x40, 5000);
  w(6, zuend, z.bsg2 & 0x80, 5000);
}

#ifdef DEMO
// Nur für Screenshots ohne Auto: echte Beispiel-Frames intern einspeisen. Auf den Bus geht dabei nichts.
static void demo() {
  static uint32_t t;
  if (t && millis() - t < 200) return;
  if (!t) {
    const uint8_t uhr[8] = {0x89, 0xA4, 0x78, 0x1A, 0x56, 0x80, 0x1A, 0x00};  // 10.12.2026, 17:10:30 MEZ
    canFrame(0x5A1, uhr, 8);
  }
  t = millis();
  static const struct { uint16_t id; uint8_t n, d[8]; } F[] = {
      {0x3E5, 8, {0x00, 0x0B, 0x0E, 0x40, 0xFA, 0x7C, 0x02, 0x00}},  // heizt, Kühlwasser 45 °C
      {0x3E1, 8, {0xE2, 0x00, 0xFF, 0x00, 0x0D, 0x00, 0x00, 0xF8}},  // Gebläse Stufe 1
      {0x571, 6, {0x98, 0x1F, 0x00, 0x08, 0x04, 0x00}},              // 12,6 V
      {0x527, 8, {0, 0, 0, 0, 0, 0x6B, 0x67, 0}},                    // außen 3,5 °C
      {0x320, 3, {0x00, 0x00, 0x34}},                                // 52 l
      {0x629, 8, {0x00, 0x80, 0x9A, 0x41, 0x11, 0xC8, 0x41, 0xFF}},  // 116.753 km, Reichweite 410 km
      {0x62B, 8, {0x66, 0x10, 0x09, 0x40, 0x0C, 0x00, 0x30, 0x40}},  // Fahrt: 10,2 l/100 km, 9 km
      {0x62D, 8, {0x5E, 0x10, 0x68, 0x41, 0x67, 0x02, 0x23, 0x40}},  // Langzeit: 9,4 l/100 km, 360 km
      {0x575, 4, {0x87, 0x20, 0x00, 0x80}},                          // Zündung an
      {0x35B, 8, {0x00, 0xF5, 0x0C, 0xB4, 0x00, 0x34, 0x0E, 0x00}},  // 829 1/min, Motor 87 °C
      {0x555, 8, {0xE0, 0x00, 0x7C, 0x80, 0x32, 0x10, 0x04, 0x98}},  // Öl 92 °C
      {0x531, 4, {0x03, 0x20, 0x00, 0x23}},                          // Abblendlicht
      {0x591, 2, {0x00, 0x00}},                                      // aufgeschlossen
      {0x470, 2, {0x40, 0x08}},                                      // Schiebetür rechts offen
      {0x381, 3, {0x00, 0x00, 0x30}},                                // Fahrerfenster etwas offen
      {0x3B5, 3, {0x00, 0x00, 0x00}},                                // Beifahrerfenster zu
  };
  for (auto &f : F) canFrame(f.id, f.d, f.n);
  z.eigenerStart = true;  // Ring mit Restzeit, bleibt bei 18 von 30 min stehen
  z.startMs = millis() - 12 * 60000UL;
}
#endif

static void steuerung(void *) {
  aus.print(canStart(TWAI_MODE_LISTEN_ONLY) ? "#st CAN an (100 kbit/s, TX D4, RX D5, Abtastung 1)\r" : "#st CAN Start FEHLER\r");
  for (;;) {
    pumpen(20);
#ifdef DEMO
    demo();
#endif
    befehlAusfuehren();
    if (txModus && millis() - letzteTx > 3000) canNeu(TWAI_MODE_LISTEN_ONLY);
    z.busWach = letzterFrame && millis() - letzterFrame < 500;
    switch (__atomic_exchange_n(&z.wunsch, (uint8_t)W_KEINER, __ATOMIC_SEQ_CST)) {
      case W_HEIZEN:
        ausOffen = false;
        if (z.modus != HEIZEN) starten();
        break;
      case W_CAMPING:
        ausOffen = false;
        campingStart();
        break;
      case W_AUS:
        z.eigenerStart = false;  // auch in den 3 s, in denen die Dachuhr schon aus ist und wir gleich neu starten würden
        if (z.camp != CAMP_AUS) campEnde(true);
        else if (z.modus != AUS || !t3E5 || ausOffen) stoppen();  // !t3E5: nach einem Neustart ist der Zustand unbekannt
        break;
    }
    zeitsteuerung();
    ruheMessung();
    warnungenPruefen();
    if (z.eigenerStart && millis() - z.startMs >= z.laufzeitMin * 60000UL) {
      meldung("Laufzeit abgelaufen");
      if (z.camp != CAMP_AUS) campEnde(true);
      else stoppen();
    }
    if (ausOffen && (int32_t)(t3E5 - ausMs) > 0 && !(z.heizBits & 0x02)) ausOffen = false;  // inzwischen aus
    if (ausOffen && millis() - ausMs > 60000) stoppen(true);
    // ohne uns ausgegangen: nach der Laufzeit der Dachuhr weiterheizen, sonst (Taste, Fernbedienung) gilt unsere nicht mehr
    if (dExtern.pruefen(z.eigenerStart && z.camp == CAMP_AUS && !(z.heizBits & 0x02), 3000)) {
      if (dachuhrFertig(weckgrund, (millis() - schubMs) / 60000) && restSek() >= 180 && !zuendungAn()) weiterheizen();
      else z.eigenerStart = false;
    }
    campingSchritt();
  }
}

// ======================= Befehle aus Web und MQTT =======================
// Lüften gibt es nicht: 5D3 04 flattert, solange die Dachuhr steckt (10.12.2026).
static void wuensche(Wunsch w) { __atomic_store_n(&z.wunsch, (uint8_t)w, __ATOMIC_SEQ_CST); }
void befehl_modus(Modus m) { wuensche(m == HEIZEN ? W_HEIZEN : W_AUS); }
void befehl_camping(bool an) { wuensche(an ? W_CAMPING : W_AUS); }

bool zuendungAn() { return millis() - t575 < 2000 && z.klemme & 0x86; }  // nur der echte 575, eigene Frames kommen nicht zurück

const char *heizText() {
  return z.startet ? "Startet …"
         : z.stoppt ? "Stoppt …"
         : z.camp != CAMP_AUS ? "Camping"
         : z.modus == HEIZEN ? (z.heizBits & 0x01 ? (z.brenner ? "Heizt" : "Regelpause") : "Startet")
         : z.modus == LUEFTEN ? "Lüftet"
         : z.pumpe ? "Nachlauf" : "Bereit";
}

const char *campText() {
  static const char *T[] = {"Aus", "Heizung startet …", "Warte auf das Gebläse …", "Gebläse gehalten", "Gebläse zurückgeben …"};
  return T[z.camp];
}

uint32_t restSek() {
  if (!z.eigenerStart) return 0;
  uint32_t l = z.laufzeitMin * 60, v = (millis() - z.startMs) / 1000;
  return v < l ? l - v : 0;
}

#ifdef SELBSTTEST
// Echte Frames aus den Logs und Beispiele aus docs/Busprotokoll.md. Ausgabe: "SELBSTTEST ok" oder die Abweichungen.
static void selbsttest() {
  bool ok = true;
  auto fehler = [&](const char *s) { Serial.printf("SELBSTTEST FEHLER %s\r\n", s); ok = false; };
  struct Fall { uint8_t d[8]; Modus modus; bool pumpe, brenner; float kw; } faelle[] = {
    {{0x00, 0x0B, 0x0E, 0x40, 0xFA, 0x7C, 0x02, 0x00}, HEIZEN, true, true, 45},
    {{0x00, 0x01, 0x00, 0x40, 0x00, 0x80, 0x00, 0x01}, LUEFTEN, false, false, 48},
    {{0x00, 0x08, 0x06, 0x40, 0x00, 0x7E, 0x02, 0x00}, AUS, true, false, 46.5f},
    {{0x00, 0x00, 0x00, 0x40, 0x00, 0x7D, 0x00, 0x00}, AUS, false, false, 45.75f},
  };
  for (auto &f : faelle) {
    canFrame(0x3E5, f.d, 8);
    if (z.modus != f.modus || z.pumpe != f.pumpe || z.brenner != f.brenner || fabsf(z.kuehlwasser - f.kw) > 0.01f ||
        z.heizBits != f.d[1])
      fehler("3E5");
  }
  const uint8_t u[6] = {0x8C, 0x1F, 0x00, 0x08, 0x04, 0x00}, g[8] = {0xE2, 0, 0xFF, 0, 0x0D, 0, 0, 0xF8};
  canFrame(0x571, u, 6);
  if (fabsf(z.bordspannung - 12.0f) > 0.01f) fehler("571");
  const uint8_t u2[6] = {0x78, 0x1F, 0x00, 0x08, 0x04, 0x00};  // 11,0 V beim Heizen: zählt nicht als Ruhespannung
  canFrame(0x3E5, faelle[0].d, 8);
  canFrame(0x571, u2, 6);
  if (fabsf(z.ruheSpannung - 12.0f) > 0.01f || fabsf(z.bordspannung - 11.0f) > 0.01f) fehler("Ruhespannung");
  canFrame(0x3E1, g, 8);
  if (z.geblaeseIst != 0x0D || !z.geblaese) fehler("3E1");
  const uint8_t k1[4] = {0x87, 0x20, 0x00, 0x80}, k2[4] = {0x01, 0x20, 0x00, 0x00};
  canFrame(0x575, k1, 4);
  bool an = z.klemme & 0x86;
  canFrame(0x575, k2, 4);
  if (!an || z.klemme & 0x86) fehler("575 Zündung");
  const uint8_t a[8] = {0, 0, 0, 0, 0, 0x66, 0x67, 0};  // 12.12.: 66 = 1,0 °C wie im Kombi
  canFrame(0x527, a, 8);
  if (fabsf(z.aussen - 1.0f) > 0.01f) fehler("527");
  const uint8_t km[8] = {0x00, 0x80, 0x9A, 0x41, 0x11, 0xC8, 0x41, 0xFF};  // 19.12.: 116.753 km
  canFrame(0x629, km, 8);
  if (z.km != 116753 || z.verbrauch.reichweite != 410) fehler("629");
  const uint8_t lz[8] = {0x60, 0x10, 0x6A, 0x41, 0xA7, 0x02, 0x20, 0x40};  // 19.12.: 9,6 l/100 km wie im Kombi, 362 km
  canFrame(0x62D, lz, 8);
  if (z.verbrauch.langzeit != 96 || z.verbrauch.langzeitKm != 362) fehler("62D");
  const uint8_t f1[8] = {0x5B, 0x10, 0x1E, 0x40, 0x41, 0x00, 0x1C, 0x40}, f0[8] = {0xFE, 0x1F, 0x00, 0x40, 0x00, 0x00, 0xFE, 0x7F},
                f2[8] = {0x66, 0x10, 0x09, 0x40, 0x0C, 0x00, 0x30, 0x40};  // 30 km mit 9,1, neue Fahrt, 9 km mit 10,2
  canFrame(0x62B, f1, 8);
  canFrame(0x62B, f0, 8);
  canFrame(0x62B, f2, 8);
  if (z.verbrauch.km != 39 || z.verbrauch.ml != 3648 || fabsf(z.verbrauch.seitReset() - 9.35f) > 0.01f) fehler("62B");
  const uint8_t mo[8] = {0x00, 0xF5, 0x0C, 0x8A, 0x00, 0x34, 0x0E, 0x00}, oe[8] = {0xE0, 0x00, 0x7C, 0x80, 0x32, 0x10, 0x04, 0x7A},
                oe0[8] = {0xF0, 0x00, 0x7C, 0x80, 0x31, 0x50, 0x00, 0x01}, li[4] = {0xC1, 0x20, 0x20, 0xC1};  // 19.12.
  canFrame(0x35B, mo, 8);
  canFrame(0x555, oe, 8);
  canFrame(0x531, li, 4);
  if (fabsf(z.motorWasser - 55.5f) > 0.01f || fabsf(z.drehzahl - 829.25f) > 0.01f || z.oel != 62 || z.licht != 0xC1) fehler("35B/555/531");
  canFrame(0x555, oe0, 8);
  if (!isnan(z.oel)) fehler("555 ohne Wert");
  uint8_t gp[8];  // erfunden: 52,5 Nord, 13,4 Ost, mit und ohne Empfang
  uint64_t gv = 52500000ULL | 13400000ULL << 27 | 1ULL << 63;
  for (int i = 0; i < 8; i++) gp[i] = gv >> (8 * i);
  canFrame(0x486, gp, 8);
  const uint8_t gf[8] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x3F};
  canFrame(0x486, gf, 8);
  if (z.breite != 52500000 || z.laenge != 13400000) fehler("486");
  const uint8_t zv[8] = {0x00, 0x01, 0x08, 0, 0, 0, 0, 0}, tu[8] = {0x40, 0x60, 0, 0x5C, 0, 0, 0, 0x16};  // 19.12.: zu, Heckklappe auf
  canFrame(0x591, zv, 8);
  canFrame(0x470, tu, 8);
  if (z.verriegelt != 1 || z.tueren != 0x60) fehler("591/470");
  const uint8_t fe[6] = {0x00, 0x00, 0x61, 0x80, 0, 0};  // 19.12.: Beifahrerfenster halb offen
  canFrame(0x3B5, fe, 6);
  if (z.fenster[1] != 0x61) fehler("3B5 Fenster");
  // 5A1: Beispiel aus docs/Busprotokoll.md = 10.12.2026, 17:10:30 MEZ
  const uint8_t u5[8] = {0x89, 0xA4, 0x78, 0x1A, 0x56, 0x80, 0x1A, 0x00};
  canFrame(0x5A1, u5, 8);
  time_t t = time(nullptr);
  struct tm lt;
  localtime_r(&t, &lt);
  if (lt.tm_year != 126 || lt.tm_mon != 11 || lt.tm_mday != 10 || lt.tm_hour != 17 || lt.tm_min != 10 || lt.tm_sec > 31)
    fehler("5A1");
  // ISO-TP: ein- und zweiteilige Anfragen
  uint8_t f[2][8];
  const uint8_t q[8] = {0x2F, 0x01, 0x65, 0x03, 0x80, 0x00, 0x00, 0x23};
  const uint8_t e0[8] = {0x10, 0x08, 0x2F, 0x01, 0x65, 0x03, 0x80, 0x00}, e1[8] = {0x21, 0x00, 0x23, 0x55, 0x55, 0x55, 0x55, 0x55};
  if (isotp(q, 8, f) != 2 || memcmp(f[0], e0, 8) || memcmp(f[1], e1, 8)) fehler("ISO-TP 2F");
  const uint8_t e2[8] = {0x02, 0x3E, 0x00, 0x55, 0x55, 0x55, 0x55, 0x55};
  if (isotp(TP, 2, f) != 1 || memcmp(f[0], e2, 8)) fehler("ISO-TP 3E");
  twai_message_t m = {};
  if (!slcanLesen("t5D320200", m) || m.identifier != 0x5D3 || m.data_length_code != 2 || m.data[0] != 2) fehler("SLCAN");
  if (slcanLesen("t5D3202", m) || slcanLesen("T12345678100", m)) fehler("SLCAN ungueltig");
  const uint8_t nm[8] = {0x18, 0x02, 0x20, 0x04, 0x01, 0x04, 0x00, 0x00};  // 11.12.: Laufzeit der Dachuhr um
  canFrame(0x438, nm, 8);
  if (weckgrund != 0x20) fehler("438");
  weckgrund = 0;
  if (!dachuhrFertig(0x20, 11) || !dachuhrFertig(0x01, 29) || dachuhrFertig(0x20, 2) || dachuhrFertig(0x04, 29) || dachuhrFertig(0x01, 20))
    fehler("Laufzeit der Dachuhr");
  Dauer dd;
  if (dd.pruefen(true, 50) || (delay(60), !dd.pruefen(true, 50)) || dd.pruefen(false, 50)) fehler("Dauer");
  Serial.println(ok ? "SELBSTTEST ok" : "SELBSTTEST mit Fehlern");
  z = Zustand();  // Testwerte wieder weg
  timeval null = {0, 0};
  settimeofday(&null, nullptr);
}
#endif

void setup() {
  Serial.setRxBufferSize(4096);
  Serial.setTxBufferSize(4096);
  Serial.begin(460800);  // USB-CDC, die Baudrate zählt nicht. mitschnitt.py öffnet mit 460800
  setenv("TZ", ZEITZONE, 1);  // 5A1 kommt in UTC
  tzset();
  // Antenne (Seeed-Wiki): GPIO3 LOW schaltet den HF-Umschalter ein, GPIO14 HIGH = u.FL-Buchse, LOW = Keramikantenne.
  // Am Tisch ohne Außenantenne: mit -D ANTENNE_EXTERN=0 bauen.
  pinMode(WIFI_ENABLE, OUTPUT);
  digitalWrite(WIFI_ENABLE, LOW);
  pinMode(WIFI_ANT_CONFIG, OUTPUT);
  digitalWrite(WIFI_ANT_CONFIG, ANTENNE_EXTERN);

#ifdef SELBSTTEST
  for (uint32_t t0 = millis(); !Serial && millis() - t0 < 30000;) delay(10);  // USB kommt nach dem Neustart erst wieder
  delay(500);
  selbsttest();
#endif
  netz_init();  // gespeicherte Einstellungen (Laufzeit, Stufe, Schwellen ...) laden
  // Der C6 hat einen Kern: Steuerung und Netz teilen ihn. Die Steuerung wartet in twai_receive, das Netz in vTaskDelay.
  xTaskCreatePinnedToCore(steuerung, "steuerung", 8192, nullptr, 1, nullptr, 0);
  netz_start();
}

void loop() { vTaskDelete(nullptr); }  // alles läuft in den Tasks steuerung und netz
