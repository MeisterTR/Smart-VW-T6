# Smart VW T6

<img src="logo.svg" width="160" alt="Logo: Umriss eines VW T6 mit Flamme">

Kleines WLAN-Gateway für den Komfort-CAN eines VW T6 Multivan. Es steuert die Standheizung, hält im Campingmodus das Gebläse leise und meldet den Fahrzeugzustand (Türen, Fenster, Schloss, Tank, Reichweite, Verbrauch, Kilometerstand, Temperaturen, Bordspannung) an eine Weboberfläche und per MQTT an Home Assistant.

Hardware: ein Seeed XIAO ESP32-C6 und ein CAN-Transceiver, versteckt hinter der Verkleidung am Stecker der Standheizungs-Dachuhr. Die originale Dachuhr bleibt drin.

> **Sicherheitshinweise, bitte zuerst lesen**
> - Das Gerät **sendet auf den CAN-Bus des Fahrzeugs**. Falsche Frames können Fehlerspeichereinträge auslösen, den Bus wachhalten und die Starterbatterie leeren. Nutzung auf eigene Gefahr, ohne Gewähr.
> - Die IDs und Abläufe sind an **einem** T6 Multivan (Komfort-CAN, 100 kbit/s) mitgeschnitten und getestet. Andere Baujahre und Ausstattungen können abweichen. Vor dem ersten Senden mithören und vergleichen.
> - **Camping** hält eine Diagnosesitzung an der Climatronic offen. Der Bus bleibt die ganze Laufzeit wach und zieht Strom. Deshalb nur mit Landstrom oder Ladegerät. Die Weboberfläche fragt das vorher ab, der Schalter in Home Assistant **nicht**.
> - Das Gerät sendet keine NM-Frames (Netzwerkmanagement), bricht ohne ACK nach 300 ms ab und wiederholt nicht endlos. Die Zündung (`0x575`) spielt es nur in kurzen Schüben von höchstens 0,65 s vor. Ohne Befehl sendet es nur, um eine selbst gestartete Heizung nach der Laufzeit der Dachuhr wieder einzuschalten, am Ende der eigenen Laufzeit, bei aktiver Zeitsteuerung zur Startzeit und nach 6 h Busruhe einmal kurz, um die Batteriespannung zu messen.
> - Zentralverriegelung, Schiebetüren und Fenster lassen sich über den Komfort-CAN **nicht** fernsteuern. Das Gerät zeigt nur ihren Zustand.
> - Ohne Web-Passwort kann jeder im WLAN die Heizung schalten. Web-Passwort setzen und das Standardpasswort des Hotspots ändern.

**Mehr dazu:**

- [Den Bus selbst mitlesen](mitschnitt/README.md): Anleitung und Python-Skript
- [Busprotokoll](docs/Busprotokoll.md): alle entschlüsselten Nachrichten des Komfort-CAN

## So sieht es aus

<p>
<img src="docs/heizung.png" width="260" alt="Seite Heizung: Standheizung heizt, noch 18 von 30 Minuten, darunter Camping mit Gebläsestufe">
<img src="docs/fahrzeug.png" width="260" alt="Seite Fahrzeug: Draufsicht mit offener Schiebetür rechts, Fahrerfenster 24 % offen, aufgeschlossen, darunter Kilometerstand, Tank, Reichweite, Verbrauch, Temperaturen, Bordspannung und Licht">
</p>
<img src="docs/desktop.png" width="800" alt="Seite Fahrzeug im breiten Browserfenster">

Die Bilder sind mit Testframes am Schreibtisch entstanden (Build-Flag `DEMO`, siehe unten), nicht im Auto.

## Was es kann

- **Standheizung:** Heizen und Aus per kurzem `0x5D3`-Schub wie die Dachuhr. Danach übernimmt die angesteckte Dachuhr. Eine eigene Laufzeit (10–120 min) gilt als harte Grenze, darunter liegt eine Heizsperre bei niedriger Bordspannung. Die Dachuhr schaltet nach ihrer eigenen Laufzeit ab (ab Werk 30 min). Ist die eingestellte länger, startet das Gerät die Heizung nach etwa 3 s neu, bis die eigene um ist. Das macht es nur bei Starts über App, Home Assistant oder Zeitsteuerung und nur, wenn noch mindestens 3 min übrig sind. Schaltet jemand an der Dachuhr oder per Fernbedienung aus, bleibt sie aus. Ist der letzte Spannungswert älter als 1 min, weckt das Gerät vor dem Start den Bus mit einem TesterPresent an die Climatronic. Wird ein Aus nicht bestätigt, versucht es das Gerät bis zu fünfmal im Abstand von 1 min erneut.
- **Zeitsteuerung:** Start an gewählten Wochentagen zu einer festen Uhrzeit, mit der eingestellten Laufzeit. Mit Temperaturcheck nur, wenn es draußen kälter ist als die Grenze (Standard 6 °C). Dafür weckt das Gerät zur Startzeit den Bus mit einem einzelnen `0x5D3 00 00` (wie beim Ausschalten) und wartet bis zu 10 s auf die Außentemperatur `0x527`. Kommt keine, heizt es trotzdem. Bei Zündung an oder laufender Heizung passiert nichts. Ab Werk aus.
- **Camping:** Die Heizung läuft, das Gebläse bleibt über den Diagnose-Stellgliedtest `0165` der Climatronic (`0x746` → `0x7B0`) auf Stufe 1–5. Die Vorgabe wird alle 110 s erneuert. Camping endet bei Laufzeit-Ende, Unterspannung, echter Zündung oder wenn die Heizung von außen ausgeht.
- **Status:** Türen, Heckklappe, Fenster in %, Schloss, Tank in Litern und Prozent (Tankgröße im Setup: 70 l Serie oder 80 l, siehe [Welcher Tank ist drin?](#welcher-tank-ist-drin)), Kilometerstand, Kühlwasser, Außentemperatur, Bordspannung, Licht, Zündung, Brenner, Pumpe und Gebläse. Bei Zündung an auch Motor- und Öltemperatur.
- **Reichweite und Verbrauch:** Alle Werte liegen im Speicher des Geräts und bleiben nach Neustart, Update oder Stromausfall stehen.
  - *Reichweite* und *Langzeitverbrauch* rechnet das Auto selbst, es sind die Werte aus dem Kombi. Die Reichweite kommt in 10-km-Schritten. Den Langzeitspeicher löscht das Auto nach etwa 100 Stunden Fahrzeit von allein.
  - *Verbrauch seit Reset* zählt das Gerät aus den einzelnen Fahrten mit, auch der Kraftstoff im Stand zählt. Zurücksetzen geht auf der Seite Fahrzeug oder in Home Assistant. Nach einem Reset mitten in einer langen Fahrt springt der Wert auf den ersten Kilometern.
  - Neue Werte kommen, sobald der Bus wach ist. Geprüft mit einem Kombi, das in km und l/100 km anzeigt.
- **Warnungen** in der Weboberfläche und in Home Assistant:
  - *Licht an ohne Zündung* nach 2 min und *Lichtmaschine lädt nicht*, wenn die Ladekontrolle bei laufendem Motor 10 s leuchtet. Beide Signale sind am Auto geprüft, der Fehlerfall selbst nicht.
  - *Öldruck, Kühlmittel fehlt, Motor zu heiß, Tank fast leer* und *Bordspannung zu niedrig* tragen den Zusatz „ungeprüft“: Die Bits stammen aus einer VW-Beschreibung, die Leuchten haben am Testauto nie gebrannt. **Verlass dich nicht darauf, es zählt das Kombi.**
  - Nach dem Abstellen bleibt der letzte Stand stehen, bis die Zündung wieder an ist oder das Gerät neu startet.
- **Standort** (ab Werk aus): Bei Autos mit Navi steht die GPS-Position auf dem Bus. Unter **Setup → Einstellungen** freigegeben, geht sie an Home Assistant, solange das Gerät im WLAN ist. Unterwegs braucht es dafür einen Hotspot und einen Weg nach Hause (siehe [Daten von unterwegs](#daten-von-unterwegs)), sonst steht der Bulli in HA auf „nicht verfügbar“. Die Weboberfläche zeigt die Position nicht an.
- **Draufsicht:** Der Bulli von oben als Bild. Offene Türen, Klappe und Fenster sind orange, das Schloss grün (zu) oder rot (auf). Das Bild gibt es in der Weboberfläche und als Bild-Entität in Home Assistant.
- **Weboberfläche** mit drei Seiten (Heizung und Camping, Fahrzeug, Setup), auf dem Handy einspaltig. Sie läuft ohne Internet, auch im Hotspot.
- **Home Assistant** per MQTT-Discovery, ohne Einrichtung in HA.
- **Unterwegs** (ab Werk aus): Bis zu drei WLANs, zum Beispiel Zuhause und der Handy-Hotspot. Von dort gehen die Daten per WireGuard oder per Webhook nach Hause, siehe [Daten von unterwegs](#daten-von-unterwegs).
- **Hotspot** „Smart-VW-T6“ (Passwort ab Werk **`smartvwt6`**, nach dem Einrichten ändern), wenn kein WLAN erreichbar ist. Ein Captive Portal öffnet die Seite von selbst.
- **Batterieschutz:** Liegt die Bordspannung bei ausgeschalteter Heizung 60 s unter einer einstellbaren Schwelle (Standard 12,2 V), geht das WLAN aus. Erst 0,3 V darüber geht es wieder an. Es zählt der letzte Wert ohne laufende Heizung. Schläft der Bus, weckt ihn das Gerät alle 6 h kurz mit einem TesterPresent an die Climatronic und misst neu. Liegt der letzte Wert schon unter der Schwelle, lässt es den Bus schlafen.
- **Uhrzeit** aus `0x5A1` vom Bus, im WLAN zusätzlich per NTP (`pool.ntp.org`). So kennt die Zeitsteuerung die Uhrzeit auch nach einem Neustart bei schlafendem Bus.
- **OTA-Update** übers WLAN.
- **Bus über WLAN:** derselbe SLCAN-Strom wie per USB über TCP, zum Mithören und Senden vom Laptop aus.
- **Status-LED.**

## Hardware

| Teil | Hinweis |
|---|---|
| Seeed XIAO ESP32-C6 | 4 MB Flash, u.FL-Buchse für eine externe Antenne |
| CAN-Transceiver SN65HVD230 (3,3 V) | **120-Ω-Abschluss vom Modul entfernen**, der Bus ist schon terminiert |
| Externe 2,4-GHz-Antenne (u.FL) | hinter Kunststoff verlegen, nicht unter Blech |
| Step-down 12 V → 5 V | mit kleinem Leerlaufstrom |
| Sicherung 1 A | in der Dauerplus-Leitung |
| Y-Adapter für den Dachuhr-Stecker | keine Kabel im Fahrzeug schneiden |

### Verdrahtung

| XIAO | Transceiver | Fahrzeug (Stecker der Dachuhr) |
|---|---|---|
| 3V3 | 3V3 | – |
| GND | GND | Pin 14 Masse (braun), zum Senden Pflicht |
| D4 (GPIO22) | CTX | – |
| D5 (GPIO23) | CRX | – |
| – | CANH | Pin 1 (orange/grün) |
| – | CANL | Pin 2 (orange/braun) |
| VBUS (5 V) | – | Pin 13 Dauerplus, über Sicherung und Step-down |

**Spannungen:** Der XIAO bekommt **5 V am Pin VBUS**, nie 12 V direkt. Von der Rückseite gesehen (USB-Buchse oben) ist das der oberste Pin links, darunter GND und 3V3. Das Pad **EN** in der Mitte der Rückseite ist der Reset des ESP32: nicht anschließen, auch nicht an EN vom Step-down. Der Pin 3V3 ist ein Ausgang mit **3,3 V** und versorgt nur den Transceiver (VCC/3V3 am Modul). Ob USB-Buchse und Pin VBUS über eine Diode getrennt sind, steht nicht im Seeed-Wiki. Solange das nicht geklärt ist: Step-down abklemmen, bevor ein USB-Kabel zum Laptop drankommt, oder per OTA flashen.

D6/D7 (GPIO16/17) sind absichtlich frei: Auf GPIO16 gibt der Bootloader beim Start sein Log aus, das ginge sonst auf den Bus.

Den Transceiver immer aus den echten Pins 3V3 und GND des XIAO versorgen, nie aus GPIOs. Beim Neustart sind die GPIOs offen, dann hinge der Transceiver ohne Masse am Bus.

Bei billigen SN65HVD230-Modulen liegt Rs (Pin 8) oft über 10 kΩ (R1) an GND. Dann schaltet der Sender beim Senden immer wieder ab. Abhilfe: R1 überbrücken, sodass Rs fest an GND liegt (High-Speed-Modus laut Datenblatt).

**Pin 5 prüfen:** Auf manchen als SN65HVD230 verkauften Modulen (hier „Hailege“) braucht der Chip an Pin 5 eine eigene Versorgung von 3,3 V, auf der Platine ist der Pin aber offen. Der Chip versorgt sich dann über CTX: Empfangen klappt, Senden gar nicht oder nur mit Aussetzern. Abhilfe: Pin 5 mit 3V3 am Modul verbinden. Vorher messen, denn beim echten SN65HVD230 ist Pin 5 ein Ausgang (Vref) und darf nicht gebrückt werden: Dort liegen fest rund 1,65 V an. Beim anderen Typ sind es rund 2 V, die beim Senden (CTX low) auf 0 V zusammenbrechen.

**Antenne:** Die Firmware schaltet beim Start auf die u.FL-Buchse (GPIO3 LOW, GPIO14 HIGH). Für einen Test am Tisch ohne Außenantenne mit `-D ANTENNE_EXTERN=0` bauen.

**Status-LED** (gelbe LED auf dem XIAO): Alle 3 s blitzt sie 1× im WLAN, 2× im Hotspot und 3×, wenn das WLAN wegen Unterspannung aus ist. Solange auf dem Bus gesendet wird, leuchtet sie dauerhaft. Ist es verkehrt herum, mit `-D LED_AN=HIGH` bauen.

## Bauen und Flashen

[PlatformIO](https://platformio.org/) mit der Plattform pioarduino (Arduino-Core 3.3.8), fest auf eine Version.

Das Projekt nutzt einen eigenen PlatformIO-Ordner (`core_dir = ~/.platformio-pioarduino`). Sonst überschreiben sich pioarduino und ältere `espressif32`-Projekte in `~/.platformio/packages` gegenseitig Framework und esptool.

```powershell
pio run -t upload --upload-port COMx
```

**Update übers WLAN:** Das Passwort ist das Web-Passwort.

```powershell
$env:SMART_VW_T6_PASS = 'web-passwort'
pio run -e xiao_c6_ota -t upload
```

Während Heizung oder Camping laufen, nimmt das Gerät kein Update an: Nach dem Neustart fehlte die eigene Laufzeitgrenze, und die Diagnosesitzung bräche ab.

**Selbsttest:** Er prüft die Dekodierung mit echten Frames aus Mitschnitten, dazu ISO-TP, SLCAN und den Zeitgeber.

```powershell
$env:PLATFORMIO_BUILD_FLAGS = '-DSELBSTTEST'; pio run -t upload --upload-port COMx; Remove-Item Env:PLATFORMIO_BUILD_FLAGS
```

Danach den USB-Port öffnen (z. B. `pio device monitor`). Das Gerät wartet bis zu 30 s auf den Monitor und meldet dann `SELBSTTEST ok`.

**Stellschrauben:** Die Gebläsewerte der Campingstufen stehen in `CAMP_WERT` (`src/main.cpp`), dazu die Build-Flags `ANTENNE_EXTERN` und `LED_AN` (siehe oben). `DEMO` speist echte Beispiel-Frames intern in die Dekodierung ein, für Screenshots ohne Auto. Auf den Bus geht dabei nichts, nach den Bildern wieder normal flashen. Bauen unter PowerShell mit `$env:PLATFORMIO_BUILD_FLAGS="-D DEMO"` vor `pio run`.

## Einrichtung

1. Ohne gespeichertes WLAN öffnet das Gerät den Hotspot **„Smart-VW-T6“** mit dem Passwort **`smartvwt6`**. Das Passwort steht hier öffentlich, deshalb nach dem Einrichten unter **Setup → Zugang** ein eigenes setzen und aufs Etikett schreiben. Über USB meldet das Gerät seinen Netzstand ebenfalls: `#st Netz Smart VW T6 …: AP Smart-VW-T6, Passwort …`.
2. Mit dem Hotspot verbinden, `http://192.168.4.1` öffnen und unter **Setup → WLAN** das Heim-WLAN eintragen (Netzsuche hilft).
3. Danach ist die Seite unter `http://smart-vw-t6.local` erreichbar (oder über die IP-Adresse aus dem Router).
4. Unter **Setup → Zugang** ein Web-Passwort setzen (Benutzer `t6`). Es gilt auch für das OTA-Update.
5. Unter **Setup → Home Assistant** den MQTT-Broker eintragen.

Ist 20 s lang kein gespeichertes WLAN erreichbar, geht der Hotspot wieder auf. Im Hotspot-Betrieb sucht das Gerät jede Minute nach den WLANs, aber nur, solange niemand am Hotspot hängt.

### Daten von unterwegs

> Neu in 0.10. Der WireGuard-Tunnel ist am Auto geprüft (wg-easy auf einem VPS). Der Wechsel in den Handy-Hotspot, die FritzBox als Gegenstelle und der Webhook sind es noch nicht.

Ohne diesen Abschnitt meldet sich der Bulli nur aus dem Heim-WLAN. Für unterwegs braucht er zwei Dinge:

1. **Ein Netz:** Unter **Setup → WLAN** den Handy-Hotspot bei „Unterwegs 1“ eintragen. Er muss mit 2,4 GHz senden (beim iPhone „Kompatibilität maximieren“). Zuhause geht immer vor. Hängt das Gerät am Hotspot, sieht es alle 5 min nach, ob das Heim-WLAN wieder da ist.
2. **Einen Weg nach Hause:** unter **Setup → Daten von unterwegs** auswählen. Er gilt nur in den beiden Netzen „Unterwegs“, zu Hause bleibt es bei MQTT ohne Umweg.

| | WireGuard | Webhook |
|---|---|---|
| Geeignet für | FritzBox oder eigenen WireGuard-Server | Nabu Casa oder eigene Domain mit HTTPS |
| Zustand in HA | ja, alle 10 s | ja, jede Minute |
| Schalten aus HA | ja | nein, die Schalter bleiben ohne Wirkung |
| Einrichtung in HA | keine | eine Automation aus der Vorlage |
| Voraussetzung | Gegenstelle mit öffentlicher IPv4-Adresse | HA per HTTPS aus dem Internet erreichbar |

Beide Wege brauchen einen eingerichteten MQTT-Broker (Setup → MQTT). Verbinde das Gerät zuerst einmal zu Hause, dabei legt es seine Entitäten in HA an. Der Knopf **Verbindung testen** prüft den gespeicherten Weg auch von zu Hause aus: Er baut den Tunnel kurz auf und meldet sich hindurch am MQTT-Broker an, oder er schickt den Webhook sofort. Steht der VPN-Server im selben Heimnetz (FritzBox), kann der Test von zu Hause scheitern, obwohl es unterwegs geht. Im Betrieb zeigt **Setup → Diagnose** den Stand in der Zeile „Unterwegs“.

**WireGuard**

1. Einen eigenen Zugang nur für den Bulli anlegen und die `.conf`-Datei herunterladen. Dieselbe Datei nicht zusätzlich auf Handy oder Laptop benutzen, sonst werfen sich beide gegenseitig aus dem Tunnel.
   - *FritzBox:* Internet → Freigaben → VPN (WireGuard) → Verbindung hinzufügen → „Einzelgerät verbinden“, am Ende „Einstellungen herunterladen“. Die Namen können je nach FRITZ!OS leicht abweichen.
   - *wg-easy:* neuen Client anlegen und die Konfiguration herunterladen.
2. Unter **Setup → MQTT** muss der Broker als **IP-Adresse** stehen, kein Name.
3. Unter **Setup → Daten von unterwegs** „WireGuard“ wählen, die Datei auswählen und speichern.

- Durch den Tunnel geht nur MQTT zum Broker. Die Weboberfläche und das Update sind darüber nicht erreichbar.
- Der Tunnel spricht nur IPv4. Hat dein Anschluss keine öffentliche IPv4-Adresse (DS-Lite, CGNAT), nimm den Webhook oder einen WireGuard-Server mit fester Adresse.
- Wer den Zugang auf dem Server enger fassen will, erlaubt dem Bulli nur die Adresse und den Port des Brokers. Geht das Gerät verloren, den Zugang auf dem Server löschen.

**Webhook**

1. Vorlage importieren: [![Vorlage in Home Assistant importieren](https://my.home-assistant.io/badges/blueprint_import.svg)](https://my.home-assistant.io/redirect/blueprint_import/?blueprint_url=https%3A%2F%2Fgithub.com%2FMeisterTR%2FSmart-VW-T6%2Fblob%2Fmain%2Fhomeassistant%2Funterwegs.yaml) oder [unterwegs.yaml](homeassistant/unterwegs.yaml) von Hand nach `config/blueprints/automation/` legen.
2. Daraus eine Automation erstellen. Als Webhook-ID eine lange Zufallsfolge eintragen, mindestens 30 Zeichen. Sie wirkt wie ein Passwort.
3. Adresse holen:
   - *Nabu Casa:* Einstellungen → Home Assistant Cloud → Webhooks, die Automation einschalten und die Adresse kopieren (`https://hooks.nabu.casa/…`).
   - *Eigene Domain:* `https://deine-domain/api/webhook/<Webhook-ID>` mit einem Zertifikat einer bekannten Stelle, zum Beispiel Let's Encrypt.
4. Unter **Setup → Daten von unterwegs** „Webhook“ wählen, die Adresse einfügen und speichern.

- Kommt 5 min nichts an, setzt die Automation den Bulli auf „nicht verfügbar“.
- Home Assistant antwortet auch auf eine falsche Webhook-ID mit „200“. Steht in der Diagnose „gesendet“ und in HA ändert sich nichts, stimmt meist die ID nicht.
- Hat der Hotspot kein Internet, reagiert die Weboberfläche beim Senden bis zu 20 s lang nicht.

VPN-Schlüssel und Webhook-Adresse liegen unverschlüsselt im Speicher des Geräts, wie die WLAN-Passwörter. Die Weboberfläche gibt sie nicht wieder heraus. „Aus“ und Speichern löscht sie.

### Welcher Tank ist drin?

Der T6 Diesel hat ab Werk 70 l, gegen Aufpreis 80 l. So lässt es sich herausfinden (Angaben aus Foren, nicht von VW):

- **PR-Nummer** auf dem Fahrzeugdatenträger, dem Aufkleber vorn im Serviceheft: `2G0` = 70 l, `2G2` = 80 l. Sie steht nicht in jedem Heft.
- **Nach dem Volltanken** auf der Seite Fahrzeug nachsehen: Deutlich über 70 l heißt großer Tank.

## Home Assistant

Per MQTT-Discovery erscheint das Gerät **„Smart VW T6“** mit:

- **Schaltern:** Standheizung, „Camping (nur mit Landstrom)“
- **Zahlen:** Gebläsestufe 1–5, Laufzeit 10–120 min
- **Sensoren:** Kühlwasser, Motortemperatur, Öltemperatur, Bordspannung, Außentemperatur, Warnungen als Text, Tank, Tankfüllstand in %, Reichweite, Verbrauch Langzeit, Verbrauch und Strecke seit Reset, Kilometerstand, Restlaufzeit, Fenster Fahrer und Beifahrer in %, Heizungszustand, Camping-Zustand, letzte Meldung, WLAN-Signal in dBm (Diagnose, geglättet, neu erst ab 5 dB Unterschied), IP-Adresse (Diagnose)
- **Binärsensoren:** Schloss, Türen gesamt und jede Tür einzeln, Fenster, Licht, Warnung, Zündung, Brenner, Pumpe, Bus wach
- **Taste:** Verbrauch zurücksetzen
- **Bild:** Draufsicht (SVG)
- **Standort**, falls im Setup freigegeben (`device_tracker`). Ausschalten löscht Entität und letzte Position beim Broker.

Auf der Geräteseite führt der Link „Besuchen“ direkt zur Weboberfläche.

Topics (Präfix einstellbar, Standard `smartvwt6`):

- Zustand als JSON auf `smartvwt6/state`, bei Änderung höchstens 1× pro Sekunde, sonst jede Minute.
- Verfügbarkeit auf `smartvwt6/status` (Last Will).
- Draufsicht auf `smartvwt6/bild`.
- Befehle auf `smartvwt6/<heizung|camping|stufe|laufzeit>/set`, `PRESS` auf `smartvwt6/verbrauch/set` setzt den Verbrauch zurück.

## Bus über WLAN

Unter **Setup → Diagnose** gibt man den Zugang für 60 min frei. Danach und nach jedem Neustart ist er wieder zu. Er gilt für das Gerät, das sich zuerst verbindet. Für ein anderes den Zugang schließen und neu freigeben.

Auf TCP-Port 3333 kommt dann derselbe Strom wie über USB:

- jeder Frame als SLCAN-Zeile (`t3E58…`), mit `\r` abgeschlossen
- eigene Sendungen als `#ich <zeile> ok|FEHLER`
- Meldungen als `#st …`

Gesendete SLCAN-Zeilen (`tIIILDD…`) gehen auf den Bus, die Antwort kommt als `#tx <zeile> ok|FEHLER`. `s0`, `s1` und `s2` stellen die Abtastung um.

Das fertige Werkzeug zum Mitlesen und Speichern am PC liegt im Ordner [mitschnitt](mitschnitt/README.md), per USB oder WLAN:

```powershell
python mitschnitt.py socket://smart-vw-t6.local:3333
```

## Schnittstelle

| Aufruf | Zweck |
|---|---|
| `GET /api/zustand` | Zustand als JSON |
| `POST /api/befehl` | `aktion` = `heizen`, `aus`, `camping` (nur mit `landstrom=1`), `stufe`, `laufzeit`, `sperre`, `wlanaus`, `tank` (`wert` 70/80), `verbrauch` (`wert` 0 = zurücksetzen), `ort` (`wert` 1/0, Standort an HA), `wegtest` (Weg für unterwegs testen, Ergebnis im Zustand unter `wegtest`), `bus` (`wert` 1/0), `zeit` (`an` 1/0, `tage` Bitmaske Mo = 1 … So = 64, `start` HH:MM, `tempAn` 1/0, `temp` °C) |
| `GET`/`POST /api/einstellungen` | WLANs, MQTT, Weg für unterwegs, Passwörter. Gespeicherte Passwörter, VPN-Schlüssel und die Webhook-Adresse gibt sie nie heraus. |
| `GET /api/wlan` | Netzsuche |
| `GET /api/bulli.svg` | Draufsicht |

## Technik

- **CAN:** 100 kbit/s mit 1 µs Raster: 1 + 7 + 2 Quanten, Abtastpunkt 80 %, sjw 2, dreifache Abtastung. Der TWAI des C6 läuft am 40-MHz-Quarz, der Treiber nimmt dafür brp 40.
- **Aufbau:** Die Steuer-Task (`src/main.cpp`) sendet als einzige auf dem Bus. Web, MQTT, OTA, der Bus-Zugang und die LED laufen in der Netz-Task (`src/netz.cpp`) und schicken nur Wünsche.
- **Speicher:** Einstellungen liegen im NVS (Namensraum `t6`). Die Weboberfläche (`web/index.html`) ist eine einzige Datei ohne externe Quellen und wird beim Bauen in den Flash gelegt.

- **Busprotokoll:** Welche ID was bedeutet, mit Umrechnung und Sicherheit der Angabe, steht in [docs/Busprotokoll.md](docs/Busprotokoll.md).

## Lizenz

MIT, siehe [LICENSE](LICENSE). Den Tunnel macht die Bibliothek [esphome/wireguard](https://github.com/esphome-libs/wireguard) (BSD-3-Clause). Nutzung auf eigene Gefahr, ohne Gewähr (siehe Sicherheitshinweise oben).
