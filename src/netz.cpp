// Netz: Heim-WLAN oder Handy-Hotspot, sonst eigener AP "Smart-VW-T6" (mit Captive Portal), Webinterface, MQTT mit
// Home-Assistant-Discovery, unterwegs auf Wunsch durch einen WireGuard-Tunnel oder als Webhook, OTA-Update, Bus-Zugang übers WLAN (SLCAN über TCP wie per USB) und Status-LED. Läuft als eigene Task.
// Web und MQTT schicken nur Wünsche (befehl_*), am Bus sendet allein die Steuerung. Einstellungen liegen im NVS ("t6").
#include <ArduinoOTA.h>
#include <DNSServer.h>
#include <HTTPClient.h>
#include <NetworkClientSecure.h>
#include <Preferences.h>
#include <PubSubClient.h>
#include <WebServer.h>
#include <WiFi.h>
#include <esp_wireguard.h>
#include <freertos/ringbuf.h>
#include <lwip/sockets.h>
#include <lwip/tcpip.h>
#include <time.h>
#include <vector>
#include "zustand.h"

extern const char webSeite[] asm("_binary_web_index_html_start");  // web/index.html, eingebettet per platformio.ini

#define NAME "Smart VW T6"
#define AP_SSID "Smart-VW-T6"
#define HOSTNAME "smart-vw-t6"
#define AP_PASS_STANDARD "smartvwt6"  // Hotspot beim ersten Start, steht in der README. Nach dem Einrichten im Web ändern.
#define VERSION "0.10.3"
#define WEB_USER "t6"     // Benutzername, falls ein Web-Passwort gesetzt ist
#define BUS_PORT 3333     // Bus-Zugang übers WLAN: mitschnitt.py socket://smart-vw-t6.local:3333
#define BUS_FREI_MIN 60   // so lange gilt eine Freigabe im Web
#define NETZE 3           // gespeicherte WLANs: 1 = Zuhause, 2 und 3 = unterwegs (Handy-Hotspot)
#define TUNNEL_MTU 1280     // größtes Paket im Tunnel, die 1420 der Bibliothek kommen im Mobilfunk nicht durch
#define TUNNEL_TAKT 10000   // unterwegs höchstens so oft senden (ms), schont das Datenvolumen
#define WEBHOOK_TAKT 60000  // jeder Webhook kostet mit TLS einige KB
#ifndef LED_AN
#define LED_AN LOW        // Status-LED (gelb, GPIO15): leuchtet bei LOW. Falls verkehrt herum: -D LED_AN=HIGH
#endif

static Preferences prefs;
static WebServer server(80);
static DNSServer dns;
static WiFiClient netClient;
static PubSubClient mqtt(netClient);
static WiFiServer busServer(BUS_PORT);
static WiFiClient bus;
static uint32_t busBis = 0;  // Freigabe aus dem Web bis millis(), 0 = zu
static IPAddress busIp;      // der erste Client nach der Freigabe, andere werden abgewiesen
static RingbufHandle_t raus, rein;  // Ringpuffer zum Bus-Client (thread-sicher, mehrere Schreiber)
static volatile bool busDa = false;

// Alles, was sonst nur auf USB ginge (SLCAN-Frames, #st, #ich, #tx), geht auch an einen verbundenen Bus-Client.
// Ist der Puffer voll, fällt die Zeile für den Client weg: Steuerung und Bus warten nie aufs WLAN.
struct Ausgabe : Print {
  size_t write(uint8_t c) override { return write(&c, 1); }
  size_t write(const uint8_t *b, size_t n) override {
    Serial.write(b, n);
    if (busDa) xRingbufferSend(raus, b, n, 0);
    return n;
  }
} static ausgabe;
Print &aus = ausgabe;

int wlanLesen() {
  size_t n;
  uint8_t *p = rein ? (uint8_t *)xRingbufferReceiveUpTo(rein, &n, 0, 1) : nullptr;
  if (!p) return -1;
  int c = *p;
  vRingbufferReturnItem(rein, p);
  return c;
}

enum Weg : uint8_t { DIREKT, TUNNEL, WEBHOOK };  // Weg nach Hause in Netz 2 und 3

static struct {
  struct { String ssid, pass; } netz[NETZE];
  String apPass, webPass;
  String mqHost, mqUser, mqPass, mqPrefix, mqDisco;
  uint16_t mqPort = 1883;
  bool mqAn = false;
  uint8_t weg = DIREKT;
  String hook;                                // Webhook-Adresse, geheim
  String wgKey, wgPub, wgPsk, wgIp, wgHost;   // aus der WireGuard-Datei
  uint16_t wgPort = 51820;
} cfg;
static const char *const K_SSID[NETZE] = {"ssid", "ssid2", "ssid3"}, *const K_PASS[NETZE] = {"pass", "pass2", "pass3"};  // NVS und Web

static String id;  // aus der MAC, für MQTT-Client und HA-unique_id
static bool apAn = false, wlanAus = false, neuVerbinden = false, mqttNeu = false;
static uint32_t staSeit = 0, staWeg = 0, staVersuch = 0, mqttVersuch = 0, mqttGesendet = 0;
static String mqttStand, bildStand;  // zuletzt gesendeter Zustand und zuletzt gesendete Draufsicht
static Dauer dNiedrig, dHoch;

// Tür-Bits in 0x470 D2, am 19.12. einzeln am Auto zugeordnet. Die Heckklappe setzt zwei Bits.
static const struct { uint8_t bit; const char *id, *name; } TUER[] = {
    {0x01, "fahrertuer", "Fahrertür"},         {0x02, "beifahrertuer", "Beifahrertür"},
    {0x04, "schiebetuer_links", "Schiebetür links"}, {0x08, "schiebetuer_rechts", "Schiebetür rechts"},
    {0x60, "heckklappe", "Heckklappe"}};

// ---------- JSON (klein, ohne Bibliothek) ----------
static void jText(String &o, const char *k, const char *v) {
  o += '"';
  o += k;
  o += "\":\"";
  for (const char *p = v ? v : ""; *p; p++) {
    if (*p == '"' || *p == '\\') o += '\\', o += *p;
    else if ((uint8_t)*p < 0x20) o += ' ';
    else o += *p;
  }
  o += "\",";
}
static void jZahl(String &o, const char *k, float v, int stellen) {
  o += '"';
  o += k;
  o += "\":";
  o += isnan(v) ? String("null") : String(v, stellen);
  o += ',';
}
static void jInt(String &o, const char *k, long v) {
  o += '"';
  o += k;
  o += "\":";
  o += v;
  o += ',';
}
static void jBool(String &o, const char *k, bool v) {
  o += '"';
  o += k;
  o += v ? "\":true," : "\":false,";
}
static void jTri(String &o, const char *k, int v) {  // -1 = unbekannt
  if (v < 0) {
    o += '"';
    o += k;
    o += "\":null,";
  } else {
    jBool(o, k, v);
  }
}
static void jHex(String &o, const char *k, uint8_t v) {
  char b[3];
  snprintf(b, sizeof b, "%02X", v);
  jText(o, k, b);
}
static String jEnde(String &o) {
  o.setCharAt(o.length() - 1, '}');
  return o;
}

// Signalstärke für MQTT: über etwa 30 s geglättet und erst ab 5 dB Unterschied neu, sonst ginge fast jede Sekunde
// der ganze Zustand raus. Wird einmal pro Sekunde aufgerufen (mqttSchritt).
static int rssiRuhig(int neu) {
  static float mittel = 0;
  static int stand = 0;
  mittel = mittel ? mittel + (neu - mittel) / 30 : neu;
  if (!stand || fabsf(mittel - stand) >= 5) stand = lroundf(mittel);
  return stand;
}

static String fernStand();  // Stand des Wegs nach Hause, siehe "Unterwegs"
static void tunnelAus(bool mitMqtt = true);
static uint32_t testMs = 0;  // Verbindungstest: Start, 0 = keiner läuft
static String testText;      // sein Ergebnis, "ok: …" oder "Fehler: …"

// Zustand für MQTT (nur was sich selten ändert) und fürs Web (alles)
static String zustandJson(bool web) {
  String o = "{";
  jText(o, "modus", z.modus == HEIZEN ? "heizen" : z.modus == LUEFTEN ? "lueften" : "aus");
  jBool(o, "heizt", z.modus == HEIZEN);
  jText(o, "text", heizText());
  jBool(o, "camping", z.camp != CAMP_AUS);
  jText(o, "camp", campText());
  jInt(o, "stufe", z.campStufe);
  jInt(o, "laufzeit", z.laufzeitMin);
  jInt(o, "rest", (restSek() + 59) / 60);
  jZahl(o, "kw", z.kuehlwasser, 1);
  jZahl(o, "spannung", z.bordspannung, 1);
  jZahl(o, "aussen", z.aussen, 1);
  bool zuend = zuendungAn();
  jZahl(o, "motor", zuend ? z.motorWasser : NAN, 0);
  jZahl(o, "oel", zuend ? z.oel : NAN, 0);
  jTri(o, "licht", z.licht < 0 ? -1 : (z.licht & 0x03) != 0);
  String warn;
  for (int i = 0; i < WARNUNGEN; i++)
    if (bitRead(z.warnungen, i)) warn += (warn.length() ? ", " : "") + String(WARNUNG[i]);
  jText(o, "warnung", warn.c_str());
  jZahl(o, "tank", z.tank, 0);
  jZahl(o, "tankProzent", z.tank > z.tankGroesse ? 100 : z.tank * 100 / z.tankGroesse, 0);  // ohne Wert bleibt es NAN
  jZahl(o, "km", z.km ? z.km : NAN, 0);
  const Verbrauch &v = z.verbrauch;
  jZahl(o, "reichweite", v.reichweite < 0x3FFE ? v.reichweite : NAN, 0);
  jZahl(o, "langzeit", v.langzeit < 0xFFE ? v.langzeit / 10.0f : NAN, 1);
  jInt(o, "langzeitKm", v.langzeitKm);
  jZahl(o, "seitReset", v.seitReset(), 1);
  jInt(o, "seitResetKm", v.km - v.nullKm);
  jTri(o, "verriegelt", z.verriegelt);
  jTri(o, "offen", z.tueren < 0 ? -1 : (z.tueren & 0x6F) != 0);
  for (auto &t : TUER) jTri(o, t.id, z.tueren < 0 ? -1 : (z.tueren & t.bit) != 0);
  const char *fe[2] = {"fensterFahrer", "fensterBeifahrer"};  // Prozent offen, C1 = ganz offen
  for (int i = 0; i < 2; i++) jZahl(o, fe[i], z.fenster[i] < 0 ? NAN : min(100, z.fenster[i] * 100 / 0xC1), 0);
  jTri(o, "fensterOffen", z.fenster[0] < 0 || z.fenster[1] < 0 ? -1 : (z.fenster[0] | z.fenster[1]) > 0);
  jBool(o, "zuendung", zuend);
  jBool(o, "brenner", z.brenner && z.heizBits & 0x01);
  jBool(o, "pumpe", z.pumpe);
  jBool(o, "geblaese", z.geblaese);
  jBool(o, "bus", z.busWach);
  jText(o, "meldung", z.meldung);
  jInt(o, "rssi", web ? z.rssi : rssiRuhig(z.rssi));
  jText(o, "ip", (z.wlan ? WiFi.localIP() : WiFi.softAPIP()).toString().c_str());
  if (!web) return jEnde(o);

  jInt(o, "anMin", z.modus != AUS ? (millis() - z.anSeitMs) / 60000 : 0);
  jBool(o, "eigen", z.eigenerStart);
  jBool(o, "startet", z.startet);
  jBool(o, "stoppt", z.stoppt);
  jInt(o, "meldungNr", z.meldungNr);
  jInt(o, "meldungVor", z.meldung ? (long)((millis() - z.meldungMs) / 1000) : -1);
  jHex(o, "campWert", z.campWert);
  jInt(o, "campVor", z.camp == CAMP_HAELT ? (long)((millis() - z.campGesetztMs) / 1000) : -1);
  jInt(o, "campErneuert", z.campErneuert);
  jInt(o, "campNeu", z.campNeu);
  jInt(o, "geblaeseIst", z.geblaeseIst);
  jHex(o, "heizBits", z.heizBits);
  jHex(o, "dachuhr", z.dachuhr);
  if (z.tueren >= 0) jHex(o, "tueren", z.tueren);
  else jText(o, "tueren", "--");
  if (z.klemmeGesehen) jHex(o, "klemme", z.klemme);
  else jText(o, "klemme", "--");
  jInt(o, "frames", z.canFrames);
  jInt(o, "txOk", z.txOk);
  jInt(o, "txFehler", z.txFehler);
  jBool(o, "senden", z.txModus);
  jInt(o, "abtast", z.abtast);
  jBool(o, "sitzung", z.sitzung);
  char a[sizeof z.antwort];
  memcpy(a, z.antwort, sizeof a - 1);  // wird auf Kern 0 geschrieben, deshalb begrenzt kopieren
  a[sizeof a - 1] = 0;
  jText(o, "antwort", a);
  time_t t = time(nullptr);
  struct tm lt;
  localtime_r(&t, &lt);
  char u[6] = "--:--";
  if (lt.tm_year >= 120) strftime(u, sizeof u, "%H:%M", &lt);
  jText(o, "uhr", u);
  jZahl(o, "sperre", z.heizSperreUnter, 1);
  jZahl(o, "wlanAus", z.wlanAusUnter, 1);
  jInt(o, "tankGroesse", z.tankGroesse);
  jBool(o, "ortAn", z.ortAn);
  jBool(o, "zeitAn", z.zeit.an);
  jInt(o, "zeitTage", z.zeit.tage);
  char st[6];
  snprintf(st, sizeof st, "%02u:%02u", z.zeit.min / 60, z.zeit.min % 60);
  jText(o, "zeitStart", st);
  jBool(o, "zeitTempAn", z.zeit.tempAn);
  jZahl(o, "zeitTemp", z.zeit.temp, 1);
  jBool(o, "wlan", z.wlan);
  jBool(o, "ap", apAn);
  jBool(o, "mqtt", z.mqtt);
  jText(o, "unterwegs", fernStand().c_str());
  jText(o, "wegtest", testMs ? "läuft" : testText.c_str());
  jText(o, "version", VERSION);
  jText(o, "gebaut", __DATE__);  // "Dec 24 2026", das Datum formatiert der Browser
  jInt(o, "busFrei", busBis ? (long)(busBis - millis()) / 60000 + 1 : 0);  // Minuten, 0 = zu
  jBool(o, "busClient", busDa);
  return jEnde(o);
}

// ---------- Einstellungen ----------
static Verbrauch verbrauchAlt;  // so liegt er im NVS

static void verbrauchSpeichern() {
  verbrauchAlt = z.verbrauch;
  prefs.putBytes("verbrauch", &verbrauchAlt, sizeof verbrauchAlt);
}

static void verbrauchNull() {
  z.verbrauch.nullKm = z.verbrauch.km;
  z.verbrauch.nullMl = z.verbrauch.ml;
  verbrauchSpeichern();
}

static void zLaden() {
  z.laufzeitMin = constrain(prefs.getUShort("lauf", z.laufzeitMin), 10, 120);
  z.campStufe = constrain(prefs.getUChar("stufe", z.campStufe), 1, 5);
  z.heizSperreUnter = constrain(prefs.getFloat("sperre", z.heizSperreUnter), 11.0f, 12.5f);
  z.wlanAusUnter = constrain(prefs.getFloat("wlanaus", z.wlanAusUnter), 11.5f, 13.0f);
  z.tankGroesse = prefs.getUChar("tank", z.tankGroesse) == 80 ? 80 : 70;
  z.ortAn = prefs.getBool("ort", z.ortAn);
  if (prefs.isKey("zeit")) prefs.getBytes("zeit", &z.zeit, sizeof z.zeit);  // sonst bleiben die Vorgaben
  z.zeit.tage &= 0x7F;
  if (prefs.isKey("verbrauch")) prefs.getBytes("verbrauch", &z.verbrauch, sizeof z.verbrauch);
  verbrauchAlt = z.verbrauch;
  z.zeit.min = min<uint16_t>(z.zeit.min, 1439);
  z.zeit.temp = constrain(z.zeit.temp, -20.0f, 15.0f);
}

// Was im Web oder per MQTT verstellt wurde, landet hier im NVS (nur bei Änderung, schont den Flash)
static void zSpeichern() {
  static uint32_t t = 0;
  if (millis() - t < 5000) return;
  t = millis();
  if (prefs.getUShort("lauf", 0) != z.laufzeitMin) prefs.putUShort("lauf", z.laufzeitMin);
  if (prefs.getUChar("stufe", 0) != z.campStufe) prefs.putUChar("stufe", z.campStufe);
  if (prefs.getFloat("sperre", 0) != z.heizSperreUnter) prefs.putFloat("sperre", z.heizSperreUnter);
  if (prefs.getFloat("wlanaus", 0) != z.wlanAusUnter) prefs.putFloat("wlanaus", z.wlanAusUnter);
  if (prefs.getUChar("tank", 0) != z.tankGroesse) prefs.putUChar("tank", z.tankGroesse);
  static uint32_t tv = 0;  // Verbrauch: in Fahrt höchstens alle 5 min, nach Zündung aus gleich
  if (memcmp(&z.verbrauch, &verbrauchAlt, sizeof verbrauchAlt) && (!zuendungAn() || millis() - tv > 300000)) {
    tv = millis();
    verbrauchSpeichern();
  }
}

static String lies(const char *k, const char *std = "") {  // ohne isKey meldet Preferences jeden fehlenden Schlüssel auf USB
  return prefs.isKey(k) ? prefs.getString(k) : String(std);
}

void netz_init() {
  prefs.begin("t6", false);
  for (int i = 0; i < NETZE; i++) cfg.netz[i].ssid = lies(K_SSID[i]), cfg.netz[i].pass = lies(K_PASS[i]);
  cfg.weg = min<uint8_t>(prefs.getUChar("weg", DIREKT), WEBHOOK);
  cfg.hook = lies("hook");
  cfg.wgKey = lies("wgkey");
  cfg.wgPub = lies("wgpub");
  cfg.wgPsk = lies("wgpsk");
  cfg.wgIp = lies("wgip");
  cfg.wgHost = lies("wghost");
  cfg.wgPort = prefs.getUShort("wgport", 51820);
  cfg.webPass = lies("webpass");
  cfg.apPass = lies("appass", AP_PASS_STANDARD);  // ohne Display kein Zufallspasswort, siehe README
  cfg.mqAn = prefs.getBool("mqan", false);
  cfg.mqHost = lies("mqhost");
  cfg.mqPort = prefs.getUShort("mqport", 1883);
  cfg.mqUser = lies("mquser");
  cfg.mqPass = lies("mqpass");
  cfg.mqPrefix = lies("mqprefix", "smartvwt6");  // eigener Präfix je Gerät, sonst reagieren zwei auf HA
  cfg.mqDisco = lies("mqdisco", "homeassistant");
  char b[7];
  snprintf(b, sizeof b, "%06lx", (unsigned long)(ESP.getEfuseMac() >> 24) & 0xFFFFFF);
  id = b;
  zLaden();
  raus = xRingbufferCreate(8192, RINGBUF_TYPE_BYTEBUF);
  rein = xRingbufferCreate(256, RINGBUF_TYPE_BYTEBUF);
}

// ---------- WLAN ----------
static void apStart() {
  WiFi.setAutoReconnect(false);  // sonst sucht der STA-Teil ständig und stört den AP
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP(AP_SSID, cfg.apPass.c_str());
  dns.start(53, "*", WiFi.softAPIP());  // jede Adresse zeigt auf uns: Handys öffnen die Seite von selbst
  apAn = z.ap = true;
  aus.printf("#st AP %s an, http://%s\r", AP_SSID, WiFi.softAPIP().toString().c_str());
}

static void apStop() {
  dns.stop();
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_STA);
  apAn = z.ap = false;
  aus.print("#st AP aus\r");
}

static uint8_t netzNr = 0;    // Netz, mit dem wir verbunden sind oder uns gerade verbinden
static uint8_t netzFehl = 0;  // Bit = war zu sehen, die Anmeldung klappte aber noch nicht
static bool sucht = false;    // unsere eigene Suche läuft

// Zuhause geht vor. Ein Netz, an dem die Anmeldung gerade scheiterte, kommt erst nach den anderen wieder dran.
static int netzWahl(uint8_t da, uint8_t &fehl) {
  if (!(da & ~fehl)) fehl = 0;
  for (int i = 0; i < NETZE; i++)
    if (da & ~fehl & 1 << i) return fehl |= 1 << i, i;
  return 0;  // keins zu sehen: Zuhause trotzdem probieren, der Name kann versteckt sein
}

static bool mehrereNetze() { return cfg.netz[1].ssid.length() || cfg.netz[2].ssid.length(); }

static void netzNehmen(int i) {
  netzNr = i;
  WiFi.begin(cfg.netz[i].ssid.c_str(), cfg.netz[i].pass.c_str());
}

static void staVerbinden() {
  staVersuch = millis();
  if (cfg.netz[0].ssid.isEmpty()) return;
  if (!mehrereNetze()) return netzNehmen(0);
  if (WiFi.status() != WL_CONNECTED) {  // ein laufender Verbindungsversuch blockiert die Suche
    WiFi.setAutoReconnect(false);
    WiFi.disconnect();
  }
  sucht = WiFi.scanNetworks(true) == WIFI_SCAN_RUNNING;
}

static void sucheFertig() {
  int n = WiFi.scanComplete();
  if (n == WIFI_SCAN_RUNNING) return;
  sucht = false;
  uint8_t da = 0;
  bool heimGut = false;
  for (int i = 0; i < n; i++)
    for (int k = 0; k < NETZE; k++)
      if (cfg.netz[k].ssid.length() && WiFi.SSID(i) == cfg.netz[k].ssid) {
        da |= 1 << k;
        if (!k && WiFi.RSSI(i) > -88) heimGut = true;
      }
  WiFi.scanDelete();
  if (WiFi.status() == WL_CONNECTED) {  // am Hotspot nur nachgesehen, ob das Heimnetz wieder da ist
    if (!heimGut) return;
    WiFi.disconnect();
    staWeg = millis();
  }
  netzNehmen(netzWahl(da, netzFehl));
}

static void wlanSchritt() {
  uint32_t jetzt = millis();
  // Batterieschutz: unter "WLAN aus unter" (Setup) 60 s am Stück → WLAN ganz aus, erst 0,3 V darüber wieder an.
  // Nur ohne Heizung: unter Last sackt die Spannung ab (gemessen 11,9 V), das ist keine leere Batterie.
  // Schläft der Bus, holt ruheMessung() in main.cpp alle 6 h einen neuen Wert.
  bool last = z.modus != AUS || z.camp != CAMP_AUS;
  if (!wlanAus && dNiedrig.pruefen(!last && z.ruheSpannung < z.wlanAusUnter, 60000)) {  // NAN (kein Bus) schaltet nie ab
    netClient.stop();  // ohne MQTT-Abmeldung: so schickt der Broker den Last Will "offline"
    tunnelAus();
    if (apAn) apStop();
    WiFi.disconnect(true);
    WiFi.mode(WIFI_OFF);
    wlanAus = true;
    sucht = false;
    z.wlan = z.mqtt = false;
    aus.print("#st WLAN aus (Bordspannung)\r");
  }
  if (wlanAus) {
    if (!dHoch.pruefen(z.ruheSpannung >= z.wlanAusUnter + 0.3f, 60000)) return;
    wlanAus = false;
    WiFi.mode(WIFI_STA);
    staWeg = jetzt;
    staVerbinden();
  }

  if (sucht) sucheFertig();
  bool sta = WiFi.status() == WL_CONNECTED;
  if (sta && !z.wlan) {
    staSeit = jetzt;
    netzFehl = 0;
    WiFi.setAutoReconnect(true);
    configTzTime(ZEITZONE, "pool.ntp.org");  // Uhrzeit auch ohne Bus (z. B. nach OTA), sonst nur aus 5A1
    aus.printf("#st WLAN %s verbunden, http://%s\r", cfg.netz[netzNr].ssid.c_str(), WiFi.localIP().toString().c_str());
  }
  if (!sta && z.wlan) staWeg = jetzt;
  z.wlan = sta;
  z.rssi = sta ? WiFi.RSSI() : 0;

  if (neuVerbinden) {
    neuVerbinden = false;
    WiFi.disconnect();
    staWeg = jetzt;
    staVerbinden();
  }
  if (!sucht && mehrereNetze()) {
    // Netz weg oder Anmeldung gescheitert: noch vor dem AP ein anderes suchen
    if (!sta && !apAn && jetzt - staWeg > 12000 && jetzt - staVersuch > 12000) staVerbinden();
    // Am Hotspot alle 5 min nachsehen, ob das Heimnetz wieder da ist
    if (sta && netzNr && jetzt - staSeit > 300000 && jetzt - staVersuch > 300000) staVerbinden();
  }
  // AP, wenn 20 s lang kein WLAN da ist (oder keins eingestellt ist)
  if (!sta && !apAn && (cfg.netz[0].ssid.isEmpty() || jetzt - staWeg > 20000)) apStart();
  // Im AP-Betrieb jede Minute die WLANs probieren, aber nicht, solange jemand am AP hängt (Suchen stört ihn)
  if (apAn && !sta && !sucht && cfg.netz[0].ssid.length() && WiFi.softAPgetStationNum() == 0 && jetzt - staVersuch > 60000) staVerbinden();
  // AP wieder aus, wenn das WLAN 1 min steht und niemand mehr am AP hängt
  if (apAn && sta && jetzt - staSeit > 60000 && WiFi.softAPgetStationNum() == 0) apStop();
}

// Ohne Display steht der Netzstand auf USB: bei jeder Änderung und sobald ein Terminal den USB-Port öffnet.
// So kommt man beim ersten Einrichten an das zufällige AP-Passwort (aufs Etikett schreiben oder im Web ändern).
static void netzText() {
  static char alt[48];
  static bool usb = false;
  char b[sizeof alt];
  if (wlanAus) snprintf(b, sizeof b, "WLAN aus (Bordspannung)");
  else if (z.wlan) snprintf(b, sizeof b, "WLAN http://%s", WiFi.localIP().toString().c_str());
  else if (apAn) snprintf(b, sizeof b, "AP %s, Passwort %s", AP_SSID, cfg.apPass.c_str());
  else snprintf(b, sizeof b, "WLAN verbinde ...");
  bool u = Serial;
  if (strcmp(b, alt) || (u && !usb)) Serial.printf(  // nur USB: das Hotspot-Passwort gehört nicht in den Bus-Zugang
        "#st Netz %s " VERSION ": %s\r", NAME, b);
  strcpy(alt, b);
  usb = u;
}

// Status-LED alle 3 s: 1x blitzen = im WLAN, 2x = Hotspot, 3x = WLAN aus (Batterieschutz). Dauerhaft an = sendet am Bus.
static void led() {
  int n = wlanAus ? 3 : apAn ? 2 : z.wlan ? 1 : 0;
  uint32_t t = millis() % 3000;
  bool an = z.txModus || (t < n * 300u && t % 300 < 60);
  digitalWrite(LED_BUILTIN, an ? LED_AN : !LED_AN);
}

// Bus-Zugang übers WLAN: nur solange im Web freigegeben und nur für die Adresse, die sich zuerst verbindet.
static void busSchritt() {
  if (busBis && (int32_t)(busBis - millis()) <= 0) busBis = 0;
  if (busServer.hasClient()) {
    WiFiClient neu = busServer.accept();
    if (busBis && (busIp == IPAddress() || busIp == neu.remoteIP())) {
      busIp = neu.remoteIP();
      bus.stop();
      bus = neu;
      bus.setNoDelay(true);
      aus.printf("#st Bus-Client %s verbunden\r", bus.remoteIP().toString().c_str());
    } else {
      neu.stop();
    }
  }
  if (!busBis && bus) bus.stop();
  busDa = bus.connected();
  if (!busDa) return;
  size_t n;
  for (uint8_t *p; (p = (uint8_t *)xRingbufferReceiveUpTo(raus, &n, 0, 1024));) {
    bus.write(p, n);
    vRingbufferReturnItem(raus, p);
  }
  while (bus.available()) {
    uint8_t c = bus.read();
    xRingbufferSend(rein, &c, 1, 0);
  }
}

// ---------- Draufsicht ----------
// Bulli von oben als SVG (Front links, Fahrerseite unten), für die Webseite und als MQTT-Bild für HA.
// Offene Türen, Heckklappe und Fenster orange, Schloss grün (zu), rot (auf), grau (unbekannt).
// Eigene vereinfachte Zeichnung, Maßstab grob wie der T6 (4,9 x 1,9 m).
static String bulliSvg() {
  static const char *G = "#8b95a3", *O = "#f59e0b";
  int t = max<int>(z.tueren, 0);
  char b[220];
  String s = "<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 -30 460 280' font-family='sans-serif' font-size='13' "
             "text-anchor='middle'><g fill='none' stroke='#8b95a3' stroke-width='3' stroke-linejoin='round' stroke-linecap='round'>"
             "<path d='M88 40H62Q30 42 28 72V148Q30 178 62 180H88M150 40H170M150 180H170M255 40H384Q392 40 392 48V172Q392 180 384 180H255'/>"
             "<path d='M82 50Q72 110 82 170M112 52Q104 110 112 168H374Q380 168 380 162V58Q380 52 374 52H112'/>"
             "<path d='M130 60H370M130 160H370' stroke-width='1.5'/>"
             "<path d='M92 40L86 27Q94 24 102 30L100 40M92 180L86 193Q94 196 102 190L100 180'/></g>";
  // Tür als Strich von x1 bis x2 an der Seite y, offen gedreht oder verschoben (tf). fe = Fenster in der Tür, -1 = keins.
  auto tuer = [&](int x1, int x2, int y, uint8_t bit, const char *tf, int fe) {
    bool offen = t & bit;
    snprintf(b, sizeof b, "<g transform='%s'><path d='M%d %dH%d' stroke='%s' stroke-width='%d' stroke-linecap='round'/>",
             offen ? tf : "", x1, y, x2, offen ? O : G, offen ? 5 : 3);
    s += b;
    if (fe >= 0 && z.fenster[fe] > 0) {
      snprintf(b, sizeof b, "<path d='M%d %dH%d' stroke='%s' stroke-width='3'/>", x1 + 8, y < 100 ? y + 5 : y - 5, x2 - 6, O);
      s += b;
    }
    s += "</g>";
  };
  tuer(88, 150, 40, 0x02, "rotate(-60 88 40)", 1);   // Beifahrertür (rechte Fahrzeugseite = oben)
  tuer(88, 150, 180, 0x01, "rotate(60 88 180)", 0);  // Fahrertür
  tuer(170, 255, 40, 0x08, "translate(70 -8)", -1);  // Schiebetür rechts
  tuer(170, 255, 180, 0x04, "translate(70 8)", -1);  // Schiebetür links
  if (t & 0x60) s += "<rect x='395' y='50' width='40' height='120' rx='5' fill='#f59e0b' fill-opacity='.2' stroke='#f59e0b' stroke-width='3'/>";
  for (int i = 0; i < 2; i++) {
    if (z.fenster[i] <= 0) continue;
    snprintf(b, sizeof b, "<text x='170' y='%d' fill='%s'>Fenster %d %%</text>", i ? 74 : 154, O, min(100, z.fenster[i] * 100 / 0xC1));
    s += b;
  }
  int v = z.verriegelt;
  const char *c = v == 1 ? "#22c55e" : v == 0 ? "#ef4444" : G;
  // Schloss rechts von der Mitte, damit "Fenster xx %" links daneben Platz hat
  snprintf(b, sizeof b, "<path d='M260 103V93a10 10 0 0 1 20 0%s' fill='none' stroke='%s' stroke-width='4'/>"
           "<rect x='253' y='102' width='34' height='25' rx='4' fill='%s'/>", v == 1 ? "V103" : "V95", c, c);
  s += b;
  snprintf(b, sizeof b, "<text x='270' y='150' fill='%s'>%s</text></svg>", c,
           v == 1 ? "Abgeschlossen" : v == 0 ? "Aufgeschlossen" : "Schloss unbekannt");
  return s + b;
}

// ---------- MQTT ----------
static String topic(const char *s) { return cfg.mqPrefix + "/" + s; }

// Bedienung und was nur im Moment gilt, wird ohne Verbindung "nicht verfügbar". Alles andere behält in HA den letzten Wert.
static bool nurLive(const char *komp, const char *oid) {
  for (auto k : {"switch", "number", "button"})
    if (!strcmp(komp, k)) return true;
  for (auto o : {"zustand", "rest", "brenner", "pumpe", "campzustand", "zuendung", "bus", "wlan", "ip"})
    if (!strcmp(oid, o)) return true;
  return false;
}

// Eine Entität für Home Assistant anmelden (MQTT-Discovery, Kurzschlüssel laut HA-Doku)
static void disco(const char *komp, const char *oid, const char *name, const String &extra) {
  String t = cfg.mqDisco + "/" + komp + "/t6dachuhr_" + id + "/" + oid + "/config";
  bool ohne = !strcmp(komp, "image") || !strcmp(komp, "device_tracker") || !strcmp(oid, "verbindung");  // haben eigene Topics
  String st = ohne ? String() : ",\"stat_t\":\"" + topic("state") + "\"";
  String p = "{\"name\":\"" + String(name) + "\",\"uniq_id\":\"t6dachuhr_" + id + "_" + oid + "\"" + st +
             (nurLive(komp, oid) ? ",\"avty_t\":\"" + topic("status") + "\"" : String()) + ",\"dev\":{\"ids\":[\"t6dachuhr_" + id +
             "\"],\"name\":\"" NAME "\",\"mdl\":\"Seeed XIAO ESP32-C6\",\"mf\":\"Eigenbau\",\"sw\":\"" VERSION "\",\"cu\":\"http://" + WiFi.localIP().toString() +
             "\"}," + extra + "}";  // cu = Link zur Weboberfläche auf der Geräteseite in HA
  mqtt.publish(t.c_str(), p.c_str(), true);
}

static int32_t ortB = 0, ortL = 0;  // zuletzt gemeldete Position, 0 = noch keine

static void discovery() {
  // Standort: eigenes Topic. Ausgeschaltet werden Entität und letzte Position beim Broker gelöscht.
  ortB = 0;
  if (z.ortAn) {
    disco("device_tracker", "standort", "Standort", "\"json_attributes_topic\":\"" + topic("ort") + "\",\"source_type\":\"gps\",\"ic\":\"mdi:van-passenger\"");
  } else {
    mqtt.publish((cfg.mqDisco + "/device_tracker/t6dachuhr_" + id + "/standort/config").c_str(), "", true);
    mqtt.publish(topic("ort").c_str(), "", true);
  }
  String an = "\"val_tpl\":\"{{ 'ON' if value_json.";
  String ende = " else 'OFF' }}\"";
  disco("switch", "heizung", "Standheizung", "\"cmd_t\":\"" + topic("heizung/set") + "\"," + an + "heizt" + ende + ",\"ic\":\"mdi:radiator\"");
  // Camping hält den Bus wach: in HA steht der Landstrom-Hinweis im Namen, die Rückfrage gehört aufs Dashboard
  disco("switch", "camping", "Camping (nur mit Landstrom)", "\"cmd_t\":\"" + topic("camping/set") + "\"," + an + "camping" + ende + ",\"ic\":\"mdi:tent\"");
  disco("number", "stufe", "Gebläsestufe Camping", "\"cmd_t\":\"" + topic("stufe/set") + "\",\"val_tpl\":\"{{ value_json.stufe }}\",\"min\":1,\"max\":5,\"step\":1,\"mode\":\"slider\",\"ic\":\"mdi:fan\"");
  disco("number", "laufzeit", "Laufzeit", "\"cmd_t\":\"" + topic("laufzeit/set") + "\",\"val_tpl\":\"{{ value_json.laufzeit }}\",\"min\":10,\"max\":120,\"step\":5,\"unit_of_meas\":\"min\",\"ic\":\"mdi:timer-outline\"");
  String m = ",\"stat_cla\":\"measurement\"";
  disco("sensor", "kuehlwasser", "Kühlwasser", "\"val_tpl\":\"{{ value_json.kw }}\",\"dev_cla\":\"temperature\",\"unit_of_meas\":\"°C\"" + m);
  disco("sensor", "bordspannung", "Bordspannung", "\"val_tpl\":\"{{ value_json.spannung }}\",\"dev_cla\":\"voltage\",\"unit_of_meas\":\"V\"" + m);
  disco("sensor", "aussen", "Außentemperatur", "\"val_tpl\":\"{{ value_json.aussen }}\",\"dev_cla\":\"temperature\",\"unit_of_meas\":\"°C\"" + m);
  disco("sensor", "motor", "Motortemperatur", "\"val_tpl\":\"{{ value_json.motor }}\",\"dev_cla\":\"temperature\",\"unit_of_meas\":\"°C\"" + m);
  disco("sensor", "oel", "Öltemperatur", "\"val_tpl\":\"{{ value_json.oel }}\",\"dev_cla\":\"temperature\",\"unit_of_meas\":\"°C\"" + m);
  disco("sensor", "warnungen", "Warnungen", "\"val_tpl\":\"{{ value_json.warnung or 'keine' }}\",\"ic\":\"mdi:car-light-alert\"");
  disco("binary_sensor", "warnung", "Warnung", "\"val_tpl\":\"{{ 'ON' if value_json.warnung else 'OFF' }}\",\"dev_cla\":\"problem\"");
  disco("sensor", "tank", "Tank", "\"val_tpl\":\"{{ value_json.tank }}\",\"dev_cla\":\"volume_storage\",\"unit_of_meas\":\"L\",\"ic\":\"mdi:gas-station\"" + m);
  disco("sensor", "tank_prozent", "Tankfüllstand", "\"val_tpl\":\"{{ value_json.tankProzent }}\",\"unit_of_meas\":\"%\",\"ic\":\"mdi:gas-station\"" + m);
  disco("sensor", "km", "Kilometerstand", "\"val_tpl\":\"{{ value_json.km }}\",\"dev_cla\":\"distance\",\"unit_of_meas\":\"km\",\"stat_cla\":\"total_increasing\",\"ic\":\"mdi:counter\"");
  disco("sensor", "reichweite", "Reichweite", "\"val_tpl\":\"{{ value_json.reichweite }}\",\"dev_cla\":\"distance\",\"unit_of_meas\":\"km\",\"ic\":\"mdi:map-marker-distance\"" + m);
  disco("sensor", "verbrauch_langzeit", "Verbrauch Langzeit", "\"val_tpl\":\"{{ value_json.langzeit }}\",\"unit_of_meas\":\"L/100 km\",\"ic\":\"mdi:fuel\"" + m);
  disco("sensor", "verbrauch_reset", "Verbrauch seit Reset", "\"val_tpl\":\"{{ value_json.seitReset }}\",\"unit_of_meas\":\"L/100 km\",\"ic\":\"mdi:fuel\"" + m);
  disco("sensor", "strecke_reset", "Strecke seit Reset", "\"val_tpl\":\"{{ value_json.seitResetKm }}\",\"dev_cla\":\"distance\",\"unit_of_meas\":\"km\",\"ic\":\"mdi:map-marker-path\"" + m);
  disco("button", "verbrauch_null", "Verbrauch zurücksetzen", "\"cmd_t\":\"" + topic("verbrauch/set") + "\",\"ic\":\"mdi:restart\"");
  disco("sensor", "fenster_fahrer", "Fenster Fahrer", "\"val_tpl\":\"{{ value_json.fensterFahrer }}\",\"unit_of_meas\":\"%\",\"ic\":\"mdi:window-open-variant\"" + m);
  disco("sensor", "fenster_beifahrer", "Fenster Beifahrer", "\"val_tpl\":\"{{ value_json.fensterBeifahrer }}\",\"unit_of_meas\":\"%\",\"ic\":\"mdi:window-open-variant\"" + m);
  disco("sensor", "rest", "Restlaufzeit", "\"val_tpl\":\"{{ value_json.rest }}\",\"dev_cla\":\"duration\",\"unit_of_meas\":\"min\"");
  disco("sensor", "zustand", "Heizung", "\"val_tpl\":\"{{ value_json.text }}\",\"ic\":\"mdi:information-outline\"");
  disco("sensor", "campzustand", "Camping-Zustand", "\"val_tpl\":\"{{ value_json.camp }}\",\"ic\":\"mdi:tent\"");
  disco("sensor", "meldung", "Letzte Meldung", "\"val_tpl\":\"{{ value_json.meldung }}\",\"ic\":\"mdi:message-alert-outline\"");
  disco("binary_sensor", "zuendung", "Zündung", an + "zuendung" + ende + ",\"ic\":\"mdi:key\"");
  disco("binary_sensor", "brenner", "Brenner", an + "brenner" + ende + ",\"dev_cla\":\"heat\"");
  disco("binary_sensor", "pumpe", "Pumpe", an + "pumpe" + ende + ",\"dev_cla\":\"running\"");
  // Türen und Schloss: vor dem ersten Frame "None" = unbekannt. Klasse "lock": ON heißt entriegelt.
  auto tri = [](const char *k, const char *wahr, const char *falsch) {
    return "\"val_tpl\":\"{{ none if value_json." + String(k) + " is none else ('" + wahr + "' if value_json." + k +
           " else '" + falsch + "') }}\"";
  };
  disco("binary_sensor", "licht", "Licht", tri("licht", "ON", "OFF") + ",\"dev_cla\":\"light\"");
  disco("binary_sensor", "schloss", "Schloss", tri("verriegelt", "OFF", "ON") + ",\"dev_cla\":\"lock\"");
  disco("binary_sensor", "fenster", "Fenster", tri("fensterOffen", "ON", "OFF") + ",\"dev_cla\":\"window\"");
  disco("binary_sensor", "tueren", "Türen", tri("offen", "ON", "OFF") + ",\"dev_cla\":\"door\"");
  for (auto &t : TUER) disco("binary_sensor", t.id, t.name, tri(t.id, "ON", "OFF") + ",\"dev_cla\":\"door\"");
  disco("image", "draufsicht", "Draufsicht", "\"image_topic\":\"" + topic("bild") + "\",\"content_type\":\"image/svg+xml\"");
  // Zeigt, ob die übrigen Werte frisch sind. "Zuletzt geändert" ist bei "Getrennt" der letzte Kontakt.
  disco("binary_sensor", "verbindung", "Verbindung", "\"stat_t\":\"" + topic("status") + "\",\"pl_on\":\"online\",\"pl_off\":\"offline\",\"dev_cla\":\"connectivity\"");
  disco("binary_sensor", "bus", "Bus wach", an + "bus" + ende + ",\"dev_cla\":\"connectivity\",\"ent_cat\":\"diagnostic\"");
  disco("sensor", "wlan", "WLAN-Signal", "\"val_tpl\":\"{{ value_json.rssi }}\",\"dev_cla\":\"signal_strength\",\"unit_of_meas\":\"dBm\",\"ent_cat\":\"diagnostic\"" + m);
  disco("sensor", "ip", "IP-Adresse", "\"val_tpl\":\"{{ value_json.ip }}\",\"ic\":\"mdi:ip-network\",\"ent_cat\":\"diagnostic\"");
}

// ---------- Unterwegs ----------
// In Netz 2 und 3 geht es je nach Setup durch einen WireGuard-Tunnel (normales MQTT, auch Befehle) oder als Webhook
// (nur senden) nach Hause. Ohne Auswahl läuft MQTT dort wie zu Hause direkt.
static wireguard_config_t wg = ESP_WIREGUARD_CONFIG_DEFAULT();
static wireguard_ctx_t wgCtx = ESP_WIREGUARD_CONTEXT_DEFAULT();
static bool wgPeer = false, wgSteht = false;  // Gegenstelle eingetragen, Tunnel offen
static const char *fernText = "aus";        // Stand für die Diagnose im Web
static int hookCode = 0;                    // letzte Antwort auf den Webhook, 0 = noch keine
static uint32_t hookMs = 0;

struct LwipSperre {  // die WireGuard-Bibliothek ruft lwIP direkt auf, das geht nur mit dieser Sperre
  LwipSperre() { LOCK_TCPIP_CORE(); }
  ~LwipSperre() { UNLOCK_TCPIP_CORE(); }
};

static bool fern() { return z.wlan && netzNr && cfg.weg != DIREKT; }

static void tunnelAus(bool mitMqtt) {
  if (!wgCtx.netif) return;
  if (mitMqtt) netClient.stop();
  LwipSperre sperre;
  esp_wireguard_disconnect(&wgCtx);
  wgPeer = wgSteht = false;
}

// Baut den Tunnel auf und sagt, ob er steht. Wird laufend aufgerufen, prüft aber nur einmal pro Sekunde.
static bool tunnelSteht() {
  static uint32_t geprueft = 0;
  static bool bereit = false;
  if (millis() - geprueft < 1000) return wgSteht;
  geprueft = millis();
  if (time(nullptr) < 1700000000) {  // WireGuard lehnt Anmeldungen mit alter Uhrzeit ab
    fernText = "Tunnel wartet auf die Uhrzeit";
    return wgSteht = false;
  }
  LwipSperre sperre;
  if (!wgPeer) {
    wg.private_key = cfg.wgKey.c_str();
    wg.public_key = cfg.wgPub.c_str();
    wg.preshared_key = cfg.wgPsk.length() ? cfg.wgPsk.c_str() : nullptr;
    wg.address = cfg.wgIp.c_str();
    wg.netmask = "255.255.255.255";
    wg.endpoint = cfg.wgHost.c_str();
    wg.port = cfg.wgPort;
    wg.persistent_keepalive = 25;  // hält den Weg durch den Hotspot offen, sonst kämen keine Befehle an
    if (!bereit && !(bereit = esp_wireguard_init(&wg, &wgCtx) == ESP_OK)) return false;
    // Solange der Name der Gegenstelle noch aufgelöst wird, meldet connect RETRY: nächste Sekunde wieder.
    // Durch den Tunnel darf nur der MQTT-Broker, alles andere bleibt draußen.
    fernText = "Tunnel sucht die Gegenstelle";
    if (esp_wireguard_connect(&wgCtx) != ESP_OK) return false;
    wgCtx.netif->mtu = TUNNEL_MTU;  // connect legt die Schnittstelle jedes Mal neu an. lwIP kündigt damit auch dem Broker kleinere Pakete an.
    wgPeer = true;
    if (esp_wireguard_add_allowed_ip(&wgCtx, cfg.mqHost.c_str(), "255.255.255.255") != ESP_OK) return false;
  }
  wgSteht = esp_wireguard_peer_is_up(&wgCtx) == ESP_OK;
  fernText = wgSteht ? "Tunnel steht" : "Tunnel wird aufgebaut";
  return wgSteht;
}

// MQTT-Verbindung mit der Tunnel-Adresse als Absender. Nur daran erkennt lwIP, dass sie durch den Tunnel soll,
// auch wenn der Hotspot zufällig denselben Adressbereich hat wie das Heimnetz.
static int tunnelSocket() {
  IPAddress von, ziel;
  int s = von.fromString(cfg.wgIp) && ziel.fromString(cfg.mqHost) ? socket(AF_INET, SOCK_STREAM, 0) : -1;
  if (s < 0) return -1;
  sockaddr_in a = {};
  a.sin_family = AF_INET;
  a.sin_addr.s_addr = von;
  bool ok = !bind(s, (sockaddr *)&a, sizeof a);
  a.sin_addr.s_addr = ziel;
  a.sin_port = htons(cfg.mqPort);
  timeval t = {5, 0};
  fd_set f;
  FD_ZERO(&f);
  FD_SET(s, &f);
  int fehl = 0;
  socklen_t n = sizeof fehl;
  fcntl(s, F_SETFL, O_NONBLOCK);
  ok = ok && (!connect(s, (sockaddr *)&a, sizeof a) || errno == EINPROGRESS) && select(s + 1, nullptr, &f, nullptr, &t) > 0 &&
       !getsockopt(s, SOL_SOCKET, SO_ERROR, &fehl, &n) && !fehl;
  if (!ok) {
    close(s);
    return -1;
  }
  fcntl(s, F_SETFL, 0);
  t = {5, 0};
  setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &t, sizeof t);
  setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &t, sizeof t);
  return s;
}

static bool tunnelMqtt() {
  int s = tunnelSocket();
  if (s >= 0) netClient = WiFiClient(s);
  return s >= 0;
}

static String ortJson(int32_t br, int32_t la) {
  char o[80];
  snprintf(o, sizeof o, "{\"latitude\":%.5f,\"longitude\":%.5f,\"gps_accuracy\":25}", br / 1e6, la / 1e6);
  return o;
}

// Zustand als JSON an die Webhook-Adresse. In Home Assistant gibt die Vorlage aus dem Ordner homeassistant ihn an MQTT weiter.
static void webhookSchritt() {
  extern const uint8_t caStart[] asm("_binary_x509_crt_bundle_start"), caEnde[] asm("_binary_x509_crt_bundle_end");
  if (hookMs && millis() - hookMs < WEBHOOK_TAKT) return;
  hookMs = millis() | 1;
  String b = "{\"state\":" + zustandJson(false), bild = bulliSvg();
  if (z.ortAn && z.breite) b += ",\"ort\":" + ortJson(z.breite, z.laenge);
  b += ',';
  if (bild != bildStand) jText(b, "bild", bild.c_str());
  jEnde(b);
  NetworkClientSecure tls;
  tls.setCACertBundle(caStart, caEnde - caStart);  // bekannte Zertifikatsstellen aus dem ESP-IDF
  tls.setHandshakeTimeout(10);
  HTTPClient http;
  http.setConnectTimeout(5000);
  http.setTimeout(5000);
  if (http.begin(tls, cfg.hook)) {
    http.addHeader("Content-Type", "application/json");
    hookCode = http.POST(b);
    http.end();
  } else {
    hookCode = HTTPC_ERROR_CONNECTION_REFUSED;
  }
  z.mqtt = hookCode >= 200 && hookCode < 300;
  if (z.mqtt) bildStand = bild;
  else aus.printf("#st Webhook fehlgeschlagen (%d)\r", hookCode);
}

static String fernStand() {
  if (cfg.weg == DIREKT) return "aus";
  if (!fern()) return "bereit, gerade nicht nötig";
  if (cfg.weg == TUNNEL) return fernText;
  if (!hookCode) return "Webhook noch nicht gesendet";
  return (z.mqtt ? "Webhook gesendet (" : "Webhook fehlgeschlagen (") + String(hookCode) + "), vor " + (millis() - hookMs) / 1000 + " s";
}

static void mqttEmpfang(char *t, byte *p, unsigned int n) {
  char v[8];
  n = min(n, (unsigned)sizeof v - 1);
  memcpy(v, p, n);
  v[n] = 0;
  String was = String(t).substring(cfg.mqPrefix.length() + 1);
  bool ein = !strcmp(v, "ON");
  if (was == "heizung/set") befehl_modus(ein ? HEIZEN : AUS);
  else if (was == "camping/set" && (ein || z.camp != CAMP_AUS)) befehl_camping(ein);  // AUS nur, wenn Camping läuft
  else if (was == "stufe/set") z.campStufe = constrain(atoi(v), 1, 5);
  else if (was == "laufzeit/set") z.laufzeitMin = constrain(atoi(v), 10, 120);
  else if (was == "verbrauch/set" && !strcmp(v, "PRESS")) verbrauchNull();
  else if (was == "status") {  // die Webhook-Vorlage meldet uns nach 5 min ab, auch wenn wir längst zu Hause sind
    if (!strcmp(v, "offline")) mqtt.publish(topic("status").c_str(), "online", true);
    return;
  }
  mqttStand = "";  // neuen Stand gleich schicken
}

// Verbindungstest aus dem Setup, geht auch zu Hause: Der Tunnel steht dafür kurz neben dem direkten MQTT, und eine zweite
// Anmeldung am Broker läuft hindurch. Beim Webhook geht eine Meldung sofort raus.
static void testSchritt() {
  if (!testMs) return;
  String t;
  if (!z.wlan) t = "Fehler: Das Gerät ist gerade in keinem WLAN";
  else if (!cfg.mqAn || cfg.mqHost.isEmpty()) t = "Fehler: Erst MQTT einrichten";
  else if (cfg.weg == WEBHOOK) {
    hookMs = 0;
    webhookSchritt();
    if (hookCode >= 200 && hookCode < 300) t = "ok: Die Adresse antwortet (" + String(hookCode) + "). Ob die Webhook-ID stimmt, zeigt die Automation unter „Zuletzt ausgelöst“";
    else if (hookCode > 0) t = "Fehler: Die Adresse antwortet mit " + String(hookCode);
    else t = "Fehler: Die Adresse ist nicht erreichbar (" + HTTPClient::errorToString(hookCode) + ")";
  } else if (cfg.weg != TUNNEL) t = "Fehler: Kein Weg gewählt";
  else if (tunnelSteht()) {
    int s = tunnelSocket();
    if (s < 0) t = "Fehler: Der Tunnel steht, aber der MQTT-Broker " + cfg.mqHost + " antwortet nicht";
    else {
      WiFiClient c(s);
      PubSubClient probe(c);
      probe.setSocketTimeout(5);
      if (probe.connect(("smartvwt6-" + id + "-test").c_str(), cfg.mqUser.length() ? cfg.mqUser.c_str() : nullptr, cfg.mqPass.c_str())) {
        // Dazu eine große Meldung zum Broker und zurück: Zu große Pakete verschwinden sonst unbemerkt, die Anmeldung allein ist klein
        static bool zurueck;
        zurueck = false;
        std::vector<uint8_t> voll(1400, 'x');
        String tt = topic("test");
        probe.setBufferSize(1500);
        probe.setCallback([](char *, byte *, unsigned int n) { zurueck = n == 1400; });
        probe.subscribe(tt.c_str());
        probe.publish(tt.c_str(), voll.data(), voll.size());
        for (uint32_t los = millis(); !zurueck && millis() - los < 5000 && probe.loop();) delay(20);
        t = zurueck ? "ok: Der Tunnel steht, die Anmeldung am MQTT-Broker klappt, Daten gehen hin und zurück"
                    : "Fehler: Die Anmeldung am MQTT-Broker klappt, aber größere Datenpakete kommen nicht durch den Tunnel";
      } else t = "Fehler: Der Tunnel steht, aber der MQTT-Broker lehnt die Anmeldung ab (" + String(probe.state()) + ")";
      probe.disconnect();
    }
  } else if (millis() - testMs < 20000) return;
  else if (wgPeer) t = "Fehler: Der VPN-Server " + cfg.wgHost + " antwortet nicht. Zugang dort eingeschaltet, Datei aktuell?";
  else t = time(nullptr) < 1700000000 ? "Fehler: Die Uhrzeit fehlt noch, bitte gleich noch einmal" : "Fehler: VPN-Server nicht gefunden oder Datei ungültig";
  testMs = 0;
  testText = t;
  if (!fern()) tunnelAus(false);
}

static void mqttSchritt() {
  if (mqttNeu) {
    mqttNeu = false;
    netClient.stop();  // Last Will "offline" auf dem alten Topic
    tunnelAus();
    mqttVersuch = hookMs = hookCode = 0;
  }
  static bool fernAlt = false;
  if (!cfg.mqAn || cfg.mqHost.isEmpty() || !z.wlan || fernAlt != fern()) {
    fernAlt = fern();
    if (mqtt.connected()) netClient.stop();
    tunnelAus();
    mqttVersuch = hookMs = hookCode = 0;
    z.mqtt = false;
    return;
  }
  if (fernAlt && cfg.weg == WEBHOOK) return webhookSchritt();
  if (fernAlt && !tunnelSteht()) {
    static Dauer dTot;  // Gegenstelle 2 min stumm: neu aufbauen, vielleicht hat sie eine neue Adresse
    if (dTot.pruefen(wgCtx.netif, 120000)) tunnelAus();
    z.mqtt = false;
    return;
  }
  if (!mqtt.connected()) {
    z.mqtt = false;
    if (mqttVersuch && millis() - mqttVersuch < 15000) return;
    mqttVersuch = millis() | 1;
    mqtt.setServer(cfg.mqHost.c_str(), cfg.mqPort);
    String cid = "smartvwt6-" + id, st = topic("status");
    if (fernAlt && !tunnelMqtt()) {
      aus.print("#st MQTT durch den Tunnel nicht erreichbar\r");
      return;
    }
    bool ok = cfg.mqUser.length() ? mqtt.connect(cid.c_str(), cfg.mqUser.c_str(), cfg.mqPass.c_str(), st.c_str(), 0, true, "offline")
                                  : mqtt.connect(cid.c_str(), st.c_str(), 0, true, "offline");
    if (!ok) {
      aus.printf("#st MQTT %s:%u nicht erreichbar (%d)\r", cfg.mqHost.c_str(), cfg.mqPort, mqtt.state());
      return;
    }
    aus.printf("#st MQTT %s verbunden\r", cfg.mqHost.c_str());
    mqtt.publish(st.c_str(), "online", true);
    discovery();
    mqtt.subscribe(topic("+/set").c_str());
    mqtt.subscribe(st.c_str());
    mqttStand = bildStand = "";
  }
  z.mqtt = true;
  mqtt.loop();
  static uint32_t geprueft = 0;
  // höchstens 1x pro Sekunde (durch den Tunnel seltener, außer nach einem Befehl), sonst nur bei Änderung, spätestens jede Minute
  if (millis() - geprueft < (fernAlt && mqttStand.length() ? TUNNEL_TAKT : 1000)) return;
  geprueft = millis();
  String s = zustandJson(false);
  if (s != mqttStand || millis() - mqttGesendet > 60000) {
    if (mqtt.publish(topic("state").c_str(), s.c_str(), true)) mqttStand = s, mqttGesendet = millis();
  }
  // Standort nur neu melden, wenn der Bulli gut 30 m weiter steht: das GPS schwankt auch im Stand
  if (z.ortAn && z.breite && (!ortB || abs(z.breite - ortB) > 300 || abs(z.laenge - ortL) > 500)) {
    int32_t br = z.breite, la = z.laenge;
    if (mqtt.publish(topic("ort").c_str(), ortJson(br, la).c_str(), true)) ortB = br, ortL = la;
  }
  String b = bulliSvg(), tb = topic("bild");  // ~2 KB, gestreamt statt über den 1,3-KB-Puffer
  if (b != bildStand && mqtt.beginPublish(tb.c_str(), b.length(), true)) {
    mqtt.write((const uint8_t *)b.c_str(), b.length());
    if (mqtt.endPublish()) bildStand = b;
  }
}

// ---------- Web ----------
static bool erlaubt() {
  if (cfg.webPass.isEmpty() || server.authenticate(WEB_USER, cfg.webPass.c_str())) return true;
  server.requestAuthentication(BASIC_AUTH, NAME);
  return false;
}

// Befehle nur von der eigenen Seite: sonst könnte jede fremde Webseite im Heimnetz ein Formular hierher schicken.
// Ohne Origin (curl, Skripte) ist es kein Browser-Formular.
static bool eigeneSeite() {
  String o = server.header("Origin");
  if (o.isEmpty() || o == "http://" + server.hostHeader()) return true;
  server.send(403, "text/plain; charset=utf-8", "Fremde Seite");
  return false;
}

static void fehler(const char *text) { server.send(400, "text/plain; charset=utf-8", text); }

static bool erlaubteZeichen(const String &s, const char *extra) {
  for (char c : s)
    if (!isalnum((unsigned char)c) && !strchr(extra, c)) return false;
  return true;
}

static bool wgSchluessel(const String &s) { return s.length() == 44 && s[43] == '=' && erlaubteZeichen(s, "+/="); }

static bool zahl(const String &s, float &v) {
  char *e;
  v = strtof(s.c_str(), &e);
  return s.length() && !*e && isfinite(v);
}

static void webBefehl() {
  if (!erlaubt() || !eigeneSeite()) return;
  String a = server.arg("aktion"), w = server.arg("wert");
  float v = 0;  // leeres Feld ablehnen, sonst würde daraus 0 und damit der kleinste erlaubte Wert
  if ((a == "stufe" || a == "laufzeit" || a == "sperre" || a == "wlanaus") && !zahl(w, v)) return fehler("Zahl fehlt");
  if (a == "heizen") befehl_modus(HEIZEN);
  else if (a == "aus") befehl_modus(AUS);  // beendet auch Camping
  else if (a == "camping") {
    if (server.arg("landstrom") != "1") return fehler("Landstrom nicht bestätigt");
    befehl_camping(true);
  } else if (a == "stufe") z.campStufe = constrain((int)v, 1, 5);
  else if (a == "laufzeit") z.laufzeitMin = constrain((int)v, 10, 120);
  else if (a == "sperre") z.heizSperreUnter = constrain(v, 11.0f, 12.5f);
  else if (a == "wlanaus") z.wlanAusUnter = constrain(v, 11.5f, 13.0f);
  else if (a == "tank") {
    if (w != "70" && w != "80") return fehler("Tankgröße: 70 oder 80");
    z.tankGroesse = w.toInt();
  } else if (a == "ort") {
    if (w != "0" && w != "1") return fehler("Standort: 0 oder 1");
    z.ortAn = w == "1";
    prefs.putBool("ort", z.ortAn);
    mqttNeu = true;  // neu anmelden, damit HA die Entität bekommt oder verliert
  } else if (a == "verbrauch") {
    if (w != "0") return fehler("Nur 0 = zurücksetzen");
    verbrauchNull();
  } else if (a == "zeit") {
    String s = server.arg("start");
    if (s.length() != 5 || s[2] != ':') return fehler("Startzeit fehlt");
    if (!zahl(server.arg("temp"), v)) return fehler("Temperatur fehlt");
    z.zeit.min = constrain(s.toInt() * 60 + s.substring(3).toInt(), 0, 1439);
    z.zeit.tage = server.arg("tage").toInt() & 0x7F;
    z.zeit.an = server.arg("an") == "1";
    z.zeit.tempAn = server.arg("tempAn") == "1";
    z.zeit.temp = constrain(v, -20.0f, 15.0f);
    prefs.putBytes("zeit", &z.zeit, sizeof z.zeit);
  } else if (a == "wegtest") testMs = millis() | 1;
  else if (a == "bus") {
    busBis = w == "1" ? (millis() + BUS_FREI_MIN * 60000UL) | 1 : 0;
    busIp = IPAddress();
  } else return fehler("Unbekannte Aktion");
  server.send(200, "application/json", zustandJson(true));
}

static void webEinstellungen() {
  if (!erlaubt()) return;
  String o = "{";  // Passwörter verlassen das Gerät nie, nur ob eins gesetzt ist
  for (int i = 0; i < NETZE; i++) {
    jText(o, K_SSID[i], cfg.netz[i].ssid.c_str());
    jBool(o, (String(K_PASS[i]) + "Gesetzt").c_str(), cfg.netz[i].pass.length());
  }
  jBool(o, "mqAn", cfg.mqAn);
  jText(o, "mqHost", cfg.mqHost.c_str());
  jInt(o, "mqPort", cfg.mqPort);
  jText(o, "mqUser", cfg.mqUser.c_str());
  jBool(o, "mqPassGesetzt", cfg.mqPass.length());
  jText(o, "mqPrefix", cfg.mqPrefix.c_str());
  jText(o, "mqDisco", cfg.mqDisco.c_str());
  jInt(o, "weg", cfg.weg);
  jText(o, "wgZiel", cfg.wgKey.length() ? (cfg.wgIp + " über " + cfg.wgHost + ":" + cfg.wgPort).c_str() : "");
  jBool(o, "hookGesetzt", cfg.hook.length());
  jBool(o, "webPassGesetzt", cfg.webPass.length());
  jText(o, "apSsid", AP_SSID);
  jBool(o, "apStandard", cfg.apPass == AP_PASS_STANDARD);
  jText(o, "id", id.c_str());
  server.send(200, "application/json", jEnde(o));
}

// Formulare schicken nur ihre eigenen Felder. Leeres Passwortfeld = unverändert.
static void webSpeichern() {
  if (!erlaubt() || !eigeneSeite()) return;
  if (server.hasArg("ssid")) {
    for (int i = 0; i < NETZE; i++) {
      String s = server.arg(K_SSID[i]), p = server.arg(K_PASS[i]);
      if ((!i && s.isEmpty()) || s.length() > 32) return fehler("WLAN-Name: 1 bis 32 Zeichen");
      if (p.length() && (p.length() < 8 || p.length() > 63)) return fehler("WLAN-Passwort: 8 bis 63 Zeichen");
    }
    for (int i = 0; i < NETZE; i++) {
      if (!server.hasArg(K_SSID[i])) continue;  // fehlt das Feld ganz, bleibt das Netz. Leer = löschen.
      String s = server.arg(K_SSID[i]), p = server.arg(K_PASS[i]);
      if (s != cfg.netz[i].ssid || p.length()) cfg.netz[i].pass = p;  // neues Netz ohne Passwort = offenes Netz
      cfg.netz[i].ssid = s;
      prefs.putString(K_SSID[i], s);
      prefs.putString(K_PASS[i], cfg.netz[i].pass);
    }
    neuVerbinden = true;
  }
  if (server.hasArg("mqHost")) {
    String h = server.arg("mqHost"), u = server.arg("mqUser"), p = server.arg("mqPass");
    String pre = server.arg("mqPrefix"), dis = server.arg("mqDisco");
    long port = server.arg("mqPort").toInt();
    bool an = server.arg("mqAn") == "1";
    if (h.length() > 63 || !erlaubteZeichen(h, ".-")) return fehler("Broker: Name oder IP-Adresse");
    if (an && h.isEmpty()) return fehler("Broker fehlt");
    if (port < 1 || port > 65535) return fehler("Port: 1 bis 65535");
    if (u.length() > 63 || p.length() > 63) return fehler("Benutzer/Passwort: höchstens 63 Zeichen");
    if (pre.isEmpty() || pre.length() > 31 || !erlaubteZeichen(pre, "_-")) return fehler("Topic: 1 bis 31 Zeichen, nur a–z, 0–9, _ und -");
    if (cfg.weg == TUNNEL && !IPAddress().fromString(h)) return fehler("Für den WireGuard-Tunnel hier die IP-Adresse des Brokers eintragen");
    if (dis.isEmpty() || dis.length() > 31 || !erlaubteZeichen(dis, "_-")) return fehler("Discovery-Präfix: nur a–z, 0–9, _ und -");
    cfg.mqAn = an, cfg.mqHost = h, cfg.mqPort = port, cfg.mqUser = u, cfg.mqPrefix = pre, cfg.mqDisco = dis;
    if (p.length() || u.isEmpty()) cfg.mqPass = p;
    prefs.putBool("mqan", cfg.mqAn);
    prefs.putString("mqhost", cfg.mqHost);
    prefs.putUShort("mqport", cfg.mqPort);
    prefs.putString("mquser", cfg.mqUser);
    prefs.putString("mqpass", cfg.mqPass);
    prefs.putString("mqprefix", cfg.mqPrefix);
    prefs.putString("mqdisco", cfg.mqDisco);
    mqttNeu = true;
  }
  if (server.hasArg("weg")) {
    String key = server.arg("wgKey"), pub = server.arg("wgPub"), psk = server.arg("wgPsk"), ip = server.arg("wgIp"), host = server.arg("wgHost");
    String hook = server.arg("hook");
    long port = server.arg("wgPort").toInt(), weg = server.arg("weg").toInt();
    if (weg < DIREKT || weg > WEBHOOK) return fehler("Unbekannter Weg");
    if (weg == TUNNEL) {
      if (key.isEmpty() && cfg.wgKey.isEmpty()) return fehler("WireGuard-Datei fehlt");
      if (key.length() && (!wgSchluessel(key) || !wgSchluessel(pub) || (psk.length() && !wgSchluessel(psk)))) return fehler("WireGuard-Datei: Schlüssel ungültig");
      if (key.length() && !IPAddress().fromString(ip)) return fehler("WireGuard-Datei: IPv4-Adresse fehlt");
      if (key.length() && (host.isEmpty() || host.length() > 63 || !erlaubteZeichen(host, ".-") || port < 1 || port > 65535)) return fehler("WireGuard-Datei: Endpoint ungültig");
      if (!IPAddress().fromString(cfg.mqHost)) return fehler("Zuerst unter MQTT die IP-Adresse des Brokers eintragen, Namen gelten im Tunnel nicht");
    }
    if (weg == WEBHOOK && hook.isEmpty() && cfg.hook.isEmpty()) return fehler("Webhook-Adresse fehlt");
    if (hook.length() && (!hook.startsWith("https://") || hook.length() > 300 || !erlaubteZeichen(hook, ":/.-_~%?=&"))) return fehler("Webhook-Adresse: muss mit https:// beginnen");
    tunnelAus();  // die Bibliothek zeigt auf die alten Texte
    if (weg == TUNNEL && key.length()) cfg.wgKey = key, cfg.wgPub = pub, cfg.wgPsk = psk, cfg.wgIp = ip, cfg.wgHost = host, cfg.wgPort = port;
    if (weg == WEBHOOK && hook.length()) cfg.hook = hook;
    if (weg == DIREKT) cfg.wgKey = cfg.wgPub = cfg.wgPsk = cfg.wgIp = cfg.wgHost = cfg.hook = "";  // Aus = Zugänge löschen
    cfg.weg = weg;
    prefs.putUChar("weg", cfg.weg);
    prefs.putString("hook", cfg.hook);
    prefs.putString("wgkey", cfg.wgKey);
    prefs.putString("wgpub", cfg.wgPub);
    prefs.putString("wgpsk", cfg.wgPsk);
    prefs.putString("wgip", cfg.wgIp);
    prefs.putString("wghost", cfg.wgHost);
    prefs.putUShort("wgport", cfg.wgPort);
    mqttNeu = true;
  }
  if (server.hasArg("webPass") || server.hasArg("apPass")) {
    String w = server.arg("webPass"), ap = server.arg("apPass");
    if (w.length() && (w.length() < 4 || w.length() > 63)) return fehler("Web-Passwort: 4 bis 63 Zeichen");
    if (ap.length() && (ap.length() < 8 || ap.length() > 63)) return fehler("AP-Passwort: 8 bis 63 Zeichen");
    if (w.length() || server.arg("webPassWeg") == "1") cfg.webPass = w, prefs.putString("webpass", w);
    if (w.length()) ArduinoOTA.setPassword(w.c_str());  // bewusst einfach: Passwort ganz weg gilt fürs OTA erst nach Neustart
    if (ap.length()) cfg.apPass = ap, prefs.putString("appass", ap);  // gilt beim nächsten AP-Start
  }
  server.send(200, "text/plain; charset=utf-8", "Gespeichert");
}

static void webWlanSuche() {
  if (!erlaubt()) return;
  while (WiFi.scanComplete() == WIFI_SCAN_RUNNING) delay(20);  // die eigene Suche läuft gerade: ihr Ergebnis nehmen
  int n = sucht ? WiFi.scanComplete() : WiFi.scanNetworks();   // blockiert 2–4 s, nur diese Task
  String o = "[";
  for (int i = 0; i < n; i++) {
    if (WiFi.SSID(i).isEmpty()) continue;
    o += '{';
    jText(o, "ssid", WiFi.SSID(i).c_str());
    jInt(o, "rssi", WiFi.RSSI(i));
    jBool(o, "offen", WiFi.encryptionType(i) == WIFI_AUTH_OPEN);
    o.setCharAt(o.length() - 1, '}');
    o += ',';
  }
  if (!sucht) WiFi.scanDelete();
  if (o.length() > 1) o.setCharAt(o.length() - 1, ']');
  else o += ']';
  server.send(200, "application/json", o);
}

static void webStart() {
  server.on("/", HTTP_GET, [] {
    if (!erlaubt()) return;
    server.sendHeader("Cache-Control", "no-cache");
    server.send_P(200, "text/html; charset=utf-8", webSeite);
  });
  server.on("/api/zustand", HTTP_GET, [] {
    if (erlaubt()) server.send(200, "application/json", zustandJson(true));
  });
  server.on("/api/befehl", HTTP_POST, webBefehl);
  server.on("/api/bulli.svg", HTTP_GET, [] {
    if (erlaubt()) server.send(200, "image/svg+xml", bulliSvg());
  });
  server.on("/api/einstellungen", HTTP_GET, webEinstellungen);
  server.on("/api/einstellungen", HTTP_POST, webSpeichern);
  server.on("/api/wlan", HTTP_GET, webWlanSuche);
  server.onNotFound([] {  // Captive Portal: fremde Adressen im AP-Betrieb auf unsere Seite umleiten
    String ip = WiFi.softAPIP().toString();
    if (apAn && server.client().localIP() == WiFi.softAPIP() && server.hostHeader() != ip) {
      server.sendHeader("Location", "http://" + ip + "/");
      server.send(302, "text/plain", "");
    } else {
      server.send(404, "text/plain", "Nicht gefunden");
    }
  });
  static const char *kopf[] = {"Origin"};
  server.collectHeaders(kopf, 1);
  server.begin();
}

static void netzTask(void *) {
  WiFi.persistent(false);  // Zugangsdaten stehen in unseren Preferences, nicht doppelt im WLAN-NVS
  pinMode(LED_BUILTIN, OUTPUT);
  WiFi.setHostname(HOSTNAME);
  WiFi.mode(WIFI_STA);
  staWeg = millis();
  staVerbinden();
  webStart();
  busServer.begin();
  // OTA: pio run -e xiao_c6_ota -t upload. Passwort = Web-Passwort (ohne Web-Passwort ohne Schutz).
  ArduinoOTA.setHostname(HOSTNAME);
  if (cfg.webPass.length()) ArduinoOTA.setPassword(cfg.webPass.c_str());
  ArduinoOTA.onStart([] { aus.print("#st OTA-Update startet\r"); });
  ArduinoOTA.begin();
  mqtt.setBufferSize(1280);  // Discovery-Meldungen sind ~600 Byte
  mqtt.setCallback(mqttEmpfang);
  for (;;) {
    wlanSchritt();
    netzText();
    led();
    if (!wlanAus) {
      if (apAn) dns.processNextRequest();
      server.handleClient();
      mqttSchritt();
      testSchritt();
      busSchritt();
      // kein Update beim Heizen oder Camping: nach dem Neustart fehlte die eigene Laufzeitgrenze
      if (z.camp == CAMP_AUS && z.modus == AUS && !z.startet && !z.eigenerStart) ArduinoOTA.handle();
    }
    zSpeichern();
    vTaskDelay(pdMS_TO_TICKS(5));
  }
}

void netz_start() { xTaskCreatePinnedToCore(netzTask, "netz", 12288, nullptr, 1, nullptr, 0); }  // C6: nur Kern 0
