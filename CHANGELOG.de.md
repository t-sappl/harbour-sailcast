# Änderungen

## 1.8.2 (2026-12-27)

**Auswählen …**: mehrere Einträge gemeinsam löschen, behalten, entfernen oder verschieben, die Downloads eines Podcasts automatisch behalten und kein Hängen mehr beim Laden auf eine langsame Speicherkarte.

### Neu

- **Auswählen …:** mehrere Einträge markieren und gemeinsam bearbeiten: Downloads löschen, behalten oder nicht mehr behalten, aus der Playlist oder einer Liste entfernen, in eine andere Liste verschieben sowie gemerkte Favoriten und Lesezeichen verschieben oder löschen.
- **Downloads automatisch behalten:** ein Schalter je Podcast, für Feeds, die nur die neuesten Folgen anbieten. Jeder fertige Download wird dann behalten.
- **Alle Lesezeichen löschen**, für eine Folge oder einen Podcast, auf der Seite „Gemerkt“. Favoriten bleiben.
- **Nicht mehr behalten** kann die Downloads gleich mit löschen.

### Geändert

- **„Download löschen“ und „Lesezeichen löschen“** zählen direkt auf dem Eintrag herunter, so lassen sich mehrere nacheinander löschen.
- **Kürzere Menüs:** ein „Auswählen …“ ersetzt die einzelnen Einträge für mehrere.
- **„Download behalten“** wirkt sofort, wenn die Datei nicht verschoben werden muss.
- **„Abbestellen“** ist in den Podcast-Einstellungen ein roter Knopf. Der zweite Schalter zum Gruppieren nach Podcast in den Einstellungen ist weg; er ist auf der Seite „Neue Folgen“.

### Behoben

- **Speicherkarte:** Die App bleibt nicht mehr stehen, während Folgen auf eine langsame Karte geladen werden.
- **Zwei Countdowns nacheinander:** Die erste Aktion ging verloren, wenn innerhalb weniger Sekunden eine zweite startete.
- **Viele Downloads löschen** blockiert die App nicht mehr und zeigt den Fortschritt.
- **Kontextmenü:** „Download“ und andere Aktionen schließen das Menü ohne Ruckeln.

## 1.8.1 (2026-12-25)

Ein kleines Update für die Listen, die sich selbst füllen.

### Neu

- **Länge der Folge:** Eine Liste, die sich selbst füllt, kann eine Mindest- und eine Höchstlänge haben, zum Beispiel höchstens 45 Minuten für den Arbeitsweg.
- **Aus der Playlist in die Liste:** Passende Folgen, die schon in der Playlist sind, lassen sich beim Speichern in die Liste verschieben. Angefangene und fixierte Folgen und die Folge im Player bleiben, wo sie sind.
- **„Nicht mehr automatisch füllen“:** Eine Liste wird wieder von Hand gefüllt und behält ihre Folgen. Halte dazu die Liste gedrückt oder öffne „Listen verwalten“.

### Geändert

- **„Passende Folgen“:** Die Vorschau zeigt jetzt Cover und was mit jeder Folge passiert: Sie wird hinzugefügt, aus der Playlist verschoben oder bleibt, wo sie ist. Das gefundene Wort ist hervorgehoben, und ein Tipp zeigt den ganzen Titel.
- **Versionsverlauf:** Nach einem Update über mehrere Versionen zeigt die Seite „Über Sailcast“ alles, was für dich neu ist, nicht nur die letzte Version.
- **Zahlen erklärt:** Passen mehr als 50 Folgen, steht jetzt dabei, dass nur die neuesten 50 hinzukommen und wie viele ältere draußen bleiben.

### Behoben

- **„Automatisch füllen“** springt nicht mehr, wenn du die Länge oder einen Schalter änderst.
- **Entdecken, „Neu“ auf Englisch:** Podnews bietet derzeit keine Liste an. Sailcast sagt das und versucht es alle drei Tage wieder, statt einen Fehler zu zeigen.
- **Serverfehler** wie „Gateway Timeout“ erscheinen als klare Meldung in deiner Sprache.
- **Hörbuch als gehört markieren** zählt jetzt „Dateien“ statt „Folgen“.

## 1.8 (2026-12-25)

Das Weihnachts-Release: auf dein Podcast-Jahr zurückblicken, eigene Hörbücher hören, Transkripte mitlesen, eigene Listen anlegen und alles auf ein neues Telefon oder eine neue Speicherkarte mitnehmen.

### Neu

- **Mein Podcast-Jahr:** dein Hören auf einen Blick, als Bild zum Teilen oder als Webseite: gehörte Stunden, meistgehörte Podcasts, die Entdeckung des Jahres und deine Monate. Auch für die letzten 30 Tage, das letzte Jahr oder alles, mit eigener Überschrift. Von Mitte Dezember bis Ende Januar erinnert eine Zeile auf der Startseite daran, wenn es genug zu zeigen gibt. Alles entsteht am Telefon, und nichts verlässt es, bevor du es teilst.
- **Eigene Listen:** Neben der Playlist kannst du eigene Listen anlegen, zum Beispiel zum Einschlafen oder für den Arbeitsweg. Eine Liste spielt ihre Folgen der Reihe nach und hält am Ende an. Eine Liste kann sich auch selbst füllen: mit allen neuen Folgen der gewählten Podcasts oder Ordner oder nur mit denen, die bestimmte Wörter im Titel oder im Podcast-Namen enthalten. Eine Vorschau zeigt, was passt. Für Nachrichten behält sie auf Wunsch nur die neueste Folge jedes Podcasts.
- **Hörbücher und Vorlesungen aus einem Ordner:** Füge einen Ordner vom Telefon oder von der Speicherkarte hinzu, und jeder Unterordner wird ein Hörbuch auf der Seite „Podcasts“, mit Cover, Fortschritt und „Weiterhören“. Die Dateien spielen nacheinander. Sailcast liest sie nur: Sie werden nie geändert, verschoben oder gelöscht, und nichts davon wird synchronisiert oder geteilt. Ordner mit Aufnahmen lassen sich stattdessen als Podcast-Folgen hinzufügen, nach Datum sortiert.
- **Alle laden:** Playlist und Listen lassen sich in einem Zug herunterladen, Größe und freier Platz stehen vorher da.
- **Transkripte:** Bietet ein Podcast eines an, kannst du mitlesen und mit einem Tipp auf einen Absatz ab dort hören. Mit heruntergeladenen Folgen kommen sie von selbst (abschaltbar), sie lassen sich für einen ganzen Podcast nachladen, und „Meine Podcasts durchsuchen“ findet Stellen in allen. Absätze lassen sich kopieren, teilen oder als Lesezeichen speichern. Auch eigene Dateien gehen (SRT, VTT, JSON, HTML oder Text), zum Beispiel aus Speech Note. Bei behaltenen Folgen wird das Transkript auch neben der Audiodatei gespeichert.
- **Gemerkt:** eine neue Seite für Favoriten (das Herz, für ganze Folgen) und Lesezeichen (für Stellen in einer Folge), mit Ordnern, Suche und Filter. Favoriten werden nie automatisch gelöscht.
- **Gemerktes exportieren:** Favoriten und Lesezeichen als lesbare Textdatei mit Zitaten aus den Transkripten, die Sailcast auch wieder einlesen kann.
- **Auf neues Telefon umziehen:** Schritt für Schritt mit Speicherkarte, nur mit der Sicherung oder durch Kopieren der Ordner. Das neue Telefon findet deine Downloads wieder und fragt nur nach den Passwörtern.
- **Aufgaben für die Speicherkarte:** alle Downloads verschieben, Karte leeren oder wechseln, mit Fortschritt und „Anhalten“. Danach können die Downloads auf die neue Karte zurück.
- **Abbestellen** zeigt jetzt alle Möglichkeiten auf einer Seite, sodass ein Podcast auch enden kann, ohne dass seine Folgen verloren gehen: abbestellen, ohne neue Folgen behalten oder behalten und alle Folgen sichern.
- **Als Text teilen:** ein Podcast oder ein Ordner als Nachricht. Für Texte und Webseiten wählst du Deutsch, Englisch oder Französisch.

### Geändert

- **Webseite „Meine Podcasts teilen“:** Suchfeld, Filter nach Ordner und Kategorie, „Abonnieren“ kopiert die Feed-Adresse für jede Podcast-App, und Cover werden größer, wenn man darauf zeigt oder tippt.
- **Geteilte Texte** zu Folgen, Lesezeichen, Transkripten, Podcasts und Ordnern sehen alle gleich aus und verlinken Folge und Podcast.
- **Cover:** Antippen des Covers eines Podcasts oder Hörbuchs zeigt es groß.
- **App-Cover:** Ist keine Folge geladen, startet eine Play-Taste die nächste aus der Playlist.
- **Deutsche und französische Texte:** Beide Übersetzungen wurden ganz durchgesehen; dasselbe heißt jetzt überall gleich.
- **Viel kleinere Sicherungen:** Sie werden auf rund ein Viertel gepackt, am Telefon, auf der Karte und in der Nextcloud. Ältere werden einmal im Hintergrund gepackt, und große alte Kopien in der Nextcloud kannst du aufräumen.
- **Sichern und Wiederherstellen ohne Warten:** Beides läuft im Hintergrund, Übertragungen zeigen ihren Fortschritt und lassen sich stoppen. Jede Sicherung wird geprüft, bevor sie deine Daten ersetzt. Eigene Transkripte sind dabei.
- **„Was möchtest du tun?“:** Die häufigsten Aufgaben stehen oben auf den Einstellungsseiten.
- **In „Neue Folgen“ ausblenden:** Podcasts wechseln sofort den Platz, du kannst die ausgeblendeten Folgen ansehen, und „Rückgängig“ holt deine Auswahl zurück.
- **Speicherplatz:** ein Hinweis, wenn der Platz am Telefon knapp wird, und eine klare Liste, was Sailcast von selbst löscht.
- **Klarere Knöpfe und Zahlen:** Beim Als-gehört-Markieren steht, wie viele Folgen es sind, und der Countdown lässt sich abbrechen; beim Abbestellen eines ganzen Ordners läuft eine gemeinsame Anzeige.
- **Leichter zu finden:** „Podcast hinzufügen“ steht immer im Pulldown-Menü der Podcasts-Seite, „Einstellungen“ auch auf der Playlist.

### Behoben

- **Behaltene Folgen auf der Speicherkarte** werden beim Abbestellen nicht mehr gelöscht (Fehler seit 1.6).
- **Nur über WLAN:** Fällt das WLAN aus, halten laufende Downloads an und gehen von selbst weiter, sobald es wieder da ist.
- **Speicherkarte:** Eine neue oder neu formatierte Karte führt nicht mehr in eine Sackgasse.
- **Abbestellen** sagt vorher, wenn Favoriten oder Lesezeichen verloren gingen.
- **Downloads**, die wegen einer alten Archivkopie irrtümlich behalten wurden, werden wieder normal aufgeräumt.
- **Abbrechen von Downloads** auf der Speicherkarte hält die App nicht mehr an, und halbe Downloads dort werden entfernt.
- **„Meine Podcasts teilen“** öffnet ohne Stocken, auch mit vielen Podcasts.
- **Seiten bleiben stehen**, statt beim Laden oder beim Umschalten zu springen.
- **Private Feeds:** Adressen mit einem „private“-Teil werden nicht mehr geteilt, und „Namen ersetzen“ verbirgt im Protokoll mehr davon.
- **Fehler beim Aktualisieren und Herunterladen** wie „Zugriff verweigert“ erscheinen jetzt auch auf Deutsch und Französisch.

### Gut zu wissen

- Sailcast 1.7.3 und älter können die neue Datenbank (Version 24) und gepackte Sicherungen nicht öffnen. Behalte eine ältere Sicherung, wenn du zurück möchtest.
- Nach dem Update werden alle Feeds einmal vollständig geladen, um die Transkripte zu finden.
- Neue Berechtigung „Dokumente“: Gespeicherte Transkripte landen in Dokumente/Sailcast.
- Nextcloud-Sicherungen älterer Versionen werden nicht automatisch gelöscht, weil sie von einem anderen Telefon stammen könnten.
- „Speicherkarte wechseln“ wurde noch nicht von Anfang bis Ende mit zwei echten Karten erprobt. Bitte vorher eine Sicherung machen.

## 1.7.3 (2026-12-18)

Podcasts aus Podcatcher und PodQast übernehmen, eine OPML-Liste von überall öffnen, einen Podcast oder Ordner teilen und ein paar Verbesserungen am Player – fast alles auf Anregung im Forum oder per Nachricht.

### Neu

- **Import aus Podcatcher und PodQast:** Einstellungen → Import, Export und Teilen → „Aus anderer App importieren“. Neben gPodder übernimmt Sailcast jetzt Abos, gehörte Folgen, Positionen und – wenn du willst – die heruntergeladenen Folgendateien. Die Dateien können dort bleiben (als Behalten markiert), kopiert oder verschoben werden; du wählst die Podcasts, und die Seite sagt vor dem Start, was passiert. „Gehörte Folgen behalten“ verhindert, dass das Aufräumen bereits gehörte Folgen löscht. Auch der erste Start der App weist darauf hin.
- **OPML-Liste von außen öffnen:** Sailcast ist Teilen-Ziel für `.opml`-Dateien (Dateimanager, Mail, Chat). Vor dem Import zeigt es, wie viele Podcasts in der Datei stehen und wie viele neu sind, und kann ältere Folgen als gehört markieren.
- **Podcast oder Ordner teilen:** „Teilen …“ im Menü des Podcasts oder durch langes Drücken auf eine Ordnerzeile: eine Webseite (Beschreibung, neueste Folgen, Links) oder eine OPML-Liste; private Feeds mit Anmeldung oder persönlichem Link sind nie dabei. Die Datei landet in Downloads, ohne eine ältere zu überschreiben („Neue Datei“ oder „Ersetzen“), und die Seite lässt sich gleich im Browser öffnen.
- **Lesezeichen teilen:** ein Lesezeichen oder alle Lesezeichen einer Folge als Text mit dem Link zur genauen Stelle.
- **Feed-Adresse kopieren:** ein Tipp auf die Feed-Adresse auf der Podcast-Seite kopiert sie.

### Geändert

- **In „Neue Folgen“ ausblenden:** eine Seite mit den ausgeblendeten Podcasts oben und den angezeigten darunter, jeweils mit der Zahl neuer Folgen. Der Schalter ist überall gleich (Podcast-Einstellungen, Abo-Dialog, die Seite): an = ausgeblendet.
- **Streams nach einer Pause:** eine gestreamte Folge, die länger als 90 Sekunden pausiert war, wird bei Play sofort neu geladen, von der Stelle, an der du aufgehört hast – keine halbe Minute Stille mehr, bis die Verbindung wieder steht.
- **Pause in den letzten Sekunden:** eine Folge, die kurz vor dem Ende pausiert wird, zählt erst nach fünf Minuten als gehört (oder wenn du eine andere startest oder die App schließt). Play innerhalb von fünf Minuten spielt die letzten Sekunden weiter, statt zur nächsten Folge zu springen.
- **Ruhigere Importseiten:** klarere Farben, eine Zeile „Podcasts wählen“ und der Seitentitel „Import, Export und Teilen“.

### Behoben

- **Doppelte Abos** mit leicht anderer Feed-Adresse (andere Schreibweise, „feed://“, ein Schrägstrich am Ende) werden erkannt und zusammengeführt; Hörstand, Lesezeichen und Favoriten wandern mit.
- **Alte Folgen**, die ein Feed nachträglich liefert, zählen nicht mehr als neu.
- **Der große Export „Meine Podcasts teilen“** blockiert die App nicht mehr (93 Podcasts, 20.000 Folgen: etwa drei Sekunden).
- **Fehlende Dateien:** eine Importseite sperrt „Importieren“ und meldet „Datei nicht gefunden“, wenn die gewählte Datei weg ist; ein gespeicherter Export, den du gelöscht hast, sagt das, statt nichts zu tun.
- **Import und Aktualisierung:** ein Import wartet, bis die Feeds aktualisiert und der Abgleich fertig sind, damit nichts doppelt hinzukommt.

### Gut zu wissen

- Nach dem Update das Telefon einmal neu starten: dann lernt das Teilen-Menü das neue Ziel „OPML-Liste importieren“.
- Im Dateimanager öffnen sich OPML-Dateien über das Teilen-Symbol; ein Antippen meldet, der Typ werde nicht unterstützt (Sailfish bietet nur für Typen mit Standard-App Programme an).
- 1.7.3 ändert die Datenbank (Version 19). Eine ältere Sailcast-Version öffnet sie nicht: mach eine Sicherung, wenn du zu 1.7.2 zurückwillst.

## 1.7.2 (2026-12-10)

Ein reines Fehlerbehebungs-Release: Das Kopieren eines großen Podcasts in den Archivordner friert die App nicht mehr ein und zeigt jetzt, wie weit es ist.

### Behoben

- **Archivkopie friert die App nicht mehr ein:** Kopierte man einen Podcast mit vielen Folgen in den Archivordner, reagierte Sailcast eine Minute oder länger nicht, wenn die Downloads-Seite Teil des Seitenrings war. Die Downloads-Seite zeigt jetzt die ersten sechs laufenden und wartenden Downloads und für den Rest „… und 98 weitere warten“.
- **Fortschritt beim Archivieren:** Die Podcast-Einstellungen sagen schon vor dem Start, dass alle Folgen geladen werden („Lädt alle 104 Folgen (etwa 14 GB) …“). Während des Kopierens zeigen sie den Schritt (Feed, Cover, Folgen, Folgenliste), „12 von 104 Folgen im Archiv“ und einen Fortschrittsbalken, der auch weiterläuft, solange eine Folge noch lädt.
- **gPodder-Import:** Die Seite reagiert während der Suche. Eine Datei, die viel kleiner ist, als gPodder vermerkt hat, wird kopiert statt verschoben, damit die einzige Kopie nie verloren geht. Als „Behalten“ markiert werden nur Folgen, die wirklich übernommen werden. Ein Download schlägt nicht mehr fehl, wenn das Aufräumen leerer Ordner seinen neuen Ordner im selben Moment entfernt hat.
- **Speicherkarte wieder da während des Streamens:** Eine Folge auf der Speicherkarte, die gestreamt wurde, weil die Karte fehlte, spielt nach einer Pause von ihrer Datei weiter, sobald die Karte wieder da ist.
- **Leere Playlist mit „Zuletzt beendet“:** Die Meldung „Die Playlist ist leer“ liegt nicht mehr über den zuletzt beendeten Folgen, sondern steht als kurze Zeile darüber (Meldung aus dem Forum).
- **Countdown vor Aktionen, die sich nicht rückgängig machen lassen:** „Nur die neueste“ bei einem neuen Podcast, „Protokoll führen“ ausschalten (löscht das Protokoll) und „Alte Karte aus Sailcast entfernen“ starten jetzt einen Countdown, den du abbrechen kannst. Nach „Abbrechen“ bleibt die Frage nach der neuesten Folge stehen.
- **Podcast-Einstellungen:** „Höchstens pro Update“ erscheint, sobald du „Neue Folgen zur Playlist hinzufügen“ wählst, ohne die Seite neu zu öffnen.
- **Wiederherstellen aus der Nextcloud:** Die Seite bleibt offen, bis die Sicherung geladen ist, und ein Download, der keine Daten mehr liefert, endet nach 60 s mit einer Meldung.
- **Downloads nach einem Neustart:** Wartende Downloads der letzten Sitzung gehen nicht mehr verloren, wenn ein neuer Download startet, bevor sie fortgesetzt werden.
- **„Ungehörte laden“ für mehrere Podcasts:** Fehlt die Speicherkarte, laden die Podcasts auf dem Telefon trotzdem, mit einer Meldung zur Karte.
- **Nur einmal gehört:** Eine Folge, die von selbst zu Ende lief, wird in der Hörstatistik nicht mehr doppelt gezählt, wenn die nächste startet.
- **Zusammengeführte doppelte Abos:** Die Playlist-Knöpfe der Folgen stimmen sofort.

## 1.7.1 (2026-12-08)

gPodder-Downloads übernehmen, aufgeräumtere Ordner und ein Feinschliff für Deutsch, Französisch und große Systemschrift.

### Neu

- **gPodder-Downloads:** Einstellungen → Import und Export → „gPodder-Import“. Neben Abos und Hörverlauf findet Sailcast jetzt auch die Folgendateien, die du mit gpodder-sailfish geladen hast (in Downloads, Musik, Videos und auf der Speicherkarte), und übernimmt sie – kopieren oder zum Platzsparen verschieben. „Gehörte Folgen behalten“ markiert die übernommenen gehörten Folgen als „Behalten“, damit das Aufräumen sie nie löscht. Dazu eine Suche in einem anderen Ordner und eine kurze Hilfe für nicht gefundene Dateien.
- **Leere Ordner werden aufgeräumt:** Podcast-Ordner ohne Folgen verschwinden nach dem Löschen von Downloads, nach dem automatischen Aufräumen und einmal am Tag. Auf „Wo liegen meine Podcasts?“ stehen Ordner, in denen nur `episodes.json` liegt (Archiv-Einträge ohne Dateien); du löschst sie mit Countdown, Sailcast löscht sie nie von selbst.
- **Gehörte auf dem Telefon löschen:** auf der Downloads-Seite eine rote Pille neben der für die Speicherkarte; die Kachel mit den gehörten Downloads zeigt nur Information.
- **Lesezeichen und Download** statt „Mark“ und „Load“ in der Leiste der Folgenseite.

### Geändert

- **Übernommene Dateien werden nicht sofort aufgeräumt:** die Tage bis „Gehörte Downloads löschen“ zählen ab dem späteren von „gehört“ und „heruntergeladen oder übernommen“.
- **Speicherseite:** „Sailcast-Ordner“ und „Interner Speicher“ statt „Telefon“; „behalten“ wird auf jeder Seite gleich gezählt.
- **Datum und Uhrzeit im Systemformat** überall (12 oder 24 Stunden, „9. Dez.“, „heute, 07:20“), ohne Umbruch in einer Zeit oder Größe.
- **Große Schrift:** die Sortierzeile bei „Neue Folgen“, Rekorde und Monate in der Statistik, lange Beschriftungen auf den Pillen, der Archiv-Text mit „Mehr“ und viele weitere Zeilen überlappen oder schneiden nicht mehr ab.
- **Deutsch und Französisch:** einheitliche Begriffe (deutsch „gehört“, „Hörstand“, „Taste“, „Tage am Stück“; französisch „écouté“, „minuteur de sommeil“, „pochette“) und viele Formulierungen verbessert.

### Gut zu wissen

- Das Kopieren eines großen Podcasts in den Archivordner kann die App etwa eine Minute lang blockieren (auch in 1.7); sie erholt sich von selbst. Dafür gibt es jetzt einen Logeintrag, die Behebung folgt in einer späteren Version.

## 1.7 (2026-12-06)

Kapitel aus den Shownotes, ein Einschlaf-Timer, der von selbst startet, und Sailcast im Auto: Mit Sailplay (kabelloses CarPlay für Sailfish OS) durchsuchst und startest du deine Folgen auf dem Bildschirm des Autos, und Fernbedienungen zeigen jetzt, wie weit die Folge ist. Danke an Boris Solboki für die Sailplay-Anbindung. Dazu viele Fehlerbehebungen, vor allem für verschlüsselte Speicherkarten.

### Neu

- **Kapitel aus den Shownotes:** viele Podcasts nennen ihre Kapitel nur als Zeitangaben in den Shownotes („00:00 Intro“, „12:30 Interview“). Sailcast liest sie und zeigt sie als Kapitel – in der Folgenliste („› 7 Kapitel“), auf der Folgenseite und im Player. Kapitel aus dem Feed haben immer Vorrang; Kapitel hinter der echten Länge der Folge werden verworfen. Folgen, die du schon hast, werden nach dem Update einmal im Hintergrund gelesen. Einstellungen → Wiedergabe und Playlist → Kapitel schaltet das für alle Podcasts aus, und jeder Podcast kann in seinen eigenen Einstellungen davon abweichen; ausgeschaltet werden die Kapitel nur ausgeblendet, und die Folgenseite sagt „Aus den Shownotes gelesen“, wenn sie daher stammen
- **Einschlaf-Timer von selbst (optional):** Einstellungen → Wiedergabe und Playlist → Einschlaf-Timer. „Einschlaf-Timer von selbst starten“: Drückst du in einem Zeitfenster (auch über Mitternacht; gleiche Zeit bei Von und Bis heißt: der ganze Tag) auf Abspielen und es läuft kein Einschlaf-Timer, startet er mit der eingestellten Dauer (voreingestellt deine letzte). Stoppst du ihn im Fenster von Hand, bleibt er bis zum Ende des Fensters aus – auch nach einem Neustart; ein Start von Hand holt ihn zurück. „Per Abspielen verlängern“: Drückst du innerhalb von 10 Minuten nach Ablauf auf Abspielen, startet er noch einmal für dieselbe Zeit (nicht nach Stoppen von Hand, nicht bei „Folgenende“). Ein von Hand gestarteter Einschlaf-Timer wird nie ersetzt. Beides ist standardmäßig aus; die Folgenwahl am Autobildschirm startet den Timer nicht
- **Archivordner mit Ordnerauswahl:** Einstellungen → Downloads → Archiv: „Ordner wählen …“ neben dem Textfeld, wie beim Ordner auf der Speicherkarte
- **Autobildschirm (Sailplay):** mit Sailplay (kabelloses CarPlay für Sailfish OS) bietet Sailcast seine Folgen auf dem Bildschirm des Autos an – Weiterhören, Neue Folgen, Playlist, Podcasts und eine Suche; eine Folge antippen und sie spielt. Auch in der Jolla-Store-Version: Sailcast braucht dafür kein zusätzliches Sandbox-Profil
- **Fortschrittsbalken bei Fernbedienungen:** Länge und Position der Folge gehen an MPRIS, Seek/SetPosition springen in der Folge – der Fortschrittsbalken des Autobildschirms (und anderer Fernbedienungen) funktioniert. Folgen, die du angefangen hast, bekommen auf dem Autobildschirm außerdem einen Balken am Fuß ihrer Zeile
- **Cover ohne Folge:** das Cover der App zeigt die Zahl der neuen Folgen und einen Knopf zum Aktualisieren (wie im Pulldown-Menü: Sync und Feeds nach Einstellung) und sagt während der Arbeit „Aktualisiere …“ mit dem Fortschritt

### Geändert

- **Im Auto wird auf dem Telefon nichts gefragt:** eine Folge, die du auf dem Autobildschirm wählst, öffnet am Telefon nie eine Frage (Datei von der Speicherkarte über Mobilfunk streamen, Video über Mobilfunk abspielen). Sie spielt, wenn es geht – mit WLAN, bei Videos die Audioversion –, sonst zeigt der Autobildschirm den Grund. Folgen, deren Datei auf einer nicht eingesteckten Speicherkarte liegt, sagen das schon in der Liste. Lange Listen laden seitenweise, und Cover werden nur für die Zeilen geholt, die das Auto zeigt
- **Einschlaf-Timer von selbst, auch aus der Player-Leiste:** unter den Zeiten steht eine Zeile „Von selbst starten …“ (oder „Auto-Start: 22:00–06:00, 45 Min.“), die Einstellungen → Wiedergabe und Playlist beim Einschlaf-Timer öffnet; sie verschwindet endgültig, wenn du sie einmal angetippt und die Funktion aus gelassen hast. Läuft ein Timer, zeigt die Leiste die Restzeit als „☾ 38 Min.“ (oder „☾ Folgenende“), und eine Meldung sagt, wenn der Timer von selbst startet. Hast du den Auto-Start weggeklickt, schaltet „Wieder an“ neben „Auto-Start: aus bis …“ (in der Player-Leiste, im Querformat und unter Einstellungen → Wiedergabe und Playlist) ihn wieder ein und startet den Timer sofort, wenn im Zeitfenster gerade eine Folge spielt. Beim Öffnen der Einstellungen aus der Player-Leiste scrollt die Seite nicht mehr, und das Zeitfenster fluchtet mit seinem Schalter. Das Zeitfenster hat ein neues Layout: Von und Bis nebeneinander, darunter „Über Nacht, 8 Std.“ oder „Am selben Tag, 4 Std.“.
- **Verschlüsselte Speicherkarte:** auf manchen Telefonen wurde eine verschlüsselte Karte nicht als Speicherkarte erkannt (der Dialog „Ordner auf der Speicherkarte“ sagte „nicht eingesteckt“, obwohl die Karte da war, und die Frage „Diese Karte ab jetzt verwenden?“ kam nie). Jetzt wird sie erkannt. Steckt ein Medium, das Sailcast nicht als Karte erkennt, sagt der Dialog „Nicht als Speicherkarte erkannt“ mit Art und Gerät und aktualisiert sich, wenn die Karte entfernt oder eingesteckt wird. „Gehörte auf der Speicherkarte löschen“ funktioniert jetzt auch mit einer verschlüsselten Karte (ihre Kennung wurde nicht gelesen, deshalb wurde nichts gelöscht und die Meldung sagte nicht, warum). Bleibt eine Datei stehen, nennt die Meldung den Grund (Karte nicht bereit, nicht erkannt, schreibgeschützt, Schreibfehler); ein früher Abbruch hat einen eigenen Text.
- **Musik-Ordner und Archivordner getrennt:** Downloads mit „Musik-Ordner“ kommen immer nach Music/Podcasts, auch wenn du einen eigenen Archivordner gewählt hast (bisher landeten sie im Archivordner – auf der Speicherkarte, wenn er dort lag). Der Archivordner enthält nur noch die dauerhaften Kopien („Podcast in Archivordner kopieren“, „Behalten“). Downloads, die früher im Archivordner gelandet sind, werden zum Verschieben angeboten; nichts wird von selbst bewegt, Archiv-Kopien bleiben, wo sie sind. „Speichern auf“ in den Podcast-Einstellungen zeigt den echten Ordner; ein Archivordner auf der Speicherkarte bekommt einen Hinweis, dass seine Kopien die Karte brauchen. Die Kachel mit dem freien Speicher bricht nicht mehr zwischen Zahl und Einheit um.
- **Eine eigene Seite für die Dateien eines Podcasts:** die Podcast-Einstellungen waren über drei Bildschirmhöhen lang. Speicherort, Ordner auf der Speicherkarte, wo die Dateien liegen, Verschieben, Neu einlesen sowie Playlist und Cover haben jetzt eine eigene Seite „Speicherort“; in den Einstellungen bleibt eine Zeile mit Ort und Zahlen, und eine Warnung (Karte fehlt, Dateien weg) bleibt dort sichtbar. „Ordner neu einlesen“ zeigt jetzt den Dateinamen, nach dem gesucht wird (Tippen kopiert ihn). Beim Verschieben steht dabei, dass es im Hintergrund weiterläuft, wenn du die Seite verlässt.
- **Downloads nicht am gewählten Speicherort:** wenn du den Speicherort eines Podcasts änderst, fragt Sailcast gleich, ob die Downloads verschoben werden sollen; die Podcast-Einstellungen zeigen eine Zeile, solange noch Downloads woanders liegen.
- **Downloads-Seite:** Mit eingerichteter Speicherkarte zählt die Kachel nur das Telefon und sagt es („auf dem Telefon bereits gehört“, Tipp: „Gehörte auf dem Telefon löschen“); die gehörten Folgen auf der Karte haben weiter ihren eigenen Knopf.
- **Neue Speicherkarte:** wird die Karte wieder entfernt, während die Frage dazu offen ist, meldet Sailcast es, statt nichts zu tun.
- **Flüssiger nach einem Verschieben oder einer neuen Karte:** die Playlists und Cover in den Ordnern auf der Speicherkarte und im Musik-Ordner werden in kleinen Schritten nachgezogen, ein Ordner nach dem anderen statt alle auf einmal – die App bleibt dabei bedienbar.
- **Sicherer importieren und wiederherstellen:** Wiederherstellen wird abgelehnt, solange ein Abbestellen oder Verschieben läuft, auch solange eines noch an der Reihe ist oder seine Playlists und Cover abschließt; beim Einspielen des Backups eines anderen Telefons bleibt keine Folge mehr im Player, die dort eine andere ist. Feeds mit Entity-Deklarationen oder über 50 MB werden abgewiesen; Feed-Adressen mit geheimem Schlüssel bleiben von der geteilten HTML-Seite fern und gehen nicht an fyyd. Das Ändern des Servertyps unter Einstellungen → Synchronisierung fragt jetzt zuerst (einige Sekunden zum Abbrechen), und „Verschieben“ nennt den Grund, wenn es grau ist.
- **Import aus gpodder-sailfish:** der Dateiwähler zeigt jetzt seine Datenbankdatei `database.minidb` (sie wurde vorher nicht gefunden), und der Hinweis nennt den richtigen Ordner (`~/.local/share/harbour-org.gpodder.sailfish/`; die Datei zuerst nach Downloads kopieren). Positionen aus einer älteren gpodder-Datei bleiben jetzt auch bei Folgen erhalten, die Sailcast schon kannte
- **Ähnliche Podcasts und Teilen:** Ein Feed mit eigenem Login oder mit einem Token in der Adresse wird bei fyyd nicht mehr über die Adresse gesucht (nur über Titel und Autor). Beim Teilen einer Folge wird keine Medienadresse mehr angeboten, die privat aussieht.
- **Podcast-Einstellungen aufgeräumt:** die Kapitel-Auswahl steht bei „Wiedergabe“, der Abschnitt „Ordner“ heißt „Anzeige“, und die Hinweise unter den Schaltern für Aktualisieren, Neue Folgen, Statistik und „Podcast ist beendet“ sind kürzer. Steht der Ordner des Podcasts auf „Nur von Hand aktualisieren“, sagt der Schalter es.
- **Einstellungsseiten einheitlich:** die Hauptseite zeigt denselben Stand wie die Seiten (Einschlaf-Fenster, Download-Ort, „Telefon und Nextcloud“), Datumsangaben lauten überall „heute 05:19“, eine Speicherkarte heißt einfach „Speicherkarte“, „Abbestellen“ an allen Stellen, die Anzeige-Schalter eines Podcasts stehen unter „Anzeige“, mehrere Hinweise gekürzt oder ergänzt.
- **Seiten bleiben, wo sie waren:** beim Zurückkommen von einem Uhrzeit-Dialog (Einstellungen → Wiedergabe), von der Ordnerauswahl (Einstellungen → Downloads) oder von der Seite „Speicherort“ eines Podcasts springt die Seite nicht mehr an eine andere Stelle.
- **Neue Folgen:** eine Folge, die du aus der Liste startest, sieht nicht mehr „weggelegt“ aus, und das Pulldown-Menü von „Neue Folgen“ ist kürzer (das Filtern nach Download steht in „Alle“).
- **Notizen von Lesezeichen:** höchstens 10 000 Zeichen (ein Zähler zeigt es, eingefügter Text wird gekürzt); die Listen zeigen die ersten 300 Zeichen, der Dialog die ganze Notiz. Längere Notizen von früher bleiben unverändert.
- **Player-Leiste und Tastatur:** bei offener Tastatur ist die Player-Leiste auf jeder Seite ausgeblendet.
- **Kopieren in den Archivordner:** ein Name („Kopiere in den Archivordner …“) für Fortschritt, Fehler und Schaltfläche.
- **Klarere Texte:** ein Name für jede Sache (Einschlaf-Timer, Playlist, Folgenseite, mobile Daten, Pulldown-Menü), mehrere holprige Sätze umformuliert, die Abschnittstitel für Staffeln übersetzt und die französischen Texte korrigiert.

### Gut zu wissen

- Die Datenbank bekommt eine neue Version (Schema 18, für die Kapitel aus den Shownotes). Eine Sicherung aus 1.7 lässt sich in 1.6 nicht einspielen; für den Weg zurück zu 1.6 braucht es eine Sicherung von vor dem Update.

### Bekannte Probleme

- Sailplay haben wir mit dem Sailplay-Testprogramm am Telefon geprüft, nicht an einem echten Autobildschirm – sag uns bitte, was du in deinem Auto siehst.
- Die Speicherkarten-Funktionen sind mit einer (verschlüsselten) Karte getestet; Rückmeldungen mit anderen Karten sind willkommen.

## 1.6 (2026-11-29)

Sailcast kann Podcasts jetzt auf der Speicherkarte ablegen – und sagt dir, wo jede Datei liegt. Dazu Dateien für andere Player und Skripte, ein neu gebauter Videoplayer und viele kleinere Fehlerbehebungen. Danke an alle, die im Forum etwas gemeldet haben!

### Neu

- **Speicherkarte als Downloadort:** pro Podcast (oder für alle) wählen, ob Downloads auf das Telefon, in den Musik-Ordner oder auf die Speicherkarte gehen (`<Karte>/Podcasts/<Podcast>`, für andere Player sichtbar). Sailcast erkennt, welche Karte es ist: eine andere Karte wird nie ungefragt benutzt, und auf der Karte wird nie automatisch etwas gelöscht, wenn sie fehlt oder Sailcast nicht sicher ist
- **„Wo sind meine Podcasts?“:** eine Seite mit der Speicherkarte (Name, freier Platz) und der Anzahl der Folgen auf der Karte, auf dem Telefon und im Musik-Ordner, je Podcast; erreichbar von der Downloads-Seite und den Einstellungen
- **Eine andere Speicherkarte:** Steckst du eine andere Karte ein, fragt Sailcast, was mit den alten Einträgen geschehen soll; Downloads auf die Karte pausieren, bis du entschieden hast
- **Einträge einer Karte, die es nicht mehr gibt:** Downloads auf einer Speicherkarte, die nicht mehr eingesteckt ist oder verwendet wird (defekt, formatiert), lassen sich unter Einstellungen → Downloads entfernen; Dateien bleiben unberührt
- **Abspielen ohne Karte:** Ohne Karte wird gestreamt (bei mobilen Daten fragt es zuerst); die Playlist überspringt, was nicht abspielbar ist, und der Player sagt, warum
- **Downloads verschieben:** verschiebt Downloads zwischen Telefon, Musik-Ordner und Speicherkarte – für einen Podcast oder mehrere – mit Fortschritt, Abbrechen und Zusammenfassung. Dateien werden kopiert und geprüft, bevor die alten entfernt werden; die laufende Folge und aktive Downloads werden übersprungen; Videos werden noch nicht auf die Karte oder von ihr verschoben. Danach werden die Playlists und Cover der verschobenen Podcasts in kleinen Schritten geschrieben, der Bildschirm bleibt bedienbar; bleibt eine Folge, weil sie im Player ist, nennen Dialog und Banner sie beim Titel
- **Eigener Ordner auf der Speicherkarte:** wähle den Ordner für Downloads auf der Karte (zum Beispiel `Audio/Podcasts`, bis zu vier Ebenen), per Eingabe oder mit der Ordnerauswahl; Downloads, die schon auf der Karte liegen, lassen sich dorthin verschieben – innerhalb der Karte werden sie nur umbenannt, das dauert Sekunden statt Minuten; die Zeile steht auch in den Einstellungen jedes Karten-Podcasts und sagt dort, dass eine Änderung für alle Podcasts gilt, „Wo sind meine Podcasts?“ zeigt den Ordner und was in früheren Ordnern geblieben ist, „Ordner neu einlesen“ sucht dort mit
- **Französisch:** Sailcast spricht Französisch – danke an Gwilherm Baudic (gbaudic) für die Übersetzung
- **Speicherort beim Abonnieren:** Der Abo-Dialog fragt, wohin die Downloads des neuen Podcasts gehen (wie global eingestellt, Telefon, Musik-Ordner oder Speicherkarte)
- **Nicht mehr behalten:** Jeder behaltene Download kann wieder ein normaler Download werden (Folgenmenü, oder alle eines Podcasts in seinen Einstellungen). Bei einer Datei aus einem Podcast-Archiv warnt der Dialog, dass das Aufräumen sie danach löschen kann – und dass ein Backup, das den Ordner abgleicht (etwa rclone sync), sie dann ebenfalls verliert. Archivkopien und selbst Behaltenes unterscheidet Sailcast einmal im Hintergrund beim Update von einer älteren Version. „Behalten“ fragt nur noch, wenn die Datei in den Musik- oder Video-Ordner verschoben wird (oder für einen ganzen Podcast), sonst genügt ein kurzer Hinweis. „Nie löschen bei“ heißt jetzt „Gehörte Folgen nie löschen“
- **Dateien für andere Player und Skripte:** Jeder Podcast-Ordner in Musik (und auf der Karte) bekommt eine Playlist (`<Podcast>.m3u8`) und ein Titelbild (`folder.jpg`); eine eigene Datei wird nie verändert
- **Ordner neu einlesen:** Hast du Dateien mit einem Dateimanager, einem Skript oder einem anderen Player hinzugefügt oder entfernt, gleicht ein Tipp die Liste mit dem Ordner ab (Telefon, Musik-Ordner und Karte). Er findet auch Dateien, die du von Hand hineinkopiert hast und die so heißen, wie Sailcast sie benennt (`<Datum> <Titel>.mp3`), sogar vor dem ersten Download
- **Podcast-Einstellungen in drei Abschnitten:** Downloads, Dateien und Aufräumen. „Dateien“ zeigt, wo der Podcast liegt, und seine Ordner (Tippen kopiert den Pfad); die Podcast-Seite zeigt den Download-Ort unter „Über diesen Podcast“
- **Automatisches Aufräumen:** eine Seite, die zeigt, was gerade mit deinen Downloads los ist (behalten, geschützt, noch nicht gehört, gehört und wann das Aufräumen sie löscht), und genau auflistet, was automatisch gelöscht wird – und was nie. Die Episodenseite sagt, wann diese Folge gelöscht wird oder warum nicht
- **Versteckte Folgen einblenden:** ein Eintrag im Pulldown-Menü von New episodes zeigt vorübergehend die Folgen der versteckten Podcasts („unten eingeblendet“ in der Zeile, ein leises „versteckt“ an den Folgen; beim nächsten Start wieder aus)
- **Namen der Playlists:** die Playlist eines Podcast-Ordners hat kein `#`, `'`, `%` und `&` mehr im Namen (der Indexer hat manche Listen übersehen); eine alte Liste von Sailcast wird ersetzt
- **Shownotes mit doppeltem HTML:** manche Feeds kodieren ihre Shownotes doppelt, dadurch erschienen `<p>` oder `<strong>` als sichtbarer Text. Diese Tags (nur bekannte Namen) werden wieder zu Formatierung; ein „<“ im Fließtext bleibt unverändert. Außerdem: Der Filter der Downloads blendet die Player-Leiste aus, solange die Tastatur offen ist, und lange Podcast-Titel auf der Speicherseite brauchen zwei Zeilen.
- **Sortierung bei „Wo sind meine Podcasts?“:** Die Reihenfolge (nach Größe, A–Z, nach Ort) steht wie bei den Downloads als Zeile über der Liste; „Nach Ort“ gruppiert die Podcasts unter Telefon, Musik-Ordner, Speicherkarte und mehrere Orte. Die Suche in den Downloads heißt überall „Suche“; in der Statistikzeile eines Podcasts steht die Folgenzahl zuerst
- **Wo ein Download liegt:** Folgenseite, Downloads-Seite und Listen zeigen, wo eine Datei liegt (Telefon, Musik-Ordner, Karte)
- **Abonnieren:** Wähle, wie viele ältere Folgen als ungehört bleiben (alle oder nur die neuesten 1, 3 oder 5); der Rest zählt nur auf diesem Telefon als gehört. Nach dem Abonnieren sagt ein Banner Bescheid, mit „Öffnen“
- **Download mit einem Tipp abbrechen:** Der Download steht in einer eigenen blauen Zeile mit ✕; „Download abbrechen“ steht oben im Folgenmenü
- **Der Player schließt sich selbst:** Endet die letzte Folge und es folgt nichts, verschwindet die Player-Leiste (Schalter in den Einstellungen; „Ende der Folge“ beim Einschlaf-Timer schließt ebenfalls)
- **Videoplayer neu gebaut:** ein Bild, das dir zwischen Folgenseite und Player-Leiste folgt

### Geändert

- **Abbestellen:** Ein Podcast mit vielen Downloads wird in Schritten entfernt, mit einer kurzen Seite „Wird entfernt …“, statt die App einzufrieren; der Dialog sagt, wo die Dateien liegen (Telefon, Musik-Ordner, Karte) und was auf der Karte bleibt
- **Namen:** „In Musik speichern“ heißt jetzt **„Im Musik-Ordner behalten“** – behaltene Folgen löscht Sailcast nie
- „Namen ersetzen“ (Protokoll und Teilen) erkennt auch Host-Namen in Großbuchstaben und Texte mit `&amp;`
- **Die Speicherkarte in den Listen** steht als „SD · 65 MB“ vor der Größe („SD ✕“ ohne Karte) statt als Symbol; der Musik-Ordner hat kein Zeichen
- Die Podcast-Einstellungen sagen, warum nichts verschoben werden kann (behaltene Downloads, die Folge im Player)
- Ein Download steht als Text in einer eigenen Zeile statt als zweiter Ring; der „·“ am Zeilenende in der Podcast-Liste ist weg

### Behoben

- **Außerhalb der App verschobene oder gelöschte Downloads** (ein Ordner umbenannt, Dateien mit dem Dateimanager entfernt) gelten nicht mehr als geladen, streamen nicht mehr und zeigen nicht mehr „0 MB“; Playlist-Folgen werden nicht übersprungen, und die App merkt es sofort beim Abspielen oder bei ➕
- **Jede automatische Löschung ist sichtbar:** im Protokoll mit Podcast und Titel und nach „Gehörte löschen“ mit einer kurzen Meldung (Anzahl und Größe)
- Die Podcast-Einstellungen zeigen den echten Ordner (Tippen kopiert den Pfad)
- **Downloads-Seite:** die behaltenen und archivierten Folgen am Ende der Liste sind wieder erreichbar – „Behalten und archiviert ›“ springt hin, Scrollen kommt dort an; sie haben das normale Folgenmenü
- **„Alle herunterladen“ bei einem langen Podcast ließ das Telefon einfrieren** („reagiert nicht“) – die Arbeit läuft jetzt in kleinen Schritten, und „Alle Downloads abbrechen“ ist schnell
- **Die Podcast-Seite ruckelte nach dem Abonnieren** (acht Listen luden jedes Mal dieselben Daten neu)
- Ein Download auf der Speicherkarte friert beim Abschluss nicht mehr den ganzen Bildschirm ein (er wartete auf die Karte; jetzt macht das ein Worker)
- Die Ecke des App-Symbols
- **Das Abbestellen eines sehr großen Podcasts ließ den Bildschirm fast eine Sekunde einfrieren** – es läuft jetzt in kleinen Schritten mit einer kurzen Anzeige „… wird entfernt“
- **„Gehörte löschen“ sagt, warum etwas geblieben ist** (Speicherkarte nicht verfügbar, in der Playlist, läuft gerade); Folgen auf einer fehlenden Speicherkarte sagen es in ihrer Zeile und auf der Downloads-Seite
- **Ohne Netz meldet der Player „Keine Netzwerkverbindung“** statt eines technischen Fehlers und versucht es nicht vergeblich erneut
- Der Wechsel zur nächsten Folge und das Ende eines Downloads halten den Bildschirm nicht mehr an

### Bekannte Probleme

- Wechselst du das Wiedergabetempo, während ein Video läuft, springt das Bild kurz vor und zurück

## 1.5 (2026-11-20)

Ab jetzt meldet Sailcast neue Versionen selbst – so kommen Fehlerbehebungen schnell bei dir an, auch wenn OpenRepos gerade nicht erreichbar ist. Dazu einige Wünsche aus dem Forum und Fehlerbehebungen am Player. Danke für all die Rückmeldungen!

### Neu

- **Sailcast meldet neue Versionen:** einmal am Tag fragt es bei GitHub nach (Schalter „Nach Updates suchen“ auf der Seite „Über Sailcast“). Eine Zeile auf der Seite Podcasts und in den Einstellungen sagt, wenn es eine gibt; herunterladen und installieren auf der Seite „Über Sailcast“. Nicht in der Version aus dem Jolla Store – die aktualisiert der Store
- **Versionsverlauf** auf der Seite „Über Sailcast“: was sich in jeder Version geändert hat, deine Version zuerst
- **Problem melden:** Wenn etwas nicht klappt, zeigt „Protokoll anzeigen“ auf der Seite „Über Sailcast“, was der Player und die Aktualisierungen getan haben – ein kurzes technisches Protokoll, das am Telefon bleibt und von der App nie gesendet wird. Dort lässt es sich auch ausschalten (es wird dann gelöscht); du kannst es lesen und bearbeiten, bevor du es teilst, speicherst oder kopierst, mit den Wegen zum Senden (Forum-Thread, GitHub-Issue, sailcast@proton.me). Passwörter und Tokens in Webadressen sowie E-Mail-Adressen werden unkenntlich gemacht; „Namen ersetzen“ macht aus den Namen deiner Podcasts und Folgen, ihren Ordnern und Webadressen Nummern („Podcast #12“) – ein geteiltes Protokoll zeigt dann, was passiert ist, aber nicht, was du hörst
- **Meine Podcasts durchsuchen, lockerer:** die Wörter dürfen in beliebiger Reihenfolge stehen und aus Podcastname und Folgentitel kommen („ct4004 iphone“), Leerzeichen und Bindestriche spielen keine Rolle („Sud Stream“ findet „Sudstream“), Umlaut-Schreibweisen auch nicht („Fruehdenker“ findet „Frühdenker“). Die Treffer haben die üblichen Menüs (Folge: Download, Playlist, gehört …; Podcast; Lesezeichen)
- **Kapitel als Lesezeichen:** ein Kapitel auf der Episodenseite (oder in der aufgeklappten Player-Leiste) gedrückt halten – ein Lesezeichen an seinem Anfang, benannt nach dem Kapitel
- **Feeds, die nicht aktualisiert werden konnten, werden genannt:** in der Meldung nach dem Aktualisieren, in einer Zeile auf der Seite Podcasts (Tippen: eine Liste mit den Gründen und was du tun kannst – einen beendeten Podcast als beendet markieren oder einen unzuverlässigen aus „Aktualisieren“ nehmen, auch per langem Druck) und mit einem „!“ am Ordner
- **Meine Podcasts teilen:** einzelne Podcasts für die Webseite auswählen, nicht nur Ordner
- „In Neue Folgen zeigen“ lässt sich schon beim Abonnieren ausschalten

### Geändert

- **„Empfehlungen aus meinen Abos“ ist jetzt aus, bis du es einschaltest** (Meine Interessen) – dabei werden die Adressen deiner 10 meistgehörten Podcasts an fyyd geschickt; solange es aus ist, weist eine Zeile oben in „Für dich“ auf den Schalter hin
- „Ungehört“ in der Podcast-Liste und auf der Podcastseite sagt auch, wie viele davon du angefangen hast: „2 ungehört (1 angefangen)“
- Die Playlist hält nicht mehr still an einer Folge an, die gerade nicht abspielbar ist (ein Video ohne WLAN bei gesperrtem Bildschirm): sie bleibt in der Playlist und die nächste spielt. Startet die nächste Folge nicht, versucht Sailcast es noch einmal und sagt es dir dann
- **Abo beenden fragt vorher, wenn der Podcast Downloads hat:** es sagt, wie viele geladene Folgen (und wie viel Platz) gelöscht würden, und bietet an, sie vorher in Musik zu speichern (Music/Podcasts/<Podcast>), wo sie bleiben und sich später wieder importieren lassen. Einen Ordner samt seinen Podcasts zu löschen nennt ebenfalls die Summe
- Das ✕ der Hinweiszeilen ist ein schlankes Kreuz
- Einheitlichere deutsche Texte: „Abo beenden“, „Pulldown-Menü“, „Ringseite“, „gehört“ statt „gespielt“, „Std.“, richtige Einzahl („1 privater Feed“); Hinweise nennen die Knöpfe so, wie sie heißen

### Behoben

- **Eine Folge konnte mittendrin als gehört gelten und beim nächsten Mal von vorne beginnen** (zum Beispiel nach dem Schließen von Sailcast) – wenn die Länge laut Podcast viel kürzer war als die echte Datei oder der Player die Länge nicht kannte
- **Bei gesperrtem Bildschirm startete die nächste Folge der Playlist oft erst, wenn du das Telefon aufgeweckt hast** (oder am Headset getippt) – das Telefon schlief in der kurzen Lücke zwischen zwei Folgen ein
- Eine Folge, die an ihrer Stelle fortgesetzt wird (nach einem Neustart oder über „Weiterhören“), spielt nicht mehr kurz ihren Anfang, bevor sie dorthin springt
- **Der Wechsel von einer Folge zu einer anderen konnte die neue von vorne starten** statt dort, wo du aufgehört hast (der bekannte Fehler aus 1.4.1)
- **Ohne WLAN und mit „Fragen“ erschien die Frage vor einem Video oder Download nicht** – stattdessen eine leere Fehlerseite („Seite konnte nicht geladen werden“), bei jedem Tippen auf Play eine weitere (seit 1.4)
- Beim Beenden eines Abos blieb der leere Download-Ordner des Podcasts zurück
- Archiv: hatte das Archiv schon eine Kopie einer heruntergeladenen Folge, blieb die eigene Kopie der App unbemerkt liegen
- Folgenzeilen: Download-Kennzeichen auf Neue Folgen mit Download-Filter, die Größe der Download-Ringe, lange Statuszeilen

## 1.4.1 (2026-11-17)

Ein kleines Release nach 1.4 – danke für die Rückmeldungen im Forum. Ein paar Dinge, die den Alltag leichter machen, und Fehlerbehebungen aus zwei Code-Reviews.

### Neu

- **Download-Filter auf Neue Folgen:** Pulldown-Menü „Nach Download filtern …“ – nur heruntergeladene oder nur nicht heruntergeladene Folgen. Solange er an ist, sagt eine Zeile unter den Ansichts-Chips das mit der Anzahl („Nur nicht geladene (4 von 12)“); Tippen schaltet um, ✕ zeigt wieder alles. „Neu leeren“ leert dann nur die angezeigten Folgen
- **Heruntergeladen auf einen Blick, wieder:** das Download-Symbol steht wieder neben der Größe auf Neue Folgen (und überall sonst außer auf der Seite Downloads)
- **Playlist und Download getrennt:** das Menü einer Folge hat „Zur Playlist ohne Laden“ (oder „… und laden“, wenn „Folgen der Playlist laden“ aus ist); ➕ gedrückt halten sagt, ob geladen wird
- **Einen Podcast in der Statistik ausblenden** statt seinen Hörverlauf zu löschen: aus der Rangliste, in den Podcast-Einstellungen („In der Statistik zeigen“) oder in der Liste „n Podcasts ausgeblendet“ am Ende der Statistikseite. Die Zeit bleibt erhalten und zählt wieder, sobald du den Podcast zeigst
- **Eine gehörte Folge, die du wieder in die Playlist legst,** wird ungehört, damit die nächste Aktualisierung sie nicht wieder herausnimmt (nur gehörte – eine angefangene behält ihre Position)
- **In Neue Folgen ausgeblendete Podcasts auf einen Blick:** eine Zeile „3 Podcasts ausgeblendet · 5 neue Folgen darin“ auf Neue Folgen („Alle Podcasts gezeigt“, wenn keiner ausgeblendet ist) – Tippen wählt die dort gezeigten Podcasts, alle auf einer Seite mit Alle / Keine, statt in den Einstellungen jedes Podcasts. Die Update-Meldung nennt die neuen Folgen in ausgeblendeten Podcasts („7 neue Folgen – 5 davon in Podcasts, die in Neu nicht gezeigt werden“), so ist eine leere Seite nach „7 neue Folgen“ kein Rätsel mehr
- **Ordnerauswahl** als eigene Seite (mit vielen Ordnern nicht mehr teils unter der Player-Leiste)

### Behoben

- Play startete die nächste Folge statt der, die du gerade wieder in die Playlist gelegt (oder als ungehört markiert) hattest, nachdem sie als gehört gegolten hatte
- Smart Shuffle: das Lösen eines Pins mischte die ganze Playlist; jetzt findet nur diese Folge ihren Platz, die laufende Folge und „Als Nächstes abspielen“-Folgen bleiben, wo sie sind
- „Zur Playlist und laden“, das auf WLAN wartete, wurde nie geladen, wenn „Folgen der Playlist laden“ aus war
- Eine Folge aus der Playlist zu entfernen konnte einen Download stoppen, den du selbst gestartet hattest
- Die geteilte Webseite (Meine Podcasts teilen, Statistik „Alles“) konnte Podcasts nennen, die nicht auf der Seite waren – ohne Abo gehört, Abo beendet, Feeds mit Anmeldung, andere Ordner
- Feeds und Downloads mit Anmeldung schicken sie nie nach einer Umleitung von https auf einfaches http, und so ein Feed behält seine https-Adresse
- Einen Video-Podcast archivieren: der Ordner Videos wird angelegt, und der Archiv-Import findet die Videos
- Die Player-Leiste verdeckt keine Auswahl- und Einstellungsseiten mehr (Sortierung, Filter, Ordnerauswahl, Bestätigungen)
- Kleinigkeiten: Tagesnamen um die Zeitumstellung, Rundung der Statistik-Kacheln, Größen mit Filter auf der Seite Downloads, ein „%“ in einem Podcasttitel auf der geteilten Webseite, „Alle aufklappen“

### Bekannter Fehler

- Der Wechsel von einer Folge zu einer anderen kann selten die neue von vorne starten statt dort, wo du aufgehört hast (auch in früheren Versionen). Auf der Episodenseite oder in der Player-Leiste von Hand zurückspringen; behoben in 1.5

## 1.4 (2026-11-15)

Der Weg, der mit 1.3 begonnen hat, geht weiter: Alltägliches soll weniger Tippen und weniger Nachdenken brauchen. Diesmal wurden die zwei Seiten neu gebaut, die du jeden Tag benutzt – Neue Folgen und Downloads –, zusammen mit Playlist, Player und ein paar Dingen nur zum Spaß.

### Neue Folgen: sehen, was neu ist, und aufräumen

- Zwei Ansichten auf der Seite: **Neu (12)** – was mit den Aktualisierungen kam und du noch nicht angesehen hast – und **Alle ungehörten**
- Eine Folge aus „Neu“ nehmen, ohne sie als gehört zu markieren: **Weglegen** (erster Eintrag im Menü); die Zeile bleibt gedimmt mit **Rückgängig**, bis du die Ansicht verlässt
- **Neu leeren** im Pulldown-Menü, mit Countdown
- ➕ (Playlist-Knopf) lädt die Folge auch herunter (Einstellung „Folgen der Playlist laden“, standardmäßig an; WLAN-Regeln gelten, Videos nur mit WLAN; ohne WLAN wird die Folge gemerkt und nach der nächsten Aktualisierung geladen)
- Umschalter **Nach Datum / Nach Podcast** auf der Seite; nach Podcast gruppiert mit dem Cover im Gruppenkopf, drei Folgen pro Podcast, „n weitere ungehörte“ öffnet den Rest, Gruppen klappen auf und zu (gemerkt), „Alle zuklappen / Alle aufklappen“
- Pro Podcast: **In Neue Folgen zeigen** (Podcast-Einstellungen, aus für tägliche Nachrichten-Feeds) und **n Downloads löschen (Größe)** für alle Downloads des Podcasts auf einmal
- **Ältere als gehört markieren** im Menü einer Folge (Podcastseite und Neue Folgen)
- Die Zahl der neuen Folgen im Chip ist die echte (kein Halt bei 100)
- Eine Größe rechts in einer Folgenzeile heißt „am Telefon“; keine Größe heißt, sie wird gestreamt
- Folgenstatus auf einen Blick: gehörte Zeilen deutlich gedimmt, angefangene zeigen die Restzeit in der Akzentfarbe und einen Ring um ▶

### Downloads

- **Downloads als Ringseite** (Einstellungen → Seiten und Navigation, standardmäßig aus): Neue Folgen → Downloads → Podcasts → Playlist
- **Mehrere löschen …**: Folgen auswählen und in einem Zug löschen – Zeilen antippen, eine zweite Zeile gedrückt halten markiert alles dazwischen, „Alle auswählen“, „Alle nicht in der Playlist auswählen“, „Auswahl umkehren“; die Leiste zeigt Anzahl und Größe; „Alle dieses Podcasts löschen …“ aus dem Menü einer Folge
- Die Kachel **Gehörte löschen** (mit dem kleinen roten Papierkorb) antippen löscht die gehörten Downloads, mit einem Countdown, der Anzahl und Größe nennt
- Sortieren nach: zuletzt geladen (Standard), neueste, älteste, nach Podcast, **größte zuerst**; die echte Dateigröße in jeder Zeile; Filterfeld
- „Ungehörte laden …“ für mehrere Podcasts auf einmal
- Archivierte Downloads (beendete Podcasts, „In Musik speichern“) in einem eigenen Abschnitt, unberührt von „Gehörte Downloads löschen“; die erste Kachel zählt alles, „gesamt inkl. Archiv“
- Downloads gehen nach einem Neustart weiter; kein Download startet, wenn weniger als 500 MB frei sind

### Playlist

- **Sortieren …**: älteste, neueste, kürzeste zuerst, zuletzt geladen, nach Podcast und **Smart Shuffle** (nach der Idee von AntennaPod: Folgen eines Podcasts werden verteilt, damit ein fleißiger Podcast nicht alles übernimmt)
- **Automatisch sortieren**: neue Folgen finden ihren Platz von selbst
- **Fixierungen**: eine Folge, die du von Hand verschoben hast, bleibt, wo du sie hingelegt hast (Pin-Symbol am Griff; „Fixierung lösen“)
- **Automatisch hinzufügen pro Podcast**: neue Folgen kommen ans Ende oder an den Anfang der Playlist, höchstens 1, 3, 5 oder alle pro Aktualisierung; am Griff gekennzeichnet
- Einstellungen → Wiedergabe und Playlist: ➕ fügt ans Ende oder als nächste hinzu
- Nach einer einzelnen Folge: wahlweise die nächste Folge desselben Podcasts
- **Zuletzt beendet** (war „Zuletzt gehört“): bis zum Ende gehörte oder übersprungene Folgen

### Player

- Setzt nach einer langen Pause an der richtigen Stelle fort (auch wenn das System den Stream fallen gelassen hatte)
- Viele Fehlerbehebungen aus einem Review der Player-Logik: schnelles Springen, Geschwindigkeit ohne Abweichung, Position alle 15 s und beim Wechsel in den Hintergrund gespeichert, Sleep-Timer, Headset-„Weiter“ ohne Kapitel
- Arbeitet besser mit anderen Playern am Telefon zusammen (MPRIS, jetzt über D-Bus)
- Die Episodenseite der laufenden Folge zählt die Restzeit live
- Aus einem zweiten Code-Review: eine Folge, deren Ende übersprungen wird („Das Ende überspringen“), gilt jetzt als gehört, „Als gehört markieren“ der geladenen Folge, die Position nach einem Sync mit einem anderen Gerät, der Sleep-Timer „Ende der Folge“, Anrufe und abgesteckte Kopfhörer, ein Stream, der abbricht (setzt an derselben Stelle fort, nicht bei 0)

### Hörstatistik (neu)

- Eine Zeile auf der Seite Podcasts („7 Tage: 3 h 20 min gehört · 5 Tage in Folge ›“), oder die Kachel „gehört“ eines Podcasts antippen; ohne die Zeile (Einstellungen → Seiten und Navigation) im Pulldown-Menü
- 7 Tage / 30 Tage / Alle: gehörte Zeit, durch schnelleres Abspielen gesparte Zeit, gehörte Folgen; Verlauf pro Tag, Woche oder Monat; Aktivität des letzten Jahres; Tage in Folge; Wochentage; Rekorde (längster Tag, meistgehörter Podcast); Ordner, Kategorien, Rangliste der Podcasts
- Zählt nur echtes Hören (die Position muss sich bewegen); von Hand als gehört markierte Folgen werden getrennt gezählt

### Meine Podcasts teilen (eine Webseite) – ein Spielplatz

Ein persönlicher Spielplatz, um auszuprobieren, was eine Podcast-App mit einer Webseite anfangen könnte. Vielleicht braucht es niemand – aber es hat Spaß gemacht, es zu bauen :)

- Eine in sich geschlossene Seite: deine Podcasts nach Ordner mit Covern, Beschreibungen, neuesten Folgen mit Kapiteln und Lesezeichen, wahlweise Hörstatistik, eine OPML-Datei zum Import in jede Podcast-App, Suchlinks (fyyd, Podcast Index, Spotify, Apple)
- Einstellungen → Import und Export → „Meine Podcasts teilen“; Ordner wählen, in Downloads speichern oder teilen; die letzte Seite wird wieder geteilt, wenn sich nichts geändert hat
- Private Feeds (mit Passwort oder persönlichem Link) werden weggelassen

### Leichter zu bedienen

- **Einstellungen neu gegliedert** in sieben Seiten nach Zweck – Seiten und Navigation, Synchronisierung, Wiedergabe und Playlist, Downloads und Speicher, Import und Export, Sichern und wiederherstellen, Über Sailcast: jede Einstellung an einem Ort, Aktionen als Knöpfe, ein kurzer Satz pro Einstellung; Import und Export in drei Teilen (Import, Export, Aufräumen und ersetzen)
- Kürzere Pulldown-Menüs mit derselben Reihenfolge auf jeder Seite (Einstellungen oben, Suche und Aktualisieren unten); auf der Seite Podcasts steht „Neuer Ordner“ im Menü eines Ordnerkopfs, sobald es einen Ordner gibt, Lesezeichen stehen in den Menüs von Playlist und Neue Folgen
- Raster oder Liste auf der Seite Podcasts mit einem Tippen (Symbol neben „Ordner ausblenden“); ▲▼ mit kurzen Namen für die Sortierung auf Podcasts, Neue Folgen und Downloads
- Folgenmenüs: Playlist, dann gehört/ungehört, dann die Datei
- Einstellungen → Seiten und Navigation: Startseite, die zusätzlichen Ringseiten und die Hörzeile
- Besseres Layout mit der größten Schriftgröße (Podcastseite, Downloads)
- Anzahl ungehörter Folgen im Punkt der Podcast-Liste

### Behoben

- Podcasts, die nur ohne Abo gehört wurden, behalten eine geladene Folge, die du noch nicht fertig gehört hast (sie wurde nach 30 Tagen mit dem Podcast entfernt)
- Datensicherheit: später geänderte Archivordner sind weiter bekannt; die Folge im Player wird nie gelöscht oder verschoben; ein beendetes Abo auf einem anderen Gerät räumt auf wie ein lokales
- Der Sync mit gpodder.net/Nextcloud markiert Folgen nicht mehr als neu
- Gleicher Dateiname für zwei Folgen mit gleichem Titel und Datum überschreibt keine mehr; der Import einer Datei, die keine Sailcast-Datenbank ist, wird abgelehnt (und vor jedem Import wird gesichert); ein Podcast, dessen Folge im Player ist, wird nicht unter ihr beendet (eine Meldung sagt warum); ein beendetes Abo auf einem anderen Gerät lässt als „beendet“ markierte Podcasts in Ruhe
- Die Kachel „geladen“ der Playlist öffnet wieder Downloads, wenn Downloads eine Ringseite ist; die Webseite deiner Podcasts rundet Zeiten wie die App
- Einen neuen Ordner anzulegen, während du einen Ordner wählst (Abonnieren, Podcast-Einstellungen, Import), zeigt nicht mehr die alte Ordnerliste

### Gut zu wissen

- Die Datenbank bekommt eine neue Version (Playlist-Einträge merken sich jetzt, wann sie hinzugefügt wurden – für eine Funktion nach 1.4). Eine mit 1.4 gemachte Sicherung lässt sich mit 1.3 nicht öffnen; zurück zu 1.3 braucht eine Sicherung von vor dem Update.

### Bekannte Fehler in 1.4

- Weiterhin wie in 1.3: während ein Video läuft, pausieren Bild und Ton kurz beim Wechsel zu oder von seiner Episodenseite (das Video wird an derselben Stelle neu geladen). Ein Umbau mit einem Bild, das zwischen den Seiten wandert, ist geplant.

## 1.3 (2026-11-06)

Zwei Themen: Video-Podcasts und eine App, die leichter zu bedienen ist – ein Usability-Check mit Blindtests und die Rückmeldungen aus dem Forum.

### Leichter zu bedienen – die letzte Runde (6. Nov.)

- Ein Stil für alle Knöpfe: abgerundete Pillen – gefüllt für die Hauptaktion einer Seite, umrandet für die anderen, rot für Löschen und Abo beenden
- Ein dezenter Pfeil an jeder Zeile, die eine eigene Seite öffnet (Einstellungen, „Ordner“, „Gerät“, „Downloads verschieben“ …)
- Die Player-Leiste nach oben wischen öffnet sie, nach unten schließt sie – auch nach unten über ihre Reiter (Kapitel, Shownotes, Lesezeichen, Als Nächstes); der Pfeilknopf bleibt
- „Nur die neueste als ungehört behalten?“ nach dem Abonnieren: klarerer Text, die zwei Möglichkeiten als Knöpfe direkt darunter
- Das Menü des letzten „Zuletzt gehört“-Eintrags in der Playlist scrollt ins Bild
- Seite Downloads: „Download-Einstellungen“ im Pulldown-Menü; „Gehörte Downloads löschen“ als roter Knopf
- Die Legende auf der Seite Podcasts sagt, was der Punkt bedeutet: „neu, seit du den Podcast zuletzt geöffnet hast“
- Die Geschwindigkeit gilt ab der ersten Sekunde auch für die erste Folge nach dem Start und für Video

### Bekannte Fehler in 1.3

- Während ein Video läuft, pausieren Bild und Ton kurz beim Wechsel zu oder von seiner Episodenseite: das Bild wird an den Player gehängt oder von ihm genommen, der das Video an derselben Stelle neu lädt (nach der Seitenanimation, damit der Bildschirm nicht mehr ruckelt).

### Außerdem in 1.3

- Eine Player-Ansicht: die Player-Leiste und der Querformat-Player zeigen dieselben Reiter (Kapitel, Shownotes, Lesezeichen, Als Nächstes); die Episodenseite hat dieselben Reiter und immer Zurück-/Weiter-Knöpfe (auch in der Videoansicht)
- Jeden Symbolknopf gedrückt halten zeigt seinen Namen
- Ordnerköpfe wie bisher, mit einer kleinen Erklärung von Punkt und Zahl unter dem ersten offenen Ordner
- Podcastseite: „Angezeigt: alle Folgen / nur ungehörte“ über der Liste; „Podcast anzeigen“ im Folgenmenü
- Behoben: die Sleep-Zeile bleibt nicht mehr über der eingeklappten Leiste offen; „Weiter“ im letzten Kapitel der Episodenseite geht zur nächsten Folge; gehörte Folgen starten nicht mehr an ihrem Ende (der Player lief durch sie durch); kein „−--:--“ mehr am Ende
- Klarer für Neulinge (aus einem blinden Usability-Test): „Meine Podcasts durchsuchen“ in den Pulldown-Menüs, eine kleine Legende für Punkte und Zahlen auf der Seite Podcasts, „3110 ungehört“ und ein klarer Klapp-Pfeil in Ordnerköpfen, „4 geladen“ in der Liste, „Lesezeichen“ auch in den Pulldown-Menüs von Neue Folgen und Podcasts
- Ein Lesezeichen-Band statt des Sterns für Lesezeichen
- Die Namen der Nachbarseiten (wischen oder tippen) unter dem Seitenkopf der vier Hauptseiten
- „Archiv“ heißt nur noch der Ordner mit Kopien: der Schalter heißt jetzt „Podcast ist beendet“, der Knopf „Podcast in Archivordner kopieren“
- Sleep-Timer: 5, 10, 20, 30, 45, 60 Minuten und ein klares „Ende der Folge“; der Geschwindigkeitsknopf ist auch im Querformat-Player; „Zurück“ über den Reitern des Players
- Playlist-Knopf in jeder Folgenzeile (Linien mit „+“: ans Ende hinzufügen; mit Haken: in der Playlist, Tippen nimmt sie heraus) – auch auf der Episodenseite, statt des Symbols, das wie ein Play-Knopf aussah
- „Nur ungehörte zeigen“ / „Alle Folgen zeigen“ als Knopf auf der Podcastseite
- Direkt nach dem Abonnieren: „Nur die neueste als ungehört behalten?“ auf der Podcastseite (einmal pro Podcast)
- Eine mittendrin übersprungene Folge startet wieder dort, wo du sie verlassen hast (aus „Zuletzt gehört“), auch wenn du sie wieder verlassen hast, bevor sie startete, oder die App geschlossen hast
- Die nächste Folge der Playlist spielt jetzt von Anfang an mit der eingestellten Geschwindigkeit (sie begann bis zum ersten Sprung mit 1,0×)
- Einstellungen → Wiedergabe: dort lässt sich die globale Geschwindigkeit einstellen (vorher nur im Player)
- Einfache Worte: was die Synchronisierung tut, „Sonstige Podcasts“ (= kein Ordner), „Podcast archivieren“, „Import und Export“, und dass Ziehen in der Playlist die Abspielreihenfolge festlegt
- „Vorige: …“ in der Player-Leiste (Reiter „Als Nächstes“): ein Tippen zurück zur zuvor gehörten Folge
- „Aus Neue Folgen entfernen“ im Folgenmenü – raus aus der Liste, ohne als gehört zu gelten
- Der Punkt an einem Podcast verschwindet auch, wenn seine neuen Folgen anderswo gehört wurden
- Downloads leichter zu finden: in den Pulldown-Menüs von Neue Folgen und Podcasts, in den Download-Einstellungen und durch Tippen auf die Kachel „geladen“; „Gehörte Downloads löschen“ als Knopf auf der Seite Downloads
- Den Lesezeichen- oder Sleep-Timer-Knopf in der Player-Leiste gedrückt halten zeigt seinen Namen
- Klarere Worte: „Ordner ausblenden“ / „Ordner einblenden“, „Das Ende überspringen (Outro)“, „Endet hier“, die Suche in Entdecken

- Seite Podcasts: „Ordner: an/aus“ zeigt alle Podcasts in einer Liste in der gewählten Reihenfolge (zum Beispiel die neuesten Abos)
- Kamera auf den Covern von Video-Folgen
- Neue Einstellung „Als gehört werten, wenn weniger übrig ist“ (Wiedergabe): Pausieren, Wechseln oder Schließen kurz vor dem Ende markiert die Folge als gehört
- Video-Streams: kein hörbarer Stream-Anfang mehr nach einem Seitenwechsel, die Position wird zuverlässig gefunden
- „Nur Ton“ sagt, wann es keine Daten spart

- Doppelte Abos (Feed-Adressen, die sich nur in Groß-/Kleinschreibung unterscheiden, aus dem Sync) werden automatisch zusammengeführt; vorher wird gesichert
- „Alle als gehört markieren …“ (Einstellungen → Allgemein) lässt dich die Podcasts wählen
- Kamerasymbol auf dem Cover in der Podcast-Liste
- Korrekte englische Einzahl („1 episode“)
- „Ungespielte zur Playlist“ zeigt die Anzahl und lässt sich rückgängig machen
- Einen Sprungknopf gedrückt halten zeigt die laufende Summe
- Ordner-Export: die Schalter zeigen, was exportiert wird

### Video-Podcasts (neu)

- Video-Folgen zeigen ihr Bild auf der Episodenseite; Tippen für Vollbild im Querformat (✕ beendet es); das Display bleibt an, solange ein Video läuft, das Folgenbild erscheint, solange es pausiert
- Umschalter „Nur Ton“ / „Video“ auf dem Bild
- Feeds, die eine Audio- und eine Video-Fassung anbieten: pro Podcast wählen („Fassung“) oder mit dem Umschalter – die Audio-Fassung ist die, die wirklich Daten spart; Downloads bleiben Audio
- HLS-Video-Streams
- Kamerasymbol an Video-Folgen und Video-Podcasts (Liste und Raster), „Video-Podcast“ auf der Podcastseite und in „Podcast hinzufügen“
- Mobile Daten: „Videos ohne WLAN streamen“ – fragen (mit der Größe), immer oder nie (dann die Audio-Fassung, falls es eine gibt); Video-Downloads fragen ohne WLAN immer
- Videodateien von „Downloads im Musik-Ordner“ und „Speichern in …“ kommen nach Videos/Podcasts in einen Ordner pro Podcast (neue Berechtigung „Videos“)

### Mehr

- Die Podcast-Liste sortieren: alphabetisch, neueste Folge, zuletzt abonniert oder meiste ungehörte Folgen („Sortiert: … ›“ oben auf der Seite Podcasts)
- Die Sprungknöpfe gedrückt halten für einen größeren Schritt (1 min, einstellbar), wiederholt, solange gehalten
- Einstellungen → Allgemein: „Alle als gehört markieren …“ – alle Folgen oder alle außer der neuesten jedes Podcasts (Forum)
- Die Playlist-Kacheln zählen die laufende Folge in beiden Zahlen mit, folgen der Wiedergabe und zeigen die Restzeit bei der aktuellen Geschwindigkeit
- Chips „Alle“ / „Keine“ in jeder Auswahlliste (Downloads verschieben, Folgen herunterladen, Musik-Ordner, nie löschen, Podcasts in einem Ordner, zu exportierende Ordner)
- Die Hörzeit wird pro Tag aufgezeichnet (für die Statistik von 1.4)
- Behoben: Abstand über der Podcast-Statistik, „0 MB“ ohne Downloads, die letzte Zeile von „Downloads verschieben“ war verdeckt, „1 Download“

## 1.2 (2026-11-01)

Die erste Version auf OpenRepos und im Jolla Store.

### Entdecken (neu)

- Aus „Podcast suchen / hinzufügen“ wurde „Entdecken“: mit leerem Suchfeld zeigt es Vorschläge, Tippen sucht wie bisher in Podcast Index; eine Feed-Adresse wird sofort geprüft
- Drei Reiter:
  - „Für dich“ – persönliche Vorschläge aus dem, was du wirklich hörst (Massen-Markierungen zählen nicht): deine Sprachen, Kategorien und Stichwörter und wahlweise Podcasts, die deinen meistgehörten ähneln; jeder Vorschlag sagt warum („Weil du Geschichte hörst“, „Ähnlich wie …“); Spam wird gefiltert, „Kein Interesse“ blendet einen Podcast für immer aus
  - „Im Trend“ – Podcast Index und fyyd zusammen; jeder Podcast mit seiner Hauptkategorie, „Nie“-Kategorien weggelassen
  - „Neu“ – erste Folgen deutschsprachiger Podcasts, neu auf fyyd (Hörsuppes Liste „Nullnummern“); auf Englisch die Trailer neuer und bemerkenswerter Shows von Podnews („New Podcasts“) – ▶ spielt den Trailer, dann die erste Folge der Show; gekennzeichnet, wenn sie zu deinen Interessen passen; Shows in anderen Sprachen als deinen weggelassen; lässt sich ausschalten
  - eine Sprachzeile auf „Im Trend“ und „Neu“: alle deine Sprachen nebeneinander, „ändern ›“ führt zu „Meine Interessen“
  - „Als Nächstes“ in der Player-Leiste zeigt die Folge, die auf den Trailer folgt
  - lange Listen (20 weitere beim Scrollen), kompakt oder ausführlich mit der Beschreibung (Pulldown-Menü)
- „Meine Interessen“: Sprachen, Kategorie-Kacheln (mehr, weniger, nie, normal) und alle Unterkategorien, Stichwörter „Mehr davon“ / „Nie“ (mit eingebauter deutsch/englischer Wortliste, z. B. Klassik = classical), Schalter „Empfehlungen aus meinen Abos“; ein Kasten auf der Seite Entdecken zeigt, wovon „Für dich“ abhängt; beim allerersten Start „Was interessiert dich?“ mit den 12 beliebtesten Kategorien
- „Kategorien durchstöbern“: Kategorie-Kacheln → eine Seite mit den aktiven Podcasts dieser Kategorie in deinen Sprachen (Podcast Index und fyyd), Unterkategorien als Chips; von beiden Quellen genannte und zu dir passende Podcasts zuerst, abonnierte zuletzt; standardmäßig ausführlich
- „Ähnliche Podcasts“ auf der Podcastseite (neben dem Cover) und in „Podcast hinzufügen“; kennt fyyd einen Podcast nicht oder nichts Ähnliches, stattdessen aktive Podcasts seiner Kategorie; schon abonnierte kommen zuletzt („Podcast hinzufügen“ zeigt nur neue); kompakt oder ausführlich
- Hören ohne Abo: ▶ an den neuesten Folgen in „Podcast hinzufügen“ und in „Neu“, „Alle Folgen“ öffnet die Podcastseite als Vorschau; der Podcast bleibt versteckt (nicht in Listen, Sync oder Aktualisierungen), seine Folgen sagen „nicht abonniert“ und bieten „Abonnieren ›“ direkt auf der Seite an (was du gehört hast, bleibt; mit Ordnern wählst du zuerst einen); entfernt nach 30 Tagen ohne Benutzung
- Geteilte Folgen-Links (die Webseite einer Folge, auch Sailcasts eigene Links mit „#t=“ für die Zeit): „Podcast hinzufügen“ zeigt die geteilte Folge zuerst und spielt sie ab dieser Zeit
- Entdecken als Ringseite zwischen Neue Folgen und Podcasts (standardmäßig an, lässt sich in Einstellungen → Allgemein ausschalten)
- Datenschutz: nur Sprachen, Kategorien und Suchbegriffe verlassen das Telefon; mit „Empfehlungen aus meinen Abos“ werden die Adressen deiner 10 meistgehörten Podcasts an fyyd geschickt

### Podcasts

- Podcast-Einstellungen: ein eigener Name für den Podcast (leer = der Name aus dem Feed; nur auf diesem Telefon, nicht synchronisiert)
- Podcast-Einstellungen: neue Folgen automatisch herunterladen – wie global eingestellt, immer oder nie für diesen Podcast
- Podcast-Einstellungen: gehörte Downloads löschen – wie global eingestellt, nie (auch von „Gehörte Downloads löschen“ verschont), direkt nach dem Hören oder nach N Tagen
- Podcast-Einstellungen: „Folgen herunterladen …“ – alle oder nur die ungehörten, gruppiert nach Staffel oder Monat/Jahr; einzelne Folgen oder ganze Gruppen auswählen, mit Anzahl und Größe
- Podcastseite: das Öffnen der Beschreibung zeigt auch Statistik (gehörte Stunden, angefangene Folgen, Platz für Downloads, Veröffentlichungsrhythmus wie „wöchentlich, Montag“, voraussichtlich nächste Folge – Rhythmus und nächste Folge auch in „Podcast hinzufügen“) und „Über diesen Podcast“ – Kategorien (deutsche Namen), Sprache, Folgen, neueste Folge, Feed-Adresse, Webseite und Unterstützung
- Lange Folgenlisten (mehr als 50): Abschnitte nach Staffel (wenn der Feed Staffeln hat) oder nach Monat und Jahr, ein Griff am rechten Rand zum Springen, die ersten 50 und „Ältere Folgen zeigen“; einen Gruppenkopf antippen, um ihn herunterzuladen, seine ungehörten Folgen zur Playlist hinzuzufügen oder ihn als gehört zu markieren
- „Als gehört / ungehört markieren …“ auf der Podcastseite: die Folgen wählen – alle, alle außer der neuesten, einzelne oder eine und alle älteren (gedrückt halten); auch gehörte zurück auf ungehört
- „Ungespielte zur Playlist“ auf der Podcastseite: ein ganzer (kurzer, abgeschlossener) Podcast auf einmal; Podcast und Gruppen kommen älteste zuerst hinein
- Suche am Telefon: Schalter „Auch in Beschreibungen“ – Folgen, die in ihren Shownotes gefunden werden, mit der passenden Stelle
- Seite Podcasts: „Suchen“ (am Telefon) im Pulldown-Menü; Entdecken ist jetzt eine Ringseite (im Menü nur, wenn es aus dem Ring genommen ist)
- Podcastseite: „Mehr: Statistik und Infos“ unter der Beschreibung; Podcast hinzufügen: die Beschreibung oben, vier Zeilen, „Mehr“ für alles
- Kürzeres Pulldown-Menü auf der Podcastseite: Abo beenden, Anmeldung, Unterstützen und „Downloads in Musik speichern“ sind in die Podcast-Einstellungen gewandert
- Sprache und Kategorien jedes Podcasts werden aus seinem Feed gelesen (jeder Feed wird nach dem Update einmal vollständig geladen)

### Player und Playlist

- Player-Leiste: ein „Weiter“-Knopf (Kapitel, dann Folge) statt des Mondes; ein langer Kapitel- oder Podcastname in der zweiten Zeile läuft durch
- Aufgeklappte Player-Leiste: eine kompakte Positionsleiste zum Spulen, Springen, Geschwindigkeit, Lesezeichen (Name und Notiz im Feld von unten) und Sleep-Timer, darunter Reiter für die Kapitel, die Lesezeichen (mit Notizen und ihrem Menü) und „Als Nächstes“ – die nächsten Playlist-Folgen, mit „Als Nächstes abspielen“, „Aus der Playlist entfernen“ und „Ganze Playlist“
- Playlist: was du siehst, ist die Reihenfolge – die laufende Folge steht immer oben, die erste darunter spielt als nächste („Als Nächstes abspielen“ legt eine Folge dorthin)
- „Weiter“ überspringt eine Folge: sie gilt als gehört und verlässt die Playlist; „Zuletzt gehört“ unten auf der Playlist-Seite holt sie zurück, ab der Stelle, an der du sie verlassen hast
- Sleep-Timer: „Andere …“ mit eigener Dauer (Stunden und Minuten)
- Eine neue Geschwindigkeit wirkt beim Abspielen sofort (vorher erst nach dem nächsten Sprung)
- Streams, deren Länge der Player viel zu lang schätzt, behalten die Länge aus dem Feed für die Positionsleiste; ein fehlgeschlagener Sprung kehrt dorthin zurück, wo er war
- Eine Wiedergabe, die bei schwachem Netz hängt, zeigt ▶ statt Pause, und „Play“ lädt sie an derselben Stelle neu (einmal auch von selbst); während ein Stream lädt, zeigt die Positionsleiste, wo er weitergeht
- Eine Meldung, wenn das Markieren als gehört Downloads löscht („direkt nach dem Hören“)
- Playlist- und Downloads-Seite mit Kacheln: Restzeit, Folgen, geladen; Größe, gehört und freier Platz

### Folgen und Downloads

- Einzelne Folgen: „Datei teilen“ (die geladene Datei, z. B. per Mail oder Bluetooth) und „In Musik speichern“ (in den Archivordner des Podcasts in Musik/Podcasts verschoben, nie aufgeräumt)
- Podcast-Einstellungen: „Downloads in Musik speichern“ für alle seine Downloads
- Downloads im Musik-Ordner (standardmäßig aus – der Musikplayer würde sie auflisten): für alle Podcasts (Einstellungen → Downloads und Archiv) oder pro Podcast („Speicherort“ in den Podcast-Einstellungen, z. B. Hörbücher in Musik, Nachrichten am Telefon); dort sind sie für andere Apps sichtbar und werden wie jeder Download aufgeräumt – „In Musik speichern“ oder „Gehörte Downloads löschen: Nie“ behält sie
- Einstellungen → Downloads und Archiv: die Podcasts im Musik-Ordner und die, deren Downloads nie gelöscht werden, aus einer Liste aller Podcasts wählen (die zweite gruppiert nach Speicherort)
- Ein geänderter Speicherort bietet an, die vorhandenen Downloads zu verschieben – alle Podcasts oder ausgewählte, mit Anzahl und Größe (auch aus den Podcast-Einstellungen); die Seite Downloads zeigt, wie viel im Musik-Ordner liegt
- Halbfertige Downloads fehlgeschlagener Versuche werden nach einer Woche entfernt; in Musik werden nur Sailcasts eigene Dateien angefasst
- Seite Downloads: „Ungespielte zur Playlist“ (älteste zuerst), z. B. vor einer Reise ohne Netz

### Sonstiges

- OPML-Import: Schalter „Nur die neueste Folge ungehört“ (standardmäßig aus) – nach dem Laden gelten die älteren Folgen der importierten Podcasts als gehört, praktisch beim Umzug aus einer anderen App
- Links wie podcast://, pcast:// und itpc:// öffnen Sailcast (auch wenn es geschlossen ist) und zeigen den Podcast zum Abonnieren
- gpodder.net: vom Server umgeschriebene Feed-Adressen werden übernommen
- Ein sanfterer erster Start: Knöpfe auf der leeren Startseite und der Seite Podcasts, um Podcasts zu entdecken, den Sync einzurichten oder eine Liste zu importieren (mit einer Zeile, wo man sie später findet), „Was interessiert dich?“ in Entdecken mit live aktualisierten Vorschlägen und kurze einmalige Hinweise, wo sie helfen (Player-Leiste, Podcast-Menü, Ordner, Lesezeichen, Springen, „Meine Interessen“), auf lesbarem Hintergrund und nur einmal gezeigt
- Design: Playlist-Symbol und „↓ N“ statt Wörtern in Listen, kleineres ▶ in Zeilen, schlichte Gruppenköpfe, überarbeitete Erstbenutzer-Hinweise; der Schatten über der Player-Leiste passt zu hellen Ambiences
- Neue Datenbank-Version – nach dem Update können Versionen vor 1.2 die Datenbank nicht mehr öffnen (vorher sichern, falls du vielleicht zurück willst)

## 1.1 (2026-10-24)

Erstes Release als Paket, auf GitHub.

- Sailcast im Teilen-Menü („Podcast hinzufügen“): ein Link oder Text, geteilt aus dem Browser oder einer anderen App, öffnet „Podcast suchen / hinzufügen“ damit (auch wenn Sailcast geschlossen ist)
- Suche am Gerät: „Suchen“ in den Pulldown-Menüs von Neue Folgen und Playlist findet deine Podcasts, Folgentitel und Lesezeichen (auch mit Umlauten in jeder Schreibung) und führt für neue zu „Podcast suchen / hinzufügen“
- Eine Adresse (auch nur eine Domain wie „cre.fm“) wird sofort geprüft: eine Webseite wird nach dem von ihr genannten Podcast-Feed mit den meisten Folgen durchsucht; gibt es keinen, wird der Titel der Seite oder der Name der Site in Podcast Index gesucht (Links von Spotify, YouTube und anderen Plattformen suchen nach dem Namen des Podcasts, Apple-Podcasts-Links werden über ihre ID nachgeschlagen); ein gefundener Podcast erscheint als Karte mit seinem Cover
- Einen Folgen-Link aus ihrem Menü oder von der Episodenseite teilen, wahlweise ab der aktuellen Position
- Abschnitt „Sperrbildschirm und Cover“ in den Einstellungen: jede der beiden Tasten am Sperrbildschirm und Headset (Kapitel, Folge oder Sprung) und der zweite Knopf auf dem App-Cover (Weiter, zurück springen, vor springen, Sleep-Timer oder ein Lesezeichen)
- Automatische Datenbank-Sicherung (aus, täglich, wöchentlich) nach Downloads/Sailcast-Backups und, mit einem Nextcloud-Sync-Konto, in den Nextcloud-Ordner „Sailcast-Backups“ (die neuesten 5 bleiben); „Jetzt sichern“; eine Sicherung vom Telefon oder aus der Nextcloud wiederherstellen (der Stand davor bleibt erhalten und lässt sich wiederherstellen)
- Staffel- und Folgennummern aus dem Feed in den Folgenlisten und auf der Episodenseite; „Podcast unterstützen“ auf der Podcastseite (wenn der Feed einen Weg nennt)
- gpodder.net: wählen, welche Geräte ihre Abos teilen (Häkchen pro Gerät, aktuelle Sync-Gruppe vorgewählt)
- Ein Lesezeichen zu setzen öffnet ein kleines Feld für Name und Notiz (daneben tippen zum Überspringen)
- Einstellungen in Unterseiten (Allgemein, Synchronisierung, Wiedergabe, Downloads und Archiv, Sicherung, Import und Export), jede mit einer Zusammenfassung
- Einstellung „Sync und Update zusammen“ (aus: getrennt „Synchronisieren“ und „Aktualisieren“ in den Pulldown-Menüs); „Jetzt synchronisieren“ in den Einstellungen

## 1.0 (2026-10-22)

Erstes öffentliches Release (Quellcode auf GitHub).

- Neue Folgen, Podcasts (Raster oder Liste) und Playlist als Ringseiten; Startseite und Sync/Update beim Start wählbar
- Ordner für Podcasts: klappbare Abschnitte in Raster und Liste, „Sonstige Podcasts“, Ordnermenü (umbenennen, Reihenfolge, nur von Hand aktualisieren, als gehört markieren, löschen), mehrere Podcasts auf einmal wählen, Ordner im OPML-Import/-Export
- Podcast-Suche über Podcast Index mit Details; eine Feed-Adresse hinzufügen mit Prüfung vor dem Abonnieren (auch aus der Zwischenablage; eine Webseite: der Feed, den sie nennt)
- Playlist mit Ziehen zum Sortieren, „Läuft gerade“, „Weiterhören“; Wiedergabe-Kontext (Playlist oder einzelne Folge) mit einer Einstellung, was folgt
- Player auf der Episodenseite mit beschrifteter Werkzeugleiste (Geschwindigkeit, Download, Playlist, Lesezeichen, Sleep-Timer), Kapitel, Sprungknöpfe; Steuerung über Sperrbildschirm, App-Cover und Headset (nächstes/voriges Kapitel)
- Lesezeichen mit Notizen, Seite mit allen Lesezeichen
- Einstellungen pro Podcast: Ordner, bei „Aktualisieren“ einbeziehen, Geschwindigkeit, Intro und Outro überspringen
- Downloads mit Fortsetzen, nur mit WLAN, automatische Downloads, Aufräumen
- Archiv ganzer Podcasts in den Musik-Ordner, Cloud-Archiv-Adresse (rclone), Import von Archivordnern
- Sync mit Nextcloud GPodder Sync (Anmeldung im Browser) und der gpodder.net-API
- Import/Export: OPML, gpodder-sailfish-Datenbank, Datenbank-Sicherung
- Feeds mit Anmeldung (Passwort in Sailfish Secrets), Reparatur kaputter Feeds, private Feed-Tokens in Meldungen verborgen
- Querformat: Player als Spalte rechts, zweispaltige Episodenseite
- Deutsche Übersetzung
