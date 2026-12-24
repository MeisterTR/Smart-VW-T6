"""Mitschnitt vom Komfort-CAN über das Smart VW T6 (USB oder WLAN).

Schreibt logs/<Datum_Zeit>.csv im GVRET-Format (öffnet auch SavvyCAN), Zeitstempel in µs ab Start (PC-Uhr).
Zeigt live, wann der Bus aufwacht und einschläft, und nach jedem Aufwachen die CAN-IDs in der
Reihenfolge, in der sie zum ersten Mal auftauchen.

Aufruf:     python mitschnitt.py [COMx]     (ohne Port: sucht den ESP32 am USB)
Übers WLAN: python mitschnitt.py socket://smart-vw-t6.local:3333     (vorher im Web unter Setup -> Diagnose freigeben)
Selbsttest: python mitschnitt.py --test
Braucht pyserial: pip install pyserial

Senden: SLCAN-Zeilen (z. B. t74680322F18755555555) in senden.txt neben diesem Skript legen.
Das Skript schickt sie an das Gerät und löscht die Datei. Am besten als senden.tmp schreiben und
umbenennen, damit nie eine halbe Datei gelesen wird. Gesendete Frames stehen mit Dir=Tx im Log.
"""
import datetime
import pathlib
import sys
import time

SCHLAF_NACH_S = 2.0
ORDNER = pathlib.Path(__file__).parent


def parse(line):
    """SLCAN-Zeile 't40C80C02...' -> (id, extended, data) oder None."""
    if not line or line[0] not in "tT":
        return None
    n = 3 if line[0] == "t" else 8
    try:
        ident = int(line[1:1 + n], 16)
        dlc = int(line[1 + n])
        data = bytes.fromhex(line[2 + n:2 + n + 2 * dlc])
    except (ValueError, IndexError):
        return None
    if len(data) != dlc:
        return None
    return ident, line[0] == "T", data


def parse_tx(line):
    """Rückmeldung '#tx t438... ok' oder '#ich t5D3... ok' -> (frame wie parse(), ok) oder None."""
    parts = line.split()
    if len(parts) != 3 or parts[0] not in ("#tx", "#ich"):
        return None
    fr = parse(parts[1])
    return (fr, parts[2] == "ok") if fr else None


def csv_zeile(ts, richtung, ident, ext, data):
    hexd = [f"{b:02X}" for b in data] + ["00"] * (8 - len(data))
    return f"{int(ts * 1e6)},{ident:08X},{str(ext).lower()},{richtung},0,{len(data)},{','.join(hexd)},\n"


def isotp_rx(ident, data, now, diag_tx, pending):
    """Diagnose-Antworten (VW: Antwort-ID = Anfrage-ID + 0x6A) zusammensetzen.
    Gibt (Flusskontroll-Zeile oder None, fertige Nutzdaten oder None) zurück."""
    req = ident - 0x6A
    if not (0x700 <= ident <= 0x7FF and data and now - diag_tx.get(req, -99) < 3):
        return None, None
    pci = data[0] >> 4
    if pci == 0:
        return None, bytes(data[1:1 + (data[0] & 0x0F)])
    if pci == 1 and len(data) >= 2:
        pending[ident] = [((data[0] & 0x0F) << 8) | data[1], bytes(data[2:])]
        return f"t{req:03X}8300000" + "55" * 5, None   # Flusskontrolle: alles senden, keine Pause
    if pci == 2 and ident in pending:
        size, got = pending[ident]
        got += bytes(data[1:])
        if len(got) >= size:
            del pending[ident]
            return None, got[:size]
        pending[ident][1] = got
    return None, None


def find_port():
    from serial.tools import list_ports
    for p in list_ports.comports():
        if p.vid == 0x303A:  # Espressif-USB
            return p.device
    sys.exit("Keinen ESP32 per USB gefunden. Port angeben, z. B.: python mitschnitt.py COM4")


def mitschneiden(ser, sock, f):
    send_file = ORDNER / "senden.txt"
    send_file.unlink(missing_ok=True)  # alte Befehle nie beim Start ausführen
    t0 = time.monotonic()
    seen, buf, last, awake = set(), b"", 0.0, False
    diag_tx, isotp_pending = {}, {}
    while True:
        if send_file.exists():
            try:  # Windows sperrt die Datei kurz, solange sie umbenannt wird
                cmds = send_file.read_text(encoding="ascii", errors="ignore").split()
                send_file.unlink()
            except PermissionError:
                cmds = []  # nächste Runde nochmal
            for c in cmds:
                ser.write(c.encode() + b"\r")
        buf += ser.read(4096 if sock else ser.in_waiting or 1)  # in_waiting kennt bei socket:// nur 0/1
        *lines, buf = buf.split(b"\r")
        now = time.monotonic()
        ts = now - t0
        for raw in lines:
            line = raw.decode("utf-8", "ignore").strip()
            if line.startswith("#st"):  # Meldung des Geräts
                print(f"{ts:8.2f}s  >>> {line[4:]}", flush=True)
                continue
            if line.startswith(("#tx", "#ich")):  # #tx = vom PC geschickt, #ich = vom Gerät selbst gesendet
                eigen = line.startswith("#ich")
                print(f"{ts:8.2f}s  >>> {'GERÄT' if eigen else 'GESENDET'} {line.split(' ', 1)[-1]}", flush=True)
                tx = parse_tx(line)
                if tx and tx[1]:
                    f.write(csv_zeile(ts, "Tx", *tx[0]))
                    if 0x700 <= tx[0][0] <= 0x7FF and not eigen:  # eigene Diagnose beantwortet das Gerät selbst
                        diag_tx[tx[0][0]] = now
                continue
            fr = parse(line)
            if not fr:
                continue
            ident, ext, data = fr
            f.write(csv_zeile(ts, "Rx", ident, ext, data))
            fc, payload = isotp_rx(ident, data, now, diag_tx, isotp_pending)
            if fc:
                ser.write(fc.encode() + b"\r")
            if payload is not None:
                text = "".join(chr(b) if 32 <= b < 127 else "." for b in payload)
                print(f"{ts:8.2f}s  <<< DIAG {ident:03X}: {payload.hex(' ').upper()}  |{text}|", flush=True)
            last = now
            if not awake:
                awake = True
                print(f"{ts:8.2f}s  Bus wach", flush=True)
            if ident not in seen:
                seen.add(ident)
                print(f"{ts:8.2f}s  neu: {ident:03X}  {data.hex(' ').upper()}", flush=True)
        if awake and now - last > SCHLAF_NACH_S:
            awake = False
            seen.clear()  # beim nächsten Aufwachen die Reihenfolge neu zeigen
            print(f"{ts:8.2f}s  Bus schläft", flush=True)


def main():
    import serial
    port = sys.argv[1] if len(sys.argv) > 1 else find_port()
    out = ORDNER / "logs" / datetime.datetime.now().strftime("%Y-%m-%d_%H%M%S.csv")
    sock = port.startswith("socket://")
    try:
        if sock:
            ser = serial.serial_for_url(port, timeout=0.01)
        else:
            ser = serial.Serial()
            ser.port, ser.baudrate, ser.timeout = port, 460800, 0.5  # bei USB zählt die Baudrate nicht
            ser.dtr = ser.rts = False  # sonst kann das Öffnen den ESP32 neu starten
            ser.open()
        out.parent.mkdir(exist_ok=True)
        print(f"Mitschnitt {port} -> {out}  (Ende mit Strg+C)", flush=True)
        with open(out, "w", newline="", buffering=1) as f:  # zeilengepuffert: bei Abbruch geht nichts verloren
            f.write("Time Stamp,ID,Extended,Dir,Bus,LEN,D1,D2,D3,D4,D5,D6,D7,D8\n")
            mitschneiden(ser, sock, f)
    except KeyboardInterrupt:
        print("Beendet.")
    except serial.SerialException as e:
        sys.exit(f"Verbindung zu {port} klappt nicht oder ist weg: {e}")


def test():
    assert parse("t40C80C02010408040000") == (0x40C, False, bytes.fromhex("0C02010408040000"))
    assert parse("T123456782ABCD") == (0x12345678, True, b"\xab\xcd")
    assert parse("t1232AA") is None      # zu kurz
    assert parse("t40C8ZZ") is None      # kein Hex
    assert parse("") is None and parse("F") is None
    assert parse_tx("#tx t5D320200 ok") == ((0x5D3, False, b"\x02\x00"), True)
    assert parse_tx("#ich t5D320200 FEHLER")[1] is False
    assert parse_tx("#tx t43 ungueltig") is None
    assert csv_zeile(1.5, "Rx", 0x5D3, False, b"\x02\x00") == "1500000,000005D3,false,Rx,0,2,02,00,00,00,00,00,00,00,\n"
    dt, pend = {0x746: 10.0}, {}
    assert isotp_rx(0x7B0, bytes.fromhex("027E00AAAAAAAAAA"), 10.1, dt, pend) == (None, b"\x7e\x00")
    assert isotp_rx(0x7B0, bytes.fromhex("027E00AAAAAAAAAA"), 20.0, dt, pend) == (None, None)  # zu alt
    assert isotp_rx(0x7B0, bytes.fromhex("100962F187374530"), 10.1, dt, pend)[0] == "t74683000005555555555"
    assert isotp_rx(0x7B0, bytes.fromhex("2139303730343041"), 10.2, dt, pend) == (None, bytes.fromhex("62F187374530393037"))
    print("ok")


if __name__ == "__main__":
    if sys.argv[1:] == ["--test"]:
        test()
    elif sys.argv[1:2] in (["-h"], ["--help"]):
        print(__doc__)
    else:
        main()
