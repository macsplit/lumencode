#include "agentqueries.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>
#include <QStringList>

#include <algorithm>

namespace AgentQueries {

namespace {

QString relative(const QString &root, const QString &path)
{
    if (root.isEmpty() || path.isEmpty()) {
        return path;
    }
    const QString relativePath = QDir(root).relativeFilePath(path);
    return relativePath.startsWith(QStringLiteral("../")) ? path : relativePath;
}

QString signatureOf(const QVariantMap &symbol)
{
    if (!symbol.contains(QStringLiteral("parameters"))) {
        return QString();
    }
    QStringList parameters;
    for (const QVariant &entry : symbol.value(QStringLiteral("parameters")).toList()) {
        const QVariantMap parameter = entry.toMap();
        QString text = parameter.value(QStringLiteral("text")).toString();
        if (text.isEmpty()) {
            const QString name = parameter.value(QStringLiteral("name")).toString();
            const QString type = parameter.value(QStringLiteral("type")).toString();
            text = type.isEmpty() ? name : name.isEmpty() ? type : name + QStringLiteral(": ") + type;
        }
        if (parameter.contains(QStringLiteral("default"))) {
            text += QStringLiteral(" = ") + parameter.value(QStringLiteral("default")).toString();
        }
        parameters.append(text);
    }
    QStringList returns;
    for (const QVariant &entry : symbol.value(QStringLiteral("returns")).toList()) {
        const QString text = entry.toMap().value(QStringLiteral("text")).toString();
        if (!text.isEmpty() && !text.contains(QStringLiteral("(line "))) {
            returns.append(text);
        }
    }
    QString signature = QLatin1Char('(') + parameters.join(QStringLiteral(", ")) + QLatin1Char(')');
    if (!returns.isEmpty()) {
        signature += QStringLiteral(" -> ") + returns.first();
    }
    return signature;
}

QStringList relationNames(const QVariantList &relations, const QString &filePath, const QString &root)
{
    QStringList names;
    for (const QVariant &entry : relations) {
        const QVariantMap relation = entry.toMap();
        const QString name = relation.value(QStringLiteral("name")).toString();
        const QString path = relation.value(QStringLiteral("path")).toString();
        if (!path.isEmpty() && QFileInfo(path).absoluteFilePath() != QFileInfo(filePath).absoluteFilePath()) {
            names.append(QStringLiteral("%1 @ %2:%3").arg(name, relative(root, path), relation.value(QStringLiteral("line")).toString()));
        } else {
            names.append(name);
        }
    }
    names.removeDuplicates();
    return names;
}

QVariantList outlineSymbols(const QVariantList &symbols, const QString &filePath, const QString &root, int depth)
{
    QVariantList out;
    for (const QVariant &entry : symbols) {
        const QVariantMap symbol = entry.toMap();
        QVariantMap item{{QStringLiteral("kind"), symbol.value(QStringLiteral("kind"))},
                         {QStringLiteral("name"), symbol.value(QStringLiteral("name"))},
                         {QStringLiteral("line"), symbol.value(QStringLiteral("line"))}};
        if (symbol.value(QStringLiteral("endLine")).toInt() > symbol.value(QStringLiteral("line")).toInt()) {
            item.insert(QStringLiteral("endLine"), symbol.value(QStringLiteral("endLine")));
        }
        const QString signature = signatureOf(symbol);
        if (!signature.isEmpty()) {
            item.insert(QStringLiteral("signature"), signature);
        }
        const QString detail = symbol.value(QStringLiteral("detail")).toString();
        if (!detail.isEmpty() && detail.size() <= 80) {
            item.insert(QStringLiteral("detail"), detail);
        }
        const QStringList calls = relationNames(symbol.value(QStringLiteral("calls")).toList(), filePath, root);
        if (!calls.isEmpty()) {
            item.insert(QStringLiteral("calls"), calls);
        }
        const QStringList calledBy = relationNames(symbol.value(QStringLiteral("calledBy")).toList(), filePath, root);
        if (!calledBy.isEmpty()) {
            item.insert(QStringLiteral("calledBy"), calledBy);
        }
        if (symbol.contains(QStringLiteral("calledByTotal"))) {
            item.insert(QStringLiteral("calledByTotal"), symbol.value(QStringLiteral("calledByTotal")));
        }
        const QString confidence = symbol.value(QStringLiteral("confidence")).toString();
        if (!confidence.isEmpty() && confidence != QStringLiteral("high")) {
            item.insert(QStringLiteral("confidence"), confidence);
        }
        if (depth < 3) {
            const QVariantList members = outlineSymbols(symbol.value(QStringLiteral("members")).toList(), filePath, root, depth + 1);
            if (!members.isEmpty()) {
                item.insert(QStringLiteral("members"), members);
            }
        }
        out.append(item);
    }
    return out;
}

void appendText(QStringList &lines, const QVariantList &symbols, int depth)
{
    for (const QVariant &entry : symbols) {
        const QVariantMap symbol = entry.toMap();
        QString line = QString(depth * 2, QLatin1Char(' ')) + symbol.value(QStringLiteral("kind")).toString() + QLatin1Char(' ')
            + symbol.value(QStringLiteral("name")).toString() + symbol.value(QStringLiteral("signature")).toString()
            + QStringLiteral("  L") + symbol.value(QStringLiteral("line")).toString();
        if (symbol.contains(QStringLiteral("endLine"))) {
            line += QLatin1Char('-') + symbol.value(QStringLiteral("endLine")).toString();
        }
        if (symbol.contains(QStringLiteral("detail"))) {
            line += QStringLiteral("  [") + symbol.value(QStringLiteral("detail")).toString() + QLatin1Char(']');
        }
        lines.append(line);
        const QString indent(depth * 2 + 4, QLatin1Char(' '));
        if (symbol.contains(QStringLiteral("calls"))) {
            lines.append(indent + QStringLiteral("calls: ") + symbol.value(QStringLiteral("calls")).toStringList().join(QStringLiteral(", ")));
        }
        if (symbol.contains(QStringLiteral("calledBy"))) {
            QString callers = symbol.value(QStringLiteral("calledBy")).toStringList().join(QStringLiteral(", "));
            if (symbol.contains(QStringLiteral("calledByTotal"))) {
                callers += QStringLiteral(" (%1 in total)").arg(symbol.value(QStringLiteral("calledByTotal")).toInt());
            }
            lines.append(indent + QStringLiteral("called by: ") + callers);
        }
        appendText(lines, symbol.value(QStringLiteral("members")).toList(), depth + 1);
    }
}

// The symbol of `analysis` matching a definition (kind, name, line).
QVariantMap findSymbol(const QVariantList &symbols, const ProjectIndex::Definition &definition)
{
    for (const QVariant &entry : symbols) {
        const QVariantMap symbol = entry.toMap();
        if (symbol.value(QStringLiteral("name")).toString() == definition.name
            && symbol.value(QStringLiteral("line")).toInt() == definition.line) {
            return symbol;
        }
        const QVariantMap nested = findSymbol(symbol.value(QStringLiteral("members")).toList(), definition);
        if (!nested.isEmpty()) {
            return nested;
        }
    }
    return {};
}

} // namespace

QVariantMap outline(const QVariantMap &analysis, const QString &root)
{
    const QString path = analysis.value(QStringLiteral("path")).toString();
    QVariantMap out{{QStringLiteral("path"), relative(root, path)},
                    {QStringLiteral("language"), analysis.value(QStringLiteral("language"))},
                    {QStringLiteral("summary"), analysis.value(QStringLiteral("summary"))},
                    {QStringLiteral("mode"), analysis.value(QStringLiteral("analysisSourceMode"))}};
    if (analysis.contains(QStringLiteral("analysisDamagedLines"))) {
        out.insert(QStringLiteral("damagedLines"), analysis.value(QStringLiteral("analysisDamagedLines")));
    }
    out.insert(QStringLiteral("symbols"), outlineSymbols(analysis.value(QStringLiteral("symbols")).toList(), path, root, 0));
    QStringList imports;
    for (const QVariant &entry : analysis.value(QStringLiteral("dependencies")).toList()) {
        const QVariantMap dependency = entry.toMap();
        const QString resolved = dependency.value(QStringLiteral("path")).toString();
        imports.append(resolved.isEmpty() ? dependency.value(QStringLiteral("target")).toString()
                                          : dependency.value(QStringLiteral("target")).toString() + QStringLiteral(" -> ") + relative(root, resolved));
    }
    if (!imports.isEmpty()) {
        out.insert(QStringLiteral("imports"), imports);
    }
    QStringList routes;
    for (const QVariant &entry : analysis.value(QStringLiteral("routes")).toList()) {
        const QVariantMap route = entry.toMap();
        QString text = route.value(QStringLiteral("label")).toString();
        if (text.isEmpty()) {
            text = route.value(QStringLiteral("method")).toString() + QLatin1Char(' ') + route.value(QStringLiteral("path")).toString();
        }
        text += QStringLiteral("  L") + route.value(QStringLiteral("line")).toString();
        const QStringList clients = relationNames(route.value(QStringLiteral("calledFrom")).toList(), path, root);
        if (!clients.isEmpty()) {
            text += QStringLiteral("  <- ") + clients.join(QStringLiteral(", "));
        }
        routes.append(text);
    }
    if (!routes.isEmpty()) {
        out.insert(QStringLiteral("routes"), routes);
    }
    QStringList httpCalls;
    for (const QVariant &entry : analysis.value(QStringLiteral("httpCalls")).toList()) {
        const QVariantMap call = entry.toMap();
        QString text = call.value(QStringLiteral("method")).toString() + QLatin1Char(' ') + call.value(QStringLiteral("url")).toString()
            + QStringLiteral("  L") + call.value(QStringLiteral("line")).toString();
        const QStringList targets = relationNames(call.value(QStringLiteral("routes")).toList(), path, root);
        if (!targets.isEmpty()) {
            text += QStringLiteral("  -> ") + targets.join(QStringLiteral(", "));
        }
        httpCalls.append(text);
    }
    if (!httpCalls.isEmpty()) {
        out.insert(QStringLiteral("httpCalls"), httpCalls);
    }
    return out;
}

QString outlineText(const QVariantMap &outline)
{
    QStringList lines;
    lines.append(QStringLiteral("%1 (%2, %3): %4")
                     .arg(outline.value(QStringLiteral("path")).toString(), outline.value(QStringLiteral("language")).toString(),
                          outline.value(QStringLiteral("mode")).toString(), outline.value(QStringLiteral("summary")).toString()));
    if (outline.contains(QStringLiteral("damagedLines"))) {
        QStringList damaged;
        for (const QVariant &line : outline.value(QStringLiteral("damagedLines")).toList()) {
            damaged.append(line.toString());
        }
        lines.append(QStringLiteral("damaged lines (repaired around): ") + damaged.join(QStringLiteral(", ")));
    }
    appendText(lines, outline.value(QStringLiteral("symbols")).toList(), 0);
    for (const QString &section : {QStringLiteral("imports"), QStringLiteral("routes"), QStringLiteral("httpCalls")}) {
        const QStringList entries = outline.value(section).toStringList();
        if (!entries.isEmpty()) {
            lines.append(section + QLatin1Char(':'));
            for (const QString &entry : entries) {
                lines.append(QStringLiteral("  ") + entry);
            }
        }
    }
    return lines.join(QLatin1Char('\n'));
}

QVariantList findDefinitions(const ProjectIndex::SnapshotPtr &snapshot, const QString &name)
{
    QVariantList out;
    if (!snapshot) {
        return out;
    }
    const bool exactQualifiedName = snapshot->definitionsByName.contains(name);
    const QString owner = !exactQualifiedName && name.contains(QLatin1Char('.')) ? name.section(QLatin1Char('.'), 0, -2) : QString();
    const QString member = exactQualifiedName ? name : name.section(QLatin1Char('.'), -1);
    const auto range = snapshot->definitionsByName.equal_range(member);
    for (auto it = range.first; it != range.second; ++it) {
        const ProjectIndex::Definition &definition = snapshot->allDefinitions.at(it.value());
        if (!owner.isEmpty() && definition.owner != owner) {
            continue;
        }
        QVariantMap item{{QStringLiteral("name"), definition.owner.isEmpty() ? definition.name : definition.owner + QLatin1Char('.') + definition.name},
                         {QStringLiteral("kind"), definition.kind},
                         {QStringLiteral("path"), relative(snapshot->root, definition.path)},
                         {QStringLiteral("line"), definition.line},
                         {QStringLiteral("language"), definition.language}};
        if (!definition.signature.isEmpty()) {
            item.insert(QStringLiteral("signature"), definition.signature);
        }
        if (definition.declaration) {
            item.insert(QStringLiteral("declaration"), true);
        }
        out.append(item);
    }
    std::sort(out.begin(), out.end(), [](const QVariant &left, const QVariant &right) {
        const QVariantMap a = left.toMap();
        const QVariantMap b = right.toMap();
        return a.value(QStringLiteral("path")).toString() != b.value(QStringLiteral("path")).toString()
            ? a.value(QStringLiteral("path")).toString() < b.value(QStringLiteral("path")).toString()
            : a.value(QStringLiteral("line")).toInt() < b.value(QStringLiteral("line")).toInt();
    });
    return out;
}

namespace {

// Score of `query` against `candidate` (both already lower-cased); 0 = no match.
// Higher is better. `original` keeps the case for camelCase-initial matching.
int matchScore(const QString &query, const QString &candidate, const QString &original)
{
    if (query.isEmpty() || candidate.isEmpty()) {
        return 0;
    }
    if (candidate == query) {
        return 1000;
    }
    if (candidate.startsWith(query)) {
        return 800 - qMin(candidate.size() - query.size(), 100);
    }
    // Word starts: snake_case, kebab-case, dotted and camelCase boundaries.
    QString initials;
    for (int i = 0; i < original.size(); ++i) {
        const QChar c = original.at(i);
        const bool boundary = i == 0 || !original.at(i - 1).isLetterOrNumber()
            || (c.isUpper() && original.at(i - 1).isLower());
        if (boundary && c.isLetterOrNumber()) {
            initials.append(c.toLower());
        }
    }
    if (query.size() >= 2 && initials.startsWith(query)) {
        return 700 - qMin(initials.size() - query.size(), 50);
    }
    const int position = candidate.indexOf(query);
    if (position >= 0) {
        return 600 - qMin(position, 100) - qMin(candidate.size() - query.size(), 100) / 4;
    }
    // Subsequence: every query character in order; tighter spans score higher.
    if (query.size() >= 4) {
        int at = 0;
        int first = -1;
        int last = -1;
        for (const QChar c : query) {
            at = candidate.indexOf(c, at);
            if (at < 0) {
                return 0;
            }
            first = first < 0 ? at : first;
            last = at++;
        }
        const int span = last - first + 1;
        if (span <= query.size() * 3) {
            return 300 - qMin(span - query.size(), 100);
        }
    }
    return 0;
}

} // namespace

QVariantList searchSymbols(const ProjectIndex::SnapshotPtr &snapshot, const QString &query, const QStringList &kinds,
                           const QString &language, const QString &pathContains, int limit)
{
    QVariantList out;
    const QStringList needles = query.toLower().split(QRegularExpression(QStringLiteral(R"(\s+)")), Qt::SkipEmptyParts);
    if (!snapshot || needles.isEmpty() || limit <= 0) {
        return out;
    }
    QStringList wantedKinds;
    for (const QString &kind : kinds) {
        for (const QString &part : kind.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
            wantedKinds.append(part.trimmed().toLower());
        }
    }
    const QString wantedLanguage = language.trimmed().toLower();
    const QString wantedPath = pathContains.trimmed().toLower();
    const bool wantsAny = wantedKinds.isEmpty();

    struct Hit
    {
        int score;
        QVariantMap item;
    };
    QVector<Hit> hits;
    auto consider = [&](const QString &name, const QString &kind, const QString &path, int line, const QString &lang, int bonus) {
        if (!wantsAny && !wantedKinds.contains(kind.toLower())) {
            return;
        }
        if (!wantedLanguage.isEmpty() && lang.toLower() != wantedLanguage) {
            return;
        }
        const QString shown = relative(snapshot->root, path);
        if (!wantedPath.isEmpty() && !shown.toLower().contains(wantedPath)) {
            return;
        }
        int score = 0;
        for (const QString &needle : needles) {
            const int tokenScore = matchScore(needle, name.toLower(), name);
            if (tokenScore <= 0) {
                return;
            }
            score += tokenScore;
        }
        // A query with a slash or dot suffix can also match on the path.
        score += bonus;
        hits.append({score, QVariantMap{{QStringLiteral("name"), name},
                                        {QStringLiteral("kind"), kind},
                                        {QStringLiteral("path"), shown},
                                        {QStringLiteral("line"), line},
                                        {QStringLiteral("language"), lang},
                                        {QStringLiteral("score"), score}}});
    };
    for (const ProjectIndex::Definition &definition : snapshot->allDefinitions) {
        if (definition.declaration) {
            continue; // the body's definition is listed instead
        }
        const QString name = definition.owner.isEmpty() ? definition.name : definition.owner + QLatin1Char('.') + definition.name;
        // Members are found by their own name too, but rank slightly below top-level symbols.
        consider(name, definition.kind, definition.path, definition.line, definition.language, definition.owner.isEmpty() ? 5 : 0);
    }
    if (wantsAny || wantedKinds.contains(QStringLiteral("file"))) {
        for (auto it = snapshot->files.constBegin(); it != snapshot->files.constEnd(); ++it) {
            consider(QFileInfo(it.key()).fileName(), QStringLiteral("file"), it.key(), 1, it->language, 0);
        }
    }
    std::sort(hits.begin(), hits.end(), [](const Hit &a, const Hit &b) {
        if (a.score != b.score) {
            return a.score > b.score;
        }
        const QString pa = a.item.value(QStringLiteral("path")).toString();
        const QString pb = b.item.value(QStringLiteral("path")).toString();
        return pa != pb ? pa < pb : a.item.value(QStringLiteral("line")).toInt() < b.item.value(QStringLiteral("line")).toInt();
    });
    for (int i = 0; i < hits.size() && i < limit; ++i) {
        out.append(hits.at(i).item);
    }
    return out;
}

QVariantList relationsOf(const ProjectIndex::SnapshotPtr &snapshot, const QString &name, const QString &field,
                         const std::function<QVariantMap(const QString &)> &analyse, bool includeLoose)
{
    QVariantList out;
    if (!snapshot) {
        return out;
    }
    const bool exactQualifiedName = snapshot->definitionsByName.contains(name);
    const QString owner = !exactQualifiedName && name.contains(QLatin1Char('.')) ? name.section(QLatin1Char('.'), 0, -2) : QString();
    const QString member = exactQualifiedName ? name : name.section(QLatin1Char('.'), -1);
    QHash<QString, QVariantMap> analyses;
    const auto range = snapshot->definitionsByName.equal_range(member);
    for (auto it = range.first; it != range.second; ++it) {
        const ProjectIndex::Definition &definition = snapshot->allDefinitions.at(it.value());
        if (!owner.isEmpty() && definition.owner != owner) {
            continue;
        }
        if (!analyses.contains(definition.path)) {
            analyses.insert(definition.path, ProjectIndex::augmentAnalysis(analyse(definition.path), snapshot));
        }
        const QVariantMap symbol = findSymbol(analyses.value(definition.path).value(QStringLiteral("symbols")).toList(), definition);
        QVariantList relations;
        for (const QVariant &entry : symbol.value(field).toList()) {
            const QVariantMap relation = entry.toMap();
            QString relationPath = relation.value(QStringLiteral("path")).toString();
            if (relationPath.isEmpty()) {
                relationPath = definition.path;
            }
            relations.append(QVariantMap{{QStringLiteral("name"), relation.value(QStringLiteral("name"))},
                                         {QStringLiteral("kind"), relation.value(QStringLiteral("kind"))},
                                         {QStringLiteral("path"), relative(snapshot->root, relationPath)},
                                         {QStringLiteral("line"), relation.value(QStringLiteral("line"))},
                                         {QStringLiteral("confidence"), relation.value(QStringLiteral("confidence"))}});
        }
        int unlinked = 0;
        QVariantList looseRelations;
        if (field == QStringLiteral("calledBy")) {
            for (auto fileIt = snapshot->files.cbegin(); fileIt != snapshot->files.cend(); ++fileIt) {
                for (const ProjectIndex::CallSite &site : fileIt->callSites) {
                    if (site.name != member) {
                        continue;
                    }
                    ProjectIndex::Edge edge;
                    if (snapshot->resolve(fileIt->path, site, &edge)) {
                        continue;
                    }
                    ++unlinked;
                    if (includeLoose) {
                        looseRelations.append(QVariantMap{{QStringLiteral("name"), site.fromName.isEmpty() ? QStringLiteral("(top level)") : site.fromName},
                                                          {QStringLiteral("kind"), site.fromKind},
                                                          {QStringLiteral("path"), relative(snapshot->root, fileIt->path)},
                                                          {QStringLiteral("line"), site.line},
                                                          {QStringLiteral("confidence"), QStringLiteral("low, unresolved")}});
                    }
                }
            }
        }
        const QString qualifiedName = definition.owner.isEmpty() ? definition.name : definition.owner + QLatin1Char('.') + definition.name;
        const QString signature = signatureOf(symbol);
        QVariantMap item{{QStringLiteral("definition"), QStringLiteral("%1 %2%3 @ %4:%5")
                                                            .arg(definition.kind,
                                                                 qualifiedName, signature,
                                                                 relative(snapshot->root, definition.path))
                                                            .arg(definition.line)},
                         {field, relations}};
        if (symbol.contains(QStringLiteral("calledByTotal")) && field == QStringLiteral("calledBy")) {
            item.insert(QStringLiteral("calledByTotal"), symbol.value(QStringLiteral("calledByTotal")));
        }
        if (unlinked > 0) {
            item.insert(QStringLiteral("unlinkedCallSites"), unlinked);
        }
        if (!looseRelations.isEmpty()) {
            item.insert(QStringLiteral("looseCalledBy"), looseRelations);
        }
        out.append(item);
    }
    return out;
}

namespace {

bool isTypeLike(const QString &kind)
{
    static const QSet<QString> kinds = {
        QStringLiteral("class"), QStringLiteral("struct"), QStringLiteral("interface"), QStringLiteral("trait"),
        QStringLiteral("enum"), QStringLiteral("type"), QStringLiteral("protocol"), QStringLiteral("union"),
        QStringLiteral("component"), QStringLiteral("record"), QStringLiteral("object"),
    };
    return kinds.contains(kind);
}

// `clicked` is one word; an Objective-C selector (setObject:forName:) is
// reached through any of its parts.
bool namesMatch(const QString &symbolName, const QString &clicked)
{
    return symbolName == clicked
        || (symbolName.contains(QLatin1Char(':')) && !symbolName.contains(QStringLiteral("::"))
            && symbolName.split(QLatin1Char(':'), Qt::SkipEmptyParts).contains(clicked));
}

// Overloads share one target: call sites cannot tell them apart.
QString targetKey(const ProjectIndex::Definition &definition)
{
    return definition.path + QLatin1Char('|') + definition.kind + QLatin1Char('|') + definition.owner + QLatin1Char('|') + definition.name;
}

// The callee in the calling file itself, which Snapshot::resolve leaves to the
// parser: a bare call, or a call on the caller's own type.
const ProjectIndex::Definition *ownCallee(const ProjectIndex::FileFacts &file, const ProjectIndex::CallSite &site)
{
    static const QSet<QString> selfNames = {
        QStringLiteral("this"), QStringLiteral("$this"), QStringLiteral("self"), QStringLiteral("Self"), QStringLiteral("static"),
        QStringLiteral("Me"), QStringLiteral("cls"),
    };
    static const QSet<QString> implicitSelf = {
        QStringLiteral("java"), QStringLiteral("csharp"), QStringLiteral("cpp"), QStringLiteral("c"), QStringLiteral("swift"),
        QStringLiteral("objc"), QStringLiteral("vbnet"), QStringLiteral("kotlin"), QStringLiteral("qml"), QStringLiteral("ruby"),
    };
    QString qualifier = site.qualifier.trimmed();
    for (const QString &separator : {QStringLiteral("::"), QStringLiteral("->"), QStringLiteral(".")}) {
        if (qualifier.endsWith(separator)) {
            qualifier.chop(separator.size());
        }
    }
    const bool bare = qualifier.isEmpty() || qualifier == QStringLiteral("new");
    const bool self = selfNames.contains(qualifier);
    QString callerOwner;
    for (const ProjectIndex::Definition &definition : file.definitions) {
        if (definition.key == site.fromKey) {
            callerOwner = definition.owner;
            break;
        }
    }
    const ProjectIndex::Definition *found = nullptr;
    for (const ProjectIndex::Definition &definition : file.definitions) {
        if (definition.name != site.name || definition.kind == QStringLiteral("scope")) {
            continue;
        }
        const bool member = !definition.owner.isEmpty() && !isTypeLike(definition.kind);
        if (self ? member && definition.owner == callerOwner
                 : bare ? !member || (definition.owner == callerOwner && implicitSelf.contains(file.language))
                        : member && definition.owner == qualifier) {
            if (!definition.declaration) {
                return &definition;
            }
            found = &definition;
        }
    }
    return found;
}

// The call site written at `column` of `text`, judged by the receiver before it.
bool receiverPrecedes(const QString &text, int column, const QString &qualifier)
{
    QString before = text.left(column - 1).trimmed();
    static const QRegularExpression separator(QStringLiteral(R"((\?\.|\.|->|::|\bnew)$)"));
    const bool qualified = separator.match(before).hasMatch();
    before.remove(separator);
    if (qualifier.isEmpty() || qualifier == QStringLiteral("new")) {
        return !qualified || qualifier == QStringLiteral("new");
    }
    QString receiver = qualifier.trimmed();
    receiver.remove(separator);
    return qualified && before.trimmed().endsWith(receiver);
}

} // namespace

QVariantMap linksAt(const ProjectIndex::SnapshotPtr &snapshot, const QString &rawPath, int line, int column, const QString &name,
                    const std::function<QVariantMap(const QString &)> &analyse)
{
    using namespace ProjectIndex;
    if (!snapshot || name.isEmpty()) {
        return {};
    }
    const QString path = QFileInfo(rawPath).absoluteFilePath();
    const QVariantMap analysis = augmentAnalysis(analyse(path), snapshot);
    const QFileInfo info(path);
    const FileFacts live = factsFromAnalysis(analysis, info.size(), info.lastModified().toMSecsSinceEpoch());

    QStringList text;
    {
        QFile file(path);
        if (file.open(QIODevice::ReadOnly)) {
            text = QString::fromUtf8(file.readAll()).split(QLatin1Char('\n'));
        }
    }
    const QString lineText = line > 0 && line <= text.size() ? text.at(line - 1) : QString();

    // 1. What the position refers to.
    QVector<Definition> targets;
    QSet<QString> targetKeys;
    auto addTarget = [&](const Definition &definition) {
        const Definition *resolved = &definition;
        const auto body = snapshot->definitionForDeclaration.constFind(
            definition.path + QLatin1Char('|') + definition.kind + QLatin1Char('|') + definition.name);
        if (definition.declaration && body != snapshot->definitionForDeclaration.constEnd()) {
            resolved = &snapshot->allDefinitions.at(body.value());
        }
        if (!targetKeys.contains(targetKey(*resolved))) {
            targetKeys.insert(targetKey(*resolved));
            targets.append(*resolved);
        }
    };
    bool atDefinition = false;
    for (const Definition &definition : live.definitions) {
        // A definition may start on the line of its attributes or return type.
        if (definition.kind != QStringLiteral("scope") && namesMatch(definition.name, name) && line == definition.line) {
            addTarget(definition);
            atDefinition = true;
        }
    }
    if (!atDefinition) {
        QVector<CallSite> sites;
        for (const CallSite &site : live.callSites) {
            if (site.line == line && namesMatch(site.name, name)) {
                sites.append(site);
            }
        }
        if (sites.size() > 1 && column > 0) {
            QVector<CallSite> here;
            for (const CallSite &site : std::as_const(sites)) {
                if (receiverPrecedes(lineText, column, site.qualifier)) {
                    here.append(site);
                }
            }
            if (!here.isEmpty()) {
                sites = here;
            }
        }
        for (const CallSite &site : std::as_const(sites)) {
            Edge edge;
            if (const Definition *own = ownCallee(live, site)) {
                addTarget(*own);
            } else if (snapshot->resolve(path, site, &edge)) {
                addTarget(edge.to);
            }
        }
    }
    if (targets.isEmpty()) {
        // An imported name.
        for (const Import &import : live.imports) {
            const auto binding = import.bindings.constFind(name);
            if (import.path.isEmpty() || binding == import.bindings.constEnd()) {
                continue;
            }
            for (const Definition &definition : snapshot->files.value(import.path).definitions) {
                if (definition.name == binding.value() && definition.owner.isEmpty()) {
                    addTarget(definition);
                }
            }
        }
    }
    bool exact = !targets.isEmpty();

    // Members the index does not hold (properties, signals, ids, CSS rules).
    QVector<QVariantMap> localSymbols;
    std::function<void(const QVariantList &)> collect = [&](const QVariantList &symbols) {
        for (const QVariant &entry : symbols) {
            const QVariantMap symbol = entry.toMap();
            QString symbolName = symbol.value(QStringLiteral("name")).toString();
            if (symbolName.startsWith(QLatin1Char('#')) || symbolName.startsWith(QLatin1Char('.')) || symbolName.startsWith(QLatin1Char('$'))) {
                symbolName.remove(0, 1);
            }
            if (symbolName == name) {
                localSymbols.append(symbol);
            }
            collect(symbol.value(QStringLiteral("members")).toList());
        }
    };
    if (!exact) {
        collect(analysis.value(QStringLiteral("symbols")).toList());
        for (const QVariantMap &symbol : std::as_const(localSymbols)) {
            atDefinition = atDefinition || symbol.value(QStringLiteral("line")).toInt() == line;
        }
        exact = atDefinition;
    }
    if (targets.isEmpty() && localSymbols.isEmpty()) {
        for (const Definition &definition : snapshot->allDefinitions) {
            if (definition.kind != QStringLiteral("scope") && namesMatch(definition.name, name)) {
                addTarget(definition);
            }
        }
    }

    // 2. Results, each place once per list.
    auto place = [&](const QString &label, const QString &kind, const QString &where, int at, const QString &confidence, const QString &via) {
        return QVariantMap{{QStringLiteral("name"), label}, {QStringLiteral("kind"), kind},
                           {QStringLiteral("path"), relative(snapshot->root, where)}, {QStringLiteral("line"), at},
                           {QStringLiteral("confidence"), confidence}, {QStringLiteral("via"), via}};
    };
    auto append = [](QVariantList &list, const QVariantMap &item) {
        for (const QVariant &entry : std::as_const(list)) {
            const QVariantMap other = entry.toMap();
            if (other.value(QStringLiteral("path")) == item.value(QStringLiteral("path"))
                && other.value(QStringLiteral("line")) == item.value(QStringLiteral("line"))) {
                return;
            }
        }
        list.append(item);
    };
    QVariantList definitions, callers, possible, calls, links, otherSites;
    const QString byName = exact ? QStringLiteral("high") : QStringLiteral("name");
    auto qualifiedName = [](const Definition &definition) {
        return (definition.owner.isEmpty() ? definition.name : definition.owner + QLatin1Char('.') + definition.name) + definition.signature;
    };
    for (const Definition &target : std::as_const(targets)) {
        append(definitions, place(qualifiedName(target), target.kind, target.path, target.line, byName, QString()));
        for (int index : snapshot->declarationsForDefinition.value(target.path + QLatin1Char('|') + target.kind + QLatin1Char('|') + target.name)) {
            const Definition &declaration = snapshot->allDefinitions.at(index);
            if (declaration.owner == target.owner) {
                append(definitions, place(qualifiedName(declaration), target.kind, declaration.path, declaration.line, byName, QStringLiteral("declaration")));
            }
        }
    }
    for (const QVariantMap &symbol : std::as_const(localSymbols)) {
        append(definitions, place(symbol.value(QStringLiteral("name")).toString(), symbol.value(QStringLiteral("kind")).toString(), path,
                                  symbol.value(QStringLiteral("line")).toInt(), QStringLiteral("high"), QString()));
    }

    // Callers: every call site is linked, a namesake's, or unresolved.
    QSet<QString> linkedCallers; // path|caller line, to merge the parser's own relations
    QStringList paths = snapshot->files.keys();
    paths.sort();
    for (const QString &filePath : std::as_const(paths)) {
        const FileFacts &file = filePath == path ? live : snapshot->files.constFind(filePath).value();
        for (const CallSite &site : file.callSites) {
            bool sameName = namesMatch(site.name, name);
            for (const Definition &target : std::as_const(targets)) {
                sameName = sameName || site.name == target.name;
            }
            // An import alias calls the target under another name.
            bool aliased = false;
            for (int index = 0; !sameName && !aliased && index < file.imports.size(); ++index) {
                const auto binding = file.imports.at(index).bindings.constFind(site.name);
                aliased = binding != file.imports.at(index).bindings.constEnd() && namesMatch(binding.value(), targets.isEmpty() ? name : targets.first().name);
            }
            if (!sameName && !aliased) {
                continue;
            }
            const QString caller = site.fromName.isEmpty() ? QStringLiteral("(top level)") : site.fromName;
            Edge edge;
            const Definition *callee = ownCallee(file, site);
            const bool own = callee != nullptr;
            if (!own && snapshot->resolve(filePath, site, &edge)) {
                callee = &edge.to;
            }
            QString key;
            if (callee) {
                key = targetKey(*callee);
                const auto body = snapshot->definitionForDeclaration.constFind(
                    callee->path + QLatin1Char('|') + callee->kind + QLatin1Char('|') + callee->name);
                if (callee->declaration && body != snapshot->definitionForDeclaration.constEnd()) {
                    key = targetKey(snapshot->allDefinitions.at(body.value()));
                }
            }
            if (!callee) {
                if (sameName) {
                    append(possible, place(caller, site.fromKind, filePath, site.line, QStringLiteral("unresolved"), site.qualifier));
                }
            } else if (targetKeys.contains(key)) {
                linkedCallers.insert(filePath + QLatin1Char('|') + QString::number(site.fromLine));
                append(callers, place(caller, site.fromKind, filePath, site.line, own ? QStringLiteral("high") : edge.confidence,
                                      own ? QStringLiteral("same file") : edge.via));
            } else if (sameName) {
                append(otherSites, QVariantMap{{QStringLiteral("path"), relative(snapshot->root, filePath)}, {QStringLiteral("line"), site.line}});
            }
        }
    }

    // What only the analysis knows: HTML handlers, route clients, signal
    // handlers as callers; and the definition's own calls, routes included.
    auto absolutePath = [](const QVariantMap &relation, const QString &fallback) {
        const QString value = relation.value(QStringLiteral("path")).toString();
        return value.isEmpty() ? fallback : QFileInfo(value).absoluteFilePath();
    };
    auto addRelations = [&](const QVariantMap &symbol, const QString &where) {
        for (const QVariant &entry : symbol.value(QStringLiteral("calledBy")).toList()) {
            const QVariantMap relation = entry.toMap();
            const QString from = absolutePath(relation, where);
            const int at = relation.value(QStringLiteral("line")).toInt();
            if (!linkedCallers.contains(from + QLatin1Char('|') + QString::number(at))) {
                append(callers, place(relation.value(QStringLiteral("name")).toString(), relation.value(QStringLiteral("kind")).toString(), from, at,
                                      relation.value(QStringLiteral("confidence")).toString(), relation.value(QStringLiteral("detail")).toString()));
            }
        }
        for (const QVariant &entry : symbol.value(QStringLiteral("calls")).toList()) {
            const QVariantMap relation = entry.toMap();
            append(calls, place(relation.value(QStringLiteral("name")).toString(), relation.value(QStringLiteral("kind")).toString(),
                                absolutePath(relation, where), relation.value(QStringLiteral("line")).toInt(),
                                relation.value(QStringLiteral("confidence")).toString(), QString()));
        }
    };
    if (exact) {
        for (const Definition &target : std::as_const(targets)) {
            const QVariantMap source = target.path == path ? analysis : augmentAnalysis(analyse(target.path), snapshot);
            addRelations(findSymbol(source.value(QStringLiteral("symbols")).toList(), target), target.path);
        }
    }
    for (const QVariantMap &symbol : std::as_const(localSymbols)) {
        addRelations(symbol, path);
    }

    // 3. Page, style, import and route links of this position.
    auto addFileLink = [&](const QVariantMap &link, const QString &kind) {
        const QString target = link.value(QStringLiteral("path")).toString();
        if (target.isEmpty() || !QFileInfo(target).isFile()) {
            return;
        }
        // A link found in this file carries its own line, not the target's.
        const bool outgoing = QFileInfo(link.value(QStringLiteral("sourcePath")).toString()).absoluteFilePath() == path;
        const int linkLine = link.value(QStringLiteral("line")).toInt();
        const QString label = link.value(QStringLiteral("label"), link.value(QStringLiteral("target"))).toString();
        const QString first = label.section(QLatin1Char(' '), 0, 0);
        const bool named = first == QLatin1Char('#') + name || first == QLatin1Char('.') + name;
        if (named || (outgoing && linkLine == line)) {
            append(links, place(label, kind, target, outgoing ? 1 : linkLine, link.value(QStringLiteral("confidence")).toString(), QString()));
        }
    };
    for (const QVariant &link : analysis.value(QStringLiteral("quickLinks")).toList()) {
        addFileLink(link.toMap(), QStringLiteral("link"));
    }
    for (const QVariant &link : analysis.value(QStringLiteral("dependencies")).toList()) {
        addFileLink(link.toMap(), QStringLiteral("import"));
    }
    const QVariantMap css = analysis.value(QStringLiteral("cssSummary")).toMap();
    for (const QString &field : {QStringLiteral("matchedClasses"), QStringLiteral("scriptAppliedClasses")}) {
        for (const QVariant &entry : css.value(field).toList()) {
            const QVariantMap item = entry.toMap();
            if (item.value(QStringLiteral("name")).toString() == name) {
                append(links, place(QLatin1Char('.') + name, field == QStringLiteral("matchedClasses") ? QStringLiteral("css rule") : QStringLiteral("script"),
                                    item.value(QStringLiteral("path")).toString(), item.value(QStringLiteral("line")).toInt(), QStringLiteral("high"),
                                    item.value(QStringLiteral("via")).toString()));
            }
        }
    }
    auto addRoutes = [&](const QString &owner, const QString &related, const QString &kind) {
        for (const QVariant &entry : analysis.value(owner).toList()) {
            const QVariantMap item = entry.toMap();
            if (item.value(QStringLiteral("line")).toInt() != line) {
                continue;
            }
            for (const QVariant &other : item.value(related).toList()) {
                const QVariantMap relation = other.toMap();
                append(links, place(relation.value(QStringLiteral("name")).toString(), kind, relation.value(QStringLiteral("path")).toString(),
                                    relation.value(QStringLiteral("line")).toInt(), relation.value(QStringLiteral("confidence")).toString(), QString()));
            }
        }
    };
    addRoutes(QStringLiteral("httpCalls"), QStringLiteral("routes"), QStringLiteral("route"));
    addRoutes(QStringLiteral("routes"), QStringLiteral("calledFrom"), QStringLiteral("route client"));
    if (live.language == QStringLiteral("qml") && name.at(0).isUpper()) {
        for (const QString &filePath : std::as_const(paths)) {
            if (QFileInfo(filePath).fileName() == name + QStringLiteral(".qml")) {
                append(links, place(name, QStringLiteral("qml component"), filePath, 1, QStringLiteral("medium"), QString()));
            }
        }
    }

    return {{QStringLiteral("symbol"), name}, {QStringLiteral("root"), snapshot->root}, {QStringLiteral("exact"), exact},
            {QStringLiteral("atDefinition"), atDefinition}, {QStringLiteral("definitions"), definitions},
            {QStringLiteral("callers"), callers}, {QStringLiteral("possible"), possible}, {QStringLiteral("calls"), calls},
            {QStringLiteral("links"), links}, {QStringLiteral("otherSites"), otherSites}};
}

QVariantList routes(const ProjectIndex::SnapshotPtr &snapshot)
{
    QVariantList out;
    if (!snapshot) {
        return out;
    }
    for (auto it = snapshot->files.cbegin(); it != snapshot->files.cend(); ++it) {
        for (const QVariant &entry : it->routes) {
            const QVariantMap route = entry.toMap();
            const QString method = route.value(QStringLiteral("method")).toString();
            if (method == QStringLiteral("USE")) {
                continue;
            }
            const int line = route.value(QStringLiteral("line")).toInt();
            QVariantList clients;
            for (int edgeIndex : snapshot->httpIncomingByRoute.value(it->path + QLatin1Char('|') + QString::number(line))) {
                const ProjectIndex::Edge &edge = snapshot->httpEdges.at(edgeIndex);
                clients.append(QStringLiteral("%1 @ %2:%3")
                                   .arg(edge.fromName.isEmpty() ? QStringLiteral("(top level)") : edge.fromName,
                                        relative(snapshot->root, edge.fromPath))
                                   .arg(edge.siteLine));
            }
            QVariantMap item{{QStringLiteral("route"), method + QLatin1Char(' ') + route.value(QStringLiteral("path")).toString()},
                             {QStringLiteral("path"), relative(snapshot->root, it->path)},
                             {QStringLiteral("line"), line}};
            const QStringList prefixes = snapshot->mountPrefixes.value(it->path);
            if (!prefixes.isEmpty()) {
                item.insert(QStringLiteral("mountedUnder"), prefixes);
            }
            if (!clients.isEmpty()) {
                item.insert(QStringLiteral("calledFrom"), clients);
            }
            out.append(item);
        }
    }
    std::sort(out.begin(), out.end(), [](const QVariant &left, const QVariant &right) {
        const QVariantMap a = left.toMap();
        const QVariantMap b = right.toMap();
        return a.value(QStringLiteral("path")).toString() != b.value(QStringLiteral("path")).toString()
            ? a.value(QStringLiteral("path")).toString() < b.value(QStringLiteral("path")).toString()
            : a.value(QStringLiteral("line")).toInt() < b.value(QStringLiteral("line")).toInt();
    });
    return out;
}

} // namespace AgentQueries
