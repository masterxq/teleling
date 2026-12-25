// SPDX-License-Identifier: GPL-3.0-or-later
//! The sample account.

use serde_json::{json, Value};

use super::media::{Avatar, Photo};
use super::world::{formatted, marked, member, permissions, text_content, Make, Person, World, ME};

pub const MIA: i64 = 1001;
pub const LENA: i64 = 1002;
pub const ROBERT: i64 = 1003;
pub const PAPA: i64 = 1004;
const MAMA: i64 = 1005;
const JONAS: i64 = 1006;
pub const BOT: i64 = 1050;
/// A bot that was not started yet.
pub const WEATHER: i64 = 1051;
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
pub const INVITE: &str = "https://t.me/+DemoInvite";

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
    super::bots::fill(w);
    super::forums::fill(w);
    for i in 0..(more_people + more_chats) as i64 {
        let id = 100_000 + i;
        let name = FIRST[i as usize % FIRST.len()];
        w.person(Person { id, first: name, last: "Extra", username: "", phone: "", contact: i < more_people as i64,
            bio: "", picture: None });
        if i >= more_people as i64 {
            w.private_chat(id).archived = Some(false);
            w.say(id, id, 100_000 + i, t("Hello!"));
        }
    }
}

fn people(w: &mut World) {
    let person = |id, first, last, username, phone, bio, picture| Person {
        id, first, last, username, phone, contact: id != ME, bio, picture,
    };
    for p in [
        person(ME, "Alex", "Berg", "alexberg", "4915100000000", "On the road with Tuxling", Some((Avatar::Portrait, BLUE, NAVY))),
        person(MIA, "Mia", "Sommer", "miasommer", "4915100000001", "Always up for a coffee", Some((Avatar::Portrait, ROSE, WINE))),
        person(LENA, "Lena", "Vogt", "", "4915100000002", "", Some((Avatar::Sun, SAND, ROSE))),
        person(ROBERT, "Robert", "Klein", "robertklein", "4915100000003", "", None),
        person(PAPA, "Dad", "", "", "4915100000004", "", Some((Avatar::Mountains, BLUE, PINE))),
        person(MAMA, "Mum", "", "", "4915100000005", "", Some((Avatar::Leaf, LEAF, PINE))),
        person(JONAS, "Jonas", "Winter", "jonaswinter", "4915100000006", "Uphill is forward, too", Some((Avatar::Bokeh, NAVY, BLUE))),
    ] {
        w.person(p);
    }
    w.person(Person { contact: false, ..person(BOT, "Notepad", "", "merkzettel_bot", "", "Remembers what you write.", None) });
    w.person(Person { contact: false, ..person(WEATHER, "Sample weather", "", "sample_weather_bot", "", "Made-up weather.", None) });
    for bot in [BOT, WEATHER] {
        if let Some(bot) = w.users.get_mut(&bot) {
            bot["type"] = json!({"@type": "userTypeBot", "can_join_groups": false});
            bot["status"] = json!({"@type": "userStatusEmpty"});
        }
    }
    if let Some(mia) = w.users.get_mut(&MIA) {
        mia["status"] = json!({"@type": "userStatusOnline", "expires": super::world::now() + 86_400});
    }
    if let Some(lena) = w.users.get_mut(&LENA) {
        lena["status"] = json!({"@type": "userStatusRecently", "by_my_privacy_settings": false});
    }
    for (i, first) in FIRST.into_iter().enumerate() {
        w.person(person(1100 + i as i64, first, "Sample", "", "", "", None));
    }
}

fn private_chats(w: &mut World) {
    for user in [ME, MIA, LENA, ROBERT, JONAS, BOT] {
        w.private_chat(user).archived = Some(false);
    }

    w.say(ME, ME, 9000, t("Shopping: oat milk, bread, coffee"));
    let boarding = w.document("Ticket.txt", "text/plain", Make::Text("Demo ticket: departure 8:14, platform 3\n"), 42, true);
    w.say(ME, ME, 2900, boarding);

    w.say(MIA, MIA, 3010, t("Hey! Have you been to the new lake yet?"));
    w.say(MIA, ME, 3005, t("Not yet, is it worth it?"));
    let lake = w.photo(Photo::Lake, 1280, 860, "This is what it looked like yesterday", true);
    let lake = w.say(MIA, MIA, 3000, lake);
    w.react(MIA, lake, ME, "❤", true);
    let answer = w.say(MIA, ME, 2990, t("Wow. We have to go there!"));
    w.change(MIA, answer, |m| {
        m["reply_to"] = json!({"@type": "messageReplyToMessage", "chat_id": MIA, "message_id": lake, "checklist_task_id": 0,
            "poll_option_id": "", "origin_send_date": 0});
    });
    let voice = w.voice(7, true);
    w.say(MIA, MIA, 1500, voice);
    let bold = json!({"@type": "textEntityTypeBold"});
    w.say(MIA, ME, 1490, text_content(marked("Saturday 10 o'clock at the station?", "10 o'clock", bold)));
    for (i, motif) in [Photo::Forest, Photo::Sunset, Photo::Food].into_iter().enumerate() {
        let photo = w.photo(motif, 1080, 1080, if i == 0 { "A few pictures from the trip" } else { "" }, i < 2);
        let id = w.say(MIA, MIA, 200, photo);
        w.change(MIA, id, |m| m["media_album_id"] = json!("4711"));
    }
    let url = json!({"@type": "textEntityTypeUrl"});
    let mut link = text_content(marked("The map: https://www.openstreetmap.org", "https://www.openstreetmap.org", url));
    link["link_preview"] = json!({"@type": "linkPreview", "url": "https://www.openstreetmap.org",
        "display_url": "openstreetmap.org", "site_name": "OpenStreetMap", "title": "OpenStreetMap",
        "description": formatted("The free map of the world"), "author": "", "type": {"@type": "linkPreviewTypeArticle"}});
    w.say(MIA, ME, 60, link);
    let first = w.say(MIA, MIA, 12, t("Perfect, can't wait!"));
    w.say(MIA, MIA, 11, t("Will you bring the camera?"));
    w.unread_from(MIA, first);
    let id = w.next_scheduled_id();
    let tomorrow = super::world::now() + 86_400;
    let mut later = w.message(MIA, id, ME, tomorrow, t("Happy birthday! 🎂"));
    later["scheduling_state"] = json!({"@type": "messageSchedulingStateSendAtDate", "send_date": tomorrow, "repeat_period": 0});
    let mia = w.private_chat(MIA);
    mia.scheduled.insert(id, later);
    mia.raw["has_scheduled_messages"] = json!(true);

    w.say(LENA, LENA, 5000, t("Thanks for the book 📚"));
    let voice = w.voice(4, false);
    w.say(LENA, LENA, 4000, voice);
    let sticker = w.file(Make::Sticker([0xff, 0xc8, 0x3d]), "sticker.webp", 40_000, true);
    w.say(LENA, ME, 3900, json!({"@type": "messageSticker", "is_premium": false, "sticker": {"@type": "sticker",
        "id": "1", "set_id": "0", "width": 512, "height": 512, "emoji": "😊", "format": {"@type": "stickerFormatWebp"},
        "sticker": sticker}}));
    w.say(LENA, LENA, 800, json!({"@type": "messageContact", "contact": {"@type": "contact",
        "phone_number": "4915100000006", "first_name": "Jonas", "last_name": "Winter", "vcard": "", "user_id": JONAS}}));

    w.say(ROBERT, ROBERT, 700, t("Can you send me the documents?"));
    let failed = w.say(ROBERT, ME, 690, t("Sure, here they are"));
    w.change(ROBERT, failed, |m| {
        m["sending_state"] = json!({"@type": "messageSendingStateFailed", "can_retry": true, "retry_after": 0.0,
            "need_another_sender": false, "need_another_reply_quote": false, "need_drop_reply": false,
            "error": {"@type": "error", "code": 400, "message": "DEMO_FAILED"}});
    });

    w.say(JONAS, JONAS, 20_000, t("Let me know when you are back."));
    let chat = w.private_chat(JONAS);
    chat.archived = Some(true);

    super::bots::say_buttons(w);
    w.say(BOT, BOT, 6000, t("Write me something, I'll remember it."));
}

fn hikers(w: &mut World) {
    let mut members = vec![member(JONAS, "owner"), member(LENA, "admin"), member(ME, "member"), member(MIA, "member")];
    members.extend((1100..1128).map(|u| member(u, "member")));
    let photo = w.picture((Avatar::Mountains, LEAF, PINE));
    let count = members.len();
    w.supergroup(2001, false, "Hiking group", "", "Out every other Sunday.", count, "member", members, photo);
    let who = [JONAS, LENA, MIA, ME, 1100, 1105];
    let lines = [
        "Who is in on Sunday?", "Me!", "How long is the route?", "About 14 kilometres.", "Is there a café on the way?",
        "Yes, after two hours.", "Great, then I'll pack less.", "The weather should hold.", "Same meeting point?",
        "Yes, at the car park.", "I'm coming by train.",
    ];
    w.say(HIKERS, JONAS, 60_000, json!({"@type": "messageSupergroupChatCreate", "title": "Hiking group"}));
    for i in 0..130 {
        w.say(HIKERS, who[i % who.len()], 59_000 - i as i64 * 420, t(lines[i % lines.len()]));
    }
    let joined = w.say(HIKERS, 1110, 3000, service("messageChatJoinByLink"));
    let option = |text: &str, votes: i64, percent: i64| json!({"@type": "pollOption", "id": text, "text": formatted(text),
        "voter_count": votes, "vote_percentage": percent, "recent_voter_ids": [], "is_chosen": false, "is_being_chosen": false});
    w.say(HIKERS, LENA, 1000, json!({"@type": "messagePoll", "description": formatted(""), "can_add_option": false,
        "poll": {"@type": "poll", "id": "9001", "question": formatted("Where to in January?"), "options": [
            option("To the waterfall", 5, 50), option("Up to the summit", 3, 30), option("Across the heath", 2, 20)],
            "total_voter_count": 10, "recent_voter_ids": [], "can_get_voters": false, "can_see_results": true,
            "is_anonymous": true, "allows_multiple_answers": false, "allows_revoting": true, "option_order": [0, 1, 2],
            "type": {"@type": "pollTypeRegular"}, "open_period": 0, "close_date": 0, "is_closed": false}}));
    let view = w.photo(Photo::Forest, 1280, 860, "Last time", true);
    let view = w.say(HIKERS, MIA, 900, view);
    for (user, emoji) in [(LENA, "🔥"), (JONAS, "🔥"), (1100, "👍")] {
        w.react(HIKERS, view, user, emoji, true);
    }
    w.say(HIKERS, JONAS, 600, json!({"@type": "messageLocation", "location": {"@type": "location", "latitude": 47.42,
        "longitude": 10.98, "horizontal_accuracy": 0.0}}));
    let mention = json!({"@type": "textEntityTypeMention"});
    let asked = w.say(HIKERS, JONAS, 45, text_content(marked("@alexberg will you bring the map?", "@alexberg", mention)));
    w.change(HIKERS, asked, |m| m["contains_unread_mention"] = json!(true));
    w.say(HIKERS, LENA, 40, t("And the thermos, please!"));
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
    w.basic_group(3001, "Family", "", members, photo);
    w.say(FAMILY, MAMA, 40_000, json!({"@type": "messageBasicGroupChatCreate", "title": "Family", "member_user_ids": [PAPA, ME]}));
    w.say(FAMILY, MAMA, 8000, t("Are you coming for dinner on Sunday?"));
    w.say(FAMILY, ME, 7990, t("Gladly!"));
    let food = w.photo(Photo::Food, 1080, 1080, "Practising already", true);
    w.say(FAMILY, PAPA, 2000, food);
    let video = w.file(Make::Empty(12_000_000), "Garden.mp4", 12_000_000, false);
    let thumb = w.file(Make::Photo(Photo::Sunset, 320, 180), "garden.jpg", 9_000, true);
    let film = w.say(FAMILY, PAPA, 300, json!({"@type": "messageVideo", "caption": formatted("Evening in the garden"),
        "video": {"@type": "video", "duration": 34, "width": 1280, "height": 720, "file_name": "Garden.mp4",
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
    let about = "News about Tuxling";
    w.supergroup(2002, true, "Tuxling News", "tuxling_demo", about, 4210, "member", Vec::new(), photo);
    if let Some(g) = w.groups.get_mut(&NEWS) {
        g.value["verification_status"] = json!({"@type": "verificationStatus", "is_verified": true, "is_scam": false,
            "is_fake": false, "bot_verification_icon_custom_emoji_id": "0"});
    }
    w.say(NEWS, NEWS, 12_000, t("Welcome to the channel!"));
    let city = w.photo(Photo::City, 1280, 860, "The new interface is here", true);
    let post = w.say(NEWS, NEWS, 1700, city);
    w.react(NEWS, post, MIA, "🎉", true);
    let size = 3_400_000;
    let notes = w.document("Manual.pdf", "application/pdf", Make::Empty(size), size, false);
    w.say(NEWS, NEWS, 90, notes);

    let photo = w.picture((Avatar::Sun, ROSE, NAVY));
    w.supergroup(2003, true, "View-only pictures", "", "Nothing may be saved here.", 87, "member", Vec::new(), photo);
    if let Some(c) = w.chats.get_mut(&PHOTOS) {
        c.raw["has_protected_content"] = json!(true);
    }
    let sunset = w.photo(Photo::Sunset, 1280, 860, "For viewing only", true);
    w.say(PHOTOS, PHOTOS, 2500, sunset);

    let members = vec![member(JONAS, "owner")];
    w.supergroup(2004, false, "Tuxling Community", "tuxling_community", "Open to everyone.", 512, "left", members, Value::Null)
        .archived = None;
    w.say(COMMUNITY, JONAS, 400, t("Hello everyone, good to have you here."));
    w.supergroup(2005, false, "Summer bike tour", "", "", 23, "left", vec![member(LENA, "owner")], Value::Null).archived = None;
    w.say(INVITED, LENA, 5000, t("The route is set."));

    let members = vec![member(JONAS, "owner"), member(ME, "member")];
    w.supergroup(2006, false, "Text only", "", "No pictures, stickers or polls.", 2, "member", members, Value::Null);
    w.say(TEXT_ONLY, JONAS, 9500, t("Writing only in here."));
    if let Some(c) = w.chats.get_mut(&TEXT_ONLY) {
        c.raw["permissions"] = permissions(false);
        c.raw["permissions"]["can_send_basic_messages"] = json!(true);
    }

    let about = "No advert here.";
    w.supergroup(2007, true, "Quiet channel", "", about, 12, "member", Vec::new(), Value::Null);
    w.say(QUIET, QUIET, 9400, t("A post every few weeks."));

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
    let sets = [(501, "Faces", "tuxling_faces", "Webp", 130, true), (502, "Moving", "tuxling_moving", "Tgs", 12, true),
        (503, "Clips", STICKER_SET, "Webm", 6, false)];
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
        w.say(user, user, 30_000 + i * 1440, t("Happy new year!"));
        w.say(user, ME, 29_990 + i * 1440, t("Thanks, you too!"));
    }
}
