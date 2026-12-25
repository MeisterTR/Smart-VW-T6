# Den Bus selbst mitlesen

Mit dem Smart VW T6 und `mitschnitt.py` lässt sich der Komfort-CAN am Laptop live mitlesen und als CSV speichern. Was die einzelnen Nachrichten bedeuten, steht im [Busprotokoll](../docs/Busprotokoll.md).

> - Das Gerät hört im Normalzustand **nur zu** (Listen-Only) und stört den Bus nicht.
> - Zum reinen Mitlesen in der Weboberfläche nichts starten und die Zeitsteuerung aus lassen. Eine Ausnahme bleibt: War der Bus 6 h still, schickt die Firmware einmal ein harmloses TesterPresent an die Climatronic, um die Batteriespannung zu messen.
> - Mitschnitte enthalten private Daten, siehe [Vor dem Teilen](#vor-dem-teilen).

## Was man braucht

- Ein Smart VW T6, verdrahtet und geflasht wie in der [Einbauanleitung](../docs/Einbau.md)
- Python 3.8 oder neuer
- pyserial:

```powershell
pip install pyserial
```

Ob das Skript läuft, zeigt der Selbsttest. Er braucht weder Gerät noch Auto und meldet `ok`:

```powershell
python mitschnitt.py --test
```

## Mitlesen per USB

1. Step-down (12 V) abklemmen, bevor das USB-Kabel drankommt (Grund: [Spannungen](../docs/Einbau.md#spannungen)). Der Laptop versorgt das Gerät.
2. Andere Programme schließen, die den Port belegen (z. B. `pio device monitor`).
3. Starten:

```powershell
python mitschnitt.py
```

Das Skript sucht den ESP32 selbst. Findet es ihn nicht, den Port angeben: `python mitschnitt.py COM4`, unter Linux `/dev/ttyACM0`.

## Mitlesen über WLAN

Praktisch, wenn das Gerät schon hinter der Verkleidung sitzt.

1. In der Weboberfläche unter **Setup → Diagnose** auf „Bus über WLAN freigeben (60 min)“ tippen.
2. Starten:

```powershell
python mitschnitt.py socket://smart-vw-t6.local:3333
```

Geht der Name nicht, die IP-Adresse nehmen. Sie steht unten in der Weboberfläche. Die Freigabe gilt für den Rechner, der sich zuerst verbindet. Bei schwachem WLAN können Nachrichten fehlen, für genaue Auswertungen ist USB besser.

## Was man sieht

```text
Mitschnitt COM4 -> logs\2026-12-24_093802.csv  (Ende mit Strg+C)
    0.14s  Bus wach
    0.14s  neu: 436  16 02 01 04 08 04 00 00
    0.14s  neu: 400  00 02 01 04 04 04 00 00
    0.17s  neu: 3E5  00 00 00 40 00 00 00 00
    0.62s  neu: 571  8C 1F 00 08 04 00
    6.58s  Bus schläft
```

- Bei ausgeschalteter Zündung **schläft der Bus**, dann kommt nichts. Er wacht zum Beispiel beim Öffnen einer Tür oder beim Aufschließen auf und schläft nach einigen Sekunden wieder ein.
- `neu:` zeigt jede ID beim ersten Auftauchen nach dem Aufwachen. Die erste ID verrät oft, wer den Bus geweckt hat.
- Alle Nachrichten landen vollständig in `logs/<Datum_Zeit>.csv` neben dem Skript.

## Die Logdatei

```text
Time Stamp,ID,Extended,Dir,Bus,LEN,D1,D2,D3,D4,D5,D6,D7,D8
140999,00000436,false,Rx,0,8,16,02,01,04,08,04,00,00,
```

| Spalte | Inhalt |
|---|---|
| `Time Stamp` | µs seit dem Start des Skripts, nach der Uhr des Laptops. Die Pakete kommen in Bündeln an, einzelne Zeiten sind deshalb nur auf etwa 0,1 s genau. |
| `ID` | CAN-ID in hex |
| `Dir` | `Rx` empfangen, `Tx` vom Gerät gesendet |
| `LEN` | Zahl der Datenbytes. Die übrigen Spalten sind mit `00` aufgefüllt. |
| `D1` … `D8` | Datenbytes in hex |

Das ist das GVRET-Format. Zum Auswerten passt [SavvyCAN](https://www.savvycan.com/), eine Tabellenkalkulation geht auch.

## So findet man ein Signal

1. **Ruhe aufnehmen:** 30 s mitschneiden, ohne etwas anzufassen. Was sich dabei ändert, sind Zähler, Prüfsummen und Messwerte.
2. **Genau eine Sache ändern**, zum Beispiel die Beifahrertür öffnen, 5 s warten, wieder schließen. Uhrzeit notieren.
3. **Mehrmals wiederholen.** Ein Bit, das jedes Mal zur selben Zeit kippt, ist ein Kandidat.
4. **Gegenprobe:** Kippt es auch bei einer anderen Tür? Bleibt es stehen, solange die Tür offen ist?
5. **Nie einem einzelnen Frame trauen.** Ab und zu kommt einer verfälscht an.

Zwei Muster helfen beim Aussortieren: Ein Halbbyte, das mit jeder Nachricht um 1 steigt, ist ein Zähler. Ein letztes Byte, das sich immer mitändert, ist meist eine Prüfsumme (Beispiel `0x531`: D4 = D1 XOR D2 XOR D3).

## Senden

> **Achtung:** Hier schreibt man auf den Bus eines echten Autos. Falsche Nachrichten können Fehlerspeichereinträge auslösen oder den Bus wachhalten und die Batterie leeren. Nur im Stand, nur einzelne Nachrichten, nie `0x400`–`0x43F` (Netzwerkmanagement).

Das Skript schickt jede Zeile aus einer Datei `senden.txt`, die neben ihm auftaucht, und löscht die Datei danach. Eine Zeile hat das SLCAN-Format `t`, 3 Stellen ID, 1 Stelle Länge, Datenbytes.

Harmloses Beispiel: Die Climatronic nach ihrer Teilenummer fragen (`0x746`, 8 Byte, `03 22 F1 87`):

```powershell
Set-Content -Encoding ascii senden.tmp 't74680322F18755555555'; Move-Item senden.tmp senden.txt
```

Die Antwort setzt das Skript selbst zusammen, auch wenn sie aus mehreren Teilen besteht:

```text
    1.91s  >>> GESENDET t74680322F18755555555 ok
    1.97s  >>> GESENDET t74683000005555555555 ok
    1.97s  <<< DIAG 7B0: 62 F1 87 37 45 30 39 30 37 30 34 30 41 46  |b..7E0907040AF|
```

`ok` heißt, ein anderes Steuergerät hat den Empfang bestätigt. `FEHLER` heißt, niemand hat bestätigt. Beim ersten Frame in den schlafenden Bus ist das normal, er weckt ihn trotzdem. Kommt es immer, stimmt die Verdrahtung nicht (Masse, 120-Ω-Widerstand, Transceiver, siehe [Transceiver vorbereiten](../docs/Einbau.md#transceiver-vorbereiten)). 3 s nach dem letzten Senden hört das Gerät wieder nur zu.

## Vor dem Teilen

Ein Mitschnitt verrät mehr, als man denkt:

| ID | Inhalt |
|---|---|
| `0x65F` | **Fahrgestellnummer** im Klartext, verteilt auf mehrere Nachrichten |
| `0x484`, `0x485`, `0x486` | **GPS-Standort** und Uhrzeit, bei Autos mit Navi auch ohne Zündung |
| `0x629`, `0x65D` | Kilometerstand |
| `0x66C`, `0x66F`, `0x67C`, `0x67D`, `0x6DA`, `0x6DB` | Texte vom Radio, zum Beispiel Sender und Titel |
| `0x5A1` | Datum und Uhrzeit |
| `0x7xx` | Diagnose-Antworten, je nach Anfrage mit Serien- oder Fahrgestellnummer |

Fahrgestellnummer, Standort, Radio-Texte und Diagnose vor dem Hochladen entfernen:

```powershell
Get-Content log.csv | Where-Object { $_ -notmatch ',00000(65F|48[4-6]|66C|66F|67C|67D|6DA|6DB|7..),' } | Set-Content log_teilen.csv
```
