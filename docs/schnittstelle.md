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
| `auth_register` | `first_name`, `last_name`, `silent` | Nummer noch ohne Konto; `silent`: Kontakte erfahren nichts davon |
| `auth_recover` | | nur bei `has_recovery`: Code an die E-Mail, dann erneut `auth` `password` mit `recovery_sent:true` |
| `auth_recover_code` | `code`, `new`, `hint` | setzt ein neues Passwort (`""` = keins) und meldet an |
| `auth_email_reset` | | kein Zugriff auf die Login-E-Mail; nur wenn `email_reset` gesetzt ist |
| `auth_delete_account` | | nur im Schritt `password`: Konto löschen und neu beginnen, letzter Ausweg; die Oberfläche fragt doppelt nach |
| `logout` | | abmelden, lokale Daten löschen |
| `message_properties` | `thread`, `id` | `data {can_edit, can_delete_me, can_delete_all, can_forward, can_reply, can_save, can_stop_poll, can_reschedule, reactions:[emoji]}`; beim Öffnen des Nachrichtenmenüs |
| `thread_join` | `thread` | Kanal/Gruppe beitreten |
| `thread_mark_unread` | `thread`, `marked` | |
| `block` | `user` oder `thread`, `blocked` | `thread` für Kanäle und Gruppen (aus `blocked_load`); der Chat einer Person meint die Person |
| `poll_vote` | `thread`, `id`, `options` `[index]` | `[]` zieht die Stimme zurück |
| `link_resolve` | `url` (t.me, tg://) | `data {type, thread, id, title, member_count, url}`; `type` `thread` (öffnen, `id` 0 = ganzer Chat), `join` (nachfragen, dann `link_join` bzw. `thread_join`), `login` (Anmeldelink: nur ein Hinweis, siehe Eigenes Konto), `sticker_set` (`sticker_set_load` mit `name` = `title`), `unsupported` (im Browser öffnen) |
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
| `send` | `thread`, `body`, `styles`, `mentions`, `reply_to` (id), `attachments` `[{path, voice_note, as_file, duration_ms, thumb}]` oder genau eins aus `sticker`, `gif`, `location`, `poll`; `silent`, `send_at` / `when_online` | `message_new` (`pending`), dann `message_id_changed`; `data {ids}`. Mehrere Bilder/Videos werden Alben zu höchstens 10, `body` steht am ersten Teil. `as_file`: Name und Inhalt unverändert als Datei, auch als Album; `thumb` (optional): Bilddatei als Vorschau für Videos, für Bilder macht der Kern sie selbst. Siehe Senden, Geplantes |
| `resend` | `thread`, `id` | fehlgeschlagene erneut |
| `edit` | `thread`, `id`, `body`, `styles`, `mentions` | |
| `delete` | `thread`, `ids`, `scope` `me`/`everyone` | |
| `forward` | `thread`, `ids`, `to`, `silent`, `send_at` / `when_online` | |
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

### Senden, Geplantes
| cmd | Felder | Wirkung |
|---|---|---|
| `scheduled_load` | `thread` | `data {messages:[message]}`, die nächste zuerst; danach gelten `message`, `download`, `edit`, `delete`, `message_properties` auch für sie |
| `scheduled_send` | `thread`, `ids` | jetzt senden |
| `scheduled_move` | `thread`, `id`, `send_at` / `when_online` | anderer Zeitpunkt; bei Alben für alle Teile; die Nachricht kann dabei eine neue ID bekommen |
| `poll_stop` | `thread`, `id` | eigene Umfrage beenden |

- `send_at`: ms seit Epoche, höchstens `limits.schedule_days` voraus, sonst `too_far`; weniger als 10 s voraus wird sofort gesendet. `when_online`: sobald die Person online
  ist, nur bei `thread.can.when_online`.
- Geplante Nachrichten stehen nie in `messages`, Vorschau, Ungelesen oder `notify`; statt `message_*` kommt `scheduled_changed`, auch nach `send` (`ids` sind dann vorläufig): neu laden. `status` ist `pending`, `failed` oder `scheduled`. `delete` mit
  `scope` `me` genügt. Zur Sendezeit verschwindet die geplante, die gesendete kommt als `message_new` mit neuer ID.
- `sticker {file_id, emoji, width, height}`, `gif {file_id, width, height, duration_ms}` (mit `body` als Unterschrift): aus der Sammlung oder aus `attachments`.
- `location {lat, lon, accuracy}`: Genauigkeit in Metern, 0 = unbekannt.
- `poll {question, options:[Text], anonymous, multiple, quiz, correct:[index], explanation}`: Vorgabe `anonymous:true`; `quiz` braucht `correct`. In Kanälen nur anonym.
- Was der Chat nicht erlaubt (`thread.can`), endet mit `forbidden`.

### Sticker und GIFs
| cmd | Felder | Wirkung |
|---|---|---|
| `sticker_sets_load` | `offset`, `limit` | installierte Sets; `data {sets:[sticker_set], total}` |
| `sticker_sets_search` | `text` | öffentliche Sets; `data {sets}` |
| `sticker_set_load` | `set` (id) oder `name`, `offset`, `limit` | `data {set, stickers:[sticker], total}` |
| `sticker_set_install` | `set`, `installed` | hinzufügen/entfernen |
| `stickers_load` | `list` `recent`/`favorite`, `offset`, `limit` | `data {stickers, total}` |
| `stickers_search` | `text` (Emoji oder Wort), `thread` (optional), `online`, `offset`, `limit` | `online` false: eigene, true: öffentliche Sets; `data {stickers}`, leer = Ende |
| `sticker_favorite` | `file_id`, `favorite` | |
| `sticker_recent_remove` | `file_id` (fehlt = alle) | |
| `gifs_load` | `offset`, `limit` | gespeicherte GIFs; `data {gifs:[gif], total}` |
| `gif_save` | `file_id`, `saved` | |
| `files_load` | `files:[file_id oder thumb_id]` | lädt Dateien der Sammlung, je Datei ein `file_ready` |

- Je Antwort höchstens 100 Einträge, `files_load` höchstens 200 Dateien.
- Sticker in Nachrichten (alle Formate) laden im offenen Chat von selbst wie Bilder: bis `auto_download_max_bytes`, nicht bei `metered`; Vorschau zuerst.
- Nichts aus der Sammlung lädt von selbst: `files_load` für sichtbare Zellen, erst `thumb_id`, zum Abspielen `file_id`. `file`/`thumb` sind gesetzt, wenn die Datei
  schon da ist. `file_id` und `thumb_id` gelten nur bis zum Ende des Programms.
- `format`: `webp` (Bild), `tgs` (Lottie, gzip), `webm` (Video). Vorschaubilder sind meist Standbilder, siehe `thumb_format`.

### Eigenes Konto
Antworten kommen im `result`, der Kern spiegelt diese Einstellungen nicht: beim Öffnen der Seite neu laden. Ohne Verbindung `offline`.

| cmd | Felder | Wirkung |
|---|---|---|
| `sessions_load` | | `data {sessions:[session], ttl_days}`, die eigene zuerst |
| `session_end` | `id` | ein Gerät abmelden |
| `sessions_end_others` | | alle anderen abmelden |
| `session_confirm` | `id` | neue Anmeldung als eigene bestätigen |
| `sessions_ttl_set` | `days` | inaktive Geräte nach so vielen Tagen abmelden |
| `device_link` | `url` | weiteres Gerät koppeln, nur `tg://login?token=…`; `data {session}` |
| `password_load` | | `data {password}` |
| `password_set` | `old`, `new`, `hint`, `email` | `old` leer = bisher keins, `new:""` entfernt, `email` fehlt = unverändert; `data {password}` |
| `password_email_set` | `password`, `email` | Wiederherstellungs-E-Mail; `data {password}` |
| `password_email_code` | `code` | bestätigt sie; `data {password}` |
| `password_email_resend`, `password_email_cancel` | | `data {password}` |
| `password_recover` | | vergessen, schon angemeldet: Code an die E-Mail; `data {email, code_length}` |
| `password_recover_code` | `code`, `new`, `hint` | `new:""` entfernt; `data {password}` |
| `password_reset`, `password_reset_cancel` | | ohne E-Mail, mit Wartezeit; `password_reset`: `data {state, at}`, `state` `done`/`pending`/`declined` |
| `login_email_set`, `login_email_code`, `login_email_resend` | `email` / `code` / – | E-Mail für Anmeldecodes; `_set` und `_resend`: `data {email, code_length}` |
| `privacy_load` | | `data {rules:[privacy]}` |
| `privacy_set` | `key`, `value`, `allow`, `deny` | fehlen `allow`/`deny`, bleiben die Ausnahmen; `data {rule}` |
| `blocked_load` | `offset`, `limit` | `data {entries:[{user, thread, name, avatar}], total}` |
| `username_check` | `username` | `data {state}`: `free`/`taken`/`invalid`/`purchasable` |
| `username_set` | `username` | `""` entfernt; danach `profile_updated` |
| `phone_change` | `phone` | Code an die neue Nummer; `data {code}` |
| `phone_change_code` | `code` | danach `account_state` mit neuer `number` und `profile_updated` |
| `phone_change_resend` | | `data {code}` |
| `account_ttl_load`, `account_ttl_set` | – / `days` | Löschfrist bei Inaktivität; `data {days}` |
| `account_delete` | `password` | endgültig; danach `account_state` `unregistered`, `reason:"deleted"` |
| `terms_accept` | `id` | siehe Ereignis `terms` |

- `device_link` bekommt nur Links aus der Kamera in der App und nur nach Rückfrage: Wer einen Anmeldelink schickt, übernähme sonst das
  Konto. Ein `tg://login`-Link von außen (Klick, Link-Handler) geht nie an `device_link`; `link_resolve` meldet dafür `type:"login"`.
- Neues Passwort mit `email`: Es gilt erst, wenn `password_email_code` die Adresse bestätigt hat; bis dahin bleibt `set` unverändert und
  `email_pending` ist gesetzt.
- `sessions_ttl_set` 1 bis 366 Tage, `account_ttl_set` 30 bis 730, sonst `invalid_command`. Wer `terms` ablehnt, muss das Konto löschen.
- Passwörter, Codes und Anmeldelinks stehen nie im Log und nie in Fehlertexten.
- `auth_resend` und `phone_change_resend` gehen erst nach `resend_in` Sekunden und nur mit `next_type`.

## Ereignisse
| ev | Felder |
|---|---|
| `account_state` | `state` `starting`/`unregistered`/`registering`/`registered`/`logging_out`, `user`, `number`, `reason` `logout`/`session_ended`/`deleted` (nur bei `unregistered`) |
| `auth` | `step` `phone`/`qr`/`code`/`email`/`email_code`/`password`/`register`/`ready`/`unsupported`; je Schritt `url`, `code_type` (`app`/`sms`/`call`/`flash_call`/`missed_call`/`fragment`/`word`/`phrase`/`other`), `code_length`, `resend_in`, `next_type` (leer = kein `auth_resend`), `phone`, `hint`, `has_recovery`, `email` (Muster), `recovery_sent`, `email_reset` (leer/`available`/`pending`), `email_reset_in` (s), `terms`, `terms_styles`, `min_age`, `reason` (`premium_required`), `support_email` |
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
| `notify` | `thread`, `message_id`, `title`, `body`, `kind`, `author`, `sender_name`, `avatar`; ob der Absender lautlos gesendet hat, sagt TDLib nicht rechtzeitig, das Feld fehlt deshalb |
| `scheduled_changed` | `thread`: geplante Nachrichten neu laden |
| `stickers_changed` | `list` `installed`/`recent`/`favorite`/`gifs` |
| `file_ready` | `id`, `path`; leer = fehlgeschlagen |
| `session_unconfirmed` | `id`, `device`, `location`, `ts`, `count`: neue Anmeldung, "Warst du das?", dann `session_confirm` oder `session_end`; `count:0` = erledigt |
| `sessions_changed` | Geräteliste neu laden |
| `terms` | `id`, `body`, `styles`, `min_age`: geänderte Nutzungsbedingungen, dann `terms_accept` |
| `service_notice` | `body`, `styles`: Mitteilung von Telegram |
| `notify_clear` | `thread` |
| `error` | `scope`, `message` |

## Abfragen
`account`, `auth` (letztes `auth`-Ereignis oder null), `user {user}` (jede bekannte Person), `threads {archived}`, `thread {thread}`, `messages {thread, before_id, limit}` (nur Spiegel: der lückenlose
Abschnitt ab der neuesten Nachricht, älteste zuerst; leer oder kurz heißt: `history_load`), `message {thread, id}`, `unread_total`, `contacts {filter}`, `profile`, `group {thread}`, `limits`, `paths`, `storage`.

## Objekte
```json
thread = {"id":"…","kind":"contact|group|channel|bot|self","user":"","joined":true,"can_save":true,"title":"","avatar":"","last_ts":0,"last_id":0,"last_snippet":"",
  "last_author":"","last_author_user":"","last_kind":"","last_status":"","last_outgoing":false,"order":"…","pinned":false,"unread":0,"unread_mentions":0,"marked_unread":false,
  "last_read_inbox_id":0,"last_read_outbox_id":0,"muted_until":0,"archived":false,"draft":"","typing":[],"blocked":false,
  "member_count":0,"can_send":true,"username":"","verified":false,"scam":false,"forum":false,
  "listed":true,"can_react":true,"unread_reactions":0,"online":false,"last_seen":0,"last_seen_kind":"|recently|week|month",
  "scheduled":false,"can":{"text":true,"image":true,"video":true,"audio":true,"voice":true,"file":true,"sticker":true,"gif":true,"poll":true,"location":true,"when_online":false}}
message = {"id":0,"thread":"","author":"","author_name":"","outgoing":false,"ts":0,"status":"pending|sent|read|failed|scheduled|''",
  "kind":"text|system|sticker|poll|location|contact|unsupported","body":"","styles":[{"start":0,"length":0,"style":"bold|italic|strikethrough|monospace|spoiler|underline|quote|link|mention","url":""}],
  "mentions":[{"start":0,"length":0,"user":""}],"edited":false,"reply_to":{"id":0,"thread":"","author":"","author_name":"","kind":"","body":""},
  "forwarded_from":"","album":"","reactions":[{"emoji":"","custom":"","count":0,"mine":false,"authors":[]}],"views":0,
  "attachments":[{"index":0,"voice_note":false,"kind":"image|video|animation|audio|voice|file|sticker","name":"","mime":"","size":0,"width":0,"height":0,
     "duration_ms":0,"file":"","thumb":"","state":"remote|loading|ready|uploading|failed","progress":0,
     "preview":"data:…","emoji":"","round":false,"title":"","performer":"","waveform":[],"spoiler":false,
     "file_id":0,"format":"webp|tgs|webm","sticker_set":""}],
  "scheduled":null,
  "can_save":true,
  "signature":"","via_bot":"","error":"","mentions_me":false,"unopened":false,"self_destruct":null,"link_preview":null,"location":null,"contact":null,
  "poll":{"question":"","multiple":false,"quiz":false,"anonymous":true,"ended":false,"voters":0,"options":[{"text":"","votes":0,"percent":0,"mine":false,"voters":[]}],
    "correct":[],"explanation":""}}
contact = {"user":"","name":"","number":"","username":"","avatar":"","blocked":false,"is_contact":true,"bot":false,
  "bio":"","online":false,"last_seen":0,"last_seen_kind":"","verified":false,"common_groups":0}
profile = {"user":"","first_name":"","last_name":"","username":"","number":"","bio":"","avatar":""}
group = {"thread":"","title":"","description":"","avatar":"","kind":"","username":"","invite_link":"","member_count":0,
  "members":[{"user":"","name":"","avatar":"","role":"owner|admin|member|restricted","online":false,"tag":""}],"can_get_members":true,
  "my_role":"","members_complete":false}
storage = {"db_bytes":0,"files_bytes":0}
paths = {"data":"","files":"","outbox":""}
sticker = {"file_id":0,"thumb_id":0,"set":"","emoji":"","width":0,"height":0,"format":"webp|tgs|webm","file":"","thumb":"","thumb_format":""}
sticker_set = {"id":"","title":"","name":"","installed":false,"official":false,"count":0,"thumb_id":0,"thumb":"","thumb_format":"","covers":[sticker]}
gif = {"file_id":0,"thumb_id":0,"width":0,"height":0,"duration_ms":0,"mime":"","file":"","thumb":"","thumb_format":"","preview":"data:…"}
limits = {"message_length":4096,"caption_length":1024,"poll_question":255,"poll_option":100,"poll_options":12,"poll_explanation":200,"schedule_days":365}
session = {"id":"…","current":false,"unconfirmed":false,"password_pending":false,"app":"","app_version":"","official":false,"device":"",
  "platform":"","system":"","type":"phone|tablet|desktop|web|other","login_ts":0,"active_ts":0,"ip":"","location":""}
password = {"set":false,"hint":"","has_email":false,"email_pending":"","code_length":0,"login_email":"","reset_at":0}
privacy = {"key":"phone|phone_lookup|last_seen|avatar|bio|forwards|invites|calls","value":"all|contacts|nobody|custom",
  "allow":["user oder chat:<thread>"],"deny":[]}
code = {"phone":"","code_type":"","code_length":0,"resend_in":0,"next_type":"","hint":"","url":""}
self_destruct = {"once":false,"seconds":0}
link_preview = {"url":"","site":"","title":"","description":"","thumb":""}
location = {"lat":0,"lon":0,"accuracy":0,"title":"","address":"","live":false}
scheduled = {"ts":0,"when_online":false}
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
- `password.email_pending`: Muster der noch unbestätigten Adresse. `code`: Felder wie `auth` bei `step:"code"`.
- `privacy`: `phone_lookup` kennt nur `all` und `contacts`. `custom`: Regeln, die in kein Schema passen; sie bleiben, bis `value` gesetzt wird.
- `thread.can`: was der Nutzer hier senden darf; `can_send` heißt Text. `poll.correct` ist erst nach der eigenen Stimme bekannt.
- `message_new` nur für neue und eigene ausstehende Nachrichten, nie beim Nachladen.

`kind:"system"`: `body` ist `code` oder `code:argument`, die Oberfläche übersetzt: `group_created`, `channel_created`, `group_title:<Name>`,
`group_avatar`, `group_avatar_removed`, `member_added:<Namen>`, `member_joined`, `member_removed:<Name>`, `member_left`, `message_pinned`,
`auto_delete:<s>`, `contact_joined`, `video_chat_started`, `video_chat_ended:<s>`, `call_incoming:<s>`, `call_outgoing:<s>`, `call_missed`,
`call_declined`, `call_unanswered`, `screenshot`, `expired:<image|video|voice>`, `custom:<Text>`, sonst `service`. Bei `kind:"unsupported"` steht im `body` die Art (`story`, `game`, `invoice`, `gift`, `checklist`, `paid_media`, `other`).

## Fehlercodes
`invalid_phone`, `phone_banned`, `wrong_code`, `code_expired`, `wrong_password`, `invalid_email`, `rate_limited:<s>` (auch ohne Sekunden), `offline`, `not_found`,
`forbidden`, `too_long`, `not_registered`, `not_supported`, `not_connected`, `too_far`, `timeout`, `core_stopped`, `unknown_command`,
`invalid_command`, `invalid_name`, `invalid_username`, `username_taken`, `phone_occupied`, `invalid_link`, `link_expired`, `link_used`,
`password_required` (`account_delete`), `fresh_session` (dieses Gerät ist dafür zu neu angemeldet), sonst `telegram:<code> <TEXT>`. Start: `no_api_credentials`, `tdlib_missing` (beide nie mit "neu beginnen"), `wrong_key`,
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
zusätzlich so viele Kontakte bzw. Chats, für Messungen mit großen Konten. Senden mit Text `fehler` schlägt fehl. Anmeldung: Code `12345`, falsch `00000`; Nummer endet auf 2: Passwort `demo` mit E-Mail, auf 5: ohne, auf 3:
Neuregistrierung, auf 4: E-Mail, auf 7: Code nur in die Telegram-App (`next_type` leer, `auth_resend` schlägt fehl), auf 9: `invalid_phone`; `auth_qr` meldet nach `link_delay_ms` `ready`. Chats: Mia, Wandergruppe (über 120 Nachrichten, 30 im
Spiegel), Familie, Lena, Robert (letzte `failed`), Archivchat, Kanal "Tuxling Neuigkeiten" (`can_send:false`), Kanal mit
`can_save:false`, Bot, eigener Chat, ein angehefteter, eine ungelesene Erwähnung, genug Chats für `threads_load`.
Konto: Startoption `password` (bool) setzt das Passwort `demo` mit E-Mail. Codes überall `12345`. Kopplungslink `tg://login?token=demo`, abgelaufen
`tg://login?token=expired`. Benutzername `belegt` ist vergeben, eine neue Nummer mit Endziffer 8 belegt. Weitere `demo`-Aktionen: `new_session`, `terms`,
`service_notice`.
Sammlung: drei Sets (`webp`, `tgs`, `webm`), davon eins nur über `https://t.me/addstickers/tuxling_demo`, dazu Favoriten, zuletzt benutzte und GIFs.
Mia hat eine geplante Nachricht, "Nur Text" ist eine Gruppe ohne Medien. `demo`-Aktion `send_scheduled {thread}`: der Zeitpunkt der nächsten ist da.
