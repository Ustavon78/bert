# Secure Boot v2 — Stand und Aktivierung

## Was schon läuft

- Jede Firmware wird **offline signiert** (`tools/sign_firmware.py`).
- Der Server prüft die Signatur bei **Upload** und **Download**.
- Ohne gültige Signatur nimmt der Server keine Datei an, sobald der
  öffentliche Schlüssel unter `firmware/keys/secure-boot-key.pub.pem` liegt.
- Das Gerät meldet beim Checkin, ob Secure Boot und Flash Encryption aktiv
  sind. Die Verwaltung zeigt das an.

Das schützt den Weg über den Server. Es schützt **nicht** gegen jemanden, der
per USB eine fremde Firmware auf das Gerät schreibt. Dafür muss Secure Boot im
Chip aktiviert werden (eFuse).

## Warum noch nicht brennen

Espressif schreibt diese Reihenfolge vor:

1. **Flash Encryption** aktivieren.
2. **Secure Boot v2** aktivieren.

Grund: Secure Boot schützt die Lesbarkeit des Signaturschlüssels im eFuse
(`RD_DIS`). Danach lässt sich Flash Encryption nicht mehr sauber einrichten.
Wer Secure Boot zuerst brennt, kann Flash Encryption später nur noch über einen
Sonderweg nachrüsten.

Deshalb gilt für Version 1.0:

- Signieren und Prüfen: **aktiv**.
- Secure Boot eFuse: **nicht brennen**, solange Flash Encryption offen ist.
- Erst wenn beide zusammen auf einem Testgerät laufen, alle Geräte umstellen.

## PlatformIO kann Secure Boot nicht

Espressif sagt ausdrücklich: Mit PlatformIO und dem Arduino-Framework lässt
sich Secure Boot nicht aktivieren. Der mitgelieferte Bootloader ist nicht
signiert und prüft keine Signaturen.

Der Release-Build mit Secure Boot braucht deshalb ESP-IDF mit Arduino als
Component:

```bash
# Arduino core als IDF component, siehe
# https://docs.espressif.com/projects/arduino-esp32/en/latest/esp-idf_component.html
idf.py set-target esp32       # Waveshare board; XIAO EE05: esp32s3
idf.py menuconfig     # Security features -> Enable hardware Secure Boot
idf.py build
```

Die Datei `sdkconfig.defaults` in diesem Ordner enthält die nötigen Optionen.
Der Pfad zum privaten Schlüssel steht dort relativ zum Projekt. Der Schlüssel
selbst bleibt außerhalb des Repositories.

Danach:

```bash
# Bootloader, Partitionstabelle und App signieren (macht idf.py mit
# CONFIG_SECURE_BOOT_BUILD_SIGNED_BINARIES automatisch)
idf.py flash
```

Beim ersten Start brennt der Bootloader den Schlüssel-Digest in das eFuse.
Das ist **endgültig**. Nur mit einem Testgerät beginnen.

## Prüfen

```bash
# Signatur der App
espsecure.py verify_signature --version 2 \
    --keyfile secure-boot-key.pub.pem dist/xiao_ee05_0.5.0.bin

# Status im Gerät (serielle Konsole)
# Die Firmware meldet "sb" und "fe" beim Checkin; die Verwaltung zeigt sie an.
```

## Rettung

- ROM-Download-Modus bleibt offen. `DIS_DOWNLOAD_MODE` **nicht** brennen.
- Rettung braucht ein signiertes Image und den Signaturschlüssel.
- Zwei Offline-Kopien des Schlüssels sind Pflicht.
