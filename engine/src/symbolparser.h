#pragma once

#include <QObject>
#include <QVariantMap>

class SymbolParser final : public QObject
{
    Q_OBJECT

public:
    explicit SymbolParser(QObject *parent = nullptr);

    QVariantMap parseFile(const QString &path) const;

    static QVariantMap makeResultSkeleton(const QString &path, const QString &fileName, const QString &language);
    static QString formatByteSize(qint64 bytes);
    // Parser development aid: Tree-sitter error/missing nodes and the result of
    // the branch-scoped repair pass for one file (see lumencode-cli --debug-ast).
    static QVariantMap debugAst(const QString &path);
    // The C/C++ source as the grammar sees it (after the macro pre-pass).
    static QByteArray cppPrepassed(const QByteArray &source);
    static QVariantList findRelatedFilesPublic(const QString &path);
    static QVariantMap makeSymbolPublic(const QString &kind, const QString &name, int line, const QString &detail,
                                        const QVariantList &members, const QString &snippet);

private:
    QVariantMap parseFileAnalysis(const QString &path) const;
    static QVariantMap makeOversizedFileResult(const QString &path, const QString &language,
                                               qint64 size, qint64 limit);
    QVariantMap parsePhpTreeSitter(const QString &path, const QString &text) const;
    QVariantMap parseSwiftTreeSitter(const QString &path, const QString &text) const;
    QVariantMap parseScriptLikeTreeSitter(const QString &path, const QString &text, const QString &language) const;
    QVariantMap parseCssTreeSitter(const QString &path, const QString &text) const;
    QVariantMap parsePythonTreeSitter(const QString &path, const QString &text) const;
    QVariantMap parseRustTreeSitter(const QString &path, const QString &text) const;
    QVariantMap parseJavaTreeSitter(const QString &path, const QString &text) const;
    QVariantMap parseCSharpTreeSitter(const QString &path, const QString &text) const;
    QVariantMap parsePython(const QString &path, const QString &text) const;
    QVariantMap parseCppLike(const QString &path, const QString &text, const QString &language) const;
    QVariantMap parseJava(const QString &path, const QString &text) const;
    QVariantMap parseCSharp(const QString &path, const QString &text) const;
    QVariantMap parseRust(const QString &path, const QString &text) const;
    QVariantMap parseCppTreeSitter(const QString &path, const QString &text) const;
    QVariantMap parseKotlin(const QString &path, const QString &text) const;
    QVariantMap parseRuby(const QString &path, const QString &text) const;
    QVariantMap parseStylesheetDialect(const QString &path, const QString &text, const QString &language) const;
    QVariantMap parseGoTreeSitter(const QString &path, const QString &text) const;
    QVariantMap parseShell(const QString &path, const QString &text) const;
    QVariantMap parseSql(const QString &path, const QString &text) const;
    QVariantMap parseVbNet(const QString &path, const QString &text) const;
    QVariantMap parseObjectiveC(const QString &path, const QString &text, const QString &language) const;

    QVariantMap parsePhp(const QString &path, const QString &text) const;
    QVariantMap parseScriptLike(const QString &path, const QString &text, bool reactMode) const;
    QVariantMap parseQml(const QString &path, const QString &text) const;
    QVariantMap parseHtml(const QString &path, const QString &text) const;
    QVariantMap parseCss(const QString &path, const QString &text) const;
    QVariantMap parseJson(const QString &path, const QString &text) const;
    QVariantMap parseRequirements(const QString &path, const QString &text) const;

    static QString detectLanguage(const QString &path);
    static QVariantMap makeSymbol(const QString &kind, const QString &name, int line,
                                  const QString &detail = QString(),
                                  const QVariantList &members = {},
                                  const QString &snippet = QString());
    static QVariantList parseClassMembers(const QString &body, const QString &language);
    static QVariantList parseObjectMembers(const QString &body);
    static QStringList extractHtmlClasses(const QString &text);
    static QStringList extractCssClasses(const QString &text);
    static QVariantList findHtmlConsumersForAsset(const QString &path, const QString &assetType);
    static void enrichCssAnalysisWithHtmlUsage(QVariantMap &result, const QString &path, const QString &text);
    static QVariantList extractDependencyLinks(const QString &path, const QString &text);
    static QVariantList extractPythonDependencies(const QString &path, const QString &text);
    static QVariantList extractCppDependencies(const QString &path, const QString &text);
    static QVariantList extractJavaDependencies(const QString &text);
    static QVariantList extractCSharpDependencies(const QString &text);
    static QVariantList extractRustDependencies(const QString &text);
    static QVariantList extractObjectiveCDependencies(const QString &path, const QString &text);
    static QVariantList extractExpressRoutes(const QString &text);
    static QVariantList extractPythonRoutes(const QString &path, const QString &text);
    static QVariantList extractAspNetRoutes(const QString &path, const QString &text);
    static QVariantList findRelatedFiles(const QString &path);
    static QVariantMap extractPackageSummary(const QString &path, const QString &text);
};
