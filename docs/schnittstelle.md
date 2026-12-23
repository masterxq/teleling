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
| `auth_start` | | (erneut) mit der Anmeldung beginnen; Schritte als Ereignis `auth` |
| `auth_phone` | `phone` | |
| `auth_qr` | | Anmeldung per QR-Code (`auth` mit `step:"qr"`, `url`, wird erneuert) |
| `auth_code` | `code` | auch für den E-Mail-Code |
| `auth_email` | `email` | wenn Telegram eine Login-E-Mail verlangt |
| `auth_resend` | | Code über den nächsten Weg |
| `auth_password` | `password` | Passwort der Zwei-Faktor-Anmeldung |
| `auth_register` | `first_name`, `last_name` | Nummer noch ohne Konto |
| `logout` | | abmelden, lokale Daten löschen |
| `connect` / `disconnect` | `mode` `persistent`/`drain` | Netz an/aus; `connection`, `queue_empty` |
| `keepalive` | `timeout_ms` | Netz geprüft und Eingegangenes verarbeitet; `rtt_ms` |
| `network` | `metered`, `type` | |
| `app_active` | `active` | Oberfläche sichtbar (steuert den Online-Status) |
| `threads_load` | `archived`, `limit` | weitere Chats laden; `data {end}` |
| `thread_open` / `thread_close` | `thread` | Chat sichtbar / nicht mehr; Spiegel der Nachrichten darf danach geleert werden |
| `history_load` | `thread`, `before_id` (0 = neueste), `limit` | lädt ältere in den Spiegel; `data {count, end}` |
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
| `account_state` | `state` `unregistered`/`registering`/`registered`, `user`, `number` |
| `auth` | `step` `phone`/`qr`/`code`/`email`/`email_code`/`password`/`register`/`ready`; `url`, `code_type`, `code_length`, `resend_in`, `hint` je Schritt |
| `connection` | `state` `offline`/`connecting`/`draining`/`online`, `error` |
| `queue_empty` | |
| `thread_updated` | `thread` (Objekt) |
| `thread_removed` | `thread` |
| `message_new`, `message_updated` | `message` |
| `message_id_changed` | `thread`, `old_id`, `message` |
| `message_removed` | `thread`, `ids` |
| `typing` | `thread`, `author`, `started` |
| `unread_total` | `count` (ohne stumme) |
| `contacts_changed`, `profile_updated`, `group_updated` | wie bei Sigmo |
| `notify` | `thread`, `message_id`, `title`, `body`, `kind`, `author`, `sender_name`, `avatar` |
| `notify_clear` | `thread` |
| `error` | `scope`, `message` |

## Abfragen
`account`, `threads {archived}`, `thread {thread}`, `messages {thread, before_id, limit}` (nur Spiegel, älteste zuerst; leer oder
kurz heißt: `history_load`), `message {thread, id}`, `unread_total`, `contacts {filter}`, `profile`, `group {thread}`, `paths`, `storage`.

## Objekte
```json
thread = {"id":"…","kind":"contact|group|channel|bot|self","title":"","avatar":"","last_ts":0,"last_id":0,"last_snippet":"",
  "last_author":"","last_author_user":"","last_kind":"","last_status":"","last_outgoing":false,"order":"…","pinned":false,"unread":0,"unread_mentions":0,"marked_unread":false,
  "last_read_inbox_id":0,"last_read_outbox_id":0,"muted_until":0,"archived":false,"draft":"","typing":[],"blocked":false,
  "member_count":0,"can_send":true,"username":"","verified":false,"forum":false,"online":false,"last_seen":0}
message = {"id":0,"thread":"","author":"","author_name":"","outgoing":false,"ts":0,"status":"pending|sent|read|failed|''",
  "kind":"text|system|sticker|poll|call|unsupported","body":"","styles":[{"start":0,"length":0,"style":"bold|italic|strike|mono|spoiler|underline|quote|link","url":""}],
  "mentions":[{"start":0,"length":0,"user":""}],"edited":false,"reply_to":{"id":0,"thread":"","author":"","author_name":"","body":""},
  "forwarded_from":"","album":"","reactions":[{"emoji":"","count":0,"mine":false,"authors":[]}],"views":0,
  "attachments":[{"kind":"image|video|animation|audio|voice|file|sticker","name":"","mime":"","size":0,"width":0,"height":0,
     "duration_ms":0,"file":"","thumbnail":"","state":"remote|loading|done|uploading|failed","progress":0}],
  "can_edit":false,"can_delete_all":false,"can_save":true,"poll":null}
contact = {"user":"","name":"","number":"","username":"","avatar":"","blocked":false,"is_contact":true,"bot":false}
```
`kind:"system"`: `body` ist `code` oder `code:argument`, die Oberfläche übersetzt.
