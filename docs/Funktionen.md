# Funktionen im Detail

[← Zurück zur Übersicht](../README.md)

- [Standheizung](#standheizung)
- [Zeitsteuerung](#zeitsteuerung)
- [Camping](#camping)
- [Fahrzeugstatus](#fahrzeugstatus)
- [Reichweite und Verbrauch](#reichweite-und-verbrauch)
- [Warnungen](#warnungen)
- [Standort](#standort)
- [Batterieschutz](#batterieschutz)
- [WLAN, Hotspot und Uhrzeit](#wlan-hotspot-und-uhrzeit)
- [Wann das Gerät von selbst sendet](#wann-das-gerät-von-selbst-sendet)
- [Welcher Tank ist drin?](#welcher-tank-ist-drin)

## Standheizung

> [!WARNING]
> Nie in Garagen oder geschlossenen Räumen heizen, die Abgase sind giftig. An der Tankstelle muss die Heizung aus sein. Zeitsteuerung dort vorher ausschalten.

- **Heizen und Aus** gehen per kurzem `0x5D3`-Schub, wie bei der Dachuhr. Danach übernimmt die angesteckte Dachuhr.
- **Laufzeit:** 10 bis 120 min. Sie ist eine harte Grenze für alles, was über das Gerät gestartet wurde. Für Starts an der Dachuhr oder per Fernbedienung gilt sie nicht.
- **Länger als die Dachuhr:** Die Dachuhr schaltet nach ihrer eigenen Laufzeit ab (ab Werk 30 min). Ist deine länger, startet das Gerät die Heizung nach etwa 3 s neu, bis deine Zeit um ist. Das macht es nur bei Starts über Weboberfläche, Home Assistant oder Zeitsteuerung und nur, wenn noch mindestens 3 min übrig sind.
- **Von Hand aus bleibt aus:** Schaltet jemand an der Dachuhr oder per Fernbedienung aus, startet nichts neu.
- **Heizsperre:** Unter einer einstellbaren Bordspannung startet die Heizung nicht (Standard 11,8 V). Ist der letzte Spannungswert älter als 1 min, weckt das Gerät vor dem Start den Bus mit einem TesterPresent an die Climatronic.
- **Aus nicht bestätigt:** Das Gerät versucht es bis zu fünfmal im Abstand von 1 min erneut.

## Zeitsteuerung

Ab Werk aus. Startet an gewählten Wochentagen zu einer festen Uhrzeit, mit der eingestellten Laufzeit.

- **Mit Temperaturcheck** heizt es nur, wenn es draußen kälter ist als die Grenze (Standard 6 °C). Dafür weckt das Gerät zur Startzeit den Bus mit einem einzelnen `0x5D3 00 00` (wie beim Ausschalten) und wartet bis zu 10 s auf die Außentemperatur `0x527`. Kommt keine, heizt es trotzdem.
- Bei Zündung an oder laufender Heizung passiert nichts.

## Camping

> [!WARNING]
> Camping hält eine Diagnosesitzung an der Climatronic offen. Der Bus bleibt die ganze Laufzeit wach und zieht Strom. Deshalb **nur mit Landstrom oder Ladegerät**. Die Weboberfläche fragt das vorher ab, der Schalter in Home Assistant **nicht**.

Die Heizung läuft, das Gebläse bleibt leise auf Stufe 1 bis 5. Das geht über den Diagnose-Stellgliedtest `0165` der Climatronic (`0x746` → `0x7B0`), die Vorgabe wird alle 110 s erneuert.

Camping endet bei Laufzeit-Ende, Unterspannung, echter Zündung oder wenn die Heizung von außen ausgeht.

## Fahrzeugstatus

- **Zustand:** Türen, Heckklappe, Fenster in %, Schloss, Licht, Zündung, Brenner, Pumpe und Gebläse
- **Werte:** Tank in Litern und Prozent, Kilometerstand, Kühlwasser, Außentemperatur, Bordspannung, bei Zündung an auch Motor- und Öltemperatur
- **Draufsicht:** der Bulli von oben als Bild. Offene Türen, Klappe und Fenster sind orange, das Schloss grün (zu) oder rot (auf). Das Bild gibt es in der Weboberfläche und als Bild-Entität in Home Assistant.

<p align="center"><img src="desktop.png" width="720" alt="Seite Fahrzeug am PC: Draufsicht, Werte und Zustände nebeneinander"></p>

Die [ganze Seite Fahrzeug am Handy](fahrzeug.png) als Bild (mit Testdaten).

Für die Prozentanzeige im Setup die Tankgröße wählen, siehe [Welcher Tank ist drin?](#welcher-tank-ist-drin)

## Reichweite und Verbrauch

Alle Werte liegen im Speicher des Geräts und bleiben nach Neustart, Update oder Stromausfall stehen. Neue Werte kommen, sobald der Bus wach ist.

- **Reichweite** und **Langzeitverbrauch** rechnet das Auto selbst, es sind die Werte aus dem Kombi. Die Reichweite kommt in 10-km-Schritten. Den Langzeitspeicher löscht das Auto nach etwa 100 Stunden Fahrzeit von allein.
- **Verbrauch seit Reset** zählt das Gerät aus den einzelnen Fahrten mit, auch der Kraftstoff im Stand zählt. Zurücksetzen geht auf der Seite Fahrzeug oder in Home Assistant. Nach einem Reset mitten in einer langen Fahrt springt der Wert auf den ersten Kilometern.

Geprüft mit einem Kombi, das in km und l/100 km anzeigt.

## Warnungen

Sie erscheinen in der Weboberfläche und in Home Assistant.

> [!IMPORTANT]
> Verlass dich nicht auf die Warnungen, es zählt das Kombi.

| Warnung | Wann | Geprüft? |
|---|---|---|
| Licht an ohne Zündung | nach 2 min | Signal am Auto geprüft, der Fehlerfall nicht |
| Lichtmaschine lädt nicht | Ladekontrolle leuchtet bei laufendem Motor 10 s | Signal am Auto geprüft, der Fehlerfall nicht |
| Öldruck, Kühlmittel fehlt, Motor zu heiß, Tank fast leer, Bordspannung zu niedrig | Bits aus einer VW-Beschreibung | nein, die Leuchten haben am Testauto nie gebrannt. Die Anzeige trägt deshalb den Zusatz „ungeprüft“. |

Nach dem Abstellen bleibt der letzte Stand stehen, bis die Zündung wieder an ist oder das Gerät neu startet.

## Standort

Ab Werk aus. Bei Autos mit Navi steht die GPS-Position auf dem Bus. Unter **Setup → Gerät** freigegeben, geht sie an Home Assistant, solange das Gerät im WLAN ist. Für unterwegs braucht es einen Hotspot und einen Weg nach Hause, siehe [Daten von unterwegs](Unterwegs.md). Sonst steht der Bulli in Home Assistant auf „nicht verfügbar“.

Die Weboberfläche zeigt die Position nicht an. Ausschalten löscht die letzte Position beim Broker.

## Batterieschutz

- Liegt die Bordspannung bei ausgeschalteter Heizung 60 s unter einer einstellbaren Schwelle (Standard 12,2 V), geht das WLAN aus. Erst 0,3 V darüber geht es wieder an.
- Es zählt der letzte Wert ohne laufende Heizung.
- Schläft der Bus, weckt ihn das Gerät alle 6 h kurz mit einem TesterPresent an die Climatronic und misst neu. Liegt der letzte Wert schon unter der Schwelle, lässt es den Bus schlafen.

## WLAN, Hotspot und Uhrzeit

- **WLANs:** bis zu drei, Zuhause geht immer vor.
- **Hotspot:** Ist 20 s lang kein gespeichertes WLAN erreichbar, öffnet das Gerät den Hotspot „Smart-VW-T6“. Ein Captive Portal öffnet die Seite von selbst. Im Hotspot-Betrieb sucht das Gerät jede Minute nach den WLANs, aber nur, solange niemand am Hotspot hängt.
- **Weboberfläche:** drei Seiten (Heizung, Fahrzeug, Setup). Sie läuft ohne Internet, auch im Hotspot.
- **Uhrzeit** kommt aus `0x5A1` vom Bus, im WLAN zusätzlich per NTP (`pool.ntp.org`). So kennt die Zeitsteuerung die Uhrzeit auch nach einem Neustart bei schlafendem Bus.

## Wann das Gerät von selbst sendet

Ohne Befehl geht nur in diesen Fällen etwas auf den Bus:

- um eine selbst gestartete Heizung nach der Laufzeit der Dachuhr wieder einzuschalten
- am Ende der eigenen Laufzeit
- bei aktiver Zeitsteuerung zur Startzeit
- nach 6 h Busruhe einmal kurz, um die Batteriespannung zu messen

Es sendet keine NM-Frames (Netzwerkmanagement), bricht ohne ACK nach 300 ms ab und wiederholt nicht endlos. Die Zündung (`0x575`) spielt es nur in kurzen Schüben von höchstens 0,65 s vor.

Zentralverriegelung, Schiebetüren und Fenster lassen sich über den Komfort-CAN **nicht** fernsteuern. Das Gerät zeigt nur ihren Zustand.

## Welcher Tank ist drin?

Der T6 Diesel hat ab Werk 70 l, gegen Aufpreis 80 l. So lässt es sich herausfinden (Angaben aus Foren, nicht von VW):

- **PR-Nummer** auf dem Fahrzeugdatenträger, dem Aufkleber vorn im Serviceheft: `2G0` = 70 l, `2G2` = 80 l. Sie steht nicht in jedem Heft.
- **Nach dem Volltanken** auf der Seite Fahrzeug nachsehen: Deutlich über 70 l heißt großer Tank.
