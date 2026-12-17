# LED-Matrix Animator

Pixel-Animationen im Browser zeichnen und per WLAN auf die **Waveshare ESP32-S3-Matrix** (8×8) laden.
Die Web-App läuft direkt auf dem ESP – kein Server nötig.

![Web-App mit Editor, Effekten, Playlist und Nachtmodus](docs/screenshots/webapp.png)

<p>
  <img src="docs/screenshots/mobile.png" alt="Web-App auf dem Handy" width="260">
  <img src="docs/screenshots/editor.png" alt="Pixel-Editor mit Frames und Vorschau" width="520">
</p>

```
web/index.html              Web-App (Editor, Vorlagen, Geräteverwaltung)
firmware/led_matrix/        Arduino-Sketch
  led_matrix.ino
  web_index.h               generiert aus web/index.html – nicht bearbeiten
tools/build.sh              HTML einbetten, kompilieren, optional flashen
```

## Einrichtung

Voraussetzungen (einmalig):

```sh
arduino-cli core install esp32:esp32
arduino-cli lib install "Adafruit NeoPixel" WiFiManager
```

Board per USB-C anschliessen, Port finden und flashen:

```sh
arduino-cli board list               # z. B. /dev/cu.usbmodem1101
tools/build.sh /dev/cu.usbmodem1101
```

Falls der Upload nicht startet: **BOOT** gedrückt halten, kurz **RESET** drücken, BOOT loslassen, nochmals flashen.

## Erster Start

| LEDs in der Mitte | Bedeutung |
|---|---|
| blau | verbindet mit WLAN |
| lila | Einrichtungsmodus: mit WLAN **LED-Matrix-Setup** verbinden, Heim-WLAN wählen |
| grün | verbunden |

Danach im Browser **http://matrix.local** öffnen (oder die IP aus dem Router).

**WLAN zurücksetzen:** BOOT-Taste 5 Sekunden halten (LEDs rot) → Neustart im Einrichtungsmodus.

## Funktionen

- **Editor** mit Live-Vorschau auf der Matrix (📡 „Live auf Matrix“)
- **Vorlagen** (im Browser berechnet) und **Effekte** (auf dem ESP berechnet: Feuer, Plasma, Game of Life, Funkeln, Digitaler Regen, Atmen; Farbe und Tempo einstellbar)
- **Playlist** aus Animationen und Effekten mit Dauer pro Eintrag
- **Nachtmodus**: zeitgesteuert gedimmt oder aus (Zeit per NTP, Zeitzone MEZ/MESZ)
- Die Matrix merkt sich nach einem Neustart, was zuletzt lief
- **Drehen** (⟳ in der Kopfzeile): Bild in 90°-Schritten drehen, falls die Ausrichtung im Gehäuse nicht stimmt – wird gespeichert

## Gehäuse (3D-Druck)

Parametrisches Modell in `cad/enclosure.py` (build123d), Dateien in `cad/out/`:

![Gehäuse: Front mit Diffusor, Rückdeckel, Schnitt mit Board](docs/screenshots/gehaeuse.png)


| Datei | Inhalt |
|---|---|
| `front_gehaeuse_diffusor.3mf` / `.step` | Gehäuse (schwarz) + Diffusor (transparent) als getrennte Bodies, bereits in Druckorientierung |
| `deckel.stl` / `.step` | Rückdeckel zum Einklicken |
| `gehaeuse.stl`, `diffusor.stl` | dasselbe einzeln; in Bambu Studio beide zusammen importieren → „als ein Objekt mit mehreren Teilen“ |

Neu erzeugen / anpassen (Masse stehen oben in der Datei):

```sh
uv venv --python 3.12 cad/.venv && VIRTUAL_ENV=cad/.venv uv pip install build123d matplotlib
cad/.venv/bin/python cad/enclosure.py
cad/.venv/bin/python cad/check.py <esp32-s3-matrix.stp>   # Kollisionsprüfung + Vorschaubild
```

Das Board-Modell gibt es bei Waveshare: `files.waveshare.com/wiki/ESP32-S3-Matrix/esp32-s3-matrix-3d.zip`.

**Drucken:** Gehäuse mit der Front nach unten, Diffusor-Teil transparentem Filament zuweisen (AMS),
0,2 mm Schichthöhe, keine Stützen. Deckel mit der Aussenseite nach unten.
**Montage:** Board mit den LEDs voran in die Tasche legen (USB-C zur Öffnung), Deckel einklicken –
die vier Eckstifte klemmen die Platine gegen das Raster. BOOT-Taste durch das kleine Loch im Deckel.

## Hinweise

- Helligkeit ist in der Firmware auf 40/255 begrenzt (Waveshare warnt vor Überhitzung).
- Beim ersten Test prüfen: Stimmen die Farben (Rot ist rot?)? Sonst in `led_matrix.ino` `NEO_RGB` ↔ `NEO_GRB` tauschen.
  Die Ausrichtung lässt sich in der Web-App mit ⟳ korrigieren.
- Max. 600 Frames pro Animation, ca. 1,4 MB Speicher für Animationen.

## Lizenz

[MIT](LICENSE) – frei verwendbar, veränderbar und weitergebbar.
