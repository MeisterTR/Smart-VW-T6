# Daten von unterwegs

[← Zurück zur Übersicht](../README.md)

- [Was du brauchst](#was-du-brauchst)
- [Welcher Weg passt?](#welcher-weg-passt)
- [WireGuard einrichten](#wireguard-einrichten)
- [Webhook einrichten](#webhook-einrichten)
- [Testen](#testen)

> [!NOTE]
> Neu in 0.10. Der WireGuard-Tunnel (wg-easy auf einem VPS) und der Wechsel in den Handy-Hotspot sind am Auto geprüft. Die FritzBox als Gegenstelle und der Webhook sind es noch nicht.

## Was du brauchst

Ab Werk meldet sich der Bulli nur aus dem Heim-WLAN. Für unterwegs braucht er zwei Dinge:

1. **Ein Netz:** Unter **Setup → WLAN** den Handy-Hotspot bei „Unterwegs 1“ eintragen. Er muss mit 2,4 GHz senden (beim iPhone „Kompatibilität maximieren“). Zuhause geht immer vor. Hängt das Gerät am Hotspot, sieht es alle 5 min nach, ob das Heim-WLAN wieder da ist.
2. **Einen Weg nach Hause:** unter **Setup → Daten von unterwegs** auswählen. Er gilt nur in den beiden Netzen „Unterwegs“, zu Hause bleibt es bei MQTT ohne Umweg.

## Welcher Weg passt?

| | WireGuard | Webhook |
|---|---|---|
| Geeignet für | FritzBox oder eigenen WireGuard-Server | Nabu Casa oder eigene Domain mit HTTPS |
| Zustand in HA | ja, alle 10 s | ja, jede Minute |
| Schalten aus HA | ja | nein, die Schalter bleiben ohne Wirkung |
| Einrichtung in HA | keine | eine Automation aus der Vorlage |
| Voraussetzung | Gegenstelle mit öffentlicher IPv4-Adresse | HA per HTTPS aus dem Internet erreichbar |

Beide Wege brauchen einen eingerichteten MQTT-Broker (**Setup → MQTT für Home Assistant**). Verbinde das Gerät zuerst einmal zu Hause, dabei legt es seine Entitäten in Home Assistant an.

## WireGuard einrichten

1. Einen eigenen Zugang nur für den Bulli anlegen und die `.conf`-Datei herunterladen. Dieselbe Datei nicht zusätzlich auf Handy oder Laptop benutzen, sonst werfen sich beide gegenseitig aus dem Tunnel.
   - *FritzBox:* Internet → Freigaben → VPN (WireGuard) → Verbindung hinzufügen → „Einzelgerät verbinden“, am Ende „Einstellungen herunterladen“. Die Namen können je nach FRITZ!OS leicht abweichen.
   - *wg-easy:* neuen Client anlegen und die Konfiguration herunterladen.
2. Unter **Setup → MQTT für Home Assistant** muss der Broker als **IP-Adresse** stehen, kein Name.
3. Unter **Setup → Daten von unterwegs** „WireGuard“ wählen, die Datei auswählen und speichern.

**Gut zu wissen**

- Durch den Tunnel geht nur MQTT zum Broker. Die Weboberfläche und das Update sind darüber nicht erreichbar.
- Der Tunnel spricht nur IPv4. Hat dein Anschluss keine öffentliche IPv4-Adresse (DS-Lite, CGNAT), nimm den Webhook oder einen WireGuard-Server mit fester Adresse.
- Wer den Zugang auf dem Server enger fassen will, erlaubt dem Bulli nur die Adresse und den Port des Brokers. Geht das Gerät verloren, den Zugang auf dem Server löschen.

## Webhook einrichten

1. Vorlage importieren: [![Vorlage in Home Assistant importieren](https://my.home-assistant.io/badges/blueprint_import.svg)](https://my.home-assistant.io/redirect/blueprint_import/?blueprint_url=https%3A%2F%2Fgithub.com%2FMeisterTR%2FSmart-VW-T6%2Fblob%2Fmain%2Fhomeassistant%2Funterwegs.yaml) oder [unterwegs.yaml](../homeassistant/unterwegs.yaml) von Hand nach `config/blueprints/automation/` legen.
2. Daraus eine Automation erstellen. Als Webhook-ID eine lange Zufallsfolge eintragen, mindestens 30 Zeichen. Sie wirkt wie ein Passwort.
3. Adresse holen:
   - *Nabu Casa:* Einstellungen → Home Assistant Cloud → Webhooks, die Automation einschalten und die Adresse kopieren (`https://hooks.nabu.casa/…`).
   - *Eigene Domain:* `https://deine-domain/api/webhook/<Webhook-ID>` mit einem Zertifikat einer bekannten Stelle, zum Beispiel Let's Encrypt.
4. Unter **Setup → Daten von unterwegs** „Webhook“ wählen, die Adresse einfügen und speichern.

**Gut zu wissen**

- Kommt 5 min nichts an, meldet die Automation den Bulli als getrennt. Die letzten Werte bleiben stehen.
- Home Assistant antwortet auch auf eine falsche Webhook-ID mit „200“. Steht in der Diagnose „gesendet“ und in HA ändert sich nichts, stimmt meist die ID nicht.
- Hat der Hotspot kein Internet, reagiert die Weboberfläche beim Senden bis zu 20 s lang nicht.

VPN-Schlüssel und Webhook-Adresse liegen unverschlüsselt im Speicher des Geräts, wie die WLAN-Passwörter. Die Weboberfläche gibt sie nicht wieder heraus. „Aus“ und Speichern löscht sie.

## Testen

Der Knopf **Verbindung testen** unter **Setup → Daten von unterwegs** prüft den gespeicherten Weg, auch von zu Hause aus:

- **WireGuard:** Das Gerät baut den Tunnel kurz auf, meldet sich hindurch am MQTT-Broker an und schickt eine größere Meldung hin und zurück.
- **Webhook:** Es schickt sofort eine Meldung und zeigt, ob die Adresse antwortet.

Steht der VPN-Server im selben Heimnetz (FritzBox), kann der Test von zu Hause scheitern, obwohl es unterwegs geht. Den Handy-Hotspot prüft der Knopf nicht mit.

Im Betrieb zeigt **Setup → Diagnose** den Stand in der Zeile „Unterwegs“.
