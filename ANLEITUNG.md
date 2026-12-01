# Wassermonitor – Anleitung

Der Wassermonitor zeigt die Wasserqualität von Berliner Messstationen. Die Messwerte werden alle 10 Minuten aus dem Internet geladen und bewertet. Der Monitor zeigt eine Empfehlung an, ob Wasser entnommen werden sollte. 

Oben auf dem Display stehen ein Gruß und der Gesamtstatus: grün bei normalen Werten, orange bei auffälligen und rot bei kritischen. Jede Seite zeigt eine Messstation mit bis zu sechs Kacheln, gewechselt wird durch Wischen nach links oder rechts. Eine Kachel zeigt den aktuellen Wert und einen Balken, dessen grüner Teil der Normalbereich ist. Rote Striche markieren die kritischen Grenzen. Das Symbol oben rechts zeigt den Zustand: ein Haken für normal, ein Pfeil nach unten oder oben für zu niedrig oder zu hoch, rot für kritisch. Unten links steht die Änderung gegenüber gestern zur selben Uhrzeit, unten rechts die Uhrzeit der Messung. Auch eine schnelle Änderung kann ein Warnzeichen sein, selbst wenn der Wert noch normal ist. Ein farbiger Rahmen zeigt, dass der Wert oder die Änderung auffällig ist.

Die letzte Seite zeigt eine Empfehlung zur Wasserentnahme. „Entnahme möglich“ bedeutet, dass alle Werte normal sind. „Möglich, Werte beobachten“ bedeutet, dass Werte auffällig, aber nicht kritisch sind. „Nicht entnehmen“ erscheint, sobald ein Wert oder eine Änderung kritisch ist, und bleibt danach 48 Stunden bestehen, auch wenn die Werte schon wieder normal sind. 

Zeigt eine Kachel „—“ oder ein Warndreieck, konnten keine aktuellen Daten geladen werden. Ein grauer Wert mit Warndreieck ist zu alt und wird nicht bewertet. Der Grund steht in der Web-App im „Abfrage-Protokoll“. Erscheint auf dem Display wieder die WLAN-Einrichtung, war das Heim-WLAN nicht erreichbar. Der Monitor versucht dann alle fünf Minuten erneut, sich zu verbinden.

## Einrichtung des Geräts

Für die Einrichtung werden ein USB-Netzteil und ein Smartphone oder Computer mit WLAN benötigt.

1. Der Monitor wird an das USB-Netzteil angeschlossen. Beim ersten Start erscheint auf dem Display die WLAN-Einrichtung mit einem QR-Code.
2. Der QR-Code wird mit dem Smartphone gescannt. Damit wird das Smartphone mit dem WLAN „Wassermonitor-Setup“ verbunden. Das Passwort steht auch auf dem Display.
3. Die Einrichtungsseite öffnet sich automatisch. Falls nicht, wird `http://192.168.4.1` im Browser geöffnet.
4. Das Heim-WLAN wird ausgewählt, das Passwort eingegeben und „Speichern und neu starten“ angetippt. Der Monitor startet neu, verbindet sich mit dem Heim-WLAN und lädt die ersten Messwerte.
5. Das Smartphone wird wieder mit dem Heim-WLAN verbunden. Auf dem Display wird bis zur letzten Seite gewischt und der dortige QR-Code gescannt. Damit öffnet sich die Web-App. Alternativ wird `http://wassermonitor.local` im Browser geöffnet.
6. In der Web-App werden Abfrageintervall und Darstellung (hell oder dunkel) gewählt. Werkseitig sind die Stationen Müggelspree Rahnsdorf und Dahme Schmöckwitz mit fünf Messwerten eingerichtet.
7. Für jeden Messwert werden bei Bedarf Normalbereich, kritische Grenzen und die erlaubte Änderung in 24 Stunden angepasst. Ein leeres Feld wird nicht geprüft. „Max. Alter“ legt fest, ab wann ein Messwert als veraltet gilt. Kacheln können als Messwert, Uhrzeit, letzte Abfrage oder leer belegt werden.
8. Für eine andere Datenquelle wird die Adresse des Messwerts geändert. Darin wird `{date}` durch das heutige Datum und `{date-2}` durch das Datum von vor zwei Tagen ersetzt. Mit „Testen“ wird die Adresse sofort geprüft.
9. Die Änderungen werden mit „Speichern“ übernommen. Der Monitor zeigt sie sofort an.

Die Einstellungen bleiben auch nach einem Stromausfall erhalten. „Auf Standard zurücksetzen“ stellt die Werkseinstellung der Seiten und Grenzen wieder her. Für ein anderes WLAN wird in der Web-App „WLAN vergessen und Setup starten“ gedrückt und die Einrichtung ab Schritt 2 wiederholt.

## Letzte Möglichkeit: Firmware neu aufspielen

Verhält sich der Monitor dauerhaft falsch und helfen weder ein Neustart (Netzteil kurz trennen) noch „Auf Standard zurücksetzen“ oder „WLAN vergessen und Setup starten“, wird die Firmware neu aufgespielt. Dafür werden ein Computer mit Internet und ein USB-Datenkabel benötigt. Der Quellcode liegt auf GitHub: https://github.com/vincenteichhorn/wassermonitor

1. Auf dem Computer werden einmalig `git` und `arduino-cli` installiert und die Schritte unter „Setup“ in der README des Repositorys ausgeführt.
2. Das Repository wird geklont: `git clone https://github.com/vincenteichhorn/wassermonitor.git`
3. Der Monitor wird per USB an den Computer angeschlossen. `arduino-cli board list` zeigt den Anschluss, zum Beispiel `/dev/ttyACM0` unter Linux oder `COM3` unter Windows.
4. Im Ordner `wassermonitor` wird die Firmware gebaut und aufgespielt: `arduino-cli compile --upload -p <Anschluss> .`

Einstellungen und WLAN bleiben dabei erhalten. Liegt der Fehler in den gespeicherten Daten, wird zusätzlich der gesamte Speicher gelöscht:

`arduino-cli compile --upload -p <Anschluss> --fqbn esp32:esp32:esp32s3:FlashSize=16M,PSRAM=opi,PartitionScheme=app3M_fat9M_16MB,EraseFlash=all .`

Danach startet der Monitor wie neu mit der WLAN-Einrichtung (ab Schritt 1). Auch eine laufende Entnahmesperre ist dann gelöscht.
