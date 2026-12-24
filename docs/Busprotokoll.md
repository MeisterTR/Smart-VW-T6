# Komfort-CAN im VW T6: Busprotokoll

Alles, was am Komfort-CAN entschlüsselt ist. Grundlage sind eigene Mitschnitte und Versuche an **einem** T6 Multivan (Diesel, Climatronic, Standheizung mit Dachuhr, elektrische Schiebetüren) von Februar bis Dezember 2026. Andere Baujahre und Ausstattungen können abweichen. Zum Selbermessen: [Den Bus selbst mitlesen](../mitschnitt/README.md).

**Wie sicher ist eine Angabe?**

| Zeichen | Bedeutung |
|---|---|
| ✅ | gemessen und gegengeprüft |
| 🟡 | passt zu allen Daten, aber nicht gegengeprüft |
| ❓ | offen |

**Schreibweise:** Datenbytes heißen D1 bis D8, D1 kommt zuerst. Alle Werte in `Schrift` sind hexadezimal. „Bit `08`“ meint die Maske, also `D2 & 0x08`.

## Inhalt

- [Der Bus](#der-bus)
- [Übersicht](#übersicht)
- [Standheizung](#standheizung)
- [Climatronic](#climatronic)
- [Diagnose der Climatronic](#diagnose-der-climatronic)
- [Gebläse leise stellen](#gebläse-leise-stellen)
- [Türen, Fenster und Schloss](#türen-fenster-und-schloss)
- [Bordnetz, Motor und Kombi](#bordnetz-motor-und-kombi)
- [Datum und Uhrzeit](#datum-und-uhrzeit)
- [Netzwerkmanagement](#netzwerkmanagement)
- [Weitere Steuergeräte per Diagnose](#weitere-steuergeräte-per-diagnose)
- [Was über diesen Bus nicht geht](#was-über-diesen-bus-nicht-geht)
- [Noch unbekannte IDs](#noch-unbekannte-ids)
- [Quellen](#quellen)

## Der Bus

- **100 kbit/s, 11-Bit-IDs.** CAN-High ist orange/grün, CAN-Low orange/braun. ✅
- Der Bus ist im Auto schon abgeschlossen. Ein weiterer 120-Ω-Widerstand gehört nicht dran. ✅
- **Bei Zündung aus schläft der Bus.** Er wacht nur für Ereignisse auf und schläft etwa 5 bis 8 s nach dem letzten Bedarf wieder ein. ✅
- **Jeder Frame weckt den schlafenden Bus**, auch ein eigener. Der allererste bekommt oft kein ACK. ✅
- **Einzelne Frames kommen verfälscht an.** Nie auf einen einzelnen Frame reagieren, sondern 1 bis 2 s lang denselben Zustand sehen. ✅
- **Zum Senden braucht das Gerät die Fahrzeugmasse.** Mitlesen geht auch ohne. ✅

### Anschluss an der Dachuhr

| Pin | Belegung |
|---|---|
| 1 | CAN-High (orange/grün) |
| 2 | CAN-Low (orange/braun) |
| 13 | Dauerplus 12 V (rot) |
| 14 | Masse (braun) |

Pin 4, 5, 6 und 11 gehen laut Forum nur bei einer Luftstandheizung zum Heizgerät.

## Übersicht

| ID | Zyklus | Länge | Inhalt | Sicher |
|---|---|---|---|---|
| [`0x5D3`](#0x5d3-heizanforderung-der-dachuhr) | 500 ms | 2 | **Heizanforderung der Dachuhr (Startbefehl)** | ✅ |
| [`0x3E5`](#0x3e5-status-der-heizung) | 200 ms | 8 | Status der Heizung, Kühlwasser, Leistung | ✅ |
| [`0x3E1`](#0x3e1-status-der-climatronic) | 100 ms | 8 | Status der Climatronic, Gebläse-Sollwert | ✅ |
| [`0x3E3`](#0x3e3-programmstatus) | 800 ms | 8 | Programmstatus der Climatronic | 🟡 |
| [`0x470`](#0x470-offene-türen) | 50 ms | 8 | Offene Türen, Ladekontrolle, Dimmung | ✅ |
| [`0x591`](#0x591-schloss) | 200 ms | 8 | Schloss | ✅ |
| [`0x381` / `0x3B5`](#0x381-und-0x3b5-fenster) | 100 ms | 6 | Fenster Fahrer / Beifahrer | ✅ |
| [`0x64F`](#0x64f-sammelstatus) | 500 ms | 8 | Schloss und Fenster gesammelt | ✅ |
| [`0x5B1` / `0x5B3`](#0x5b1-und-0x5b3-elektrische-schiebetüren) | 100 ms | 2 | Schiebetür links / rechts | ✅ |
| [`0x291`](#0x291-ab--und-aufschließen) | nur bei Ereignis | 8 | Ab- und Aufschließen | ✅ |
| `0x635` | 200 ms | 3 | Innenlicht, D3 = Helligkeit | 🟡 |
| [`0x575`](#0x575-klemmenstatus) | 200 ms | 4 | Klemmenstatus (Zündung) | ✅ |
| [`0x571`](#weitere-werte) | 500 ms | 6 | Bordspannung | ✅ |
| [`0x531`](#weitere-werte) | 50 ms | 4 | Klemmenstatus mit Zähler und Prüfsumme | 🟡 |
| [`0x35B`](#weitere-werte) | 100 ms | 8 | Motordrehzahl, Motor-Kühlmittel | ✅ |
| [`0x320`](#weitere-werte) | 200 ms | 8 | Tankinhalt | ✅ |
| [`0x621`](#weitere-werte) | 100 ms | 8 | Tankinhalt, gleicher Wert | ✅ |
| [`0x527`](#weitere-werte) | 200 ms | 8 | Außentemperatur | ✅ |
| [`0x629`](#weitere-werte) | 1 s | 8 | Kilometerstand | ✅ |
| [`0x65D`](#weitere-werte) | 1 s | 8 | Kilometerstand | ✅ |
| [`0x65F`](#weitere-werte) | 200 ms | 8 | Fahrgestellnummer | ✅ |
| [`0x5A1`](#datum-und-uhrzeit) | 1 s | 8 | Datum und Uhrzeit | ✅ |
| [`0x400`–`0x43F`](#netzwerkmanagement) | etwa 370 ms | 8 | Netzwerkmanagement, **keine Befehle** | ✅ |
| [`0x746` / `0x7B0`](#diagnose-der-climatronic) | auf Anfrage | 8 | Diagnose der Climatronic | ✅ |

Der Zyklus gilt, solange der Bus wach ist.

## Standheizung

### `0x5D3`: Heizanforderung der Dachuhr

**Das ist der Startbefehl.** ✅ Die Dachuhr sendet ihn alle 500 ms, solange der Bus wach ist.

| Byte | Wert | Bedeutung |
|---|---|---|
| D1 | `00` | aus |
| | `02` | heizen |
| | `04` | lüften |
| | Bit `80` | Bedeutung offen ❓. Kam unter anderem nach dem Wiederanstecken der Dachuhr dazu und stört nicht. |
| D2 | `00` | immer |

- Die Heizung reagiert nach etwa 50 ms. ✅
- **Sie überwacht das Signal.** Ist der Bus wach und kommt 5 s lang kein `5D3 02`, schaltet sie ab. Wer ohne Dachuhr startet, muss also bei jedem Aufwachen weitersenden. ✅
- **Mit angesteckter Dachuhr reicht ein kurzer Schub:** `02 00` alle 500 ms senden, bis die Dachuhr selbst `02` oder `82` meldet. Danach hält sie die Anforderung selbst. Beim Übergang geht die Heizung kurz an und aus, das ist normal. Ausschalten geht genauso mit `00 00`. ✅
- **Lüften übernimmt die Dachuhr nicht.** Es springt mit jedem fremden Frame an und mit dem nächsten der Dachuhr wieder aus. ✅
- Andere Bits in D1 und jeder Wert in D2 sind wirkungslos. Gebläse und Temperatur lassen sich hier nicht einstellen. ✅
- **Die Laufzeit steht nur in der Dachuhr**, nicht auf dem Bus. Am Ende weckt sie den Bus und sendet `00`. ✅

### `0x3E5`: Status der Heizung

Der Aufbau entspricht `STH_01` aus der öffentlichen MQB-Beschreibung, um ein Byte verschoben.

| Byte | Bedeutung | Sicher |
|---|---|---|
| D1 | Ereignis für etwa 0,4 s: `01` Start per Fernbedienung, `02` Aus per Fernbedienung, sonst `00` | ✅ |
| D2 Bit `02` | Heizen angefordert | ✅ |
| D2 Bit `08` | Umwälzpumpe läuft, auch im Nachlauf | ✅ |
| D2 Bit `01` | Fahrzeuggebläse angefordert. Beim Heizen erst ab etwa 45 °C Kühlwasser. | ✅ |
| D2 Bit `80` | an manchen Tagen dauernd gesetzt | ❓ |
| D3 | Kraftstoffverbrauch seit dem Start in ml (gemessen etwa 0,62 l/h) | 🟡 |
| D4 | immer `40` | ❓ |
| D5 | Heizleistung, `FA` = Volllast, wird ab etwa 76 °C kleiner. `00` bei laufendem Heizen = Regelpause. | 🟡 |
| D6 | **Kühlwasser** in °C = `D6 · 0,75 − 48`. Direkt nach dem Aufwachen `00` oder `40` = noch ungültig. | ✅ |
| D7 | `02` = Kühlwasser warm (ab etwa 45 °C, mit Hysterese) | 🟡 |
| D8 | `01` = Lüften aktiv | ✅ |

**Ablauf von D2** ✅

```text
Heizen:  00 → 02 → 0A → 0B       0B ab etwa 45 °C Kühlwasser, dann läuft das Gebläse
Aus:     0B → 08 → 00            08 = Pumpe läuft 2,5 bis 3 min nach
Lüften:  00 → 01 → 00            D8 = 01
```

**Beispiele**

| Frame | Bedeutung |
|---|---|
| `00 0B 0E 40 FA 7C 02 00` | heizt mit Volllast, Kühlwasser 45 °C, 14 ml verbraucht |
| `00 08 06 40 00 7E 02 00` | Nachlauf, 46,5 °C |
| `00 01 00 40 00 80 00 01` | lüftet, 48 °C |

### Verhalten beim Heizen

Die Heizung arbeitet eigenständig. **Der Bus schläft beim Heizen die meiste Zeit** und wacht nur für Meldungen kurz auf. ✅ Ein Heizlauf über 12,5 min:

| Zeit nach dem Start | Wer weckt | Was passiert |
|---|---|---|
| 0:00 | Dachuhr | Start, `3E5` D2 `02` → `0A` |
| 2:07 | Heizung | 45 °C erreicht, D2 `0B`, das Gebläse fährt hoch |
| 4:26 | Bordnetzsteuergerät | keine Änderung an der Heizung |
| 11:12 | Knoten `16` | 76,5 °C, die Leistung sinkt |
| 12:34 | Dachuhr | Aus, D2 `08` |
| 15:05 | Heizung | Nachlauf endet |

**Die Fernbedienung** funkt über einen eigenen Empfänger am LIN-Bus der Heizung, nicht über den CAN. Die Heizung meldet den Start danach in `3E5` D1, und die Dachuhr zieht nach etwa 0,4 s mit `5D3 02` nach. ✅

## Climatronic

### `0x3E1`: Status der Climatronic

Nur eine Meldung. Fremde Werte auf dieser ID ändern nichts. ✅

| Byte | Bedeutung | Sicher |
|---|---|---|
| D1 Bit `02` | Gebläse läuft | ✅ |
| D1 Bits `C0` | gesetzt bei Zündung aus | 🟡 |
| D1 Bit `20` | gesetzt bei Zündung an und im Standheizprogramm | ❓ |
| D3 | vermutlich Außentemperatur, 0,5 °C pro Schritt | ❓ |
| D5 | **Gebläse-Sollwert.** Stufe 1 = `0D`, Standheizprogramm = `47` | ✅ |
| D8 | `FB`, wenn das Gebläse trotz aktiver Climatronic steht, sonst `F8` | 🟡 |

### `0x3E3`: Programmstatus

| Byte | Bedeutung | Sicher |
|---|---|---|
| D4 | `40` bei Zündung an, `43` bei Zündung aus, `00`, wenn jemand das Programm am Bedienteil verstellt hat | 🟡 |
| D5 | `01` = Standheiz- oder Lüftprogramm aktiv | ✅ |
| D7 | Temperatur- oder Klappenwert, bei 22 °C `A4` | ❓ |

### Das Standheizprogramm

Startet die Heizung, lädt die Climatronic ein festes Programm: 22 °C und kräftiges Gebläse. ✅

- Am Bedienteil lässt es sich während des Heizens verstellen. Beim nächsten Start ist die Einstellung vergessen. ✅
- Das Bedienteil und das Steuergerät sind ein Teil. Tastendrücke erscheinen nicht auf dem Bus, es gibt also keinen Tastendruck zum Nachsenden. ✅

## Diagnose der Climatronic

UDS über ISO-TP. **Anfrage `0x746`, Antwort `0x7B0`** (bei VW: Anfrage + `0x6A`). ✅ Füllbytes `55`.

| Anfrage | Zweck | Antwort |
|---|---|---|
| `3E 00` | TesterPresent, hält die Sitzung offen | `7E 00` |
| `10 03` | erweiterte Sitzung, ohne Zugangscode | `50 03 …` |
| `10 01` | zurück zur normalen Sitzung | `50 01 …` |
| `22 <DID>` | Wert lesen | `62 <DID> …` |
| `2F <DID> 03 80 00 00 XX` | Stellglied auf `XX` stellen | `6F …` |
| `2F <DID> 00` | Stellglied zurückgeben | `6F …` |

Fehlerantworten sehen so aus: `7F <Dienst> <Grund>`. Häufige Gründe: `22` Bedingung nicht erfüllt (meist fehlt die Zündung), `31` gibt es nicht oder Wert außerhalb des Bereichs, `13` falsche Länge.

Die erweiterte Sitzung fällt nach 5 s ohne Anfrage zurück. Sie hält den Bus wach.

### Lesbare Werte

| DID | Inhalt | Umrechnung | Sicher |
|---|---|---|---|
| `F187` | Teilenummer (hier `7E0907040AF`) | ASCII | ✅ |
| `F189` | Softwareversion | ASCII | ✅ |
| `0600` | Codierung | | ✅ |
| `2605` | **Innentemperatur**, nur bei Zündung an, sonst `FF` | `x · 0,5` °C | ✅ |
| `260A` | Außentemperatur | `x · 0,5` °C | ✅ |
| `2617` | Gebläse-Ansteuerung vorne, `20` bis `7F` | | ✅ |
| `2618` | Gebläse-Sollwert vorne, gleich `3E1` D5 | ≈ `2,6 · (2617) − 79` | ✅ |
| `2622` / `2623` | Temperaturklappe Fahrer, Ist / Soll | | ✅ |
| `2626` / `2627` | Temperaturklappe Beifahrer, Ist / Soll | | ✅ |
| `260C`, `260D`, `260F`, `2610` | Ausblastemperaturen | `x · 0,5` °C | 🟡 |
| `2612` | vermutlich Verdampfer | `x · 0,5` °C | 🟡 |
| `263D` | Luft im Klimagerät, **nicht** der Innenraum | `x · 0,5` °C | 🟡 |

Bei Zündung aus gibt es über den CAN keine brauchbare Innentemperatur. ✅

### Stellglieder

| DID | Stellglied | Sicher |
|---|---|---|
| `015D` | Temperaturklappe Fahrer | ✅ |
| `015E` | Temperaturklappe Beifahrer | ✅ |
| `0165` | **Gebläse vorne**, `20` bis `7F` | ✅ |
| `0169` | Gebläse hinten | ✅ |
| `0161`, `0162` | hörbar Klappen, Zuordnung offen | 🟡 |
| `0164` | setzt `3E1` D4 auf `04`, Wirkung offen | ❓ |
| `0166`, `0167`, `016A`, `0197`, `0198`, `02D2`–`02D4`, `02DD`, `02DE` | nehmen Befehle an, Wirkung offen | ❓ |

Die Vorgabe gilt nur, solange die Sitzung offen ist, und braucht Zündung an.

## Gebläse leise stellen

So hält der Campingmodus das Gebläse bei laufender Standheizung leise, obwohl die Zündung aus ist. ✅ (10 min am Stück, 373 Frames ohne Fehler)

> Das hält den Bus dauernd wach. Nur mit Landstrom oder Ladegerät.

1. Heizung starten und warten, bis das Gebläse läuft (`3E1` D5 nicht `00`).
2. `10 03` senden.
3. **Zündung vorspielen:** 6 × `0x575` mit `87 20 00 80`, alle 50 ms.
4. Direkt danach `2F 01 65 03 80 00 00 XX` senden. Antwort `6F …`.
5. Alle 2 s TesterPresent senden.
6. **Alle 110 s erneuern:** Schritt 3 und 4 wiederholen, ohne neues `10 03`.
7. Am Ende `2F 01 65 00` und `10 01` senden.

| Stufe | `XX` | `3E1` D5 |
|---|---|---|
| 1 | `23` | `0D` |
| 2 | `29` | `1C` |
| 3 | `2E` | `2A` |
| 4 | `34` | `39` |
| 5 | `39` | `47` (wie das Standheizprogramm) |

**Stolperfallen** ✅

- Ein einzelnes `0x575` reicht nicht, die Climatronic lehnt dann mit `7F 2F 22` ab.
- **Länger als etwa 1,5 s Zündung vorspielen schaltet die Standheizung ab.**
- Die Climatronic lässt die Vorgabe nach 128 s von selbst fallen, trotz TesterPresent.
- Ein neues `10 03` gibt das Gebläse sofort frei. Deshalb beim Erneuern weglassen.
- Den Stellbefehl direkt nach einem echten `0x575` senden. Kommt das echte kurz vor dem Ende des Befehls, lehnt die Climatronic ab.
- Etwa jedes siebte TesterPresent bleibt unbeantwortet. Einmal wiederholen reicht.
- **Bei echter Zündung sofort zurückgeben**, sonst bleibt das Gebläse beim Fahren fest eingestellt (beschlagene Scheiben).

## Türen, Fenster und Schloss

Alles hier sind Meldungen. Fernsteuern lässt sich damit nichts, siehe [Was über diesen Bus nicht geht](#was-über-diesen-bus-nicht-geht).

### `0x470`: Offene Türen

| Byte | Bedeutung | Sicher |
|---|---|---|
| D1 Bit `80` | Ladekontrolle (Zündung an, Motor aus) | 🟡 |
| D1 `43` statt `40` | Blinken beim Ab- und Aufschließen | ✅ |
| D2 Bit `01` | Fahrertür | ✅ |
| D2 Bit `02` | Beifahrertür | ✅ |
| D2 Bit `04` | Schiebetür links | ✅ |
| D2 Bit `08` | Schiebetür rechts | ✅ |
| D2 Bits `60` | Heckklappe (`20` allein = nicht ganz zu) | ✅ |
| D3, D4 | Dimmung der Beleuchtung in % | 🟡 |

Eine nicht ganz eingerastete Tür zählt als offen.

### `0x591`: Schloss

| D2 | Bedeutung |
|---|---|
| `00` | aufgeschlossen |
| `01` | von innen verriegelt (Innentaster) |
| `02` | mit dem Schlüssel abgeschlossen |

### `0x381` und `0x3B5`: Fenster

`0x381` ist die Fahrertür, `0x3B5` die Beifahrertür. ✅

| Byte | Bedeutung |
|---|---|
| D1 Bit `01` | Tür offen |
| D1 Bit `02` | verriegelt |
| D3 | **Fensterposition**, `00` zu bis `C1` ganz offen |

### `0x64F`: Sammelstatus

| Byte | Bedeutung |
|---|---|
| D3 | `0C` verriegelt, dazu Bits `30`, wenn mit dem Schlüssel abgeschlossen |
| D4 / D5 | Fensterposition Fahrer / Beifahrer |

### `0x5B1` und `0x5B3`: Elektrische Schiebetüren

`0x5B1` ist links, `0x5B3` rechts. ✅ D1: `00` steht, `01` fährt zu, `02` fährt auf. D2: `22` = offen.

### `0x291`: Ab- und Aufschließen

Kurze Meldung des Bordnetzsteuergeräts. Nachsenden bewirkt nichts. ✅

| Anfang des Frames | Auslöser |
|---|---|
| `89 55` | mit dem Schlüssel zu |
| `49 00 02`, danach `00 AA 02` | mit dem Schlüssel auf |
| `00 55 00` | Innentaster zu |
| `00 AA 00` | Innentaster auf |

## Bordnetz, Motor und Kombi

### `0x575`: Klemmenstatus

| Byte | Bedeutung | Sicher |
|---|---|---|
| D1 | `87` Zündung an, `01` Zündung aus (vermutlich steckt der Schlüssel noch), `00` Ruhe | ✅ |
| D3 Bit `80` | Taster der Innenraumüberwachung gedrückt | ✅ |
| D4 | `80` bei Zündung an | ✅ |

Beim Einschalten läuft D1 `03` → `83` → `87`, beim Ausschalten `87` → `85` → `81` → `01`. Die Firmware wertet `D1 & 0x86` als Zündung an.

### Weitere Werte

| ID | Bytes | Inhalt | Umrechnung | Sicher |
|---|---|---|---|---|
| `0x571` | D1 | Bordspannung | `(D1 / 2 + 50) / 10` V. Bei laufendem Motor 14,3 bis 14,9 V | ✅ |
| `0x35B` | D2, D3 | Motordrehzahl | `(D2 + D3 · 256) / 4` 1/min. Im Leerlauf 830, sonst 0 | ✅ |
| | D4 | Motor-Kühlmittel | `D4 · 0,75 − 48` °C. Weicht vom Fühler der Standheizung (`3E5` D6) ab, solange nur die Heizung läuft. | ✅ |
| `0x320` | D3 | Tankinhalt | `D3 & 0x7F` Liter, nur bei Zündung an, sonst `00` | ✅ |
| `0x621` | D4 | Tankinhalt | `D4 & 0x7F` Liter, gleicher Wert | ✅ |
| `0x527` | D6 | Außentemperatur wie im Kombi | `D6 · 0,5 − 50` °C, auch bei Zündung aus | ✅ |
| | D7 | Außentemperatur, meist bis 0,5 °C daneben | wie D6 | 🟡 |
| `0x629` | D5–D7 | Kilometerstand | `D5 + D6 · 256 + (D7 & 0x0F) · 65536` | ✅ |
| `0x65D` | D2–D4 | Kilometerstand | gleiche Rechnung, zeitweise `00 00` | ✅ |
| `0x65F` | D1, D2–D8 | Fahrgestellnummer | D1 = Teil 0 bis 2, ASCII. Teil 0 enthält nur in D6–D8 Zeichen, Teil 1 und 2 je sieben. | ✅ |
| `0x531` | D1 | Klemmenstatus | `00` ohne Schlüssel, `C1` mit Schlüssel | 🟡 |
| | D3 | Zähler im oberen Halbbyte | +1 pro Frame, damit lassen sich verlorene Frames zählen | ✅ |
| | D4 | Prüfsumme | D1 XOR D2 XOR D3 | ✅ |
| `0x151` | D3 / D4 | Zähler / Prüfsumme | wie bei `0x531`, Inhalt offen | ✅ |
| `0x2C1` | D5 | vermutlich Schlüssel | `22` an, `02` aus | 🟡 |
| `0x635` | D3 | Innenlicht | Helligkeit `00` bis `08`, mit Rampe | 🟡 |

**Beispiele**

| ID | Frame | Bedeutung |
|---|---|---|
| `0x571` | `8C 1F 00 08 04 00` | 12,0 V |
| `0x320` | `00 30 2A 01 00 05 00 80` | 42 Liter |
| `0x527` | `10 01 00 F0 83 76 8E 08` | 9,0 °C |

## Datum und Uhrzeit

`0x5A1` kommt einmal pro Sekunde, auch ohne Dachuhr. ✅ Das Bitfeld ist little endian, Bit 0 ist das niedrigste Bit von D1.

| Bits | Inhalt |
|---|---|
| 0–2 | unbekannt |
| 7 | PM (1 = nachmittags) |
| 8–11 | Stunde, 12-Stunden-Format, **UTC** |
| 12–17 | Minute |
| 18–23 | Sekunde |
| 24–30 | Jahr − 2000 |
| 31–34 | Monat |
| 35–39 | Tag |

```python
v = int.from_bytes(daten, "little")
stunde = (v >> 8 & 15) % 12 + (v >> 7 & 1) * 12   # UTC
minute, sekunde = v >> 12 & 63, v >> 18 & 63
jahr, monat, tag = 2000 + (v >> 24 & 127), v >> 31 & 15, v >> 35 & 31
```

Beispiel: `89 A4 78 1A 56 80 1A 00` = 10.12.2026, 16:10:30 UTC.

Direkt nach dem Aufwachen kann der Frame leer oder ungültig sein, deshalb Monat und Tag prüfen. Ob 12 Uhr als 12 oder 0 kommt, ist nicht gemessen, das `% 12` deckt beides ab.

## Netzwerkmanagement

`0x400` bis `0x43F` ist der OSEK-Ring, über den sich die Steuergeräte wach halten und schlafen legen. ✅

> **Hier nie senden.** Es sind keine Befehle. Falsche Frames halten den Bus wach und leeren die Batterie.

| Byte | Bedeutung |
|---|---|
| ID | die unteren 5 Bit sind die Knotenadresse (`0x438` → Knoten `18`) |
| D1 | nächster Knoten im Ring, beim Anmelden die eigene Adresse |
| D2 | `02` meldet sich an, `01` Ring läuft, `11` bereit zum Schlafen, `31` Schlafbestätigung |
| D3 | Weckgrund |

**Ring:** `00` → `04` → `05` → `07` → `0C` → `14` → `16` → `18` → `00`. Eine Runde dauert etwa 0,38 s. Fehlt die Dachuhr, schließt er sich ohne sie. ✅

| ID | Knoten | Steuergerät | Sicher |
|---|---|---|---|
| `0x400` | `00` | Bordnetzsteuergerät | 🟡 |
| `0x404` | `04` | Schiebetür links | ✅ |
| `0x405` | `05` | Schiebetür rechts | ✅ |
| `0x427` | `07` | Standheizung | 🟡 |
| `0x40C` | `0C` | vermutlich Climatronic | ❓ |
| `0x414` | `14` | unbekannt | ❓ |
| `0x436` | `16` | unbekannt | ❓ |
| `0x438` | `18` | Dachuhr. D5: `01` heizt, `02` aus, nur Status | ✅ |

| Weckgrund D3 | Bedeutung | Sicher |
|---|---|---|
| `01` | vom Bus geweckt | ✅ |
| `02` | Standheizung, Ende des Nachlaufs | ✅ |
| `04` | Taste an der Dachuhr | ✅ |
| `09` | Schlüssel im Zündschloss | ✅ |
| `0C` | Funkschlüssel (`0x400`) | ✅ |
| `20` | Laufzeit der Dachuhr abgelaufen | ✅ |
| `00` | Schiebetür (`0x404`, `0x405`) | ✅ |
| `03` | vermutlich Dachuhr wieder angesteckt | 🟡 |
| `0A`, `40`, `A0` | offen | ❓ |

## Weitere Steuergeräte per Diagnose

**UDS** (Antwort-ID = Anfrage-ID + `0x6A`):

| Anfrage | Antwort | Teilenummer | Steuergerät |
|---|---|---|---|
| `0x746` | `0x7B0` | `7E0907040AF` | Climatronic |
| `0x76A` | `0x7D4` | `7E0963272B` | vermutlich Dachuhr |
| `0x773` | `0x7DD` | `5C0035680G` | Radio |

**VW TP 2.0** (Kanalaufbau über `0x200` mit `<Adresse> C0 00 10 00 03 01`, Antwort auf `0x200` + Adresse):

| Adresse | Teilenummer | Steuergerät | Bemerkung |
|---|---|---|---|
| `24`, `25` | `7E0959243D` | Schiebetüren | nur bei Zündung an, KWP2000 |
| `3D` | `7E5919037J` | unklar | spricht UDS |
| `43` | `1K0907383H` | vermutlich Anhänger | nur bei Zündung an |

Das Bordnetzsteuergerät antwortet am Komfort-CAN auf keinem der beiden Wege. ✅

## Was über diesen Bus nicht geht

- **Auf- und Abschließen, Schiebetüren, Fenster:** Die Taster hängen direkt an ihren Steuergeräten. `0x291` und `0x591` sind nur Meldungen, Nachsenden bleibt wirkungslos. ✅
- **Innenlicht schalten:** `0x635` ist nur eine Meldung. ✅
- **Innenraumüberwachung:** Man sieht den Tastendruck, aber nicht, ob sie an oder aus ist. ✅
- **Temperatur des Standheizprogramms:** Kein Frame und keine gefundene Kennung ändert die 22 °C dauerhaft. 🟡
- **Heizung über `0x438` starten:** Das ist Netzwerkmanagement und wirkungslos. ✅

## Noch unbekannte IDs

Diese IDs sind regelmäßig da, aber nicht entschlüsselt. Wer etwas herausfindet, kann gern ein Issue oder einen Pull Request aufmachen.

| ID | Zyklus | Länge | Hinweis |
|---|---|---|---|
| `0x359`, `0x369`, `0x397` | 100 ms | 8 | |
| `0x367` | 200 ms | 8 | |
| `0x3C3` | 100 ms | 8 | vermutlich Lenkwinkel. D6 enthält einen Zähler, alle 8 Bytes ergeben zusammen immer `1D` (letztes Byte der Summe). |
| `0x3DA`, `0x3EA` | bei Bedarf | 8 | sieht nach Transportprotokoll aus, vielleicht das hintere Bedienteil |
| `0x457` | 100 ms | 3 | |
| `0x481` | 1 s | 2 | |
| `0x484`, `0x485`, `0x486` | 200 ms | 8 | |
| `0x497` | 100 ms | 8 | |
| `0x4B9`, `0x4BD` | 100 ms | 6 | |
| `0x550` | 200 ms | 8 | |
| `0x555`, `0x58C` | 100 ms | 8 | |
| `0x595` | 100 ms | 3 | |
| `0x5A3` | 1 s | 8 | |
| `0x5B5` | 200 ms | 8 | enthält einen Zähler |
| `0x5BF`, `0x5C1` | bei Bedarf | 4 | vermutlich Lenkradtasten |
| `0x5D1`, `0x5E1` | 200 ms | 2 / 7 | |
| `0x5F5`, `0x653`, `0x655` | 500 ms | 8 / 4 / 8 | |
| `0x604`, `0x60E`, `0x661`, `0x665`, `0x666` | 1 s | 8 / 2 / 8 / 7 / 2 | |
| `0x62B`, `0x62D` | 1 s | 8 | D5 zählt im Minutentakt, vielleicht Betriebszeit |
| `0x651`, `0x658` | 100 ms | 8 | |
| `0x66C`, `0x66F`, `0x672`, `0x678`, `0x67A`, `0x67C`, `0x67D`, `0x6DA`, `0x6DB` | bei Bedarf | 2–8 | Radio und Anzeigen (BAP), teils Klartext wie Sendernamen |

## Quellen

- Eigene Mitschnitte und Versuche. Sie sind nicht veröffentlicht, weil sie die Fahrgestellnummer enthalten.
- [opendbc](https://github.com/commaai/opendbc): `vw_pq.dbc` passt für `0x320` und `0x470`, `vw_mqb.dbc` diente als Muster für `0x3E5`.
- Steckerbelegung und Heizungsaufbau: [tx-board](https://tx-board.de/threads/fernbedienungen-fuer-wasserstandheizung-nachruesten.105620/), [t6forum](https://www.t6forum.com/threads/webasto-thermo-top-evo-please-help-me-set-it-up.63290/).
