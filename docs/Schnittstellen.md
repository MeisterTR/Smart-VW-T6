# Schnittstellen und Technik

[← Zurück zur Übersicht](../README.md)

- [Home Assistant](#home-assistant)
- [HTTP-Schnittstelle](#http-schnittstelle)
- [Bus über WLAN](#bus-über-wlan)
- [Technik](#technik)

## Home Assistant

Per MQTT-Discovery erscheint das Gerät **„Smart VW T6“** mit:

- **Schaltern:** Standheizung, „Camping (nur mit Landstrom)“
- **Zahlen:** Gebläsestufe 1–5, Laufzeit 10–120 min
- **Sensoren:** Kühlwasser, Motortemperatur, Öltemperatur, Bordspannung, Außentemperatur, Warnungen als Text, Tank, Tankfüllstand in %, Reichweite, Verbrauch Langzeit, Verbrauch und Strecke seit Reset, Kilometerstand, Restlaufzeit, Fenster Fahrer und Beifahrer in %, Heizungszustand, Camping-Zustand, letzte Meldung, WLAN-Signal in dBm (Diagnose, geglättet, neu erst ab 5 dB Unterschied), IP-Adresse (Diagnose)
- **Binärsensoren:** Schloss, Türen gesamt und jede Tür einzeln, Fenster, Licht, Warnung, Zündung, Brenner, Pumpe, Verbindung, Bus wach
- **Taste:** Verbrauch zurücksetzen
- **Bild:** Draufsicht (SVG)
- **Standort**, falls im Setup freigegeben (`device_tracker`). Ausschalten löscht Entität und letzte Position beim Broker.

Auf der Geräteseite führt der Link „Besuchen“ direkt zur Weboberfläche.

Ohne Verbindung behalten Tank, Reichweite, Türen, Standort und die übrigen Fahrzeugwerte ihren letzten Stand. Wie alt er ist, zeigt „Verbindung“: Steht sie auf „Getrennt“, ist ihre letzte Änderung der letzte Kontakt. „Nicht verfügbar“ werden nur Schalter, Zahlen und Taste und was nur im Moment gilt: Heizung, Restlaufzeit, Brenner, Pumpe, Camping-Zustand, Zündung, Bus wach, WLAN-Signal und IP-Adresse.

### MQTT-Topics

Das Präfix ist einstellbar, Standard `smartvwt6`.

- Zustand als JSON auf `smartvwt6/state`, bei Änderung höchstens 1× pro Sekunde, sonst jede Minute.
- Verbindung auf `smartvwt6/status` (`online`/`offline`, Last Will).
- Draufsicht auf `smartvwt6/bild`, der Standort auf `smartvwt6/ort`, falls freigegeben.
- Befehle auf `smartvwt6/<heizung|camping|stufe|laufzeit>/set`, `PRESS` auf `smartvwt6/verbrauch/set` setzt den Verbrauch zurück.

> [!WARNING]
> `camping/set` fragt **nicht** nach Landstrom. Camping hält den Bus wach und leert ohne Ladegerät die Batterie.

## HTTP-Schnittstelle

Mit gesetztem Web-Passwort ist eine Anmeldung nötig (Benutzer `t6`).

| Aufruf | Zweck |
|---|---|
| `GET /api/zustand` | Zustand als JSON |
| `POST /api/befehl` | Befehl ausführen, siehe unten |
| `GET`/`POST /api/einstellungen` | WLANs, MQTT, Weg für unterwegs, Passwörter. Gespeicherte Passwörter, VPN-Schlüssel und die Webhook-Adresse gibt sie nie heraus. |
| `GET /api/wlan` | Netzsuche |
| `GET /api/bulli.svg` | Draufsicht |

Aktionen für `/api/befehl`, jeweils `aktion=…`, dazu bei Bedarf `wert=…`:

| `aktion` | `wert` und weitere Felder |
|---|---|
| `heizen`, `aus` | – |
| `camping` | nur mit `landstrom=1` |
| `stufe`, `laufzeit` | Gebläsestufe 1–5, Laufzeit 10–120 min |
| `sperre`, `wlanaus` | Heizsperre und Batterieschutz in Volt |
| `tank` | 70 oder 80 |
| `verbrauch` | 0 = zurücksetzen |
| `ort` | 1 oder 0, Standort an Home Assistant |
| `wegtest` | Weg für unterwegs testen, das Ergebnis steht im Zustand unter `wegtest` |
| `bus` | 1 oder 0, Bus über WLAN |
| `zeit` | `an` 1/0, `tage` Bitmaske Mo = 1 … So = 64, `start` HH:MM, `tempAn` 1/0, `temp` °C |

## Bus über WLAN

Unter **Setup → Diagnose** gibt man den Zugang für 60 min frei. Danach und nach jedem Neustart ist er wieder zu. Er gilt für das Gerät, das sich zuerst verbindet. Für ein anderes den Zugang schließen und neu freigeben.

Auf TCP-Port 3333 kommt dann derselbe Strom wie über USB:

- jeder Frame als SLCAN-Zeile (`t3E58…`), mit `\r` abgeschlossen
- eigene Sendungen als `#ich <zeile> ok|FEHLER`
- Meldungen als `#st …`

> [!CAUTION]
> Gesendete Zeilen gehen ungeprüft auf den Bus eines echten Autos. Nur im Stand, nur einzelne Nachrichten, nie `0x400` bis `0x43F` (Netzwerkmanagement).

Gesendete SLCAN-Zeilen (`tIIILDD…`) gehen auf den Bus, die Antwort kommt als `#tx <zeile> ok|FEHLER`. `s0`, `s1` und `s2` stellen die Abtastung um.

Das fertige Werkzeug zum Mitlesen und Speichern am PC liegt im Ordner [mitschnitt](../mitschnitt/README.md), per USB oder WLAN:

```powershell
python mitschnitt.py socket://smart-vw-t6.local:3333
```

## Technik

- **CAN:** 100 kbit/s mit 1 µs Raster: 1 + 7 + 2 Quanten, Abtastpunkt 80 %, sjw 2, dreifache Abtastung. Der TWAI des C6 läuft am 40-MHz-Quarz, der Treiber nimmt dafür brp 40.
- **Aufbau:** Die Steuer-Task (`src/main.cpp`) sendet als einzige auf dem Bus. Web, MQTT, OTA, der Bus-Zugang und die LED laufen in der Netz-Task (`src/netz.cpp`) und schicken nur Wünsche.
- **Speicher:** Einstellungen liegen im NVS (Namensraum `t6`). Die Weboberfläche (`web/index.html`) ist eine einzige Datei ohne externe Quellen und wird beim Bauen in den Flash gelegt.

Welche ID auf dem Bus was bedeutet, steht im [Busprotokoll](Busprotokoll.md).
