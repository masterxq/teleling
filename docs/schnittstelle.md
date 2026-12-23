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
| `link_resolve` | `url` (t.me, tg://) | `data {thread, id}` (`id` 0 = ganzer Chat); Fehler `not_supported`: im Browser öffnen |
| `profile_set` | `first_name`, `last_name`, `bio`, `avatar` | fehlt = unverändert, `avatar:""` entfernt das Bild |
| `demo` | `action` `incoming`/`typing`/`session_ended`, `thread`, `text` | nur Demo |
| `connect` / `disconnect` | `mode` `persistent`/`drain` | Netz an/aus; `connection`, `queue_empty` |
| `keepalive` | `timeout_ms` | Netz geprüft und Eingegangenes verarbeitet; `rtt_ms` |
| `network` | `metered`, `type`, `auto_download_max_bytes` (0 = nie) | Laufzeitzustand; bei `metered` lädt der Kern nur Sprachnachrichten automatisch |
| `app_active` | `active` | Oberfläche sichtbar (steuert den Online-Status) |
| `threads_load` | `archived`, `limit` | weitere Chats laden; `data {end}` |
| `thread_open` / `thread_close` | `thread` | Chat sichtbar / nicht mehr; Spiegel der Nachrichten darf danach geleert werden |
| `history_load` | `thread`, `before_id` (0 = neueste), `limit` | lädt ältere in den Spiegel (höchstens 100), wiederholt intern, bis mindestens eine neue da ist oder `end:true`; erzeugt keine `message_new`; `data {count, end}` |
| `send` | `thread`, `body`, `styles`, `mentions`, `reply_to` (id), `attachments` `[{path, voice_note, as_file, duration_ms}]` | `message_new` (`pending`), dann `message_id_changed` |
| `resend` | `thread`, `id` | fehlgeschlagene erneut |
| `edit` | `thread`, `id`, `body`, `styles`, `mentions` | |
| `delete` | `thread`, `ids`, `scope` `me`/`everyone` | |
| `forward` | `thread`, `ids`, `to` | |
| `react` | `thread`, `id`, `emoji`, `remove` | |
| `mark_read` | `thread`, `up_to_id` | |
| `typing` | `thread`, `started` | |
| `set_draft` | `thread`, `text` | |
| `thread_mute` | `thread`, `until` (0 aus, -1 immer) | |
| `thread_archive`, `thread_pin` | `thread`, `archived` / `pinned` | |
| `thread_delete` | `thread`, `scope` | Verlauf löschen bzw. Gruppe/Kanal verlassen |
| `download` | `thread`, `id`, `index` | Datei laden; Fortschritt über `message_updated` |
| `search` | `text`, `thread` (optional), `limit` | Server und lokal; `data {messages, threads}` |
| `contact_lookup` | `phone` oder `username` | `data {user, thread, name}` |
| `chat_with` | `user` | `data {thread}` |
| `group_load` | `thread` | lädt Mitglieder/Info für Abfrage `group` |

## Ereignisse
| ev | Felder |
|---|---|
| `account_state` | `state` `unregistered`/`registering`/`registered`, `user`, `number`, `reason` `logout`/`session_ended` (nur bei `unregistered`) |
| `auth` | `step` `phone`/`qr`/`code`/`email`/`email_code`/`password`/`register`/`ready`/`unsupported`; je Schritt `url`, `code_type` (`app`/`sms`/`call`/`flash_call`/`missed_call`/`fragment`/`email`/`other`), `code_length`, `resend_in`, `next_type`, `phone`, `hint`, `terms`, `reason` |
| `connection` | `state` `offline`/`connecting`/`draining`/`online`, `error` |
| `queue_empty` | |
| `thread_updated` | `thread` (Objekt) |
| `thread_removed` | `thread` |
| `message_new`, `message_updated` | `message` |
| `message_id_changed` | `thread`, `old_id`, `message` |
| `message_removed` | `thread`, `ids` |
| `typing` | `thread`, `author`, `started` |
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
  "member_count":0,"can_send":true,"username":"","verified":false,"forum":false,"online":false,"last_seen":0}
message = {"id":0,"thread":"","author":"","author_name":"","outgoing":false,"ts":0,"status":"pending|sent|read|failed|''",
  "kind":"text|system|sticker|poll|unsupported","body":"","styles":[{"start":0,"length":0,"style":"bold|italic|strikethrough|monospace|spoiler|underline|quote|link|mention","url":""}],
  "mentions":[{"start":0,"length":0,"user":""}],"edited":false,"reply_to":{"id":0,"thread":"","author":"","author_name":"","kind":"","body":""},
  "forwarded_from":"","album":"","reactions":[{"emoji":"","count":0,"mine":false,"authors":[]}],"views":0,
  "attachments":[{"index":0,"voice_note":false,"kind":"image|video|animation|audio|voice|file|sticker","name":"","mime":"","size":0,"width":0,"height":0,
     "duration_ms":0,"file":"","thumb":"","state":"remote|loading|ready|uploading|failed","progress":0}],
  "can_save":true,
  "poll":{"question":"","multiple":false,"quiz":false,"anonymous":true,"ended":false,"voters":0,"options":[{"text":"","votes":0,"mine":false,"voters":[]}]}}
contact = {"user":"","name":"","number":"","username":"","avatar":"","blocked":false,"is_contact":true,"bot":false,
  "bio":"","online":false,"last_seen":0}
profile = {"user":"","first_name":"","last_name":"","username":"","number":"","bio":"","avatar":""}
group = {"thread":"","title":"","description":"","avatar":"","kind":"","member_count":0,"members":[{"user":"","name":"","role":"owner|admin|member"}],
  "my_role":"","members_complete":false}
storage = {"db_bytes":0,"files_bytes":0}
```
- `last_kind` und `reply_to.kind`: `text|photo|video|animation|voice|audio|file|sticker|poll|album|system|unsupported`; `last_snippet` ist
  Text, Bildunterschrift oder Frage, bei `system` der Code.
- `order`: Dezimalzahl als Zeichenkette, angeheftete liegen darin schon oben; `"0"` = nicht in der Liste.
- `poll` ist `null`, wenn die Nachricht keine Umfrage ist. `group` ist vor `group_load` `null`.
- Erwähnungen: der Text steht im `body`. `mentions` nur mit Nutzer-ID, `@name` als Stil `mention`.
- `message_new` nur für neue und eigene ausstehende Nachrichten, nie beim Nachladen.

`kind:"system"`: `body` ist `code` oder `code:argument`, die Oberfläche übersetzt: `group_created`, `channel_created`, `group_title:<Name>`,
`group_avatar`, `group_avatar_removed`, `member_added:<Namen>`, `member_joined`, `member_removed:<Name>`, `member_left`, `message_pinned`,
`auto_delete:<s>`, `contact_joined`, `video_chat_started`, `video_chat_ended:<s>`, `call_incoming:<s>`, `call_outgoing:<s>`, `call_missed`,
`call_declined`, `call_unanswered`, sonst `service`. Bei `kind:"unsupported"` steht im `body` die Art (`location`, `contact`, `story` ...).

## Fehlercodes
`invalid_phone`, `phone_banned`, `wrong_code`, `code_expired`, `wrong_password`, `invalid_email`, `rate_limited:<s>`, `offline`, `not_found`,
`forbidden`, `too_long`, `not_registered`, `not_supported`, `timeout`, `core_stopped`, `unknown_command`. Start: `no_api_key`, `wrong_key`,
`db_corrupt`, `storage_full`, `io`, `core_running`.

## Demo
Startoptionen `state`, `link_delay_ms`, `simulate`. Anmeldung: Code `12345`, falsch `00000`; Nummer endet auf 2: Passwort `demo`, auf 3:
Neuregistrierung, auf 4: E-Mail; `auth_qr` meldet nach `link_delay_ms` `ready`. Chats: Mia, Wandergruppe (über 120 Nachrichten, 30 im
Spiegel), Familie, Lena, Robert (letzte `failed`), Archivchat, Kanal "Tuxling Neuigkeiten" (`can_send:false`), Kanal mit
`can_save:false`, Bot, eigener Chat, ein angehefteter, eine ungelesene Erwähnung, genug Chats für `threads_load`.
