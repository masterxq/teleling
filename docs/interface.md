# Interface core <-> user interface

Bridge (cxx) as in Sigmo: `teleling_core_start(data_dir, db_key, sink)`, `teleling_core_start_demo(data_dir, options,
sink)`, `CoreHandle::command(json) -> u64` (asynchronous, exactly one event `result`), `query(json) -> String`
(synchronous, from memory only, never waits), `shutdown() -> bool` (2 s at most), `teleling_log_init`,
`teleling_log_set_filter`.

`result`: `{"ev":"result","id","cmd","ok":true,"data":{}}` or `{"ok":false,"error":"code: text"}`.

## Identifiers
- `thread`: chat ID of TDLib as a decimal string (`"-1001234"`). Own chat: `kind:"self"`.
- Topic of a forum: `"<chat>:<topic>"` (`"-1001234:17"`), used as `thread` like any other. Never read a `thread` as a number.
- `user`: user ID as a string. `author`: user ID or, when a chat/channel sends, `"chat:<thread>"`.
- `message id`: integer (below 2^53), unique only together with `thread`. Sorting is by `id`, not by time.
  A sent message gets a new ID once it has been sent (`message_id_changed`).
- Times: ms since the epoch. Files: absolute paths. Text positions: UTF-16 units (like Qt and TDLib).

## Commands
| cmd | Fields | Effect |
|---|---|---|
| `auth_start` | | cancels from any step and leads back to `phone`; steps come as event `auth` |
| `auth_phone` | `phone` | |
| `auth_qr` | | sign-in by QR code (`auth` with `step:"qr"`, `url`, is renewed) |
| `auth_code` | `code` | also for the email code |
| `auth_email` | `email` | when Telegram requires a login email |
| `auth_resend` | | code by the next way |
| `auth_password` | `password` | password of the two-step verification |
| `auth_register` | `first_name`, `last_name`, `silent` | number without an account yet; `silent`: contacts are not told |
| `auth_recover` | | only with `has_recovery`: code to the email, then `auth` `password` again with `recovery_sent:true` |
| `auth_recover_code` | `code`, `new`, `hint` | sets a new password (`""` = none) and signs in |
| `auth_email_reset` | | no access to the login email; only when `email_reset` is set |
| `auth_delete_account` | | only in the step `password`: delete the account and start over, last resort; the user interface asks twice |
| `logout` | | sign out, delete local data |
| `message_properties` | `thread`, `id` | `data {can_edit, can_delete_me, can_delete_all, can_forward, can_reply, can_save, can_stop_poll, can_reschedule, reactions:[emoji]}`; when the message menu opens |
| `thread_join` | `thread` | join a channel/group |
| `thread_mark_unread` | `thread`, `marked` | |
| `block` | `user` or `thread`, `blocked` | `thread` for channels and groups (from `blocked_load`); the chat of a person means the person |
| `poll_vote` | `thread`, `id`, `options` `[index]` | `[]` retracts the vote |
| `link_resolve` | `url` (t.me, tg://) | `data {type, thread, id, title, member_count, url}`; `type` `thread` (open, `id` 0 = whole chat), `join` (ask, then `link_join` or `thread_join`), `login` (login link: only a notice, see Own account), `sticker_set` (`sticker_set_load` with `name` = `title`), `unsupported` (open in the browser). Links to a bot with a start parameter: `thread` with `start`, only sent (`bot_start`) when the user taps "Start" |
| `link_join` | `url` | accept an invitation; `data {thread}`; never without the user's consent |
| `profile_set` | `first_name`, `last_name`, `bio`, `avatar` | missing = unchanged, `avatar:""` removes the picture |
| `demo` | `action` `incoming {thread, text, from}`, `typing {thread, started}`, `read {thread}`, `react {thread, id, emoji}`, `edit`/`delete {thread, id, text}`, `drop_connection`, `session_ended` | demo only |
| `connect` / `disconnect` | `mode` `persistent`/`drain` | network on/off, see Start, connection |
| `keepalive` | `ping` (default true), `timeout_ms` (default 5000) | true: request to the server and back, everything received before it is processed; false: only finish what is pending (under 2 s); `rtt_ms`; errors `not_connected`, `timeout` |
| `network` | `metered`, `type` `none`/`wifi`/`mobile`/`roaming`/`other`, `auto_download_max_bytes` (0 = never), `reconnect` (bool) | run-time state, from the platform at start and on change. The connection is rebuilt only when `type` changes or with `reconnect:true` (change of route). `metered`: only voice messages load automatically |
| `app_active` | `active` | user interface visible (controls the online status) |
| `threads_load` | `archived`, `limit` | load more chats; `data {end}` |
| `topics_load` | `thread` (forum), `limit` (100 at most), `restart` (bool) | load more topics from the server into the mirror, `restart` from the top; `data {count, end}`. `offline` without a network |
| `thread_open` / `thread_close` | `thread` | chat visible / no longer visible; the mirror of its messages may be emptied afterwards |
| `history_load` | `thread`, `before_id` (0 = newest), `limit`, `until_id` (optional) | loads older ones into the mirror (100 at most), repeats internally until there is at least one new one or `end:true`; no `message_new`; `data {count, end}`. With `until_id` up to and including that message (2000 at most), otherwise error `too_far`. Also works without `thread_open` |
| `send` | `thread`, `body`, `styles`, `mentions`, `reply_to` (id), `attachments` `[{path, voice_note, as_file, duration_ms, thumb}]` or exactly one of `sticker`, `gif`, `location`, `poll`; `silent`, `send_at` / `when_online` | `message_new` (`pending`), then `message_id_changed`; `data {ids}`. Several pictures/videos become albums of 10 at most, `body` is on the first part. `as_file`: name and content unchanged as a file, also as an album; `thumb` (optional): image file as preview for videos, for pictures the core makes it itself. See Sending, scheduled messages |
| `resend` | `thread`, `id` | failed ones again |
| `edit` | `thread`, `id`, `body`, `styles`, `mentions` | |
| `delete` | `thread`, `ids`, `scope` `me`/`everyone` | |
| `forward` | `thread`, `ids`, `to`, `silent`, `send_at` / `when_online` | |
| `react` | `thread`, `id`, `emoji`, `remove` | |
| `mark_read` | `thread`, `up_to_id` | |
| `typing` | `thread`, `started` | repeat every 5 s while the user is typing |
| `set_draft` | `thread`, `text` | |
| `thread_mute` | `thread`, `until` (0 off, -1 forever) | |
| `thread_archive`, `thread_pin` | `thread`, `archived` / `pinned` | |
| `thread_delete` | `thread`, `scope` | delete the history, or leave the group/channel |
| `download` | `thread`, `id`, `index`, `thumbnail` (bool) | load a file; progress through `message_updated` |
| `download_cancel` | `thread`, `id`, `index` | |
| `content_open` | `thread`, `id` | voice/video message played, content viewed |
| `search` | `text`, `thread` (optional), `limit`, `from` (optional) | server and local; `data {messages, threads, next}` (`next` empty = end, otherwise pass it as `from` for the next page) |
| `contact_lookup` | `phone` or `username` | `data {user, thread, name}` |
| `chat_with` | `user` | `data {thread}` |
| `group_load` | `thread`, `offset` | info and 200 members at a time; `data {count, end}`, then `group_updated` |
| `user_load` | `user` | full details of the person, then `user_updated` |

### Sending, scheduled messages
| cmd | Fields | Effect |
|---|---|---|
| `scheduled_load` | `thread` | `data {messages:[message]}`, the next one first; from then on `message`, `download`, `edit`, `delete`, `message_properties` work for them too |
| `scheduled_send` | `thread`, `ids` | send now |
| `scheduled_move` | `thread`, `id`, `send_at` / `when_online` | another time; for albums it applies to all parts; the message may get a new ID |
| `poll_stop` | `thread`, `id` | end an own poll |

- `send_at`: ms since the epoch, `limits.schedule_days` ahead at most, otherwise `too_far`; less than 10 s ahead is sent
  at once. `when_online`: as soon as the person is online, only with `thread.can.when_online`.
- Scheduled messages are never in `messages`, preview, unread or `notify`; instead of `message_*` there is
  `scheduled_changed`, also after `send` (`ids` are provisional then): load again. `status` is `pending`, `failed` or
  `scheduled`. `delete` with `scope` `me` is enough. At the time of sending the scheduled one disappears, the sent one
  comes as `message_new` with a new ID.
- `sticker {file_id, emoji, width, height}`, `gif {file_id, width, height, duration_ms}` (with `body` as caption): from
  the collection or from `attachments`.
- `location {lat, lon, accuracy}`: accuracy in metres, 0 = unknown.
- `poll {question, options:[text], anonymous, multiple, quiz, correct:[index], explanation}`: default `anonymous:true`;
  `quiz` needs `correct`. In channels only anonymous.
- What the chat does not allow (`thread.can`) ends with `forbidden`.

### Stickers and GIFs
| cmd | Fields | Effect |
|---|---|---|
| `sticker_sets_load` | `offset`, `limit` | installed sets; `data {sets:[sticker_set], total}` |
| `sticker_sets_search` | `text` | public sets; `data {sets}` |
| `sticker_set_load` | `set` (id) or `name`, `offset`, `limit` | `data {set, stickers:[sticker], total}` |
| `sticker_set_install` | `set`, `installed` | add/remove |
| `stickers_load` | `list` `recent`/`favorite`, `offset`, `limit` | `data {stickers, total}` |
| `stickers_search` | `text` (emoji or word), `thread` (optional), `online`, `offset`, `limit` | `online` false: own sets, true: public sets; `data {stickers}`, empty = end |
| `sticker_favorite` | `file_id`, `favorite` | |
| `sticker_recent_remove` | `file_id` (missing = all) | |
| `gifs_load` | `offset`, `limit` | saved GIFs; `data {gifs:[gif], total}` |
| `gif_save` | `file_id`, `saved` | |
| `files_load` | `files:[file_id or thumb_id]` | loads files of the collection, one `file_ready` per file |

- 100 entries per answer at most, `files_load` 200 files at most.
- Stickers in messages (all formats) load by themselves in the open chat, like pictures: up to
  `auto_download_max_bytes`, not with `metered`; preview first.
- Nothing from the collection loads by itself: `files_load` for visible cells, first `thumb_id`, then `file_id` to play
  it. `file`/`thumb` are set when the file is already there. `file_id` and `thumb_id` are valid only until the program
  ends.
- `format`: `webp` (image), `tgs` (Lottie, gzip), `webm` (video). Previews are mostly still images, see `thumb_format`.

### Sponsored messages
Telegram requires them in channels, in chats with bots and in the search. Advertisements in videos are not supported yet.

| cmd | Fields | Effect |
|---|---|---|
| `ads_load` | `thread` | channel or bot, when the chat opens; `data {ad}`, `null` = none. Answers only when everything the ad shows (`media`, `photo`) is on the device, whatever `network` says; if that fails there is no ad. Within 5 minutes the same answer without a request |
| `ads_search` | `text` | together with `search` over all chats; `data {ads:[search_ad]}` |
| `ad_viewed` | `id`, `thread` (not for a `search_ad`) | once the whole text (without the button) has been on screen, or the row in the search; the core reports each ad once per load |
| `ad_clicked` | `id`, `thread` (not for a `search_ad`), `media` (bool) | before the link, the chat or the media opens; does not open anything itself |
| `ad_report` | `id`, `thread` (not for a `search_ad`), `option` (missing at first) | `data {state, title, options:[{id, text}]}`; `state` `choose` (show `title` and `options`, then again with `option`), `reported`, `hidden` (no more ads in any chat), `premium_required`, `expired` |

- An ad is not a message: never in `messages`, preview, unread, `notify` or search results, and it cannot be answered,
  forwarded or saved.
- In channels it is below the newest post, seen only by scrolling past that post; in chats with bots it is a bar above
  the messages. It never moves what the user is reading.
- `url` opens at once when `trusted` is set (`link_resolve` first), otherwise only after the user has agreed.

### Bots
| cmd | Fields | Effect |
|---|---|---|
| `bot_load` | `thread` (`kind:"bot"`) | `data {description, commands:[{command, description}]}`, commands without `/` |
| `bot_start` | `thread`, `parameter` (optional) | the button "Start", also for links with a start parameter (`link_resolve` `start`) |
| `button_press` | `thread`, `id`, `row`, `column` | a button of `message.buttons` with `kind:"callback"`; `data {text, alert, url}`: `alert` false = short notice, true = dialog, all empty = nothing to show. `timeout` when the bot does not answer |
| `keyboard_press` | `thread`, `message_id`, `row`, `column` | a button of `thread.keyboard` with `kind` `text` or `phone`; sends the text or the own contact, in groups as a reply. `data {ids}`; `not_found` when the keyboard is no longer the same |
| `keyboard_hide` | `thread`, `message_id` | drops the keyboard of the chat for good, also after a restart; ok as well when another one has replaced it |

- Only the user interface opens links, never the core. Buttons hide their address: `url` (also from `button_press`) goes
  through `link_resolve` first and opens outside Telegram only after the user has seen the address and agreed.
- `kind:"phone"` gives the bot the own phone number, `location` the position: both only after asking, every time.
  `location` is sent with `send`, `reply_to` = `message_id` in groups.
- `kind:"unsupported"` (web apps, payments, games, password) stays visible; a tap says that Teleling cannot do it yet.
- A `one_time` keyboard goes away after a press or the location it asked for, `force_reply` after an answer to its message;
  the core does that and sends `thread_updated`.
- Login buttons come as `url`: the page opens without a login. `bot_load` and `bot_start` give `not_supported` for a chat
  that is not a bot, `button_press` for a button of another kind.
- What a button does (callback data, answers of bots) is never in the log.

### Forums
- A group with `forum:true` only holds topics. Show the list of topics (`topics_load`, query `topics`) instead of a chat.
  Its own `can_send` is false; `send`, `forward` to it, `history_load`, `set_draft` and `typing` give `not_supported`.
- A topic is a `thread` object with `parent` (ID of the group), `topic` and `listed:false`; `kind` stays `group`.
  Messages always carry the ID of the topic, never that of the group.
- Not for topics (`not_supported`): `thread_archive`, `thread_delete`, `thread_mark_unread` with `marked:true`, `thread_join`. `group_load`,
  `block` and the ads take the ID of the group. `thread_pin` needs `can_manage_topics`, otherwise `forbidden`.
- `mark_read` with the group reads its unread topics (100 at most per call, needs a network; `up_to_id` is ignored).
  Reading the last unread topic also reads the group, otherwise Telegram's own number for it would stay.
- `unread` of the group is the number of topics with something unread, not of messages; muted topics only count when there
  are no others. Until the topics are loaded it is 0 and `marked_unread` true when there is something. While the application
  is visible the core loads them by itself, at most once a minute.
- A topic with `unread` 0 and `marked_unread` true has unread messages, but nobody knows how many: Telegram does not count
  in a topic that was never read. `thread_mark_unread` with `marked:false` reads it, like `mark_read`.
- `search` with the group searches all topics; the hits carry the ID of their topic.
- `unread_total` already contains the messages of the topics (an unknown number as 1): never add them up. The numbers of a topic may be corrected shortly after a
  message.
- `topic.closed`: `can_send` is false unless the user may still write. `topic.hidden`: leave it out of the list.
- The history of a topic comes from the server: offline only what is in the mirror.
- A group can become a forum or a normal group at any time: `thread_updated` with the new `forum` and `history_reset` for
  the group; when it stops being a forum also `thread_removed` for every topic.
- Topics cannot be created, edited, closed or deleted here.

### Push
Telegram can wake the app through a push service while it has no connection of its own. The push carries nothing that is
used: it only says that something is waiting, the messages come with `connect`/`drain` as always.

| Command | Fields | Effect |
|---|---|---|
| `push_set` | `endpoint`, `p256dh`, `auth` (base64url without padding, Web Push) | registers this device with Telegram for the endpoint. Remembered; the same values again are cheap. Needs a connection: without one it is done at the next `online` |
| `push_clear` | | takes the registration back, also remembered until the next `online`. Signing out does it by itself |

- `push_state` (event) and `{"q":"push"}`: `state` `off`/`pending`/`registered`/`rejected`, `error` (code, only for
  `rejected`), `since` (ms, of the last successful registration, else 0). The event comes with every change.
- Both commands answer at once, the outcome comes with `push_state`. `push_clear` reports `off` right away.
- `rejected`: `invalid_endpoint` (address or keys unusable, also a direct error of `push_set`) and `not_supported` (kind of
  token unknown) stay until the next `push_set`, the same values will do. After `rate_limited:N` the core tries again after
  N s, after other errors after 15 min, at the next `online` or `keepalive`.
- The registration is renewed after 24 h, at the next `online` or `keepalive`: Telegram may drop it without telling. Only
  a `push_state` with a new `since` tells of it.
- In a `drain` the registration comes after `queue_empty` and before `offline` (20 s at most).
- The endpoint is a secret, whoever knows it can wake the phone: it is never logged and not part of any event or query.
- Muted chats cause no push.
- Demo: `push_set` ends in `registered`; the demo action `push` (`error` optional) decides what the next one ends in.

### Own account
Answers come in the `result`, the core does not mirror these settings: load them again when the page opens. Without a
connection: `offline`.

| cmd | Fields | Effect |
|---|---|---|
| `sessions_load` | | `data {sessions:[session], ttl_days}`, the own one first |
| `session_end` | `id` | sign out one device |
| `sessions_end_others` | | sign out all others |
| `session_confirm` | `id` | confirm a new login as the user's own |
| `sessions_ttl_set` | `days` | sign out inactive devices after this many days |
| `device_link` | `url` | link another device, only `tg://login?token=…`; `data {session}` |
| `password_load` | | `data {password}` |
| `password_set` | `old`, `new`, `hint`, `email` | `old` empty = none so far, `new:""` removes it, `email` missing = unchanged; `data {password}` |
| `password_email_set` | `password`, `email` | recovery email; `data {password}` |
| `password_email_code` | `code` | confirms it; `data {password}` |
| `password_email_resend`, `password_email_cancel` | | `data {password}` |
| `password_recover` | | forgotten while signed in: code to the email; `data {email, code_length}` |
| `password_recover_code` | `code`, `new`, `hint` | `new:""` removes it; `data {password}` |
| `password_reset`, `password_reset_cancel` | | without an email, with a waiting period; `password_reset`: `data {state, at}`, `state` `done`/`pending`/`declined` |
| `login_email_set`, `login_email_code`, `login_email_resend` | `email` / `code` / – | email for login codes; `_set` and `_resend`: `data {email, code_length}` |
| `privacy_load` | | `data {rules:[privacy]}` |
| `privacy_set` | `key`, `value`, `allow`, `deny` | without `allow`/`deny` the exceptions stay; `data {rule}` |
| `blocked_load` | `offset`, `limit` | `data {entries:[{user, thread, name, avatar}], total}` |
| `username_check` | `username` | `data {state}`: `free`/`taken`/`invalid`/`purchasable` |
| `username_set` | `username` | `""` removes it; then `profile_updated` |
| `phone_change` | `phone` | code to the new number; `data {code}` |
| `phone_change_code` | `code` | then `account_state` with the new `number` and `profile_updated` |
| `phone_change_resend` | | `data {code}` |
| `account_ttl_load`, `account_ttl_set` | – / `days` | period of inactivity before deletion; `data {days}` |
| `account_delete` | `password` | final; then `account_state` `unregistered`, `reason:"deleted"` |
| `terms_accept` | `id` | see event `terms` |

- `device_link` only gets links from the camera inside the app, and only after asking the user: otherwise whoever sends
  a login link would take over the account. A `tg://login` link from outside (click, link handler) never goes to
  `device_link`; `link_resolve` reports `type:"login"` for it.
- New password with `email`: it applies only once `password_email_code` has confirmed the address; until then `set`
  stays unchanged and `email_pending` is set.
- `sessions_ttl_set` 1 to 366 days, `account_ttl_set` 30 to 730, otherwise `invalid_command`. Whoever declines `terms`
  has to delete the account.
- Passwords, codes and login links are never in the log and never in error texts.
- `auth_resend` and `phone_change_resend` work only after `resend_in` seconds and only with `next_type`.

## Events
| ev | Fields |
|---|---|
| `account_state` | `state` `starting`/`unregistered`/`registering`/`registered`/`logging_out`, `user`, `number`, `reason` `logout`/`session_ended`/`deleted` (only with `unregistered`) |
| `auth` | `step` `phone`/`qr`/`code`/`email`/`email_code`/`password`/`register`/`ready`/`unsupported`; depending on the step `url`, `code_type` (`app`/`sms`/`call`/`flash_call`/`missed_call`/`fragment`/`word`/`phrase`/`other`), `code_length`, `resend_in`, `next_type` (empty = no `auth_resend`), `phone`, `hint`, `has_recovery`, `email` (pattern), `recovery_sent`, `email_reset` (empty/`available`/`pending`), `email_reset_in` (s), `terms`, `terms_styles`, `min_age`, `reason` (`premium_required`), `support_email` |
| `connection` | `state` `offline`/`connecting`/`draining`/`online` |
| `queue_empty` | |
| `thread_updated` | `thread` (object) |
| `thread_removed` | `thread` |
| `message_new`, `message_updated` | `message` |
| `message_id_changed` | `thread`, `old_id`, `message` |
| `message_removed` | `thread`, `ids` |
| `history_reset` | `thread`: the mirror had a gap and was emptied, query `messages` again |
| `typing` | `thread`, `author`, `started`, `kind` (`typing`/`voice`/`video`/`photo`/`file`/`sticker`); the end always comes |
| `unread_total` | `count` (without muted ones) |
| `contacts_changed`, `profile_updated {profile}`, `group_updated {thread}` (thread ID) | |
| `user_updated` | `user` (object); on a change of name, picture, username, block |
| `notify` | `thread`, `message_id`, `title`, `body`, `kind`, `author`, `sender_name`, `avatar`, `topic` (name of the topic, empty outside forums; `title` stays the group, `thread` is the topic), `at` (ms, the time of the message at the server); TDLib does not tell in time whether the sender sent it silently, so there is no field for it |
| `scheduled_changed` | `thread`: load the scheduled messages again |
| `stickers_changed` | `list` `installed`/`recent`/`favorite`/`gifs` |
| `file_ready` | `id`, `path`; empty = failed |
| `session_unconfirmed` | `id`, `device`, `location`, `ts`, `count`: new login, "Was this you?", then `session_confirm` or `session_end`; `count:0` = settled, also when that session has ended meanwhile (checked on `app_active`, `sessions_load` and when online) |
| `sessions_changed` | load the list of devices again |
| `terms` | `id`, `body`, `styles`, `min_age`: changed terms of service, then `terms_accept` |
| `service_notice` | `body`, `styles`: notice from Telegram |
| `notify_clear` | `thread`; in forums once per topic |
| `error` | `scope`, `message` |

## Queries
`account`, `auth` (last `auth` event or null), `user {user}` (every known person), `threads {archived}`,
`topics {thread}` (mirror only: pinned ones first, then by `order`), `thread {thread}`, `messages {thread, before_id, limit}` (mirror only: the section without gaps from the newest message
on, oldest first; empty or short means: `history_load`), `message {thread, id}`, `unread_total`, `contacts {filter}`,
`profile`, `group {thread}`, `limits`, `paths`, `storage`.

## Objects
```json
thread = {"id":"…","kind":"contact|group|channel|bot|self","user":"","joined":true,"can_save":true,"title":"","avatar":"","last_ts":0,"last_id":0,"last_snippet":"",
  "last_author":"","last_author_user":"","last_kind":"","last_status":"","last_outgoing":false,"order":"…","pinned":false,"unread":0,"unread_mentions":0,"marked_unread":false,
  "last_read_inbox_id":0,"last_read_outbox_id":0,"muted_until":0,"archived":false,"draft":"","typing":[],"blocked":false,
  "member_count":0,"can_send":true,"username":"","verified":false,"scam":false,"forum":false,
  "listed":true,"can_react":true,"unread_reactions":0,"online":false,"last_seen":0,"last_seen_kind":"|recently|week|month",
  "scheduled":false,"keyboard":null,"parent":"","topic":null,"can_manage_topics":false,"can":{"text":true,"image":true,"video":true,"audio":true,"voice":true,"file":true,"sticker":true,"gif":true,"poll":true,"location":true,"when_online":false}}
message = {"id":0,"thread":"","author":"","author_name":"","outgoing":false,"ts":0,"status":"pending|sent|read|failed|scheduled|''",
  "kind":"text|system|sticker|poll|location|contact|unsupported","body":"","styles":[{"start":0,"length":0,"style":"bold|italic|strikethrough|monospace|spoiler|underline|quote|link|mention","url":""}],
  "mentions":[{"start":0,"length":0,"user":""}],"edited":false,"reply_to":{"id":0,"thread":"","author":"","author_name":"","kind":"","body":""},
  "forwarded_from":"","album":"","reactions":[{"emoji":"","custom":"","count":0,"mine":false,"authors":[]}],"views":0,
  "attachments":[{"index":0,"voice_note":false,"kind":"image|video|animation|audio|voice|file|sticker","name":"","mime":"","size":0,"width":0,"height":0,
     "duration_ms":0,"file":"","thumb":"","state":"remote|loading|ready|uploading|failed","progress":0,
     "preview":"data:…","emoji":"","round":false,"title":"","performer":"","waveform":[],"spoiler":false,
     "file_id":0,"format":"webp|tgs|webm","sticker_set":""}],
  "scheduled":null,"buttons":[[button]],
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
ad = {"id":"…","thread":"","recommended":false,"can_report":false,"title":"","body":"","styles":[],"button":"","url":"","trusted":false,
  "photo":"","sponsor_info":"","additional_info":"","color":0,
  "media":null}
search_ad = {"id":"…","thread":thread,"sponsor_info":"","additional_info":""}
session = {"id":"…","current":false,"unconfirmed":false,"password_pending":false,"app":"","app_version":"","official":false,"device":"",
  "platform":"","system":"","type":"phone|tablet|desktop|web|other","login_ts":0,"active_ts":0,"ip":"","location":""}
password = {"set":false,"hint":"","has_email":false,"email_pending":"","code_length":0,"login_email":"","reset_at":0}
privacy = {"key":"phone|phone_lookup|last_seen|avatar|bio|forwards|invites|calls","value":"all|contacts|nobody|custom",
  "allow":["user or chat:<thread>"],"deny":[]}
code = {"phone":"","code_type":"","code_length":0,"resend_in":0,"next_type":"","hint":"","url":""}
topic = {"color":"#6fb9f0","emoji":"","general":false,"closed":false,"hidden":false}
button = {"text":"","kind":"callback|url|user|copy|unsupported","style":"|primary|success|danger","url":"","user":"","copy":""}
keyboard = {"message_id":0,"rows":[[{"text":"","kind":"text|phone|location|unsupported"}]],"one_time":false,"persistent":false,"force_reply":false,"placeholder":""}
self_destruct = {"once":false,"seconds":0}
link_preview = {"url":"","site":"","title":"","description":"","thumb":""}
location = {"lat":0,"lon":0,"accuracy":0,"title":"","address":"","live":false}
scheduled = {"ts":0,"when_online":false}
message.contact = {"name":"","number":"","user":""}
```
- `last_kind`, `reply_to.kind`, `notify.kind`: `text|image|video|animation|voice|audio|file|sticker|poll|album|location|contact|system|unsupported`
  (with an attachment its kind). `last_snippet`/`notify.body`: text, caption, file name (file/music without text), emoji
  (sticker), question (poll), code (`system`); may be empty.
- `order`: string padded to 20 digits, comparable as text (descending, `id` on a tie), pinned chats are already on top
  in it. `listed:false`: is in no list, do not show it in the chat list.
- `threads` without `archived` returns all loaded ones. Phone numbers are always E.164 with `+`.
- Custom emoji in `reactions`: `emoji` empty, `custom` set. Animated stickers have a still image in `thumb`.
- The user interface stores voice recordings and pasted pictures under `paths.outbox`.
- Missing fields mean the default (empty/0/false), the user interface tolerates unknown values.
- `poll` is `null` when the message is not a poll. `group` is `null` before `group_load`.
- Mentions: the text is in `body`. `mentions` only with a user ID, `@name` as style `mention`.
- `password.email_pending`: pattern of the address not confirmed yet. `code`: fields as in `auth` with `step:"code"`.
- `ad.media`: an entry like in `message.attachments` (`image`, `animation` or `video`), always `ready`. `ad.color`: index of the
  accent color of Telegram (0 to 6, others count as 0). `search_ad.thread` is a thread object.
- `privacy`: `phone_lookup` only knows `all` and `contacts`. `custom`: rules that fit no scheme; they stay until `value`
  is set.
- `message.buttons` are below the message, rows as the bot sent them; empty = none. `thread.keyboard` is `null` without one;
  `force_reply` has no `rows`, the message field then answers `message_id`.
- `topic.color`: background of the symbol; `topic.emoji`: ID of a custom emoji, empty = first letter of the title.
- `can_manage_topics`: the user may pin topics and write in closed ones; for a forum and its topics, else false.
- `thread.can`: what the user may send here; `can_send` means text. `poll.correct` is known only after the own vote.
- `message_new` only for new and own pending messages, never when loading older ones.

`kind:"system"`: `body` is `code` or `code:argument`, the user interface translates it: `group_created`,
`channel_created`, `group_title:<name>`, `group_avatar`, `group_avatar_removed`, `member_added:<names>`, `member_joined`,
`member_removed:<name>`, `member_left`, `message_pinned`, `auto_delete:<s>`, `contact_joined`, `video_chat_started`,
`video_chat_ended:<s>`, `call_incoming:<s>`, `call_outgoing:<s>`, `call_missed`, `call_declined`, `call_unanswered`,
`screenshot`, `expired:<image|video|voice>`, `custom:<text>`, `topic_created:<name>`, `topic_edited:<name>` (empty: only
the symbol was changed), `topic_closed`, `topic_reopened`, `topic_hidden`, `topic_shown`, otherwise `service`. Only the
first colon separates: names and texts may contain more. With `kind:"unsupported"` the `body`
is the kind (`story`, `game`, `invoice`, `gift`, `checklist`, `paid_media`, `other`).

## Error codes
`invalid_phone`, `phone_banned`, `wrong_code`, `code_expired`, `wrong_password`, `invalid_email`, `rate_limited:<s>`
(also without seconds), `offline`, `not_found`, `forbidden`, `too_long`, `not_registered`, `not_supported`,
`not_connected`, `too_far`, `timeout`, `core_stopped`, `unknown_command`, `invalid_command`, `invalid_name`,
`invalid_username`, `username_taken`, `phone_occupied`, `invalid_link`, `invalid_endpoint`, `link_expired`, `link_used`, `password_required`
(`account_delete`), `fresh_session` (this device signed in too recently for it), otherwise `telegram:<code> <TEXT>`.
Start: `no_api_credentials`, `tdlib_missing` (both never with "start over"), `wrong_key`, `db_corrupt`, `storage_full`,
`io`, `core_running`.

## Large amounts of data
A phone book with several thousand entries is the normal case; on Telegram itself there are usually far fewer people.
- The phone book stays on the device: it is never uploaded to Telegram as a whole. The core looks up a number only when
  the user taps the entry (`contact_lookup`).
- `contacts_changed` comes once at most while loading, collected afterwards; `thread_updated` per chat only with the
  latest state.
- The query `contacts {filter, offset, limit}` returns pages sorted by name; without `limit` all of them.
- The core loads profile pictures only on request (`avatar_load {ids: [user or "chat:<thread>"]}`, for visible rows) and
  for chats of the loaded list, never for all contacts. Once the picture is there, `user_updated` or `thread_updated`
  comes.

## Start, connection
- Key: 64 hex digits. TDLib database `<data_dir>/tdlib/`, files `<data_dir>/files/`. `teleling_core_start` returns when
  the database is open, otherwise with a start error. The log of TDLib is off.
- Before the first `connect` the network is off; without an account the core turns it on itself for signing in
  (`connect`: `not_registered`).
- `connect`: `connecting`, then `online` (or `draining`), then exactly one `queue_empty`: in both modes once everything
  that was missed has arrived, 0.4 s after `online` at the earliest. `drain` disconnects by itself afterwards (pending
  sends 20 s at most). `disconnect`: pending sends 2 s at most, then exactly one `offline`, even when already
  disconnected.
- When the connection breaks, TDLib reconnects by itself: `connecting`, `online`, `queue_empty`. `offline` comes only
  after `disconnect`/`drain`.
- Only the platform sends `app_active` and `network`, only the user interface sends
  `thread_open`/`thread_close`/`threads_load`.

## Demo
Start options `state`, `link_delay_ms` (default 8000), `delay_ms` (default 300), `simulate`. `people` and `chats`
(number): creates that many additional contacts or chats, for measurements with large accounts. Sending the text `fail`
fails.

Sign-in: code `12345`, wrong `00000`; number ending in 2: password `demo` with email, in 5: without, in 3: new
registration, in 4: email, in 7: code only to the Telegram app (`next_type` empty, `auth_resend` fails), in 9:
`invalid_phone`; `auth_qr` reports `ready` after `link_delay_ms`.

Chats: Mia, Hiking group (over 120 messages, 30 in the mirror), Family, Lena, Robert (last one `failed`), an archived
chat, channel "Tuxling News" (`can_send:false`), a channel with `can_save:false`, a bot, the own chat, a pinned
one, an unread mention, enough chats for `threads_load`.

Account: the start option `password` (bool) sets the password `demo` with email. Codes are `12345` everywhere. Link for
linking a device `tg://login?token=demo`, expired `tg://login?token=expired`. The username `taken` is taken, a new
number ending in 8 is occupied. More `demo` actions: `new_session`, `new_sessions_gone` (they sign out by themselves), `terms`, `service_notice`.

Collection: three sets (`webp`, `tgs`, `webm`), one of them only through `https://t.me/addstickers/tuxling_demo`, plus
favorites, recently used ones and GIFs. Mia has a scheduled message, "Text only" is a group without media. `demo` action
`send_scheduled {thread}`: the time of the next one has come.

Bots: "Notepad" has a message with buttons of every kind, among them "No answer" (`timeout`), "Change this message" and
"Weather bot" (link with a start parameter). It answers `/start` with a keyboard, `/note` with `force_reply`, `/confirm`
with a `one_time` keyboard; `/close` removes it. "Sample weather" (`@sample_weather_bot`) is not started and in no list,
only reached by the button, the link or the search.

Forum: "Tuxling Forum" with five topics (pinned and closed, long history, muted, unread with a mention, general); action
`forum {thread, on, admin}` turns a group into a forum and back; `admin` (bool, optional) gives the user the right to
manage topics or takes it away.

Sponsored messages, all of them made up: "Tuxling News" (picture, photo of the sponsor, `trusted` link,
`sponsor_info` and `additional_info`, `can_report`), "View-only pictures" (text only, link to another website, not
`trusted`), the bot (`recommended`, `can_report`). "Quiet channel" has none. A search containing `demo` or `tux` has one
`search_ad`. `ad_report` first answers `choose`: "Spam" gives `reported`, "Something else" a second `choose`, "Fewer
adverts" `premium_required`, "Show no more adverts" `hidden`; after `reported` and `hidden` the ads are gone, an
unknown one is `expired`.
