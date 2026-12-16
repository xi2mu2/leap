#pragma once

#include <QJsonObject>
#include <QString>
#include <QVector>

struct FindOptions {
    bool caseSensitive = false;
    bool wholeWord = false;
    bool useRegex = false;
};

struct FindMatch {
    QString nodeId;
    int blockIndex = -1;
    int start = 0;
    int length = 0;
    QString preview;
    QString matchedText;
    QString nodePath;
};

class FindReplaceEngine {
public:
    static bool validatePattern(const QString& query, const FindOptions& options,
                                QString* error = nullptr);
    static QVector<FindMatch> findMatches(const QJsonObject& doc, const QString& query,
                                          const FindOptions& options);
    static bool replaceOne(QJsonObject& doc, const FindMatch& match, const QString& replacement,
                           QString* error = nullptr);
    static int replaceAll(QJsonObject& doc, const QString& query, const QString& replacement,
                          const FindOptions& options, QString* error = nullptr);
};
