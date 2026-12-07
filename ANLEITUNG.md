# Wassermonitor – Anleitung

Der Wassermonitor zeigt die Wasserqualität Berliner Messstationen und empfiehlt, ob Wasser entnommen werden kann. Die Messwerte werden alle 10 Minuten aktualisiert.

## Das Display

Jede Seite zeigt eine Messstation, gewechselt wird durch Wischen. Die letzte Seite zeigt die Empfehlung und einen QR-Code zur Web-App. Oben steht der Gesamtstatus: grün = alle Werte normal, orange = Werte auffällig, rot = mindestens ein Wert kritisch.

Eine Kachel zeigt Name, Zustand (Haken = normal, Pfeil = zu niedrig/zu hoch, rot = kritisch), aktuellen Wert, einen Balken (grün = Normalbereich, roter Strich = kritische Grenze), die Änderung zu gestern zur gleichen Uhrzeit und die Messzeit. Ein farbiger Rahmen markiert einen auffälligen Wert oder eine auffällige Änderung.

## Empfehlung zur Entnahme

- **Entnahme möglich**: Alle Werte normal.
- **Möglich, Werte beobachten**: Werte auffällig, aber nicht kritisch.
- **Nicht entnehmen**: Ein Wert oder eine Änderung ist kritisch. Gilt danach 48 Stunden.
- **Unklar**: Keine aktuellen Daten.

## Einrichtung

Benötigt werden ein USB-Netzteil und ein Smartphone.

1. Der Monitor wird an das USB-Netzteil angeschlossen. Das Display zeigt einen QR-Code für die WLAN-Einrichtung.
2. Der QR-Code wird mit dem Smartphone gescannt. Die Einrichtungsseite öffnet sich, sonst wird `http://192.168.4.1` aufgerufen.
3. Das Heim-WLAN wird ausgewählt, das Passwort eingegeben und „Speichern und neu starten“ angetippt.
4. Mit dem Smartphone im Heim-WLAN wird die Web-App über den QR-Code auf der letzten Display-Seite oder über `http://wassermonitor.local` geöffnet.

## Einstellungen

In der Web-App werden Abfrageintervall und Darstellung sowie für jeden Messwert Normalbereich, kritische Grenzen und erlaubte Änderung in 24 Stunden eingestellt. Leere Felder werden nicht geprüft. Änderungen werden mit „Speichern“ übernommen und bleiben auch bei Stromausfall erhalten. „Auf Standard zurücksetzen“ stellt die Werkseinstellung wieder her.

## Störungen

- **„—“ oder Warndreieck**: Keine aktuellen Daten. Der Grund steht in der Web-App im „Abfrage-Protokoll“.
- **Grauer Wert mit Warndreieck**: Messwert zu alt, er wird nicht bewertet.
- **WLAN-Einrichtung erscheint**: Heim-WLAN nicht erreichbar. Alle fünf Minuten wird ein neuer Versuch gestartet.
- **Anderes WLAN**: In der Web-App wird „WLAN vergessen und Setup starten“ gedrückt, dann die Einrichtung ab Schritt 2 wiederholt.

## Messstationen

Werkseitig eingerichtet sind **Müggelspree · Rahnsdorf** (Nr. 111) und **Dahme · Schmöckwitz** (Nr. 211) aus dem Wasserportal Berlin. Eine Karte enthält die PDF-Anleitung.

## Firmware neu aufspielen

Nur nötig, wenn weder ein Neustart noch „Auf Standard zurücksetzen“ hilft. Benötigt werden ein Computer mit `git` und `arduino-cli` (Einrichtung siehe [README](README.md)) und ein USB-Datenkabel.

1. Das Repository wird geklont: `git clone https://github.com/vincenteichhorn/wassermonitor.git`
2. Der Monitor wird per USB angeschlossen. `arduino-cli board list` zeigt den Anschluss, z. B. `/dev/ttyACM0` oder `COM3`.
3. Die Firmware wird im Ordner `wassermonitor` gebaut und aufgespielt: `arduino-cli compile --upload -p <Anschluss> .`

Einstellungen und WLAN bleiben erhalten. Zum Löschen des gesamten Speichers, auch der Entnahmesperre, wird stattdessen dieser Befehl verwendet:

`arduino-cli compile --upload -p <Anschluss> --fqbn esp32:esp32:esp32s3:FlashSize=16M,PSRAM=opi,PartitionScheme=app3M_fat9M_16MB,EraseFlash=all .`
