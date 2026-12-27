<p align="center">
  <img src="docs/banner.png" width="100%" alt="MeisterTR: Keine Probleme, sondern Lösungen.">
</p>

<p align="center">
  <img src="logo.svg" width="180" alt="Logo: Umriss eines VW T6 mit Flamme">
</p>

<h1 align="center">Smart VW T6</h1>

<p align="center">
  <b>Standheizung und Fahrzeugzustand im Browser und in Home Assistant.</b><br>
  Ein kleines WLAN-Modul für den VW T6, versteckt hinter der Abdeckung der Dachuhr.
</p>

<p align="center">
  <img src="https://img.shields.io/badge/Hardware-XIAO_ESP32--C6-555555" alt="Hardware: XIAO ESP32-C6">
  <img src="https://img.shields.io/badge/Home_Assistant-MQTT_Discovery-41BDF5" alt="Home Assistant: MQTT-Discovery">
  <img src="https://img.shields.io/badge/getestet_an-einem_T6_Multivan-FF7A2F" alt="Getestet an einem T6 Multivan">
  <a href="LICENSE"><img src="https://img.shields.io/badge/Lizenz-MIT-blue" alt="Lizenz: MIT"></a>
</p>

<p align="center">
  <a href="https://www.paypal.com/paypalme/MeisterTR"><img src="https://img.shields.io/badge/%E2%98%95_Buy_me_a_coffee-PayPal-FFB02E?style=for-the-badge" alt="Buy me a coffee über PayPal"></a>
</p>

<p align="center">
  <img src="docs/heizung.png" width="260" alt="Seite Heizung: Standheizung heizt, noch 18 von 30 Minuten, darunter Camping mit Gebläsestufe">
  &nbsp;
  <img src="docs/fahrzeug-kurz.png" width="260" alt="Seite Fahrzeug: Draufsicht mit offener Schiebetür und Fenster 24 % offen, darunter Kilometerstand, Tank, Reichweite und Verbrauch">
</p>

## Inhalt

**Auf dieser Seite**

- [Was es kann](#was-es-kann)
- [Sicherheit](#sicherheit)
- [Einbau: Abdeckung ab, anschließen, fertig](#einbau-abdeckung-ab-anschließen-fertig)
- [Passt es zu meinem Auto?](#passt-es-zu-meinem-auto)
- [In vier Schritten nachbauen](#in-vier-schritten-nachbauen)
- [So hängt alles zusammen](#so-hängt-alles-zusammen)
- [Kaffee ausgeben](#kaffee-ausgeben)
- [Lizenz](#lizenz)

**Ausführliche Anleitungen**

| Seite | Darum geht es |
|---|---|
| [Hardware und Einbau](docs/Einbau.md) | Teile, Verdrahtung, Einbau, erster Test, Fehlersuche |
| [Flashen und Einrichten](docs/Einrichtung.md) | Software aufspielen, WLAN, MQTT, Updates |
| [Funktionen im Detail](docs/Funktionen.md) | was jede Funktion genau macht und wo ihre Grenzen sind |
| [Daten von unterwegs](docs/Unterwegs.md) | Handy-Hotspot, WireGuard, Webhook |
| [Schnittstellen und Technik](docs/Schnittstellen.md) | Entitäten in Home Assistant, MQTT, HTTP |
| [Busprotokoll](docs/Busprotokoll.md) | alle entschlüsselten Nachrichten des Komfort-CAN |
| [Den Bus selbst mitlesen](mitschnitt/README.md) | Anleitung und Python-Skript |

## Was es kann

| | |
|---|---|
| **Standheizung** | ein- und ausschalten, Laufzeit 10 bis 120 min |
| **Zeitsteuerung** | feste Uhrzeit an gewählten Tagen, auf Wunsch nur bei Kälte |
| **Camping** | heizen mit leisem Gebläse in fünf Stufen, nur mit Landstrom |
| **Fahrzeug** | Türen, Fenster, Schloss, Tank, Kilometerstand, Reichweite, Verbrauch, Temperaturen, Bordspannung |
| **Warnungen** | zum Beispiel Licht an oder Lichtmaschine lädt nicht, teils noch ungeprüft |
| **Home Assistant** | erscheint von selbst, mit Schaltern, Sensoren und Bild (braucht einen MQTT-Broker) |
| **Unterwegs** | Daten über den Handy-Hotspot nach Hause, per WireGuard oder Webhook |
| **Batterieschutz** | schaltet das WLAN ab und verhindert den Heizungsstart, wenn die Spannung zu niedrig ist |

Die Weboberfläche läuft auf dem Gerät selbst, ohne Cloud, ohne Internet und auch ohne Home Assistant. Schloss, Schiebetüren und Fenster zeigt es nur an, fernsteuern lassen sie sich über diesen Bus nicht. Alle Einzelheiten stehen unter [Funktionen im Detail](docs/Funktionen.md).

## Sicherheit

> [!WARNING]
> **Das Gerät sendet auf den CAN-Bus des Fahrzeugs. Nutzung auf eigene Gefahr, ohne Gewähr.**
> - Falsche Nachrichten können Fehlerspeichereinträge auslösen, den Bus wachhalten und die Starterbatterie leeren.
> - **Nie in Garagen oder geschlossenen Räumen heizen**, die Abgase sind giftig. An der Tankstelle muss die Heizung aus sein. Das gilt auch für Zeitsteuerung und Fernstart.
> - Vor dem ersten Heizen mithören und vergleichen, ob die Werte stimmen.
> - **Camping nur mit Landstrom oder Ladegerät.** Die Weboberfläche fragt vorher nach, der Schalter in Home Assistant **nicht**.
> - Web-Passwort setzen und das Passwort des Hotspots ändern. Sonst kann jeder im WLAN die Heizung schalten.
> - Die Platine (XIAO) verträgt nur 5 V, nie direkt 12 V. In die Plus-Leitung gehört eine Sicherung.
> - Die Warnungen ersetzen nicht das Kombiinstrument.

Wann das Gerät von selbst etwas sendet, steht [hier](docs/Funktionen.md#wann-das-gerät-von-selbst-sendet).

## Einbau: Abdeckung ab, anschließen, fertig

Alles, was das Modul braucht, liegt an einem einzigen Stecker. Ist es am Tisch fertig gebaut, geht der Einbau schnell:

1. **Abdeckung vor der Dachuhr entfernen.** Sie ist nur geklipst.
2. **Modul anschließen.** Dahinter sitzt der Stecker mit den vier Leitungen der Dachuhr. Genau an diese vier kommt das Modul, Plus immer **über Sicherung und Step-down**:

   | Leitung | Farbe | Pin im Stecker |
   |---|---|---|
   | Plus (12 V, dauernd), nie direkt an die Platine | rot | 13 |
   | Minus (Masse) | braun | 14 |
   | CAN High | orange/grün | 1 |
   | CAN Low | orange/braun | 2 |

3. **Modul dahinter verstauen, Abdeckung wieder aufklipsen.** Von außen ist nichts zu sehen.

Die originale Dachuhr bleibt drin und funktioniert weiter. Mit einem Y-Adapter wird im Auto kein Kabel geschnitten, und der Rückbau geht genauso schnell. Mehr dazu: [Hardware und Einbau](docs/Einbau.md#einbau-im-auto).

## Passt es zu meinem Auto?

Getestet ist es an **einem** T6 Multivan Diesel mit Standheizung, Dachuhr, Climatronic und elektrischen Schiebetüren. Andere Baujahre und Ausstattungen können abweichen und sind nicht geprüft, auch T5 und T6.1 nicht.

So findest du es heraus: einbauen, erst nur mithören und prüfen, ob Türen, Schloss und Kilometerstand stimmen. Wie das geht, steht unter [Erster Test im Auto](docs/Einbau.md#erster-test-im-auto).

## In vier Schritten nachbauen

**Du brauchst:** Seeed XIAO ESP32-C6, CAN-Transceiver SN65HVD230, Step-down von 12 auf 5 V, 2,4-GHz-Antenne, 1-A-Sicherung und Y-Adapter für den Dachuhr-Stecker. Das [Gehäuse](docs/Einbau.md#gehäuse) gibt es zum Selberdrucken. Etwas Löten gehört dazu.

<p align="center">
  <a href="docs/Einbau.md#aufbau"><img src="docs/aufbau.png" width="640" alt="Zeichnung vom Aufbau: Step-down oben, XIAO ESP32-C6 in der Mitte, CAN-Modul unten, verbunden mit zwei 2er-Stiftleisten und zwei Kabeln"></a>
</p>

1. **Zusammenbauen:** erst den Transceiver [vorbereiten](docs/Einbau.md#transceiver-vorbereiten), dann alles wie in der Zeichnung verlöten → [Hardware](docs/Einbau.md#aufbau)
2. **Flashen** am Tisch per USB mit [PlatformIO](https://platformio.org/) → [Anleitung](docs/Einrichtung.md#flashen)

   ```powershell
   pio run -t upload --upload-port COMx
   ```
3. **Einrichten:** mit dem Hotspot „Smart-VW-T6“ verbinden (Passwort `smartvwt6`), `http://192.168.4.1` öffnen, WLAN und MQTT eintragen → [Anleitung](docs/Einrichtung.md#erster-start)
4. **Einbauen und testen** → [Einbau im Auto](docs/Einbau.md#einbau-im-auto)

## So hängt alles zusammen

```mermaid
flowchart TD
    CAN["Komfort-CAN im T6"] --- UHR["Dachuhr (bleibt drin)"]
    CAN <--> GW["Smart VW T6"]
    GW <-->|WLAN oder Hotspot| WEB["Handy, Browser"]
    GW <-->|zu Hause direkt| MQTT["MQTT-Broker"]
    GW <-.->|unterwegs per WireGuard| MQTT
    MQTT <--> HA["Home Assistant"]
    GW -.->|unterwegs per Webhook| HA
```

## Kaffee ausgeben

Smart VW T6 ist kostenlos und bleibt es. Wenn dir das Projekt hilft, freue ich mich über einen Kaffee:

[![Buy me a coffee über PayPal](https://img.shields.io/badge/%E2%98%95_Buy_me_a_coffee-PayPal-FFB02E?style=for-the-badge)](https://www.paypal.com/paypalme/MeisterTR)

## Lizenz

MIT, siehe [LICENSE](LICENSE). Den Tunnel macht die Bibliothek [esphome/wireguard](https://github.com/esphome-libs/wireguard) (BSD-3-Clause).

<sub>Die Bilder sind mit Testdaten am Schreibtisch entstanden, nicht im Auto.</sub>
