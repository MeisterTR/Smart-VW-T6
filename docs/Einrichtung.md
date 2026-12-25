# Flashen und Einrichten

[← Zurück zur Übersicht](../README.md)

- [Flashen](#flashen)
- [Erster Start](#erster-start)
- [Update übers WLAN](#update-übers-wlan)
- [Selbsttest](#selbsttest)
- [Build-Flags](#build-flags)

## Flashen

Beim ersten Mal per USB am Tisch, ohne 12 V.

1. [PlatformIO](https://platformio.org/) installieren.
2. Das Projekt holen, per `git clone` oder oben auf der Projektseite über **Code → Download ZIP**.
3. Den XIAO per USB anschließen und im Projektordner ausführen (`COMx` ist der Port des XIAO):

```powershell
pio run -t upload --upload-port COMx
```

PlatformIO lädt beim ersten Mal die Plattform pioarduino (Arduino-Core 3.3.8), fest auf eine Version. Das Projekt nutzt dafür einen eigenen Ordner (`core_dir = ~/.platformio-pioarduino`). Sonst überschreiben sich pioarduino und ältere `espressif32`-Projekte in `~/.platformio/packages` gegenseitig Framework und esptool.

## Erster Start

1. Ohne gespeichertes WLAN öffnet das Gerät den Hotspot **„Smart-VW-T6“** mit dem Passwort **`smartvwt6`**. Erscheint er, hat das Flashen geklappt.
2. Mit dem Hotspot verbinden, `http://192.168.4.1` öffnen und unter **Setup → WLAN** das Heim-WLAN eintragen (Netzsuche hilft).
3. Danach ist die Seite unter `http://smart-vw-t6.local` erreichbar, oder über die IP-Adresse aus dem Router.
4. Unter **Setup → Zugang** ein Web-Passwort setzen (Benutzer `t6`). Es gilt auch für das Update übers WLAN.
5. Dort auch das Hotspot-Passwort ändern und aufs Etikett schreiben. Das Standardpasswort steht hier öffentlich.
6. Unter **Setup → MQTT für Home Assistant** den MQTT-Broker eintragen. Das Gerät erscheint dann von selbst in Home Assistant, siehe [Schnittstellen](Schnittstellen.md#home-assistant).
7. Unter **Setup → Gerät** die [Tankgröße](Funktionen.md#welcher-tank-ist-drin) wählen.

Über USB meldet das Gerät seinen Netzstand ebenfalls: `#st Netz Smart VW T6 …: AP Smart-VW-T6, Passwort …`.

Weiter geht es mit dem [Einbau im Auto](Einbau.md#einbau-im-auto) oder mit [Daten von unterwegs](Unterwegs.md).

## Update übers WLAN

Das Passwort ist das Web-Passwort.

```powershell
$env:SMART_VW_T6_PASS = 'web-passwort'
pio run -e xiao_c6_ota -t upload
```

Während Heizung oder Camping laufen, nimmt das Gerät kein Update an: Nach dem Neustart fehlte die eigene Laufzeitgrenze, und die Diagnosesitzung bräche ab.

## Selbsttest

Er prüft die Dekodierung mit echten Frames aus Mitschnitten, dazu ISO-TP, SLCAN und den Zeitgeber.

```powershell
$env:PLATFORMIO_BUILD_FLAGS = '-DSELBSTTEST'; pio run -t upload --upload-port COMx; Remove-Item Env:PLATFORMIO_BUILD_FLAGS
```

Danach den USB-Port öffnen (z. B. `pio device monitor`). Das Gerät wartet bis zu 30 s auf den Monitor und meldet dann `SELBSTTEST ok`.

## Build-Flags

Unter PowerShell vor `pio run` setzen, zum Beispiel `$env:PLATFORMIO_BUILD_FLAGS="-D DEMO"`.

| Flag | Wirkung |
|---|---|
| `ANTENNE_EXTERN=0` | Antenne auf der Platine statt der externen, für Tests am Tisch |
| `LED_AN=HIGH` | dreht die Status-LED um |
| `DEMO` | speist echte Beispiel-Frames in die Dekodierung ein, für Screenshots ohne Auto. Auf den Bus geht dabei nichts, danach wieder normal flashen. |
| `SELBSTTEST` | siehe oben |

Die Gebläsewerte der Campingstufen stehen in `CAMP_WERT` (`src/main.cpp`).
