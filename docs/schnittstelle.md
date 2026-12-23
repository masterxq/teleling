# Schnittstelle Kern <-> Oberfläche

Brücke (cxx) wie bei Sigmo: `teleling_core_start(data_dir, db_key, sink)`, `teleling_core_start_demo(data_dir, options,
sink)`, `CoreHandle::command(json) -> u64` (asynchron, genau ein Ereignis `result`), `query(json) -> String` (synchron,
nur aus dem Speicher, nie wartend), `shutdown() -> bool` (höchstens 2 s), `teleling_log_init`, `teleling_log_set_filter`.

`result`: `{"ev":"result","id","cmd","ok":true,"data":{}}` oder `{"ok":false,"error":"code: Text"}`.

## Bezeichner
- `thread`: Chat-ID von TDLib als dezimale Zeichenkette (`"-1001234"`). Eigener Chat: `kind:"self"`.
- `user`: Nutzer-ID als Zeichenkette. `author`: Nutzer-ID oder, wenn ein Chat/Kanal sendet, `"chat:<thread>"`.
- `message id`: ganze Zahl (unter 2^53), nur zusammen mit `thread` eindeutig. Sortiert wird nach `id`, nicht nach Zeit.
  Eine gesendete Nachricht bekommt nach dem Versand eine neue ID (`message_id_changed`).
- Zeiten: ms seit Epoche. Dateien: absolute Pfade. Textpositionen: UTF-16-Einheiten (wie Qt und TDLib).

## Befehle
| cmd | Felder | Wirkung |
|---|---|---|
| `auth_start` | | bricht aus jedem Schritt ab und führt zurück zu `phone`; Schritte als Ereignis `auth` |
| `auth_phone` | `phone` | |
| `auth_qr` | | Anmeldung per QR-Code (`auth` mit `step:"qr"`, `url`, wird erneuert) |
| `auth_code` | `code` | auch für den E-Mail-Code |
| `auth_email` | `email` | wenn Telegram eine Login-E-Mail verlangt |
| `auth_resend` | | Code über den nächsten Weg |
| `auth_password` | `password` | Passwort der Zwei-Faktor-Anmeldung |
| `auth_register` | `first_name`, `last_name` | Nummer noch ohne Konto |
| `logout` | | abmelden, lokale Daten löschen |
| `message_properties` | `thread`, `id` | `data {can_edit, can_delete_me, can_delete_all, can_forward, can_reply, can_save, reactions:[emoji]}`; beim Öffnen des Nachrichtenmenüs |
| `thread_join` | `thread` | Kanal/Gruppe beitreten |
| `thread_mark_unread` | `thread`, `marked` | |
| `block` | `user`, `blocked` | |
| `poll_vote` | `thread`, `id`, `options` `[index]` | `[]` zieht die Stimme zurück |
| `link_resolve` | `url` (t.me, tg://) | `data {type, thread, id, title, member_count, url}`; `type` `thread` (öffnen, `id` 0 = ganzer Chat), `join` (nachfragen, dann `link_join` bzw. `thread_join`), `unsupported` (im Browser öffnen) |
| `link_join` | `url` | Einladung annehmen; `data {thread}`; nie ohne Zustimmung des Nutzers |
| `profile_set` | `first_name`, `last_name`, `bio`, `avatar` | fehlt = unverändert, `avatar:""` entfernt das Bild |
| `demo` | `action` `incoming {thread, text, from}`, `typing {thread, started}`, `read {thread}`, `react {thread, id, emoji}`, `edit`/`delete {thread, id, text}`, `drop_connection`, `session_ended` | nur Demo |
| `connect` / `disconnect` | `mode` `persistent`/`drain` | Netz an/aus, siehe Verbindung |
| `keepalive` | `ping` (Vorgabe true), `timeout_ms` (Vorgabe 5000) | true: Anfrage zum Server und zurück, alles davor Eingegangene verarbeitet; false: nur Ausstehendes fertig machen (unter 2 s); `rtt_ms`; Fehler `not_connected`, `timeout` |
| `network` | `metered`, `type` `none`/`wifi`/`mobile`/`roaming`/`other`, `auto_download_max_bytes` (0 = nie), `reconnect` (bool) | Laufzeitzustand, von der Plattform beim Start und bei Änderung. Neu aufgebaut wird die Verbindung nur bei geändertem `type` oder `reconnect:true` (Routenwechsel). `metered`: nur Sprachnachrichten automatisch |
| `app_active` | `active` | Oberfläche sichtbar (steuert den Online-Status) |
| `threads_load` | `archived`, `limit` | weitere Chats laden; `data {end}` |
| `thread_open` / `thread_close` | `thread` | Chat sichtbar / nicht mehr; Spiegel der Nachrichten darf danach geleert werden |
| `history_load` | `thread`, `before_id` (0 = neueste), `limit`, `until_id` (optional) | lädt ältere in den Spiegel (höchstens 100), wiederholt intern, bis mindestens eine neue da ist oder `end:true`; keine `message_new`; `data {count, end}`. Mit `until_id` bis einschließlich dieser Nachricht (höchstens 2000), sonst Fehler `too_far`. Geht auch ohne `thread_open` |
| `send` | `thread`, `body`, `styles`, `mentions`, `reply_to` (id), `attachments` `[{path, voice_note, as_file, duration_ms}]`, `silent` | `message_new` (`pending`), dann `message_id_changed`; `data {ids}`. Mehrere Bilder/Videos werden Alben zu höchstens 10, `body` steht am ersten Teil |
| `resend` | `thread`, `id` | fehlgeschlagene erneut |
| `edit` | `thread`, `id`, `body`, `styles`, `mentions` | |
| `delete` | `thread`, `ids`, `scope` `me`/`everyone` | |
| `forward` | `thread`, `ids`, `to` | |
| `react` | `thread`, `id`, `emoji`, `remove` | |
| `mark_read` | `thread`, `up_to_id` | |
| `typing` | `thread`, `started` | alle 5 s wiederholen, solange getippt wird |
| `set_draft` | `thread`, `text` | |
| `thread_mute` | `thread`, `until` (0 aus, -1 immer) | |
| `thread_archive`, `thread_pin` | `thread`, `archived` / `pinned` | |
| `thread_delete` | `thread`, `scope` | Verlauf löschen bzw. Gruppe/Kanal verlassen |
| `download` | `thread`, `id`, `index`, `thumbnail` (bool) | Datei laden; Fortschritt über `message_updated` |
| `download_cancel` | `thread`, `id`, `index` | |
| `content_open` | `thread`, `id` | Sprach-/Videonachricht abgespielt, Inhalt angesehen |
| `search` | `text`, `thread` (optional), `limit`, `from` (optional) | Server und lokal; `data {messages, threads, next}` (`next` leer = Ende, sonst als `from` weiterblättern) |
| `contact_lookup` | `phone` oder `username` | `data {user, thread, name}` |
| `chat_with` | `user` | `data {thread}` |
| `group_load` | `thread`, `offset` | Info und je 200 Mitglieder; `data {count, end}`, dann `group_updated` |
| `user_load` | `user` | volle Angaben zur Person, dann `user_updated` |

## Ereignisse
| ev | Felder |
|---|---|
| `account_state` | `state` `starting`/`unregistered`/`registering`/`registered`/`logging_out`, `user`, `number`, `reason` `logout`/`session_ended` (nur bei `unregistered`) |
| `auth` | `step` `phone`/`qr`/`code`/`email`/`email_code`/`password`/`register`/`ready`/`unsupported`; je Schritt `url`, `code_type` (`app`/`sms`/`call`/`flash_call`/`missed_call`/`fragment`/`word`/`phrase`/`other`), `code_length`, `resend_in`, `next_type` (leer = kein `auth_resend`), `phone`, `hint`, `has_recovery`, `terms`, `reason` (`premium_required`) |
| `connection` | `state` `offline`/`connecting`/`draining`/`online` |
| `queue_empty` | |
| `thread_updated` | `thread` (Objekt) |
| `thread_removed` | `thread` |
| `message_new`, `message_updated` | `message` |
| `message_id_changed` | `thread`, `old_id`, `message` |
| `message_removed` | `thread`, `ids` |
| `history_reset` | `thread`: Spiegel hatte eine Lücke und wurde geleert, `messages` neu abfragen |
| `typing` | `thread`, `author`, `started`, `kind` (`typing`/`voice`/`video`/`photo`/`file`/`sticker`); das Ende kommt immer |
| `unread_total` | `count` (ohne stumme) |
| `contacts_changed`, `profile_updated {profile}`, `group_updated {thread}` (Thread-ID) | |
| `user_updated` | `user` (Objekt); bei Name, Bild, Benutzername, Sperre |
| `notify` | `thread`, `message_id`, `title`, `body`, `kind`, `author`, `sender_name`, `avatar` |
| `notify_clear` | `thread` |
| `error` | `scope`, `message` |

## Abfragen
`account`, `auth` (letztes `auth`-Ereignis oder null), `user {user}` (jede bekannte Person), `threads {archived}`, `thread {thread}`, `messages {thread, before_id, limit}` (nur Spiegel: der lückenlose
Abschnitt ab der neuesten Nachricht, älteste zuerst; leer oder kurz heißt: `history_load`), `message {thread, id}`, `unread_total`, `contacts {filter}`, `profile`, `group {thread}`, `paths`, `storage`.

## Objekte
```json
thread = {"id":"…","kind":"contact|group|channel|bot|self","user":"","joined":true,"can_save":true,"title":"","avatar":"","last_ts":0,"last_id":0,"last_snippet":"",
  "last_author":"","last_author_user":"","last_kind":"","last_status":"","last_outgoing":false,"order":"…","pinned":false,"unread":0,"unread_mentions":0,"marked_unread":false,
  "last_read_inbox_id":0,"last_read_outbox_id":0,"muted_until":0,"archived":false,"draft":"","typing":[],"blocked":false,
  "member_count":0,"can_send":true,"username":"","verified":false,"scam":false,"forum":false,
  "listed":true,"can_react":true,"unread_reactions":0,"online":false,"last_seen":0,"last_seen_kind":"|recently|week|month"}
message = {"id":0,"thread":"","author":"","author_name":"","outgoing":false,"ts":0,"status":"pending|sent|read|failed|''",
  "kind":"text|system|sticker|poll|location|contact|unsupported","body":"","styles":[{"start":0,"length":0,"style":"bold|italic|strikethrough|monospace|spoiler|underline|quote|link|mention","url":""}],
  "mentions":[{"start":0,"length":0,"user":""}],"edited":false,"reply_to":{"id":0,"thread":"","author":"","author_name":"","kind":"","body":""},
  "forwarded_from":"","album":"","reactions":[{"emoji":"","custom":"","count":0,"mine":false,"authors":[]}],"views":0,
  "attachments":[{"index":0,"voice_note":false,"kind":"image|video|animation|audio|voice|file|sticker","name":"","mime":"","size":0,"width":0,"height":0,
     "duration_ms":0,"file":"","thumb":"","state":"remote|loading|ready|uploading|failed","progress":0,
     "preview":"data:…","emoji":"","round":false,"title":"","performer":"","waveform":[],"spoiler":false}],
  "can_save":true,
  "signature":"","via_bot":"","error":"","mentions_me":false,"unopened":false,"self_destruct":null,"link_preview":null,"location":null,"contact":null,
  "poll":{"question":"","multiple":false,"quiz":false,"anonymous":true,"ended":false,"voters":0,"options":[{"text":"","votes":0,"percent":0,"mine":false,"voters":[]}]}}
contact = {"user":"","name":"","number":"","username":"","avatar":"","blocked":false,"is_contact":true,"bot":false,
  "bio":"","online":false,"last_seen":0,"last_seen_kind":"","verified":false,"common_groups":0}
profile = {"user":"","first_name":"","last_name":"","username":"","number":"","bio":"","avatar":""}
group = {"thread":"","title":"","description":"","avatar":"","kind":"","username":"","invite_link":"","member_count":0,
  "members":[{"user":"","name":"","avatar":"","role":"owner|admin|member|restricted","online":false,"tag":""}],"can_get_members":true,
  "my_role":"","members_complete":false}
storage = {"db_bytes":0,"files_bytes":0}
paths = {"data":"","files":"","outbox":""}
self_destruct = {"once":false,"seconds":0}
link_preview = {"url":"","site":"","title":"","description":"","thumb":""}
location = {"lat":0,"lon":0,"title":"","address":"","live":false}
message.contact = {"name":"","number":"","user":""}
```
- `last_kind`, `reply_to.kind`, `notify.kind`: `text|image|video|animation|voice|audio|file|sticker|poll|album|location|contact|system|unsupported`
  (bei Anhang dessen Art). `last_snippet`/`notify.body`: Text, Bildunterschrift, Dateiname (Datei/Musik ohne Text), Emoji (Sticker), Frage
  (Umfrage), Code (`system`); darf leer sein.
- `order`: auf 20 Stellen aufgefüllte Zeichenkette, als Text vergleichbar (absteigend, bei Gleichstand `id`), angeheftete liegen darin
  schon oben. `listed:false`: steht in keiner Liste, nicht in der Chatliste zeigen.
- `threads` ohne `archived` liefert alle geladenen. Rufnummern immer E.164 mit `+`.
- Eigene Emojis in `reactions`: `emoji` leer, `custom` gesetzt. Animierte Sticker haben ein Standbild in `thumb`.
- Sprachaufnahmen und eingefügte Bilder legt die Oberfläche unter `paths.outbox` ab.
- Fehlende Felder heißen Vorgabe (leer/0/false), unbekannte Werte duldet die Oberfläche.
- `poll` ist `null`, wenn die Nachricht keine Umfrage ist. `group` ist vor `group_load` `null`.
- Erwähnungen: der Text steht im `body`. `mentions` nur mit Nutzer-ID, `@name` als Stil `mention`.
- `message_new` nur für neue und eigene ausstehende Nachrichten, nie beim Nachladen.

`kind:"system"`: `body` ist `code` oder `code:argument`, die Oberfläche übersetzt: `group_created`, `channel_created`, `group_title:<Name>`,
`group_avatar`, `group_avatar_removed`, `member_added:<Namen>`, `member_joined`, `member_removed:<Name>`, `member_left`, `message_pinned`,
`auto_delete:<s>`, `contact_joined`, `video_chat_started`, `video_chat_ended:<s>`, `call_incoming:<s>`, `call_outgoing:<s>`, `call_missed`,
`call_declined`, `call_unanswered`, `screenshot`, `expired:<image|video|voice>`, `custom:<Text>`, sonst `service`. Bei `kind:"unsupported"` steht im `body` die Art (`story`, `game`, `invoice`, `gift`, `checklist`, `paid_media`, `other`).

## Fehlercodes
`invalid_phone`, `phone_banned`, `wrong_code`, `code_expired`, `wrong_password`, `invalid_email`, `rate_limited:<s>`, `offline`, `not_found`,
`forbidden`, `too_long`, `not_registered`, `not_supported`, `not_connected`, `too_far`, `timeout`, `core_stopped`, `unknown_command`,
`invalid_command`, sonst `telegram:<code> <TEXT>`. Start: `no_api_credentials`, `tdlib_missing` (beide nie mit "neu beginnen"), `wrong_key`,
`db_corrupt`, `storage_full`, `io`, `core_running`.

## Große Datenmengen
Ein Telefonbuch mit mehreren Tausend Einträgen ist der Normalfall; bei Telegram selbst sind es meist deutlich weniger Personen.
- Das Telefonbuch bleibt auf dem Gerät: Es wird nie als Ganzes zu Telegram hochgeladen. Eine Nummer fragt der Kern nur ab, wenn der
  Nutzer den Eintrag antippt (`contact_lookup`).
- `contacts_changed` kommt beim Laden höchstens einmal, danach gesammelt; `thread_updated` je Chat nur mit dem letzten Stand.
- Abfrage `contacts {filter, offset, limit}` liefert seitenweise, nach Namen sortiert; ohne `limit` alle.
- Profilbilder lädt der Kern nur auf Anforderung (`avatar_load {ids: [user oder "chat:<thread>"]}`, für sichtbare Zeilen) und für Chats der
  geladenen Liste, nie für alle Kontakte. Ist das Bild da, kommt `user_updated` bzw. `thread_updated`.

## Start, Verbindung
- Schlüssel: 64 Hexziffern. TDLib-Datenbank `<data_dir>/tdlib/`, Dateien `<data_dir>/files/`. `teleling_core_start` kehrt zurück, wenn die
  Datenbank offen ist, sonst Startfehler. Das Log von TDLib ist aus.
- Vor dem ersten `connect` ist das Netz aus; ohne Konto schaltet es der Kern für die Anmeldung selbst ein (`connect`: `not_registered`).
- `connect`: `connecting`, dann `online` (bzw. `draining`), dann genau ein `queue_empty`. `drain` trennt danach selbst (offene Sendungen
  höchstens 20 s). `disconnect`: offene Sendungen höchstens 2 s, dann genau ein `offline`, auch wenn schon getrennt.
- Reißt die Verbindung ab, verbindet TDLib selbst neu: `connecting`, `online`, `queue_empty`. `offline` kommt nur nach `disconnect`/`drain`.
- `app_active` und `network` sendet nur die Plattform, `thread_open`/`thread_close`/`threads_load` nur die Oberfläche.

## Demo
Startoptionen `state`, `link_delay_ms` (Vorgabe 8000), `delay_ms` (Vorgabe 300), `simulate`. `people` und `chats` (Zahl): erzeugt
zusätzlich so viele Kontakte bzw. Chats, für Messungen mit großen Konten. Senden mit Text `fehler` schlägt fehl. Anmeldung: Code `12345`, falsch `00000`; Nummer endet auf 2: Passwort `demo`, auf 3:
Neuregistrierung, auf 4: E-Mail, auf 9: `invalid_phone`; `auth_qr` meldet nach `link_delay_ms` `ready`. Chats: Mia, Wandergruppe (über 120 Nachrichten, 30 im
Spiegel), Familie, Lena, Robert (letzte `failed`), Archivchat, Kanal "Tuxling Neuigkeiten" (`can_send:false`), Kanal mit
`can_save:false`, Bot, eigener Chat, ein angehefteter, eine ungelesene Erwähnung, genug Chats für `threads_load`.
