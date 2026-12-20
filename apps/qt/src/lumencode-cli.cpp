#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QTextStream>
#include <QThread>

#include <iostream>

#include "filesystemmodel.h"
#include "projectcontroller.h"
#include "agentqueries.h"
#include "projectindex.h"
#include "symbolparser.h"

static QString resolveCliPath(const QString &rawPath, const QString &basePath)
{
    if (rawPath.isEmpty()) {
        return rawPath;
    }

    const QFileInfo info(rawPath);
    if (info.isAbsolute()) {
        return info.absoluteFilePath();
    }

    const QString effectiveBase = basePath.isEmpty() ? QDir::currentPath() : basePath;
    return QFileInfo(QDir(effectiveBase).filePath(rawPath)).absoluteFilePath();
}

static bool waitForAnalysis(ProjectController &controller, int timeoutMs = 20000)
{
    if (!controller.analysisInProgress()) {
        return true;
    }

    QElapsedTimer timer;
    timer.start();
    while (controller.analysisInProgress() && timer.elapsed() < timeoutMs) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
        QThread::msleep(10);
    }
    return !controller.analysisInProgress();
}

static void printState(ProjectController &controller)
{
    QJsonObject output;
    output["rootPath"] = controller.rootPath();
    output["projectSummary"] = QJsonObject::fromVariantMap(controller.projectSummary());
    output["selectedPath"] = controller.selectedPath();
    output["selectedRelativePath"] = controller.selectedRelativePath();
    output["selectedFileData"] = QJsonObject::fromVariantMap(controller.selectedFileData());
    output["selectedSymbol"] = QJsonObject::fromVariantMap(controller.selectedSymbol());
    output["selectedSymbolMembers"] = QJsonArray::fromVariantList(controller.selectedSymbolMembers());
    output["selectedSnippet"] = QJsonObject::fromVariantMap(controller.selectedSnippet());
    output["analysisInProgress"] = controller.analysisInProgress();

    FileSystemModel *fsModel = qobject_cast<FileSystemModel *>(controller.fileSystemModel());
    if (fsModel) {
        QJsonArray entries;
        const QVariantList visible = fsModel->visibleEntries();
        for (const QVariant &value : visible) {
            entries.append(QJsonObject::fromVariantMap(value.toMap()));
        }
        output["fileSystem"] = entries;
    }

    const QJsonDocument doc(output);
    std::cout << doc.toJson(QJsonDocument::Compact).toStdString() << std::endl;
}

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("lumencode-cli"));
    app.setApplicationVersion(QStringLiteral("0.1.0"));

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("CLI interface for LumenCode project analysis"));
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addPositionalArgument(QStringLiteral("rootPath"),
                                 QStringLiteral("The root path of the project to analyze (optional in interactive mode)"));

    QCommandLineOption selectPathOption(QStringList() << "p" << "path",
                                        QStringLiteral("Select a specific path for analysis."),
                                        QStringLiteral("path"));
    parser.addOption(selectPathOption);

    QCommandLineOption selectSymbolOption(QStringList() << "s" << "symbol",
                                          QStringLiteral("Select a symbol by index from the selected path."),
                                          QStringLiteral("index"));
    parser.addOption(selectSymbolOption);

    QCommandLineOption interactiveOption(QStringList() << "i" << "interactive",
                                         QStringLiteral("Start in interactive mode reading JSON commands from stdin."));
    parser.addOption(interactiveOption);

    QCommandLineOption dumpFileOption(QStringList() << "dump-file",
                                      QStringLiteral("Parse a single file and print only its analysis JSON."),
                                      QStringLiteral("path"));
    parser.addOption(dumpFileOption);

    QCommandLineOption debugAstOption(QStringList() << "debug-ast",
                                      QStringLiteral("Print the Tree-sitter error nodes and the repair pass for a file (parser development aid)."),
                                      QStringLiteral("path"));
    parser.addOption(debugAstOption);

    QCommandLineOption indexFactsOption(QStringList() << "index-facts",
                                        QStringLiteral("Read file paths from stdin and print one line of project-index facts (JSON) per file."));
    parser.addOption(indexFactsOption);

    QCommandLineOption indexProjectOption(QStringList() << "index-project",
                                          QStringLiteral("Build (or refresh) the project index for a folder and print its statistics."),
                                          QStringLiteral("root"));
    parser.addOption(indexProjectOption);

    QCommandLineOption alsoIndexOption(QStringList() << "also-index",
                                        QStringLiteral("Additional folder to include in --index-project (repeatable; useful for a separate SQL schema)."),
                                        QStringLiteral("root"));
    parser.addOption(alsoIndexOption);

    QCommandLineOption indexRelationsOption(QStringList() << "index-relations",
                                            QStringLiteral("With --index-project: print the cross-file Calls / Called By of one file's symbols."),
                                            QStringLiteral("path"));
    parser.addOption(indexRelationsOption);

    QCommandLineOption indexEdgesOption(QStringList() << "index-edges",
                                        QStringLiteral("With --index-project: print every cross-file call edge, one JSON object per line."));
    parser.addOption(indexEdgesOption);

    QCommandLineOption outlineOption(QStringList() << "outline",
                                     QStringLiteral("Compact outline of one file (names, kinds, lines, signatures, relation names; no snippets). "
                                                    "With --index-project, cross-file relations are included."),
                                     QStringLiteral("path"));
    parser.addOption(outlineOption);

    QCommandLineOption formatOption(QStringList() << "format",
                                    QStringLiteral("Output format for --outline and the queries: json (default) or text."),
                                    QStringLiteral("json|text"), QStringLiteral("json"));
    parser.addOption(formatOption);

    QCommandLineOption findOption(QStringList() << "find",
                                  QStringLiteral("With --index-project: definitions named <name> (or Owner.name) across the project."),
                                  QStringLiteral("name"));
    parser.addOption(findOption);

    QCommandLineOption searchOption(QStringList() << "search",
                                    QStringLiteral("With --index-project: ranked search over symbol names and file names "
                                                   "(exact, prefix, camelCase initials, substring, subsequence)."),
                                    QStringLiteral("query"));
    parser.addOption(searchOption);

    QCommandLineOption kindOption(QStringList() << "kind",
                                  QStringLiteral("With --search: only these kinds, comma separated (function,class,method,route,file...)."),
                                  QStringLiteral("kinds"));
    parser.addOption(kindOption);

    QCommandLineOption languageOption(QStringList() << "language",
                                      QStringLiteral("With --search: only this language."), QStringLiteral("language"));
    parser.addOption(languageOption);

    QCommandLineOption inPathOption(QStringList() << "in",
                                    QStringLiteral("With --search: only paths containing this text."), QStringLiteral("text"));
    parser.addOption(inPathOption);

    QCommandLineOption limitOption(QStringList() << "limit",
                                   QStringLiteral("With --search: maximum results (default 50)."), QStringLiteral("n"), QStringLiteral("50"));
    parser.addOption(limitOption);

    QCommandLineOption callersOption(QStringList() << "callers",
                                     QStringLiteral("With --index-project: everything that calls <name> (same-file and cross-file)."),
                                     QStringLiteral("name"));
    parser.addOption(callersOption);

    QCommandLineOption calleesOption(QStringList() << "callees",
                                     QStringLiteral("With --index-project: everything <name> calls (same-file and cross-file)."),
                                     QStringLiteral("name"));
    parser.addOption(calleesOption);

    QCommandLineOption looseOption(QStringList() << "loose",
                                    QStringLiteral("With --callers: include unresolved name-only call sites as low-confidence candidates."));
    parser.addOption(looseOption);

    QCommandLineOption linksAtOption(QStringList() << "links-at",
                                     QStringLiteral("With --index-project and --symbol-name: definitions, call sites, calls and page/route links of the "
                                                    "symbol at <path>:<line>[:<column>] (1-based), as JSON for editors."),
                                     QStringLiteral("path:line[:column]"));
    parser.addOption(linksAtOption);

    QCommandLineOption symbolNameOption(QStringList() << "symbol-name",
                                        QStringLiteral("With --links-at: the word at that position."), QStringLiteral("name"));
    parser.addOption(symbolNameOption);

    QCommandLineOption routesOption(QStringList() << "routes",
                                    QStringLiteral("With --index-project: every backend route and the client calls that reach it."));
    parser.addOption(routesOption);

    QCommandLineOption noIndexOption(QStringList() << "no-index",
                                     QStringLiteral("Do not build the project index (cross-file relations fall back to the per-file JS/TS crawl)."));
    parser.addOption(noIndexOption);

    QCommandLineOption cppPrepassOption(QStringList() << "cpp-prepass",
                                        QStringLiteral("Print a C/C++ file as the grammar sees it, after the macro pre-pass (parser development aid)."),
                                        QStringLiteral("path"));
    parser.addOption(cppPrepassOption);

    parser.process(app);

    if (parser.isSet(cppPrepassOption)) {
        QFile file(resolveCliPath(parser.value(cppPrepassOption), QDir::currentPath()));
        if (!file.open(QIODevice::ReadOnly)) {
            return 1;
        }
        std::cout << SymbolParser::cppPrepassed(file.readAll()).toStdString();
        return 0;
    }

    if (parser.isSet(indexFactsOption)) {
        QTextStream qin(stdin);
        qin.setCodec("UTF-8");
        SymbolParser symbolParser;
        while (true) {
            const QString line = qin.readLine();
            if (line.isNull()) {
                break;
            }
            const QString path = line.trimmed();
            if (path.isEmpty()) {
                continue;
            }
            const QFileInfo info(path);
            QVariantMap analysis = symbolParser.parseFile(info.absoluteFilePath());
            analysis.insert(QStringLiteral("path"), info.absoluteFilePath());
            const ProjectIndex::FileFacts facts = ProjectIndex::factsFromAnalysis(analysis, info.size(),
                                                                                  info.lastModified().toMSecsSinceEpoch());
            QVariantMap payload = ProjectIndex::factsToVariant(facts);
            payload.insert(QStringLiteral("path"), info.absoluteFilePath());
            std::cout << QJsonDocument(QJsonObject::fromVariantMap(payload)).toJson(QJsonDocument::Compact).toStdString()
                      << std::endl;
        }
        return 0;
    }

    const bool textFormat = parser.value(formatOption) == QStringLiteral("text");
    auto printJson = [](const QVariant &value) {
        const QJsonDocument doc = value.type() == QVariant::List ? QJsonDocument(QJsonArray::fromVariantList(value.toList()))
                                                                 : QJsonDocument(QJsonObject::fromVariantMap(value.toMap()));
        std::cout << doc.toJson(QJsonDocument::Indented).toStdString() << std::endl;
    };

    if (parser.isSet(outlineOption) && !parser.isSet(indexProjectOption)) {
        const QString targetPath = resolveCliPath(parser.value(outlineOption), QDir::currentPath());
        SymbolParser symbolParser;
        const QVariantMap outline = AgentQueries::outline(symbolParser.parseFile(targetPath), QFileInfo(targetPath).absolutePath());
        if (textFormat) {
            std::cout << AgentQueries::outlineText(outline).toStdString() << std::endl;
        } else {
            printJson(outline);
        }
        return 0;
    }

    if (parser.isSet(indexProjectOption)) {
        ProjectIndex::BuildOptions options;
        options.root = resolveCliPath(parser.value(indexProjectOption), QDir::currentPath());
        for (const QString &extraRoot : parser.values(alsoIndexOption)) {
            options.alsoRoots.append(resolveCliPath(extraRoot, QDir::currentPath()));
        }
        options.helperPath = QCoreApplication::applicationFilePath();
        const ProjectIndex::SnapshotPtr snapshot = ProjectIndex::build(options);
        auto analyse = [](const QString &path) {
            SymbolParser symbolParser;
            QVariantMap analysis = symbolParser.parseFile(path);
            analysis.insert(QStringLiteral("path"), QFileInfo(path).absoluteFilePath());
            return analysis;
        };
        if (parser.isSet(outlineOption)) {
            const QString targetPath = resolveCliPath(parser.value(outlineOption), QDir::currentPath());
            const QVariantMap outline = AgentQueries::outline(ProjectIndex::augmentAnalysis(analyse(targetPath), snapshot), snapshot->root);
            if (textFormat) {
                std::cout << AgentQueries::outlineText(outline).toStdString() << std::endl;
            } else {
                printJson(outline);
            }
            return 0;
        }
        auto printList = [&](const QVariantList &list, const std::function<QString(const QVariantMap &)> &line) {
            if (!textFormat) {
                printJson(list);
                return;
            }
            for (const QVariant &entry : list) {
                std::cout << line(entry.toMap()).toStdString() << std::endl;
            }
        };
        if (parser.isSet(findOption)) {
            printList(AgentQueries::findDefinitions(snapshot, parser.value(findOption)), [](const QVariantMap &item) {
                return QStringLiteral("%1 %2%3 @ %4:%5").arg(item.value(QStringLiteral("kind")).toString(), item.value(QStringLiteral("name")).toString(),
                                                           item.value(QStringLiteral("signature")).toString(),
                                                           item.value(QStringLiteral("path")).toString(), item.value(QStringLiteral("line")).toString());
            });
            return 0;
        }
        if (parser.isSet(searchOption)) {
            const QVariantList matches = AgentQueries::searchSymbols(snapshot, parser.value(searchOption), QStringList{parser.value(kindOption)},
                                                                       parser.value(languageOption), parser.value(inPathOption),
                                                                       parser.value(limitOption).toInt());
            printList(matches,
                      [](const QVariantMap &item) {
                          return QStringLiteral("%1 %2 @ %3:%4").arg(item.value(QStringLiteral("kind")).toString(), item.value(QStringLiteral("name")).toString(),
                                                                     item.value(QStringLiteral("path")).toString(), item.value(QStringLiteral("line")).toString());
                      });
            if (matches.isEmpty()) {
                QTextStream(stderr) << "no matches\n";
            }
            return 0;
        }
        if (parser.isSet(callersOption) || parser.isSet(calleesOption)) {
            const bool callers = parser.isSet(callersOption);
            const QString field = callers ? QStringLiteral("calledBy") : QStringLiteral("calls");
            printList(AgentQueries::relationsOf(snapshot, parser.value(callers ? callersOption : calleesOption), field, analyse,
                                                 callers && parser.isSet(looseOption)),
                      [&](const QVariantMap &item) {
                          QStringList lines{item.value(QStringLiteral("definition")).toString()};
                          for (const QVariant &entry : item.value(field).toList()) {
                              const QVariantMap relation = entry.toMap();
                              lines.append(QStringLiteral("  %1 %2 @ %3:%4%5")
                                               .arg(callers ? QStringLiteral("<-") : QStringLiteral("->"),
                                                    relation.value(QStringLiteral("name")).toString(),
                                                    relation.value(QStringLiteral("path")).toString(),
                                                    relation.value(QStringLiteral("line")).toString(),
                                                    relation.value(QStringLiteral("confidence")).toString().isEmpty()
                                                        ? QString()
                                                        : QStringLiteral(" (%1)").arg(relation.value(QStringLiteral("confidence")).toString())));
                          }
                          if (item.contains(QStringLiteral("calledByTotal"))) {
                              lines.append(QStringLiteral("  (%1 callers in total)").arg(item.value(QStringLiteral("calledByTotal")).toInt()));
                          }
                          if (item.contains(QStringLiteral("unlinkedCallSites"))) {
                              lines.append(QStringLiteral("  note: %1 unlinked call sites by name; confirm with grep or use --loose")
                                               .arg(item.value(QStringLiteral("unlinkedCallSites")).toInt()));
                          }
                          for (const QVariant &entry : item.value(QStringLiteral("looseCalledBy")).toList()) {
                              const QVariantMap relation = entry.toMap();
                              lines.append(QStringLiteral("  ? %1 @ %2:%3 (low, unresolved)")
                                               .arg(relation.value(QStringLiteral("name")).toString(), relation.value(QStringLiteral("path")).toString(),
                                                    relation.value(QStringLiteral("line")).toString()));
                          }
                          return lines.join(QLatin1Char('\n'));
                      });
            return 0;
        }
        if (parser.isSet(linksAtOption)) {
            static const QRegularExpression position(QStringLiteral(R"(^(.+?):(\d+)(?::(\d+))?$)"));
            const QRegularExpressionMatch match = position.match(parser.value(linksAtOption));
            if (!match.hasMatch() || parser.value(symbolNameOption).isEmpty()) {
                std::cerr << "Error: --links-at needs <path>:<line>[:<column>] and --symbol-name <name>" << std::endl;
                return 1;
            }
            printJson(AgentQueries::linksAt(snapshot, resolveCliPath(match.captured(1), QDir::currentPath()), match.captured(2).toInt(),
                                            match.captured(3).toInt(), parser.value(symbolNameOption), analyse));
            return 0;
        }
        if (parser.isSet(routesOption)) {
            printList(AgentQueries::routes(snapshot), [](const QVariantMap &item) {
                QString line = QStringLiteral("%1 @ %2:%3").arg(item.value(QStringLiteral("route")).toString(),
                                                                item.value(QStringLiteral("path")).toString(),
                                                                item.value(QStringLiteral("line")).toString());
                if (item.contains(QStringLiteral("mountedUnder"))) {
                    line += QStringLiteral("  (mounted under ") + item.value(QStringLiteral("mountedUnder")).toStringList().join(QStringLiteral(", "))
                        + QLatin1Char(')');
                }
                if (item.contains(QStringLiteral("calledFrom"))) {
                    line += QStringLiteral("  <- ") + item.value(QStringLiteral("calledFrom")).toStringList().join(QStringLiteral(", "));
                }
                return line;
            });
            return 0;
        }
        if (parser.isSet(indexEdgesOption)) {
            const QDir root(snapshot->root);
            for (const ProjectIndex::Edge &edge : snapshot->edges) {
                const QVariantMap item{
                    {QStringLiteral("from"), root.relativeFilePath(edge.fromPath)},
                    {QStringLiteral("caller"), edge.fromKey.isEmpty() ? QStringLiteral("(top level)") : edge.fromName},
                    {QStringLiteral("line"), edge.siteLine},
                    {QStringLiteral("to"), root.relativeFilePath(edge.to.path)},
                    {QStringLiteral("callee"), edge.to.owner.isEmpty() ? edge.to.name : edge.to.owner + QLatin1Char('.') + edge.to.name},
                    {QStringLiteral("calleeKind"), edge.to.kind},
                    {QStringLiteral("calleeLine"), edge.to.line},
                    {QStringLiteral("via"), edge.via},
                    {QStringLiteral("confidence"), edge.confidence},
                };
                std::cout << QJsonDocument(QJsonObject::fromVariantMap(item)).toJson(QJsonDocument::Compact).toStdString() << '\n';
            }
            std::cout.flush();
            return 0;
        }
        if (!parser.isSet(indexRelationsOption)) {
            std::cout << QJsonDocument(QJsonObject::fromVariantMap(snapshot->stats)).toJson(QJsonDocument::Indented).toStdString()
                      << std::endl;
            return 0;
        }
        const QString targetPath = resolveCliPath(parser.value(indexRelationsOption), QDir::currentPath());
        SymbolParser symbolParser;
        QVariantMap analysis = symbolParser.parseFile(targetPath);
        analysis.insert(QStringLiteral("path"), targetPath);
        analysis = ProjectIndex::augmentAnalysis(analysis, snapshot);
        // Compact view: symbol -> cross-file relation names.
        QVariantList out;
        std::function<void(const QVariantList &, const QString &)> collect = [&](const QVariantList &symbols, const QString &owner) {
            for (const QVariant &entry : symbols) {
                const QVariantMap symbol = entry.toMap();
                const QString name = owner.isEmpty() ? symbol.value(QStringLiteral("name")).toString()
                                                     : owner + QLatin1Char('.') + symbol.value(QStringLiteral("name")).toString();
                QVariantMap item;
                for (const QString &field : {QStringLiteral("calls"), QStringLiteral("calledBy")}) {
                    QVariantList relations;
                    for (const QVariant &relationEntry : symbol.value(field).toList()) {
                        const QVariantMap relation = relationEntry.toMap();
                        const QString relationPath = relation.value(QStringLiteral("path")).toString();
                        if (relationPath.isEmpty() || QFileInfo(relationPath).absoluteFilePath() == targetPath) {
                            continue;
                        }
                        relations.append(QVariantMap{
                            {QStringLiteral("name"), relation.value(QStringLiteral("name"))},
                            {QStringLiteral("kind"), relation.value(QStringLiteral("kind"))},
                            {QStringLiteral("path"), QDir(options.root).relativeFilePath(relationPath)},
                            {QStringLiteral("line"), relation.value(QStringLiteral("line"))},
                            {QStringLiteral("confidence"), relation.value(QStringLiteral("confidence"))},
                        });
                    }
                    if (!relations.isEmpty()) {
                        item.insert(field, relations);
                    }
                }
                if (symbol.contains(QStringLiteral("definition"))) {
                    const QVariantMap body = symbol.value(QStringLiteral("definition")).toMap();
                    item.insert(QStringLiteral("definition"), QStringLiteral("%1:%2").arg(
                        QDir(options.root).relativeFilePath(body.value(QStringLiteral("path")).toString()),
                        body.value(QStringLiteral("line")).toString()));
                }
                QStringList declarations;
                for (const QVariant &entry : symbol.value(QStringLiteral("declaredIn")).toList()) {
                    const QVariantMap declaration = entry.toMap();
                    declarations.append(QStringLiteral("%1:%2").arg(
                        QDir(options.root).relativeFilePath(declaration.value(QStringLiteral("path")).toString()),
                        declaration.value(QStringLiteral("line")).toString()));
                }
                if (!declarations.isEmpty()) {
                    item.insert(QStringLiteral("declaredIn"), declarations);
                }
                if (!item.isEmpty()) {
                    item.insert(QStringLiteral("symbol"), name);
                    item.insert(QStringLiteral("line"), symbol.value(QStringLiteral("line")));
                    if (symbol.contains(QStringLiteral("calledByTotal"))) {
                        item.insert(QStringLiteral("calledByTotal"), symbol.value(QStringLiteral("calledByTotal")));
                    }
                    out.append(item);
                }
                collect(symbol.value(QStringLiteral("members")).toList(), name);
            }
        };
        collect(analysis.value(QStringLiteral("symbols")).toList(), QString());
        // Routes this file serves, with the client calls that reach them, and
        // this file's own HTTP calls with the routes they reach.
        for (const QVariant &entry : analysis.value(QStringLiteral("routes")).toList()) {
            const QVariantMap route = entry.toMap();
            QVariantList clients;
            for (const QVariant &clientEntry : route.value(QStringLiteral("calledFrom")).toList()) {
                const QVariantMap client = clientEntry.toMap();
                clients.append(QVariantMap{{QStringLiteral("name"), client.value(QStringLiteral("name"))},
                                           {QStringLiteral("path"), QDir(options.root).relativeFilePath(client.value(QStringLiteral("path")).toString())},
                                           {QStringLiteral("line"), client.value(QStringLiteral("line"))},
                                           {QStringLiteral("confidence"), client.value(QStringLiteral("confidence"))}});
            }
            if (!clients.isEmpty()) {
                out.append(QVariantMap{{QStringLiteral("route"), route.value(QStringLiteral("label"), route.value(QStringLiteral("path")))},
                                       {QStringLiteral("line"), route.value(QStringLiteral("line"))},
                                       {QStringLiteral("calledFrom"), clients}});
            }
        }
        for (const QVariant &entry : analysis.value(QStringLiteral("httpCalls")).toList()) {
            const QVariantMap call = entry.toMap();
            QVariantList routes;
            for (const QVariant &routeEntry : call.value(QStringLiteral("routes")).toList()) {
                const QVariantMap route = routeEntry.toMap();
                routes.append(QVariantMap{{QStringLiteral("name"), route.value(QStringLiteral("name"))},
                                          {QStringLiteral("path"), QDir(options.root).relativeFilePath(route.value(QStringLiteral("path")).toString())},
                                          {QStringLiteral("line"), route.value(QStringLiteral("line"))},
                                          {QStringLiteral("confidence"), route.value(QStringLiteral("confidence"))}});
            }
            out.append(QVariantMap{{QStringLiteral("httpCall"), QStringLiteral("%1 %2").arg(call.value(QStringLiteral("method")).toString(),
                                                                                         call.value(QStringLiteral("url")).toString())},
                                   {QStringLiteral("line"), call.value(QStringLiteral("line"))},
                                   {QStringLiteral("routes"), routes}});
        }
        std::cout << QJsonDocument(QJsonArray::fromVariantList(out)).toJson(QJsonDocument::Indented).toStdString() << std::endl;
        return 0;
    }

    if (parser.isSet(debugAstOption)) {
        const QString targetPath = resolveCliPath(parser.value(debugAstOption), QDir::currentPath());
        const QJsonDocument doc(QJsonObject::fromVariantMap(SymbolParser::debugAst(targetPath)));
        std::cout << doc.toJson(QJsonDocument::Indented).toStdString() << std::endl;
        return 0;
    }

    if (parser.isSet(dumpFileOption)) {
        const QString targetPath = resolveCliPath(parser.value(dumpFileOption), QDir::currentPath());
        SymbolParser symbolParser;
        const QVariantMap parsed = symbolParser.parseFile(targetPath);
        const QJsonDocument doc(QJsonObject::fromVariantMap(parsed));
        std::cout << doc.toJson(QJsonDocument::Compact).toStdString() << std::endl;
        return 0;
    }

    ProjectController controller;
    // Deterministic output: the CLI builds the project index before analysing.
    controller.setIndexMode(parser.isSet(noIndexOption) ? ProjectController::IndexMode::Off
                                                        : ProjectController::IndexMode::Synchronous);

    const QStringList args = parser.positionalArguments();
    if (!args.isEmpty()) {
        const QString rootPath = QFileInfo(args.at(0)).absoluteFilePath();
        if (QFileInfo::exists(rootPath) && QFileInfo(rootPath).isDir()) {
            controller.setRootPath(rootPath);
            waitForAnalysis(controller);
        } else if (!parser.isSet(interactiveOption)) {
            std::cerr << "Error: Project root path does not exist or is not a directory: "
                      << rootPath.toStdString() << std::endl;
            return 1;
        }
    } else if (!parser.isSet(interactiveOption)) {
        std::cerr << "Error: No project root path specified" << std::endl;
        parser.showHelp(1);
    }

    if (parser.isSet(interactiveOption)) {
        QTextStream qin(stdin);
        qin.setCodec("UTF-8");
        while (true) {
            const QString line = qin.readLine();
            if (line.isNull()) {
                break;
            }

            const QJsonDocument doc = QJsonDocument::fromJson(line.toUtf8());
            if (doc.isNull() || !doc.isObject()) {
                std::cerr << "Invalid JSON command" << std::endl;
                continue;
            }

            const QJsonObject cmdObj = doc.object();
            const QString command = cmdObj["command"].toString();
            const QJsonObject params = cmdObj["params"].toObject();

            if (command == QStringLiteral("setRootPath")) {
                controller.setRootPath(resolveCliPath(params["path"].toString(), QDir::currentPath()));
                waitForAnalysis(controller);
            } else if (command == QStringLiteral("selectPath")) {
                controller.selectPath(resolveCliPath(params["path"].toString(), controller.rootPath()));
                waitForAnalysis(controller);
            } else if (command == QStringLiteral("selectSymbol")) {
                controller.selectSymbol(params["index"].toInt());
            } else if (command == QStringLiteral("selectSymbolByData")) {
                controller.selectSymbolByData(params.toVariantMap());
                waitForAnalysis(controller);
            } else if (command == QStringLiteral("toggleExpanded")) {
                FileSystemModel *fsModel = qobject_cast<FileSystemModel *>(controller.fileSystemModel());
                if (fsModel) {
                    fsModel->toggleExpanded(resolveCliPath(params["path"].toString(), controller.rootPath()));
                }
            } else if (command == QStringLiteral("exit")) {
                break;
            } else if (command == QStringLiteral("getState") || command == QStringLiteral("getProjectSummary")) {
                // Print current state below.
            } else {
                std::cerr << "Unknown command: " << command.toStdString() << std::endl;
            }

            printState(controller);
        }
        return 0;
    }

    if (parser.isSet(selectPathOption)) {
        controller.selectPath(resolveCliPath(parser.value(selectPathOption), controller.rootPath()));
        waitForAnalysis(controller);
        if (parser.isSet(selectSymbolOption)) {
            bool ok = false;
            const int symbolIndex = parser.value(selectSymbolOption).toInt(&ok);
            if (ok) {
                controller.selectSymbol(symbolIndex);
            }
        }
    }

    printState(controller);
    return 0;
}
