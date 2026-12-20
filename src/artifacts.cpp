// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "artifacts.h"

#include <QHash>
#include <QJsonDocument>
#include <QLocale>
#include <QObject>
#include <QRegularExpression>
#include <QSet>
#include <QUrl>
#include <algorithm>
#include <functional>

namespace Artifacts {

namespace {

using RE = QRegularExpression;
const RE::PatternOptions I = RE::CaseInsensitiveOption | RE::UseUnicodePropertiesOption;
const RE::PatternOptions N = RE::UseUnicodePropertiesOption;

const RE &markdownImage() { static const RE r(QStringLiteral(R"re(!\[([^\]]*)\]\(([^)\s]+)\))re"), N); return r; }
const RE &markdownLink() { static const RE r(QStringLiteral(R"re(\[([^\]]+)\]\(([^)\s]+)\))re"), N); return r; }
// A URL stops at Markdown punctuation (`code`, **bold**, a link's "]").
const RE &urlRe() { static const RE r(QStringLiteral(R"re(https?://[^\s<>"'`)\]*\\]+)re"), N); return r; }
const RE &pathRe() {
    static const RE r(QStringLiteral(R"re((^|[\s("'`])((?:/|~[\\/]|\.\.?[\\/]|\\\\)[^\s"'`<>]+(?:\.[a-z0-9]{1,8})?))re"), I);
    return r;
}
const RE &windowsPathRe() {
    static const RE r(QStringLiteral(R"re((^|[\s("'`])([A-Za-z]:[\\/][^\s"'`<>]+(?:\.[a-z0-9]{1,8})?))re"), I);
    return r;
}
const RE &imageExt() { static const RE r(QStringLiteral(R"re(\.(?:png|jpe?g|gif|webp|svg|bmp)(?:\?.*)?$)re"), I); return r; }
const RE &fileExt() {
    static const RE r(QStringLiteral(R"re(\.(?:png|jpe?g|gif|webp|svg|bmp|pdf|txt|json|md|csv|xlsx?|docx?|pptx?|html|zip|tar|gz|avi|flac|m4a|mkv|mp3|ogg|opus|wav|webm|mp4|mov)(?:\?.*)?$)re"), I);
    return r;
}
const RE &producerTool() {
    static const RE r(QStringLiteral(R"re((?:^|_)(?:creat(?:e|ion)|download|export|generat(?:e|ion)|render|save|speech|tts|write)(?:_|$))re"), I);
    return r;
}
const RE &strongKey() {
    static const RE r(QStringLiteral(R"re(^(?:artifact_(?:file|image|path|url)|files?_(?:created|modified|written)|generated_(?:file|image|path|url)|media_tag|output_(?:file|path|url)|result_(?:file|path|url)|saved_to|screenshot_path)$)re"), I);
    return r;
}
const RE &producerKey() {
    static const RE r(QStringLiteral(R"re(^(?:artifact(?:s|_(?:file|image|path|url))?|attachment(?:s|_(?:file|image|path|url))?|download(?:s|_(?:file|path|url))?|(?:audio|image|video)(?:_(?:file|path|url))?|file_path|local_path|media(?:_(?:file|path|url))?|path)$)re"), I);
    return r;
}
const RE &shellOutputKey() { static const RE r(QStringLiteral(R"re(^(?:output|stdout|path)$)re"), I); return r; }
const RE &screenshotPath() { static const RE r(QStringLiteral(R"re(Screenshot path:\s*([^\r\n<>]+))re"), I); return r; }
const RE &artifactFilePath() { static const RE r(QStringLiteral(R"re(^(?:file:|/|[~.][\\/]|\.\.[\\/]|[a-z]:[\\/]|\\\\))re"), I); return r; }

const RE &mediaTag() {
    static const RE r = [] {
        QStringList exts{"png", "jpg", "jpeg", "gif", "webp", "bmp", "tiff", "svg", "mp4", "mov", "avi", "mkv", "webm", "3gp",
                         "mp3", "m2a", "wav", "ogg", "opus", "m4a", "flac", "pdf", "docx", "doc", "odt", "rtf", "txt", "md",
                         "epub", "xlsx", "xls", "ods", "csv", "tsv", "json", "xml", "yaml", "yml", "kmz", "kml", "geojson",
                         "gpx", "pptx", "ppt", "odp", "key", "zip", "tar", "gz", "tgz", "bz2", "xz", "7z", "rar", "apk",
                         "ipa", "html", "htm"};
        std::stable_sort(exts.begin(), exts.end(), [](const QString &a, const QString &b) { return a.size() > b.size(); });
        const QString anchored = QStringLiteral(R"re((?:~/|/|[A-Za-z]:[/\\])\S+?(?:[^\S\n]+\S+?)*?\.(?:)re") + exts.join('|')
                                 + QStringLiteral(R"re()(?=[\s`"'*_,;:)\]}]|MEDIA:|$))re");
        return RE(QStringLiteral(R"re([`"']?MEDIA:\s*(`[^`\n]+`|"[^"\n]+"|'[^'\n]+'|)re") + anchored
                      + QStringLiteral(R"re(|[^\s`"]+)[`"']?)re"),
                  N);
    }();
    return r;
}

bool isQuote(QChar c) { return c == u'"' || c == u'\'' || c == u'`'; }

bool startsHttp(const QString &v) { return v.startsWith(u"http://") || v.startsWith(u"https://"); }

bool isWindowsPath(const QString &v) {
    static const RE drive(QStringLiteral(R"re(^[A-Za-z]:[\\/])re"));
    return drive.match(v).hasMatch() || v.startsWith(QStringLiteral("\\\\"));
}

// A web or file address with a scheme of its own.
QUrl webUrl(const QString &value) {
    static const RE scheme(QStringLiteral("^[A-Za-z][A-Za-z0-9+.-]*:"));
    if (!scheme.match(value).hasMatch())
        return {};
    const QUrl url(value, QUrl::StrictMode);
    if (url.isValid())
        return url;
    const QUrl loose(value);
    return loose.isValid() ? loose : QUrl();
}

QString urlPath(const QUrl &url) { return url.path(QUrl::FullyDecoded); }

QString pathForFiltering(const QString &value) {
    static const RE scheme(QStringLiteral(R"re(^(?:https?|file)://)re"), I);
    if (scheme.match(value).hasMatch()) {
        const QUrl url = webUrl(value);
        if (url.isValid())
            return urlPath(url).toLower();
    }
    QString out = value;
    out.replace(QLatin1Char('\\'), QLatin1Char('/'));
    return out.toLower();
}

bool pythonPackageDownload(const QString &value) {
    static const RE cache(QStringLiteral(R"re(/(?:\.cache/pip|library/caches/pip|appdata/local/pip/cache)/)re"));
    static const RE wheel(QStringLiteral(R"re(\.whl(?:\.metadata)?$)re"));
    static const RE dist(QStringLiteral(R"re(/packages/.+\.(?:tar\.gz|tar\.bz2|zip|egg)(?:\.metadata)?$)re"));
    const QString path = pathForFiltering(value);
    return cache.match(path).hasMatch() || wheel.match(path).hasMatch() || (startsHttp(value) && dist.match(path).hasMatch());
}

QString percentDecode(const QString &s) {
    if (!s.contains(QLatin1Char('%')))
        return s;
    return QUrl::fromPercentEncoding(s.toUtf8());
}

QString decodeMediaHref(const QString &value) {
    QString destination = value.startsWith(u"#media:") ? percentDecode(value.mid(7)) : value;
    // A sandbox: link names a file on the bot's machine: "sandbox:/mnt/data/x" or "sandbox:///mnt/data/x".
    if (destination.startsWith(QLatin1String("sandbox:"), Qt::CaseInsensitive)) {
        QString path = destination.mid(8);
        if (path.startsWith(QStringLiteral("///")))
            path = path.mid(2);
        else if (path.startsWith(QStringLiteral("//")))
            return {}; // a host isn't a file
        if (!path.startsWith(QLatin1Char('/')))
            return {};
        return percentDecode(path);
    }
    return destination;
}

QString unquoteMediaValue(const QString &value) {
    static const RE marks(QStringLiteral(R"re([`"'*_]{1,3}$)re"));
    QString trimmed = value.trimmed();
    if (trimmed.size() >= 2 && isQuote(trimmed.front()) && trimmed.front() == trimmed.back())
        return trimmed.mid(1, trimmed.size() - 2);
    return trimmed.remove(marks);
}

bool plausibleMediaPath(const QString &value) {
    static const RE dot(QStringLiteral(R"re(\.[^.])re"));
    return value.contains(QLatin1Char('/')) || value.contains(QLatin1Char('\\')) || dot.match(value).hasMatch();
}

QString hostedUrl(const QString &value) {
    static const RE hosted(QStringLiteral(R"re(^//(?:[a-z0-9](?:[a-z0-9-]*[a-z0-9])?\.)+[a-z]{2,}(?::\d+)?/)re"), I);
    return hosted.match(value).hasMatch() ? QStringLiteral("https:") + value : value;
}

QStringList candidates(const QString &value, const Session &session) {
    QStringList out;
    for (const QString &part : splitValue(value)) {
        const QString v = hostedUrl(part);
        if (!(session.lacksCwd() && relativePath(v)))
            out << v;
    }
    return out;
}

QString urlFileLabel(const QString &value) {
    static const RE fileName(QStringLiteral(R"re(^[^\\/]+\.[A-Za-z][A-Za-z0-9]{0,7}$)re"));
    const QUrl url = webUrl(value);
    if (!url.isValid())
        return {};
    const QStringList parts = urlPath(url).split(QLatin1Char('/'), Qt::SkipEmptyParts);
    const QString name = parts.isEmpty() ? QString() : parts.last();
    return fileName.match(name).hasMatch() ? name : QString();
}

const QSet<QString> &ccTlds() {
    static const QSet<QString> set = [] {
        const QString all = QStringLiteral(
            "ac ad ae af ag ai al am ao aq ar as at au aw ax az ba bb bd be bf bg bh bi bj bm bn bo bq br bs bt bw by bz "
            "ca cc cd cf cg ch ci ck cl cm cn co cr cu cv cw cx cy cz de dj dk dm do dz ec ee eg er es et eu fi fj fk fm fo fr ga gb gd ge gf gg "
            "gh gi gl gm gn gp gq gr gs gt gu gw gy hk hm hn hr ht hu id ie il im in io iq ir is it je jm jo jp ke kg kh ki km kn kp kr kw ky kz "
            "la lb lc li lk lr ls lt lu lv ly ma mc md me mg mh mk ml mm mn mo mp mq mr ms mt mu mv mw mx my mz na nc ne nf ng ni nl no np nr nu "
            "nz om pa pe pf pg ph pk pl pm pn pr ps pt pw py qa re ro rs ru rw sa sb sc sd se sg sh si sk sl sm sn so sr ss st su sv sx sy sz tc "
            "td tf tg th tj tk tl tm tn to tr tt tv tw tz ua ug uk us uy uz va vc ve vg vi vn vu wf ws ye yt za zm zw ai");
        const QStringList list = all.split(QLatin1Char(' '), Qt::SkipEmptyParts);
        return QSet<QString>(list.begin(), list.end());
    }();
    return set;
}

// "..." inside a URL elides it, except a git compare range inside one path segment.
bool elided(const QString &raw) {
    if (!raw.contains(QStringLiteral("...")))
        return false;
    static const RE parts(QStringLiteral(R"re(^([a-z][a-z0-9+.-]*://[^/?#]*)([^?#]*)(.*)$)re"), I);
    static const RE range(QStringLiteral(R"re(^[\w.-]*\w\.{3}\w[\w.-]*$)re"));
    const auto m = parts.match(raw);
    if (!m.hasMatch())
        return true;
    if (m.captured(1).contains(QStringLiteral("...")) || m.captured(3).contains(QStringLiteral("...")))
        return true;
    for (const QString &segment : m.captured(2).split(QLatin1Char('/')))
        if (segment.contains(QStringLiteral("...")) && !range.match(segment).hasMatch())
            return true;
    return false;
}

QString cleanSlug(const QString &segment) {
    static const RE a(QStringLiteral(R"re(\.a\d+\..*$)re"), I);
    static const RE ext(QStringLiteral(R"re(\.(?:html?|php|aspx?)$)re"), I);
    static const RE tail(QStringLiteral(R"re((?:[-_.](?:[a-z]{1,3}\d{2,}|i\d{2,}))+$)re"), I);
    static const RE dashes(QStringLiteral("[_-]+"));
    static const RE spaces(QStringLiteral(R"re(\s+)re"));
    QString s = percentDecode(segment);
    s.replace(a, QString()).replace(ext, QString()).replace(tail, QString()).replace(dashes, QStringLiteral(" "));
    return s.replace(spaces, QStringLiteral(" ")).trimmed();
}

QString hostPathLabel(const QString &value) {
    const QUrl url = webUrl(value);
    if (!url.isValid() || url.host().isEmpty())
        return value;
    QString host = url.host();
    if (host.startsWith(u"www."))
        host = host.mid(4);
    QString path = urlPath(url);
    if (path == u"/")
        path.clear();
    if (path.endsWith(QLatin1Char('/')))
        path.chop(1);
    return host + path;
}

QString slugTitleLabel(const QString &value) {
    static const RE letter(QStringLiteral("[a-z]"), I);
    static const RE codeLike(QStringLiteral(R"re(^(?:[a-z]{1,3}\d+|\d+)$)re"), I);
    static const RE wordStart(QStringLiteral(R"re(\b[a-z])re"));
    const QUrl url = webUrl(value);
    if (!url.isValid())
        return value;
    QStringList segments = url.path(QUrl::FullyEncoded).split(QLatin1Char('/'), Qt::SkipEmptyParts);
    std::reverse(segments.begin(), segments.end());
    for (const QString &segment : std::as_const(segments)) {
        const QString cleaned = cleanSlug(segment);
        if (cleaned.isEmpty() || !letter.match(cleaned).hasMatch())
            continue;
        if (codeLike.match(QString(cleaned).remove(QLatin1Char(' '))).hasMatch())
            continue;
        bool digit = false, upper = false;
        for (const QChar c : cleaned) {
            digit |= c.isDigit();
            upper |= c.isUpper();
        }
        const bool identifier = digit || upper || cleaned.contains(QLatin1Char('.'));
        QString label = cleaned;
        if (!(identifier && !cleaned.contains(QLatin1Char(' ')))) {
            auto it = wordStart.globalMatch(cleaned);
            while (it.hasNext()) {
                const auto m = it.next();
                label[m.capturedStart()] = label[m.capturedStart()].toUpper();
            }
        }
        if (label.size() >= 4)
            return label;
    }
    return hostPathLabel(value);
}

QString messageText(const QJsonObject &message) {
    for (const char *key : {"content", "text", "context"}) {
        const QJsonValue v = message.value(QLatin1String(key));
        if (v.isString() && !v.toString().trimmed().isEmpty())
            return v.toString();
    }
    return {};
}

double normalizeTimestamp(double v) {
    if (!(v > 0) || !std::isfinite(v))
        return 0;
    return v < 10000000000.0 ? v * 1000 : v;
}

double number(const QJsonValue &v) {
    if (v.isDouble())
        return v.toDouble();
    if (v.isString()) {
        bool ok = false;
        const double d = v.toString().toDouble(&ok);
        if (ok)
            return d;
        const QDateTime when = QDateTime::fromString(v.toString(), Qt::ISODateWithMs);
        if (when.isValid())
            return when.toMSecsSinceEpoch() / 1000.0;
    }
    return 0;
}

QString untrustedPayload(const QString &value) {
    static const RE open(QStringLiteral(R"re(^<untrusted_tool_result\b[^>]*>\s*)re"));
    const QString trimmed = value.trimmed();
    const auto m = open.match(trimmed);
    if (!m.hasMatch())
        return {};
    const qsizetype close = trimmed.lastIndexOf(QStringLiteral("</untrusted_tool_result>"));
    if (close < 0 || close <= m.capturedLength())
        return {};
    const QString wrapped = trimmed.mid(m.capturedLength(), close - m.capturedLength()).trimmed();
    const qsizetype blank = wrapped.indexOf(QStringLiteral("\n\n"));
    return blank >= 0 ? wrapped.mid(blank + 2).trimmed() : wrapped;
}

QList<QJsonValue> toolPayloads(const QString &text) {
    QList<QJsonValue> out;
    for (const QString &candidate : {text, untrustedPayload(text)}) {
        if (candidate.trimmed().isEmpty())
            continue;
        QJsonParseError error;
        const QJsonDocument doc = QJsonDocument::fromJson(candidate.toUtf8(), &error);
        if (error.error != QJsonParseError::NoError)
            continue;
        out.append(doc.isArray() ? QJsonValue(doc.array()) : QJsonValue(doc.object()));
    }
    return out;
}

void collectStrings(const QJsonValue &value, const QString &keyPath, const std::function<void(const QString &, const QString &)> &f) {
    if (value.isString()) {
        f(value.toString(), keyPath);
    } else if (value.isArray()) {
        const QJsonArray a = value.toArray();
        for (int i = 0; i < a.size(); ++i)
            collectStrings(a.at(i), keyPath + QLatin1Char('.') + QString::number(i), f);
    } else if (value.isObject()) {
        const QJsonObject o = value.toObject();
        QStringList keys = o.keys();
        std::sort(keys.begin(), keys.end());
        for (const QString &key : std::as_const(keys))
            if (!o.value(key).isNull())
                collectStrings(o.value(key), keyPath.isEmpty() ? key : keyPath + QLatin1Char('.') + key, f);
    }
}

using Push = std::function<void(const QString &raw, bool explicitly)>;

void collectFromText(const QString &text, const Push &push) {
    static const RE trailingMarks(QStringLiteral(R"re([.,;:!?*_~`]+$)re"));
    for (const QString &value : mediaTagValues(text))
        push(unquoteMediaValue(value), true);
    // The desktop app's inline page (`::preview{file="…"}`) is a file the reply hands over too.
    for (const QString &line : text.split(QLatin1Char('\n'))) {
        const QString page = previewPath(line);
        if (!page.isEmpty())
            push(page, true);
    }
    for (auto it = markdownImage().globalMatch(text); it.hasNext();)
        push(it.next().captured(2), false);
    for (auto it = markdownLink().globalMatch(text); it.hasNext();) {
        const auto m = it.next();
        if (m.capturedStart() > 0 && text.at(m.capturedStart() - 1) == u'!')
            continue;
        const QString value = decodeMediaHref(m.captured(2));
        if (looksLikeArtifact(value))
            push(value, false);
    }
    for (auto it = urlRe().globalMatch(text); it.hasNext();) {
        const auto m = it.next();
        const QString raw = m.captured(0);
        const qsizetype end = m.capturedEnd();
        const QString next = end < text.size() ? text.mid(end, 1) : QString();
        if (urlCutOff(raw, next))
            continue;
        const QString value = QString(raw).remove(trailingMarks);
        if (looksLikeArtifact(value))
            push(value, false);
    }
    for (auto it = pathRe().globalMatch(text); it.hasNext();)
        push(it.next().captured(2), false);
    for (auto it = windowsPathRe().globalMatch(text); it.hasNext();)
        push(it.next().captured(2), false);
}

// The values in what a shell printed that are on the machine: every web address and inline picture dropped.
QStringList localValues(const QString &raw) {
    static const RE webOrData(QStringLiteral(R"re(^(?:https?:|data:))re"), I);
    QStringList out;
    for (const QString &v : splitValue(normalizeValue(decodeMediaHref(raw)))) {
        const QString value = hostedUrl(normalizeValue(v));
        if (!webOrData.match(value).hasMatch())
            out << value;
    }
    return out;
}

bool matchesIn(const RE &re, const QString &value) { return re.match(value).hasMatch(); }

QString slashed(QString value) { return value.replace(QLatin1Char('\\'), QLatin1Char('/')); }

// A file in a bot's own working folder under `.hermes` (state, …_state) is its bookkeeping.
bool botStateFile(const QString &value) {
    static const RE re(QStringLiteral(R"re((?:^|/)\.hermes/(?:[^/]+/)*?(?:state|[^/]+_state)/)re"), I);
    return isArtifactFilePath(value) && matchesIn(re, slashed(value));
}

// A bot's own working pictures count only when handed over.
bool workingPicture(const QString &value) {
    static const RE re(QStringLiteral(R"re((?:^|/)\.hermes/(?:[^/]+/)*?cache/(?:images|screenshots)/|/\.config/browser-harness/tmp/|(?:^|/)(?:computer_use|browser_screenshot)_[0-9a-f]+\.(?:png|jpe?g|webp)$)re"), I);
    return isArtifactFilePath(value) && matchesIn(re, slashed(value));
}

// An email's inline pictures saved one part at a time are the mail.
bool savedEmailPart(const QString &value) {
    static const RE re(QStringLiteral(R"re((?:^|/)[^/]*email[_-]?evidence[^/]*/|(?:^|/)[^/]*(?:mail|icloud|inbox|outlook|mime|eml)[^/]*/(?:[^/]+/)*part-\d+(?:\.\d+)*\.(?:png|jpe?g|gif|webp|bmp|svg)$|(?:^|/)image0\d\d\.(?:png|jpe?g|gif)$)re"), I);
    return matchesIn(re, pathForFiltering(value));
}

// A site's own icons and a weather feed's pictures are page furniture.
bool webIcon(const QString &value) {
    static const RE re(QStringLiteral(R"re((?:^|/)(?:favicon|apple-touch-icon|android-chrome|mstile|safari-pinned-tab)[^/]*\.(?:png|ico|svg|jpe?g|gif|webp)$|/weather/(?:[^/]+/)*(?:\d+x\d+|icons?)/|/onebox/weather/|/img/wn?/\d+[dn](?:@\dx)?\.png$|(?:^|/)wsymbols?\d*_|(?:^|/)weather[-_]?icons?/|/icons?/weather/)re"), I);
    return matchesIn(re, pathForFiltering(value));
}

bool schemelessWebAddress(const QString &value) {
    static const RE escaped(QStringLiteral(R"re(\\+/)re"));
    return QString(value).replace(escaped, QStringLiteral("/")).startsWith(QStringLiteral("//"));
}

// Hermes's context-compaction handoff retells earlier turns; it hands nothing over.
bool compactionSummary(const QJsonObject &message) {
    static const RE head(QStringLiteral(R"re(^\s*\[(?:CONTEXT COMPACTION|CONTEXT SUMMARY\]:|PRIOR CONTEXT\b))re"));
    if (message.value("_compressed_summary").toBool())
        return true;
    return matchesIn(head, messageText(message).left(300));
}

void collectFromMessage(const QJsonObject &message, const Push &pushAny) {
    const QString role = message.value("role").toString();
    const QString text = messageText(message);
    if (role == u"assistant") {
        if (!text.isEmpty())
            collectFromText(text, pushAny);
        return;
    }
    if (role != u"tool")
        return;
    QString name = message.value("tool_name").toString();
    if (name.isEmpty())
        name = message.value("name").toString();
    name = name.trimmed().toLower();
    static const RE looking(QStringLiteral("^(?:computer_use|browser_[a-z_]+|vision_analyze)$"));
    const bool producer = matchesIn(producerTool(), name) || name.startsWith(u"bfl_flux3_");
    const bool terminal = name == u"terminal";
    const bool isLooking = matchesIn(looking, name);
    const Push push = [&](const QString &raw, bool explicitly) {
        if (explicitly && !terminal) {
            pushAny(raw, true);
            return;
        }
        if (isLooking)
            return;
        if (!terminal) {
            pushAny(raw, false);
            return;
        }
        for (const QString &value : localValues(raw))
            if (kindOf(value) != Kind::Image)
                pushAny(value, false);
    };
    QList<QJsonValue> payloads = toolPayloads(text);
    // A tool that failed made nothing.
    for (const QJsonValue &p : std::as_const(payloads))
        if (p.isObject() && p.toObject().value("success").isBool() && !p.toObject().value("success").toBool())
            return;
    if (!text.isEmpty() && (producer || terminal))
        collectFromText(text, push);
    if (name == u"browser_vision" && !text.isEmpty())
        for (auto it = screenshotPath().globalMatch(text); it.hasNext();)
            push(it.next().captured(1), false);
    const QJsonValue content = message.value("content");
    if (content.isObject()) {
        const QJsonObject o = content.toObject();
        payloads.append(o.value("_multimodal").toBool() ? o.value("meta") : QJsonValue(o));
    } else if (content.isArray()) {
        payloads.append(content);
    }
    for (const QJsonValue &parsed : std::as_const(payloads)) {
        collectStrings(parsed, QStringLiteral("tool_result"), [&](const QString &value, const QString &keyPath) {
            bool shellOutput = false, explicitKey = false;
            for (const QString &segment : keyPath.split(QLatin1Char('.'), Qt::SkipEmptyParts)) {
                bool numeric = false;
                segment.toInt(&numeric);
                if (numeric)
                    continue;
                shellOutput |= terminal && matchesIn(shellOutputKey(), segment);
                explicitKey |= matchesIn(strongKey(), segment) || (producer && matchesIn(producerKey(), segment));
            }
            if (!shellOutput && !explicitKey)
                return;
            if (shellOutput) {
                if (!value.isEmpty())
                    collectFromText(value, push);
                return;
            }
            for (const QString &media : mediaTagValues(value))
                push(unquoteMediaValue(media), true);
            const QString normalized = normalizeValue(decodeMediaHref(value));
            if (!normalized.isEmpty() && looksLikeArtifact(normalized))
                push(normalized, false);
        });
    }
}

} // namespace

QString kindName(Kind kind) {
    switch (kind) {
    case Kind::Image: return QStringLiteral("image");
    case Kind::File: return QStringLiteral("file");
    case Kind::Link: return QStringLiteral("link");
    }
    return {};
}

QString Session::displayTitle() const {
    if (!title.trimmed().isEmpty())
        return title.trimmed();
    if (!preview.trimmed().isEmpty())
        return preview.trimmed();
    return QObject::tr("Untitled session");
}

Session sessionFromJson(const QJsonObject &row, const QString &listedProfile) {
    Session s;
    s.id = row.value("id").toString(row.value("session_id").toString());
    s.profile = row.value("profile").toString();
    if (s.profile.isEmpty())
        s.profile = listedProfile.isEmpty() ? QStringLiteral("default") : listedProfile;
    s.title = row.value("title").toString();
    s.preview = row.value("preview").toString();
    s.lastActive = number(row.value("last_active"));
    s.startedAt = number(row.value("started_at"));
    s.messageCount = row.value("message_count").toInt();
    s.hasCwd = row.contains("cwd") && !row.value("cwd").isNull();
    s.cwd = row.value("cwd").toString();
    return s;
}

bool isArtifactFilePath(const QString &value) { return matchesIn(artifactFilePath(), value); }

bool relativePath(const QString &value) {
    static const RE windows(QStringLiteral(R"re(^(?:[A-Za-z]:[\\/]|\\\\))re"));
    static const RE rooted(QStringLiteral(R"re(^(?:[a-z][a-z0-9+.-]*:|/|~))re"), I);
    return !matchesIn(windows, value) && !matchesIn(rooted, value);
}

bool looksLikeArtifact(const QString &value, bool explicitly) {
    if (!explicitly && pythonPackageDownload(value))
        return false;
    if (startsHttp(value) || value.startsWith(u"data:image/"))
        return true;
    if (!isArtifactFilePath(value))
        return false;
    if (explicitly)
        return true;
    return matchesIn(imageExt(), value) || matchesIn(fileExt(), value);
}

QString normalizeValue(const QString &value) {
    static const RE ticks(QStringLiteral(R"re([`*]+$)re"));
    static const RE punct(QStringLiteral(R"re([),.;]+$)re"));
    QString trimmed = value.trimmed();
    for (int i = 0; i < 3; ++i) {
        if (trimmed.size() < 2 || !isQuote(trimmed.front()) || trimmed.front() != trimmed.back())
            break;
        trimmed = trimmed.mid(1, trimmed.size() - 2).trimmed();
    }
    trimmed.remove(ticks);
    return trimmed.remove(punct);
}

QStringList mediaTagValues(const QString &text) {
    QStringList out;
    static const QString sentence = QStringLiteral(".,;:!?");
    for (auto it = mediaTag().globalMatch(text); it.hasNext();) {
        const QString value = it.next().captured(1);
        QString path = value.trimmed();
        if (path.size() >= 2 && isQuote(path.front()) && path.front() == path.back())
            path = path.mid(1, path.size() - 2);
        else if (!path.isEmpty() && (path.back() == u'`' || path.back() == u'"'))
            path.chop(1);
        qsizetype end = path.size();
        while (end > 0 && sentence.contains(path.at(end - 1))) {
            if (!plausibleMediaPath(path.left(end - 1)))
                break;
            --end;
        }
        const qsizetype punctuation = path.size() - end;
        if (!plausibleMediaPath(path.left(end)))
            continue;
        out << (punctuation > 0 ? value.left(std::max<qsizetype>(0, value.size() - punctuation)) : value);
    }
    return out;
}

QStringList splitValue(const QString &value) {
    static const RE pathWord(QStringLiteral(R"re(^(?:[a-z][a-z0-9+.-]*://|/|~[\\/]|\.\.?[\\/]|data:))re"), I);
    static const RE windows(QStringLiteral(R"re(^(?:[A-Za-z]:[\\/]|\\\\))re"));
    static const RE data(QStringLiteral("^data:"), I);
    static const RE lineSplit(QStringLiteral(R"re(\\[nrt]|[\r\n]+)re"));
    const QString trimmed = value.trimmed();
    if (trimmed.isEmpty())
        return {};
    if (matchesIn(data, trimmed))
        return {trimmed};
    const QStringList lines = matchesIn(windows, trimmed) ? QStringList{trimmed} : trimmed.split(lineSplit);
    QStringList out;
    for (const QString &line : lines) {
        const QString text = line.trimmed();
        if (text.isEmpty())
            continue;
        const QStringList words = text.split(QRegularExpression(QStringLiteral(R"re(\s+)re")), Qt::SkipEmptyParts);
        bool allPaths = words.size() > 1;
        for (const QString &word : words)
            allPaths &= matchesIn(pathWord, word);
        if (allPaths)
            out += words;
        else
            out << text;
    }
    return out;
}

bool urlCutOff(const QString &raw, const QString &next) {
    static const RE cutEnd(QStringLiteral(R"re(\.{2,}$|…)re"));
    static const RE trailing(QStringLiteral(R"re([.,;:!?*_~`…]+$)re"));
    static const RE ipv4(QStringLiteral(R"re(^\d{1,3}(?:\.\d{1,3}){3}$)re"));
    static const RE letters(QStringLiteral("^[a-z]+$"), I);
    if (matchesIn(cutEnd, raw) || next == u"…" || elided(raw))
        return true;
    const QUrl url = webUrl(QString(raw).remove(trailing));
    if (!url.isValid() || url.host().isEmpty())
        return true;
    const QString host = url.host();
    if (!host.contains(QLatin1Char('.')) || matchesIn(ipv4, host) || host.startsWith(QLatin1Char('[')))
        return false;
    const QString tld = host.split(QLatin1Char('.')).last();
    if (tld.startsWith(QLatin1String("xn--"), Qt::CaseInsensitive))
        return false;
    if (!matchesIn(letters, tld) || tld.size() < 2)
        return true;
    return tld.size() == 2 && !ccTlds().contains(tld.toLower());
}

bool isJunk(const QString &value) {
    static const RE http(QStringLiteral("^https?://"), I);
    if (!matchesIn(http, value))
        return false;
    const QUrl url = webUrl(value);
    if (!url.isValid() || url.host().isEmpty())
        return false;
    QString host = url.host().toLower();
    if (host.startsWith(u"www."))
        host = host.mid(4);
    const QString rest = urlPath(url).toLower() + (url.hasQuery() && !url.query().isEmpty() ? QStringLiteral("?") + url.query().toLower() : QString());
    struct Rule {
        QStringList hosts;
        const RE *path = nullptr;
        const RE *keep = nullptr;
    };
    static const RE socialKeep(QStringLiteral(R"re(^/(?:(?:[^/]+/)+status/\d|(?:p|reels?|tv|shorts|live|embed)/[^/?]+|watch/?\?(?:[^#]*&)?v=|playlist\?|@[^/]+/video/\d|(?:[^/]+/)?(?:posts|videos)/[^/?]+|feed/update/|pulse/|events/\d|jobs/view/|photo|permalink|story\.php|groups/[^/]+/(?:posts|permalink)/|adsmanager/|business/|ads/manager/))re"));
    static const RE unsubscribe(QStringLiteral(R"re(unsubscribe|\bunsub\b|opt[-_]?out|(?:e-?mail|subscription)s?[-_]?(?:preferences?|prefs|cent(?:er|re))|manage[-_]?(?:subscriptions?|preferences|prefs)|preference[-_]?cent(?:er|re))re"));
    static const RE proxy(QStringLiteral(R"re(^/(?:meips|proxy)/)re"));
    static const RE pixel(QStringLiteral(R"re((?:^|/)(?:opens?|pixel|beacon)(?:\.[a-z]{2,4})?(?:/|\?|$)|(?:^|/)(?:track|trk|tracking)(?:/(?:open|click)|\.(?:gif|png|php|aspx?))|(?:^|/)ls/click|(?:^|[/_-])(?:1x1|spacer|transparent|blank)\.(?:gif|png)(?:\?|$)|/1x1(?:/|\?|$))re"));
    static const QList<Rule> rules{
        {{"tiktok.com", "instagram.com", "facebook.com", "linkedin.com", "x.com", "twitter.com", "youtube.com"}, nullptr, &socialKeep},
        {{}, &unsubscribe, nullptr},
        {{"list-manage.com", "mailchi.mp", "mcusercontent.com", "campaign-archive.com", "mail.beehiiv.com", "media.beehiiv.com",
          "sendgrid.net", "klclick.com", "klclick1.com", "klclick2.com", "klclick3.com", "trk.klaviyo.com", "ctrk.klaviyo.com",
          "klaviyomail.com", "hubspotlinks.com", "hubspotemail.net", "track.hubspot.com", "mandrillapp.com", "mailgun.org",
          "mailgun.net", "sparkmailapp.com", "cdninstagram.com", "fbcdn.net"}, nullptr, nullptr},
        {{"googleusercontent.com"}, &proxy, nullptr},
        {{}, &pixel, nullptr},
    };
    for (const Rule &rule : rules) {
        bool hostOk = rule.hosts.isEmpty();
        for (const QString &h : rule.hosts)
            hostOk |= host == h || host.endsWith(QLatin1Char('.') + h);
        if (hostOk && (!rule.path || matchesIn(*rule.path, rest)) && !(rule.keep && matchesIn(*rule.keep, rest)))
            return true;
    }
    return false;
}

QString previewPath(const QString &line) {
    static const RE directive(QStringLiteral(R"re(^\s*::preview\{([^}\n]*)\}\s*$)re"));
    static const RE file(QStringLiteral(R"re((?:^|\s)(?:file|src|path)\s*=\s*(?:"([^"\n]+)"|'([^'\n]+)'|(\S+)))re"));
    if (!line.contains(QStringLiteral("::preview{")))
        return {};
    const auto m = directive.match(line);
    if (!m.hasMatch())
        return {};
    const auto f = file.match(m.captured(1));
    if (!f.hasMatch())
        return {};
    for (int i = 1; i <= 3; ++i) {
        if (f.capturedStart(i) < 0)
            continue;
        QString path = f.captured(i);
        while (!path.isEmpty() && (path.front() == u' ' || path.front() == u'\t'))
            path.remove(0, 1);
        while (!path.isEmpty() && (path.back() == u' ' || path.back() == u'\t'))
            path.chop(1);
        return plausibleMediaPath(path) ? path : QString();
    }
    return {};
}

Kind kindOf(const QString &value) {
    if (value.startsWith(u"data:image/") || matchesIn(imageExt(), value))
        return Kind::Image;
    if (isArtifactFilePath(value))
        return Kind::File;
    return Kind::Link;
}

QString label(const QString &value, Kind kind) {
    if (value.startsWith(u"data:"))
        return QObject::tr("Image");
    if (kind == Kind::Link) {
        const QString file = urlFileLabel(value);
        return file.isEmpty() ? slugTitleLabel(value) : file;
    }
    if (startsHttp(value)) {
        const QString file = urlFileLabel(value);
        if (!file.isEmpty())
            return file;
        const QUrl url = webUrl(value);
        const QStringList parts = urlPath(url).split(QLatin1Char('/'), Qt::SkipEmptyParts);
        return parts.isEmpty() ? value : parts.last();
    }
    QString path = value;
    if (path.startsWith(u"file://")) {
        const QUrl url = webUrl(path);
        if (url.isValid())
            path = urlPath(url);
    }
    const QStringList parts = path.split(QRegularExpression(QStringLiteral(R"re([/\\])re")), Qt::SkipEmptyParts);
    return parts.isEmpty() ? value : parts.last();
}

QString href(const QString &value) {
    if (startsHttp(value) || value.startsWith(u"data:") || value.startsWith(u"file://"))
        return value;
    if (value.startsWith(QLatin1Char('/')) || isWindowsPath(value)) {
        QString v = value;
        v.replace(QLatin1Char('%'), QStringLiteral("%25")).replace(QLatin1Char('#'), QStringLiteral("%23")).replace(QLatin1Char('?'), QStringLiteral("%3F"));
        return QStringLiteral("file://") + v;
    }
    return value;
}

QList<Record> collect(const Session &session, const QJsonArray &messages, double nowMs) {
    QHash<QString, int> found;
    QList<Record> out;
    const QString title = session.displayTitle();
    for (const QJsonValue &item : messages) {
        const QJsonObject message = item.toObject();
        const QString role = message.value("role").toString();
        if ((role != u"assistant" && role != u"tool") || compactionSummary(message))
            continue;
        collectFromMessage(message, [&](const QString &raw, bool explicitly) {
            const QString normalized = normalizeValue(decodeMediaHref(raw));
            QStringList parts;
            if (explicitly) {
                parts << normalized;
            } else {
                for (const QString &p : splitValue(normalized))
                    if (!schemelessWebAddress(p))
                        parts << p;
            }
            for (const QString &part : std::as_const(parts)) {
                for (const QString &candidate : candidates(part, session)) {
                    const QString value = normalizeValue(candidate);
                    if (value.isEmpty() || !looksLikeArtifact(value, explicitly) || isJunk(value))
                        continue;
                    if (!explicitly && (botStateFile(value) || workingPicture(value) || savedEmailPart(value) || webIcon(value)))
                        continue;
                    // The profile is part of the id: two profiles can hold the same chat id.
                    const QString key = session.profile + QChar(0x1f) + session.id + QLatin1Char(':') + value;
                    if (found.contains(key)) {
                        ++out[found.value(key)].repeats;
                        continue;
                    }
                    Record record;
                    record.id = key;
                    record.kind = kindOf(value);
                    record.value = value;
                    record.href = href(value);
                    record.label = label(value, record.kind);
                    record.sessionId = session.id;
                    record.profile = session.profile;
                    record.sessionTitle = title;
                    double stamp = normalizeTimestamp(number(message.value("timestamp")));
                    if (stamp <= 0)
                        stamp = normalizeTimestamp(session.lastActive);
                    if (stamp <= 0)
                        stamp = normalizeTimestamp(session.startedAt);
                    record.timestamp = stamp > 0 ? stamp : nowMs;
                    found.insert(key, int(out.size()));
                    out.append(record);
                }
            }
        });
    }
    return out;
}

QList<Record> unique(const QList<Record> &items) {
    QList<Record> sorted = items;
    std::stable_sort(sorted.begin(), sorted.end(), [](const Record &a, const Record &b) { return a.timestamp > b.timestamp; });
    QHash<QString, int> seen;
    QList<QHash<QString, int>> counts;
    QList<Record> out;
    for (const Record &item : std::as_const(sorted)) {
        const QString chat = relativePath(item.value) ? item.sessionId : QString();
        const QString key = QStringList{item.profile, chat, kindName(item.kind), item.value, item.href}.join(QChar(0x1f));
        if (seen.contains(key)) {
            const int index = seen.value(key);
            counts[index][item.id] = std::max(counts[index].value(item.id), item.repeats);
            int sum = 0;
            for (int n : std::as_const(counts[index]))
                sum += n;
            out[index].repeats = sum;
            continue;
        }
        seen.insert(key, int(out.size()));
        counts.append({{item.id, item.repeats}});
        out.append(item);
    }
    return out;
}

QString dayHeading(double ms, const QDateTime &now, const QTimeZone &zone) {
    const QDate date = QDateTime::fromMSecsSinceEpoch(qint64(ms), zone).date();
    const QDate today = now.toTimeZone(zone).date();
    const qint64 days = date.daysTo(today);
    const QLocale english(QLocale::English);
    if (days <= 0)
        return QObject::tr("Today");
    if (days == 1)
        return QObject::tr("Yesterday");
    if (days < 7)
        return english.standaloneDayName(date.dayOfWeek());
    if (date.year() == today.year())
        return english.toString(date, QStringLiteral("MMMM d"));
    return english.toString(date, QStringLiteral("MMMM d, yyyy"));
}

QString rowSubtitle(const Record &record, const QDateTime &now, const QTimeZone &zone) {
    // A run's title carries its own stamp (" · Sep 28 06:01"); the row says when itself.
    static const RE stamp(QStringLiteral(R"re(\s·\s[A-Z][a-z]{2} \d{1,2} \d{2}:\d{2}$)re"));
    const QString title = QString(record.sessionTitle).remove(stamp);
    const QDateTime when = QDateTime::fromMSecsSinceEpoch(qint64(record.timestamp), zone);
    const QLocale english(QLocale::English);
    const qint64 days = when.date().daysTo(now.toTimeZone(zone).date());
    const QString time = days < 7 ? english.toString(when, QStringLiteral("h:mm AP"))
                                  : english.toString(when.date(), when.date().year() == now.toTimeZone(zone).date().year()
                                                                      ? QStringLiteral("MMM d") : QStringLiteral("MMM d, yyyy"));
    return title + QStringLiteral(" · ") + time;
}

QString fileGlyph(const Record &record) {
    if (record.kind == Kind::Link)
        return QStringLiteral("🔗");
    const QString ext = record.label.section(QLatin1Char('.'), -1).toLower();
    static const QSet<QString> text{"md", "txt", "json", "jsonl", "yaml", "yml", "toml", "py", "js", "ts", "sh", "swift",
                                    "go", "rs", "c", "h", "cpp", "css", "html", "xml", "sql", "log"};
    if (text.contains(ext)) return QStringLiteral("📄");
    if (ext == u"pdf") return QStringLiteral("📕");
    if (ext == u"csv" || ext == u"xlsx" || ext == u"xls" || ext == u"tsv") return QStringLiteral("📊");
    if (QStringList{"mp3", "wav", "ogg", "opus", "m4a", "flac"}.contains(ext)) return QStringLiteral("🎵");
    if (QStringList{"mp4", "mov", "mkv", "webm", "avi"}.contains(ext)) return QStringLiteral("🎬");
    if (QStringList{"zip", "tar", "gz", "tgz", "7z", "rar", "bz2", "xz"}.contains(ext)) return QStringLiteral("🗜");
    return QStringLiteral("📎");
}

QString opens(const Record &record) {
    if (record.kind == Kind::Link)
        return QStringLiteral("link");
    if (record.kind == Kind::Image)
        return QStringLiteral("image");
    static const QSet<QString> text{"md", "markdown", "mdx", "txt", "text", "log", "json", "jsonl", "yaml", "yml", "toml",
                                    "ini", "cfg", "conf", "xml", "py", "js", "mjs", "cjs", "ts", "tsx", "jsx", "sh", "zsh",
                                    "bash", "swift", "rb", "go", "rs", "java", "kt", "c", "h", "cc", "cpp", "hpp", "css",
                                    "scss", "sql"};
    const QString name = record.label.toLower();
    const QString ext = name.contains(QLatin1Char('.')) ? name.section(QLatin1Char('.'), -1) : QString();
    return text.contains(ext) ? QStringLiteral("text") : QStringLiteral("file");
}

QString failureWords(int status, const QByteArray &body, bool image) {
    const QString detail = QJsonDocument::fromJson(body).object().value("detail").toString();
    if (status == 404)
        return QObject::tr("This file is no longer on your gateway computer. It may have been moved or deleted.");
    if (status == 403)
        return QObject::tr("Your gateway computer does not allow reading this file.");
    if (status == 413)
        return image ? QObject::tr("This image is too large to preview. Use Open to download it.")
                     : QObject::tr("This file is too large to open here.");
    if (status == 400 && detail.contains(QLatin1String("working directory is unavailable"), Qt::CaseInsensitive))
        return QObject::tr("From an older session whose folder is unknown.");
    if (status == 400)
        return QObject::tr("The gateway can't open this file path.");
    return QObject::tr("The computer running Hermes took too long to answer. Try again in a moment.");
}

QStringList emptyWords(const QString &filter, const QString &bot) {
    QString title, what;
    if (filter == u"images") {
        title = bot.isEmpty() ? QObject::tr("No Images in Recent Chats") : QObject::tr("No Images in %1’s Recent Chats").arg(bot);
        what = QObject::tr("Images your bots make or share appear here.");
    } else if (filter == u"files") {
        title = bot.isEmpty() ? QObject::tr("No Files in Recent Chats") : QObject::tr("No Files in %1’s Recent Chats").arg(bot);
        what = QObject::tr("Files your bots create or send appear here.");
    } else if (filter == u"links") {
        title = bot.isEmpty() ? QObject::tr("No Links in Recent Chats") : QObject::tr("No Links in %1’s Recent Chats").arg(bot);
        what = QObject::tr("Links from your chats appear here.");
    } else {
        title = bot.isEmpty() ? QObject::tr("No Artifacts in Recent Chats") : QObject::tr("No Artifacts in %1’s Recent Chats").arg(bot);
        what = QObject::tr("Images, files and links from your chats appear here.");
    }
    const QString where = bot.isEmpty() ? QObject::tr("Artifacts looks through the 50 most recent chats of each bot.")
                                        : QObject::tr("Artifacts looks through %1’s 50 most recent chats.").arg(bot);
    return {title, what + QLatin1Char(' ') + where};
}

} // namespace Artifacts
