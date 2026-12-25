// SPDX-License-Identifier: GPL-3.0-or-later
pragma Singleton
import QtQuick
import org.kde.kirigami as Kirigami
import org.teleling.models

// Shared colors and sizes. The accent is Teleling's own plum, also of its icon: outgoing bubbles, buttons and counters
// use it in every color scheme, so that the app is told apart at a glance; everything else follows the Kirigami theme
// (light and dark).
QtObject {
    readonly property bool dark: Kirigami.ColorUtils.brightnessForColor(Kirigami.Theme.backgroundColor) === Kirigami.ColorUtils.Dark
    // Areas with white text or symbols on them.
    readonly property color accent: "#a62b82"
    readonly property color accentPressed: "#861f68"
    readonly property color textOnAccent: "white"
    // Text and symbols in the accent on the background of the theme.
    readonly property color accentText: dark ? "#ee8fcf" : accent
    readonly property color outgoingBubble: accent
    readonly property color outgoingText: "white"
    readonly property color outgoingSubtle: Qt.rgba(1, 1, 1, 0.78)
    readonly property real bubbleRadius: Kirigami.Units.gridUnit * 0.95
    readonly property real bubbleJoinRadius: Kirigami.Units.gridUnit * 0.25
    // Kirigami's small font may be defined in pixels only; keep a usable point size either way.
    readonly property real smallPt: Kirigami.Theme.smallFont.pointSize > 0
                                    ? Math.min(Kirigami.Theme.smallFont.pointSize, Kirigami.Theme.defaultFont.pointSize * 0.9)
                                    : Kirigami.Theme.defaultFont.pointSize * 0.85
    readonly property real touchTarget: Kirigami.Units.gridUnit * 2.5
    // Page headers: a row of touch targets with the tool bar's padding.
    readonly property real headerHeight: touchTarget + Kirigami.Units.smallSpacing * 2
    // The audio attachment that played last (only one plays at a time).
    property Item playingAudio: null
    readonly property var quickReactions: ["❤️", "👍", "👎", "😂", "😮", "😢"]

    // Length of audio or video as "m:ss", from an hour on "h:mm:ss".
    function formatDuration(ms) {
        const s = Math.max(0, Math.floor(ms / 1000));
        const m = Math.floor(s / 60);
        const ss = String(s % 60).padStart(2, "0");
        return m < 60 ? m + ":" + ss : Math.floor(m / 60) + ":" + String(m % 60).padStart(2, "0") + ":" + ss;
    }
    function incomingBubble(theme) {
        return Kirigami.ColorUtils.linearInterpolation(theme.backgroundColor, theme.textColor, 0.075);
    }
    // The accent colors of Telegram (0 to 6: red, orange, violet, green, cyan, blue, pink) as text on the background.
    function adColor(index) {
        const colors = dark ? ["#ff8a80", "#f0a860", "#b9a0ff", "#7fd070", "#5fc8d4", "#7ab8f5", "#f58fc0"]
                            : ["#c03d33", "#9c5108", "#7a4fc4", "#2d7a1f", "#1a7480", "#2a6db5", "#b0397a"];
        return colors[index] || colors[0];
    }
    function subtle(theme) {
        return Kirigami.ColorUtils.linearInterpolation(theme.backgroundColor, theme.textColor, 0.6);
    }
    // Whether a file to send is a picture (by its name; one that cannot be decoded is shown as a file).
    function isPicture(path) {
        return /\.(jpe?g|png|webp|gif|bmp|heic|heif|avif)$/i.test(path);
    }

    function isVideo(path) {
        return /\.(mp4|m4v|mov|webm|mkv|3gp|avi)$/i.test(path);
    }
    function isAudio(path) {
        return /\.(mp3|m4a|ogg|oga|opus|flac|wav|aac)$/i.test(path);
    }

    // Text of others for controls that take markup and cannot be told not to: no "<" starts a tag any more.
    function plain(text) {
        return text.replace(/</g, "<\u200b");
    }
    // Escapes text for StyledText and marks every occurrence of query (case-insensitive) in bold with the
    // given color; no links (search results).
    function highlight(text, query, color) {
        const esc = t => t.replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;");
        if (!query)
            return esc(text).replace(/\n/g, "<br>");
        const lower = text.toLowerCase(), q = query.toLowerCase();
        let out = "", pos = 0;
        for (let i = lower.indexOf(q); i >= 0; i = lower.indexOf(q, pos)) {
            out += esc(text.substring(pos, i)) + "<b><u><font color=\"" + color + "\">" + esc(text.substring(i, i + q.length)) + "</font></u></b>";
            pos = i + q.length;
        }
        return (out + esc(text.substring(pos))).replace(/\n/g, "<br>");
    }
    // Escapes text for StyledText and turns URLs into links.
    function linkify(text) {
        let s = text.replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;");
        s = s.replace(/(https?:\/\/[^\s<]+[^\s<.,;:!?)\]'"])/g, '<a href="$1">$1</a>');
        return s.replace(/\n/g, "<br>");
    }
    // StyledText of a message. mentions: [{start, length, user}], as links "mention:<user>"; styles: [{start, length,
    // style, url}] with bold, italic, strikethrough, underline, monospace, quote, link (its url), mention ("@username",
    // as link "username:<name>") and spoiler, which stays covered (a link "spoiler:") until revealed. URLs in the
    // rest become links.
    function richText(text, mentions, styles, revealed) {
        mentions = mentions || [];
        styles = styles || [];
        if (mentions.length === 0 && styles.length === 0)
            return linkify(text);
        const esc = t => t.replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;");
        const n = text.length;
        const cuts = [0, n];
        for (const r of mentions.concat(styles))
            cuts.push(Math.max(0, Math.min(n, r.start)), Math.max(0, Math.min(n, r.start + r.length)));
        const points = Array.from(new Set(cuts)).sort((a, b) => a - b);
        let out = "";
        for (let i = 0; i + 1 < points.length; ++i) {
            const a = points[i], b = points[i + 1];
            const covers = r => r.start <= a && r.start + r.length >= b;
            const mention = mentions.find(covers);
            const own = styles.filter(covers);
            const st = own.map(r => r.style);
            const target = own.find(r => r.style === "link" && r.url);
            const seg = text.substring(a, b);
            let html;
            if (st.includes("spoiler") && !revealed)
                html = '<a href="spoiler:">' + seg.replace(/\S/g, "▒") + "</a>";
            else if (mention)
                html = '<a href="mention:' + mention.user + '">' + esc(seg) + "</a>";
            else if (st.includes("mention"))
                html = '<a href="username:' + esc(seg.replace(/^@/, "")) + '">' + esc(seg) + "</a>";
            else if (target)
                html = '<a href="' + esc(target.url).replace(/"/g, "&quot;") + '">' + esc(seg) + "</a>";
            else if (st.includes("monospace"))
                html = "<tt>" + esc(seg) + "</tt>";
            else
                html = linkify(seg);
            if (st.includes("bold") || mention)
                html = "<b>" + html + "</b>";
            if (st.includes("italic") || st.includes("quote"))
                html = "<i>" + html + "</i>";
            if (st.includes("strikethrough"))
                html = "<s>" + html + "</s>";
            if (st.includes("underline"))
                html = "<u>" + html + "</u>";
            out += html;
        }
        return out.replace(/\n/g, "<br>");
    }
}
