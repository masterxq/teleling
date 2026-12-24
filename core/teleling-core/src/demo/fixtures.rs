// SPDX-License-Identifier: GPL-3.0-or-later
//! The sample account.

use serde_json::{json, Value};

use super::media::{Avatar, Photo};
use super::world::{formatted, marked, member, permissions, text_content, Make, Person, World, ME};

pub const MIA: i64 = 1001;
const LENA: i64 = 1002;
const ROBERT: i64 = 1003;
pub const PAPA: i64 = 1004;
const MAMA: i64 = 1005;
const JONAS: i64 = 1006;
pub const BOT: i64 = 1050;
const HIKERS: i64 = -1_000_000_002_001;
pub const FAMILY: i64 = -3001;
pub const NEWS: i64 = -1_000_000_002_002;
pub const PHOTOS: i64 = -1_000_000_002_003;
/// Public, not joined.
pub const COMMUNITY: i64 = -1_000_000_002_004;
/// Only reached by the link.
pub const INVITED: i64 = -1_000_000_002_005;
pub const TEXT_ONLY: i64 = -1_000_000_002_006;
/// A channel without an advertisement.
const QUIET: i64 = -1_000_000_002_007;
/// Reached by "https://t.me/addstickers/<name>".
const STICKER_SET: &str = "tuxling_demo";
pub const INVITE: &str = "https://t.me/+DemoEinladung";

const BLUE: [u8; 3] = [0x5b, 0x8d, 0xd6];
const NAVY: [u8; 3] = [0x2a, 0x4a, 0x8a];
const ROSE: [u8; 3] = [0xe0, 0x7a, 0x9a];
const WINE: [u8; 3] = [0x8a, 0x2a, 0x4a];
const SAND: [u8; 3] = [0xe8, 0xc8, 0x8a];
const LEAF: [u8; 3] = [0x6a, 0xb0, 0x6a];
const PINE: [u8; 3] = [0x2a, 0x60, 0x3a];

const FIRST: [&str; 28] = [
    "Anna", "Ben", "Clara", "David", "Emma", "Felix", "Greta", "Hannes", "Ida", "Jan", "Karla", "Leo", "Marie", "Nils",
    "Olga", "Paul", "Rosa", "Simon", "Tina", "Uwe", "Vera", "Willi", "Yara", "Zoe", "Moritz", "Nora", "Oskar", "Pia",
];

fn t(text: &str) -> Value {
    text_content(formatted(text))
}

fn service(kind: &str) -> Value {
    json!({"@type": kind})
}

/// `more_people` contacts and `more_chats` chats are added for measurements.
pub fn fill(w: &mut World, more_people: u64, more_chats: u64) {
    people(w);
    private_chats(w);
    hikers(w);
    family(w);
    channels(w);
    small_chats(w);
    collection(w);
    super::ads::fill(w);
    for i in 0..(more_people + more_chats) as i64 {
        let id = 100_000 + i;
        let name = FIRST[i as usize % FIRST.len()];
        w.person(Person { id, first: name, last: "Zusatz", username: "", phone: "", contact: i < more_people as i64,
            bio: "", picture: None });
        if i >= more_people as i64 {
            w.private_chat(id).archived = Some(false);
            w.say(id, id, 100_000 + i, t("Hallo!"));
        }
    }
}

fn people(w: &mut World) {
    let person = |id, first, last, username, phone, bio, picture| Person {
        id, first, last, username, phone, contact: id != ME, bio, picture,
    };
    for p in [
        person(ME, "Alex", "Berg", "alexberg", "4915100000000", "Unterwegs mit Tuxling", Some((Avatar::Portrait, BLUE, NAVY))),
        person(MIA, "Mia", "Sommer", "miasommer", "4915100000001", "Immer für einen Kaffee zu haben", Some((Avatar::Portrait, ROSE, WINE))),
        person(LENA, "Lena", "Vogt", "", "4915100000002", "", Some((Avatar::Sun, SAND, ROSE))),
        person(ROBERT, "Robert", "Klein", "robertklein", "4915100000003", "", None),
        person(PAPA, "Papa", "", "", "4915100000004", "", Some((Avatar::Mountains, BLUE, PINE))),
        person(MAMA, "Mama", "", "", "4915100000005", "", Some((Avatar::Leaf, LEAF, PINE))),
        person(JONAS, "Jonas", "Winter", "jonaswinter", "4915100000006", "Bergauf ist auch vorwärts", Some((Avatar::Bokeh, NAVY, BLUE))),
    ] {
        w.person(p);
    }
    w.person(Person { contact: false, ..person(BOT, "Merkzettel", "", "merkzettel_bot", "", "Merkt sich, was du schreibst.", None) });
    if let Some(bot) = w.users.get_mut(&BOT) {
        bot["type"] = json!({"@type": "userTypeBot", "can_join_groups": false});
        bot["status"] = json!({"@type": "userStatusEmpty"});
    }
    if let Some(mia) = w.users.get_mut(&MIA) {
        mia["status"] = json!({"@type": "userStatusOnline", "expires": super::world::now() + 86_400});
    }
    if let Some(lena) = w.users.get_mut(&LENA) {
        lena["status"] = json!({"@type": "userStatusRecently", "by_my_privacy_settings": false});
    }
    for (i, first) in FIRST.into_iter().enumerate() {
        w.person(person(1100 + i as i64, first, "Muster", "", "", "", None));
    }
}

fn private_chats(w: &mut World) {
    for user in [ME, MIA, LENA, ROBERT, JONAS, BOT] {
        w.private_chat(user).archived = Some(false);
    }

    w.say(ME, ME, 9000, t("Einkaufen: Hafermilch, Brot, Kaffee"));
    let boarding = w.document("Fahrkarte.txt", "text/plain", Make::Text("Demo-Fahrkarte: Hinfahrt 8:14 Uhr, Gleis 3\n"), 42, true);
    w.say(ME, ME, 2900, boarding);

    w.say(MIA, MIA, 3010, t("Hey! Warst du schon am neuen See?"));
    w.say(MIA, ME, 3005, t("Noch nicht, lohnt es sich?"));
    let lake = w.photo(Photo::Lake, 1280, 860, "So sah es gestern aus", true);
    let lake = w.say(MIA, MIA, 3000, lake);
    w.react(MIA, lake, ME, "❤", true);
    let answer = w.say(MIA, ME, 2990, t("Wow. Da müssen wir hin!"));
    w.change(MIA, answer, |m| {
        m["reply_to"] = json!({"@type": "messageReplyToMessage", "chat_id": MIA, "message_id": lake, "checklist_task_id": 0,
            "poll_option_id": "", "origin_send_date": 0});
    });
    let voice = w.voice(7, true);
    w.say(MIA, MIA, 1500, voice);
    let bold = json!({"@type": "textEntityTypeBold"});
    w.say(MIA, ME, 1490, text_content(marked("Samstag 10 Uhr am Bahnhof?", "10 Uhr", bold)));
    for (i, motif) in [Photo::Forest, Photo::Sunset, Photo::Food].into_iter().enumerate() {
        let photo = w.photo(motif, 1080, 1080, if i == 0 { "Ein paar Bilder von unterwegs" } else { "" }, i < 2);
        let id = w.say(MIA, MIA, 200, photo);
        w.change(MIA, id, |m| m["media_album_id"] = json!("4711"));
    }
    let url = json!({"@type": "textEntityTypeUrl"});
    let mut link = text_content(marked("Die Karte: https://www.openstreetmap.org", "https://www.openstreetmap.org", url));
    link["link_preview"] = json!({"@type": "linkPreview", "url": "https://www.openstreetmap.org",
        "display_url": "openstreetmap.org", "site_name": "OpenStreetMap", "title": "OpenStreetMap",
        "description": formatted("Die freie Weltkarte"), "author": "", "type": {"@type": "linkPreviewTypeArticle"}});
    w.say(MIA, ME, 60, link);
    let first = w.say(MIA, MIA, 12, t("Perfekt, ich freu mich!"));
    w.say(MIA, MIA, 11, t("Nimmst du die Kamera mit?"));
    w.unread_from(MIA, first);
    let id = w.next_scheduled_id();
    let tomorrow = super::world::now() + 86_400;
    let mut later = w.message(MIA, id, ME, tomorrow, t("Alles Gute zum Geburtstag! 🎂"));
    later["scheduling_state"] = json!({"@type": "messageSchedulingStateSendAtDate", "send_date": tomorrow, "repeat_period": 0});
    let mia = w.private_chat(MIA);
    mia.scheduled.insert(id, later);
    mia.raw["has_scheduled_messages"] = json!(true);

    w.say(LENA, LENA, 5000, t("Danke für das Buch 📚"));
    let voice = w.voice(4, false);
    w.say(LENA, LENA, 4000, voice);
    let sticker = w.file(Make::Sticker([0xff, 0xc8, 0x3d]), "sticker.webp", 40_000, true);
    w.say(LENA, ME, 3900, json!({"@type": "messageSticker", "is_premium": false, "sticker": {"@type": "sticker",
        "id": "1", "set_id": "0", "width": 512, "height": 512, "emoji": "😊", "format": {"@type": "stickerFormatWebp"},
        "sticker": sticker}}));
    w.say(LENA, LENA, 800, json!({"@type": "messageContact", "contact": {"@type": "contact",
        "phone_number": "4915100000006", "first_name": "Jonas", "last_name": "Winter", "vcard": "", "user_id": JONAS}}));

    w.say(ROBERT, ROBERT, 700, t("Kannst du mir die Unterlagen schicken?"));
    let failed = w.say(ROBERT, ME, 690, t("Klar, hier kommen sie"));
    w.change(ROBERT, failed, |m| {
        m["sending_state"] = json!({"@type": "messageSendingStateFailed", "can_retry": true, "retry_after": 0.0,
            "need_another_sender": false, "need_another_reply_quote": false, "need_drop_reply": false,
            "error": {"@type": "error", "code": 400, "message": "DEMO_FAILED"}});
    });

    w.say(JONAS, JONAS, 20_000, t("Meld dich, wenn du wieder da bist."));
    let chat = w.private_chat(JONAS);
    chat.archived = Some(true);

    w.say(BOT, BOT, 6000, t("Schreib mir etwas, ich merke es mir."));
}

fn hikers(w: &mut World) {
    let mut members = vec![member(JONAS, "owner"), member(LENA, "admin"), member(ME, "member"), member(MIA, "member")];
    members.extend((1100..1128).map(|u| member(u, "member")));
    let photo = w.picture((Avatar::Mountains, LEAF, PINE));
    let count = members.len();
    w.supergroup(2001, false, "Wandergruppe", "", "Jeden zweiten Sonntag raus.", count, "member", members, photo);
    let who = [JONAS, LENA, MIA, ME, 1100, 1105];
    let lines = [
        "Wer ist am Sonntag dabei?", "Ich!", "Wie lang ist die Strecke?", "Etwa 14 Kilometer.", "Gibt es unterwegs eine Hütte?",
        "Ja, nach zwei Stunden.", "Super, dann nehme ich weniger mit.", "Das Wetter soll halten.", "Treffpunkt wie immer?",
        "Genau, am Parkplatz.", "Ich komme mit dem Zug.",
    ];
    w.say(HIKERS, JONAS, 60_000, json!({"@type": "messageSupergroupChatCreate", "title": "Wandergruppe"}));
    for i in 0..130 {
        w.say(HIKERS, who[i % who.len()], 59_000 - i as i64 * 420, t(lines[i % lines.len()]));
    }
    let joined = w.say(HIKERS, 1110, 3000, service("messageChatJoinByLink"));
    let option = |text: &str, votes: i64, percent: i64| json!({"@type": "pollOption", "id": text, "text": formatted(text),
        "voter_count": votes, "vote_percentage": percent, "recent_voter_ids": [], "is_chosen": false, "is_being_chosen": false});
    w.say(HIKERS, LENA, 1000, json!({"@type": "messagePoll", "description": formatted(""), "can_add_option": false,
        "poll": {"@type": "poll", "id": "9001", "question": formatted("Wohin im Januar?"), "options": [
            option("Zum Wasserfall", 5, 50), option("Auf den Gipfel", 3, 30), option("Durch die Heide", 2, 20)],
            "total_voter_count": 10, "recent_voter_ids": [], "can_get_voters": false, "can_see_results": true,
            "is_anonymous": true, "allows_multiple_answers": false, "allows_revoting": true, "option_order": [0, 1, 2],
            "type": {"@type": "pollTypeRegular"}, "open_period": 0, "close_date": 0, "is_closed": false}}));
    let view = w.photo(Photo::Forest, 1280, 860, "Letztes Mal", true);
    let view = w.say(HIKERS, MIA, 900, view);
    for (user, emoji) in [(LENA, "🔥"), (JONAS, "🔥"), (1100, "👍")] {
        w.react(HIKERS, view, user, emoji, true);
    }
    w.say(HIKERS, JONAS, 600, json!({"@type": "messageLocation", "location": {"@type": "location", "latitude": 47.42,
        "longitude": 10.98, "horizontal_accuracy": 0.0}}));
    let mention = json!({"@type": "textEntityTypeMention"});
    let asked = w.say(HIKERS, JONAS, 45, text_content(marked("@alexberg bringst du die Karte mit?", "@alexberg", mention)));
    w.change(HIKERS, asked, |m| m["contains_unread_mention"] = json!(true));
    w.say(HIKERS, LENA, 40, t("Und bitte die Thermoskanne!"));
    w.unread_from(HIKERS, asked);
    if let Some(c) = w.chats.get_mut(&HIKERS) {
        c.pinned = true;
        // Older ones come from the server.
        c.stored_from = joined - (60 << 20);
    }
}

fn family(w: &mut World) {
    let photo = w.picture((Avatar::Leaf, SAND, LEAF));
    let members = vec![member(MAMA, "owner"), member(PAPA, "member"), member(ME, "member")];
    w.basic_group(3001, "Familie", "", members, photo);
    w.say(FAMILY, MAMA, 40_000, json!({"@type": "messageBasicGroupChatCreate", "title": "Familie", "member_user_ids": [PAPA, ME]}));
    w.say(FAMILY, MAMA, 8000, t("Kommt ihr am Sonntag zum Essen?"));
    w.say(FAMILY, ME, 7990, t("Gerne!"));
    let food = w.photo(Photo::Food, 1080, 1080, "Schon mal geübt", true);
    w.say(FAMILY, PAPA, 2000, food);
    let video = w.file(Make::Empty(12_000_000), "Garten.mp4", 12_000_000, false);
    let thumb = w.file(Make::Photo(Photo::Sunset, 320, 180), "garten.jpg", 9_000, true);
    let film = w.say(FAMILY, PAPA, 300, json!({"@type": "messageVideo", "caption": formatted("Abends im Garten"),
        "video": {"@type": "video", "duration": 34, "width": 1280, "height": 720, "file_name": "Garten.mp4",
            "mime_type": "video/mp4", "thumbnail": {"@type": "thumbnail", "format": {"@type": "thumbnailFormatJpeg"},
                "width": 320, "height": 180, "file": thumb}, "video": video}}));
    w.unread_from(FAMILY, film);
    if let Some(c) = w.chats.get_mut(&FAMILY) {
        c.raw["notification_settings"] = json!({"@type": "chatNotificationSettings", "use_default_mute_for": false,
            "mute_for": i32::MAX});
    }
}

fn channels(w: &mut World) {
    let photo = w.picture((Avatar::Bokeh, BLUE, ROSE));
    let about = "Neues rund um Tuxling";
    w.supergroup(2002, true, "Tuxling Neuigkeiten", "tuxling_demo", about, 4210, "member", Vec::new(), photo);
    if let Some(g) = w.groups.get_mut(&NEWS) {
        g.value["verification_status"] = json!({"@type": "verificationStatus", "is_verified": true, "is_scam": false,
            "is_fake": false, "bot_verification_icon_custom_emoji_id": "0"});
    }
    w.say(NEWS, NEWS, 12_000, t("Willkommen im Kanal!"));
    let city = w.photo(Photo::City, 1280, 860, "Die neue Oberfläche ist da", true);
    let post = w.say(NEWS, NEWS, 1700, city);
    w.react(NEWS, post, MIA, "🎉", true);
    let size = 3_400_000;
    let notes = w.document("Anleitung.pdf", "application/pdf", Make::Empty(size), size, false);
    w.say(NEWS, NEWS, 90, notes);

    let photo = w.picture((Avatar::Sun, ROSE, NAVY));
    w.supergroup(2003, true, "Bilder ohne Weitergabe", "", "Hier darf nichts gespeichert werden.", 87, "member", Vec::new(), photo);
    if let Some(c) = w.chats.get_mut(&PHOTOS) {
        c.raw["has_protected_content"] = json!(true);
    }
    let sunset = w.photo(Photo::Sunset, 1280, 860, "Nur zum Ansehen", true);
    w.say(PHOTOS, PHOTOS, 2500, sunset);

    let members = vec![member(JONAS, "owner")];
    w.supergroup(2004, false, "Tuxling Community", "tuxling_community", "Offen für alle.", 512, "left", members, Value::Null)
        .archived = None;
    w.say(COMMUNITY, JONAS, 400, t("Hallo zusammen, schön, dass ihr da seid."));
    w.supergroup(2005, false, "Radtour Sommer", "", "", 23, "left", vec![member(LENA, "owner")], Value::Null).archived = None;
    w.say(INVITED, LENA, 5000, t("Die Route steht."));

    let members = vec![member(JONAS, "owner"), member(ME, "member")];
    w.supergroup(2006, false, "Nur Text", "", "Keine Bilder, Sticker und Umfragen.", 2, "member", members, Value::Null);
    w.say(TEXT_ONLY, JONAS, 9500, t("Hier wird nur geschrieben."));
    if let Some(c) = w.chats.get_mut(&TEXT_ONLY) {
        c.raw["permissions"] = permissions(false);
        c.raw["permissions"]["can_send_basic_messages"] = json!(true);
    }

    let about = "Hier gibt es keine Anzeige.";
    w.supergroup(2007, true, "Stiller Kanal", "", about, 12, "member", Vec::new(), Value::Null);
    w.say(QUIET, QUIET, 9400, t("Alle paar Wochen ein Beitrag."));

    for channel in [NEWS, PHOTOS, QUIET] {
        if let Some(c) = w.chats.get_mut(&channel) {
            c.raw["permissions"] = permissions(false);
        }
    }
}

/// Two installed sets, one that is only reached by its link, and GIFs.
fn collection(w: &mut World) {
    const EMOJI: [&str; 12] = ["😀", "😂", "😍", "😎", "😢", "😡", "👍", "🎉", "❤", "☕", "🌲", "👋"];
    let color = |i: usize| [(40 + i * 53 % 200) as u8, (60 + i * 97 % 180) as u8, (50 + i * 31 % 190) as u8];
    let sets = [(501, "Gesichter", "tuxling_gesichter", "Webp", 130, true), (502, "Bewegt", "tuxling_bewegt", "Tgs", 12, true),
        (503, "Filmchen", STICKER_SET, "Webm", 6, false)];
    for (id, title, name, format, count, installed) in sets {
        let stickers: Vec<Value> = (0..count).map(|i| w.sticker(id, EMOJI[i % EMOJI.len()], format, color(i))).collect();
        w.collection.sets.push(json!({"@type": "stickerSet", "id": id.to_string(), "title": title, "name": name,
            "thumbnail": stickers[0]["thumbnail"], "is_owned": false, "is_installed": installed, "is_archived": false,
            "is_official": false, "sticker_type": {"@type": "stickerTypeRegular"}, "is_viewed": true, "stickers": stickers,
            "emojis": []}));
    }
    let of = |w: &World, set: usize, i: usize| w.collection.sets[set]["stickers"][i].clone();
    w.collection.recent = vec![of(w, 1, 0), of(w, 0, 3), of(w, 0, 7)];
    w.collection.favorite = vec![of(w, 0, 1), of(w, 1, 2)];
    w.collection.gifs = [Photo::Lake, Photo::Sunset, Photo::City].into_iter().map(|motif| w.gif(motif)).collect();
}

/// Enough chats for a second page.
fn small_chats(w: &mut World) {
    for i in 0..28 {
        let user = 1100 + i;
        w.private_chat(user).archived = Some(false);
        w.say(user, user, 30_000 + i * 1440, t("Frohes neues Jahr!"));
        w.say(user, ME, 29_990 + i * 1440, t("Danke, dir auch!"));
    }
}
