# Hardware und Einbau

[← Zurück zur Übersicht](../README.md)

- [Teile](#teile)
- [Verdrahtung](#verdrahtung)
- [Aufbau](#aufbau)
- [Gehäuse](#gehäuse)
- [Spannungen](#spannungen)
- [Transceiver vorbereiten](#transceiver-vorbereiten)
- [Einbau im Auto](#einbau-im-auto)
- [Erster Test im Auto](#erster-test-im-auto)
- [Wenn etwas nicht geht](#wenn-etwas-nicht-geht)
- [Antenne](#antenne)
- [Status-LED](#status-led)

## Teile

| Teil | Hinweis |
|---|---|
| Seeed XIAO ESP32-C6 | 4 MB Flash, u.FL-Buchse für eine externe Antenne |
| CAN-Transceiver SN65HVD230 (3,3 V) | braucht etwas Vorarbeit, siehe [Transceiver vorbereiten](#transceiver-vorbereiten) |
| Externe 2,4-GHz-Antenne (u.FL) | hinter Kunststoff verlegen, nicht unter Blech |
| Step-down 12 V → 5 V | mit kleinem Leerlaufstrom |
| Sicherung 1 A | in der Dauerplus-Leitung |
| Y-Adapter für den Dachuhr-Stecker | keine Kabel im Fahrzeug schneiden |

## Verdrahtung

Zum Auto gehen nur **vier Leitungen**, alle liegen am Stecker der Standheizungs-Dachuhr: Dauerplus, Masse, CANH und CANL. Die Dachuhr bleibt über den Y-Adapter angesteckt.

| XIAO | Transceiver | Fahrzeug (Stecker der Dachuhr) |
|---|---|---|
| 3V3 | 3V3 | – |
| GND | GND | Pin 14 Masse (braun), zum Senden Pflicht |
| D4 (GPIO22) | CTX | – |
| D5 (GPIO23) | CRX | – |
| – | CANH | Pin 1 (orange/grün) |
| – | CANL | Pin 2 (orange/braun) |
| VBUS (5 V) | – | Pin 13 Dauerplus (rot), über Sicherung und Step-down |

D6/D7 (GPIO16/17) sind absichtlich frei: Auf GPIO16 gibt der Bootloader beim Start sein Log aus, das ginge sonst auf den Bus.

## Aufbau

Die drei Platinen sitzen übereinander: oben der Step-down, in der Mitte der XIAO, unten das CAN-Modul. Zwei kurze Stiftleisten halten alles zusammen, dazu kommen zwei Kabel.

<p align="center">
  <img src="aufbau.png" width="800" alt="Zeichnung: Step-down oben, XIAO ESP32-C6 in der Mitte, CAN-Modul unten. Eine 2er-Stiftleiste verbindet VO+ mit VBUS und GND mit GND, eine zweite CTX mit D4 und CRX mit D5. Zwei Kabel gehen vom CAN-Modul an 3V3 und GND.">
</p>

- **Step-down auf dem XIAO:** Bauteile nach oben, VO+ auf VBUS, GND auf GND. **Nur diese zwei Stifte einsetzen:** Genau über dem 3V3-Pin liegt IN+ mit 12 V. Etwa 4 mm Abstand lassen, sonst stößt die Platine an die USB-Buchse.
- **CAN-Modul unter dem XIAO:** Bauteile nach oben, also zum XIAO hin. CTX sitzt dann genau unter D4 und CRX unter D5. Auch hier nur zwei Stifte.
- **Zwei Kabel** vom CAN-Modul: 3V3 an 3V3 und GND an GND.

Das passt so für das CAN-Modul mit sechs Löchern in einer Reihe (3V3, GND, CTX, CRX, CANH, CANL) und den kleinen Step-down mit EN, IN+, GND, VO+ an einer Kante. Bei anderen Modulen zählt der Aufdruck.

## Gehäuse

Zum Selberdrucken, zwei Teile für den Aufbau oben, zusammen etwa 23 × 25 mm groß. GitHub zeigt sie beim Anklicken in 3D:

- [Unterteil.stl](../gehaeuse/Unterteil.stl): 17 mm hoch, mit Öffnungen an zwei Seiten
- [Deckel.stl](../gehaeuse/Deckel.stl): mit Lüftungsschlitzen

Beide liegen schon richtig zum Drucken, Stützen braucht es nicht. Bewährt: PETG mit 0,16 mm Schichthöhe. PLA wird im Sommer im Auto weich.

## Spannungen

> [!CAUTION]
> Der XIAO bekommt **5 V am Pin VBUS**, nie 12 V direkt. Den Step-down vor dem Anschließen einstellen und nachmessen.

- **VBUS:** von der Rückseite gesehen (USB-Buchse oben) der oberste Pin links, darunter GND und 3V3.
- **3V3** ist ein Ausgang mit 3,3 V und versorgt nur den Transceiver (VCC/3V3 am Modul).
- **EN** in der Mitte der Rückseite ist der Reset des ESP32: nicht anschließen, auch nicht an EN vom Step-down.
- **USB und 12 V nicht gleichzeitig:** Ob USB-Buchse und Pin VBUS über eine Diode getrennt sind, steht nicht im Seeed-Wiki. Solange das nicht geklärt ist, den Step-down abklemmen, bevor ein USB-Kabel zum Laptop drankommt, oder übers WLAN flashen.
- **Transceiver** immer aus den echten Pins 3V3 und GND des XIAO versorgen, nie aus GPIOs. Beim Neustart sind die GPIOs offen, dann hinge der Transceiver ohne Masse am Bus.

## Transceiver vorbereiten

Drei Dinge an billigen SN65HVD230-Modulen, **bevor** sie ans Auto kommen:

1. **Abschlusswiderstand entfernen.** Der 120-Ω-Widerstand auf dem Modul muss weg, der Bus im Auto ist schon terminiert.
2. **R1 überbrücken.** Oft liegt Rs (Pin 8) über 10 kΩ (R1) an GND. Dann schaltet der Sender beim Senden immer wieder ab. Mit überbrücktem R1 liegt Rs fest an GND (High-Speed-Modus laut Datenblatt).
3. **Pin 5 messen.** Auf manchen als SN65HVD230 verkauften Modulen (hier „Hailege“) sitzt ein anderer Chip, der an Pin 5 eine eigene Versorgung braucht. Auf der Platine ist der Pin aber offen. Der Chip versorgt sich dann über CTX: Empfangen klappt, Senden gar nicht oder nur mit Aussetzern.

| Messung an Pin 5 | Chip | Was tun |
|---|---|---|
| fest rund 1,65 V | echter SN65HVD230, Pin 5 ist ein Ausgang (Vref) | **nicht brücken** |
| rund 2 V, beim Senden (CTX low) bricht sie auf 0 V zusammen | anderer Typ | Pin 5 mit 3V3 am Modul verbinden |

## Einbau im Auto

Vorher am Tisch fertig machen: Transceiver vorbereiten, alles verlöten, [flashen](Einrichtung.md#flashen) und das Heim-WLAN eintragen. Dann ist der Einbau kurz:

1. **Abdeckung vor der Dachuhr entfernen.** Sie ist nur geklipst.
2. **Stecker der Dachuhr suchen.** Er sitzt dahinter und hat vier Leitungen. An genau diese vier kommt das Modul:

   | Leitung | Farbe | Pin | kommt an |
   |---|---|---|---|
   | Plus (12 V, dauernd) | rot | 13 | Sicherung, dann Step-down |
   | Minus (Masse) | braun | 14 | Masse von Step-down und XIAO |
   | CAN High | orange/grün | 1 | CANH am Transceiver |
   | CAN Low | orange/braun | 2 | CANL am Transceiver |

   Mit dem Y-Adapter bleibt die Dachuhr angesteckt, und im Auto wird kein Kabel geschnitten. Vor dem Anschließen Plus und Minus nachmessen.
3. **Modul und Antenne hinter der Abdeckung verstauen.** Das Modul in das [Gehäuse](#gehäuse) setzen, damit nichts an Metall kommt. Die Antenne hinter Kunststoff legen, nicht unter Blech.
4. **Abdeckung wieder aufklipsen.** Von außen ist nichts zu sehen.

Zum Rückbau die Abdeckung abnehmen und den Adapter wieder abziehen.

## Erster Test im Auto

1. **Mithören:** Weboberfläche öffnen und eine Tür aufmachen. Oben steht „Bus wach“, auf der Seite Fahrzeug erscheint die offene Tür. Schläft der Bus, weckt ihn die Tür. Dabei sendet das Gerät nichts, außer nach 6 h ohne Spannungswert einmal kurz zur [Batteriemessung](Funktionen.md#batterieschutz). Die Zeitsteuerung noch aus lassen.
2. **Vergleichen:** Passen Türen, Schloss, Kilometerstand und Außentemperatur? Dann einmal an der **Dachuhr** heizen: Unter **Setup → Diagnose** muss „Dachuhr 5D3“ auf `02` oder `82` springen. Erst dann stimmt auch der Startbefehl.
3. **Heizen:** Im Freien und erst jetzt auf „Heizen“ tippen. Zuerst steht dort „Startet“. Bei etwa 45 °C Kühlwasser läuft das Gebläse an und die Anzeige wechselt auf „Heizt“ (am Testauto nach gut 2 min).
4. **Aus** tippen. Die Heizung läuft noch etwas nach, das ist normal.

## Wenn etwas nicht geht

| Problem | Woran es liegen kann |
|---|---|
| „Bus wach“ kommt nie | Der Bus schläft nur: eine Tür öffnen. Hilft das nicht: kein Kontakt oder CANH und CANL vertauscht |
| Empfang klappt, Senden nicht oder nur mit Aussetzern | Transceiver: R1 und Pin 5 prüfen, siehe [Transceiver vorbereiten](#transceiver-vorbereiten). Wie viele Sendungen niemand bestätigt hat, zeigt **Setup → Diagnose** bei „Gesendet“. |
| Heizung startet nicht | Bordspannung unter der Heizsperre (Standard 11,8 V) |
| Gerät verschwindet aus dem WLAN | schwaches Signal, oder der [Batterieschutz](Funktionen.md#batterieschutz) hat das WLAN abgeschaltet |

Den ganzen Bus am Laptop mitlesen geht mit dem [Mitschnitt-Skript](../mitschnitt/README.md).

## Antenne

Die Firmware schaltet beim Start auf die u.FL-Buchse (GPIO3 LOW, GPIO14 HIGH). Für einen Test am Tisch ohne Außenantenne mit `-D ANTENNE_EXTERN=0` bauen.

## Status-LED

Die gelbe LED auf dem XIAO blitzt alle 3 s:

| Zeichen | Bedeutung |
|---|---|
| 1× | im WLAN verbunden |
| 2× | eigener Hotspot ist offen |
| 3× | WLAN aus wegen Unterspannung |
| dauerhaft an | es wird gerade auf dem Bus gesendet |

Ist es verkehrt herum, mit `-D LED_AN=HIGH` bauen.
