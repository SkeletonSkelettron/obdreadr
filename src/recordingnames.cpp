#include "recordingnames.h"

#include <QRegularExpression>
#include <QSet>

namespace recordingnames {

namespace {

QString key(const QString &fileName)
{
    return QStringLiteral("recordings/names/") + fileName;
}

} // namespace

QString name(const QSettings &settings, const QString &fileName)
{
    return settings.value(key(fileName)).toString();
}

void setName(QSettings &settings, const QString &fileName, const QString &name)
{
    if (fileName.isEmpty())
        return; // the key would be the whole group
    QString tidy = name.simplified();
    if (tidy.size() > kMaxLength) {
        // Not between the halves of a character such as an emoji.
        tidy.truncate(tidy[kMaxLength - 1].isHighSurrogate() ? kMaxLength - 1 : kMaxLength);
        tidy = tidy.trimmed();
    }
    if (tidy.isEmpty())
        settings.remove(key(fileName));
    else
        settings.setValue(key(fileName), tidy);
}

void keepOnly(QSettings &settings, const QStringList &fileNames)
{
    if (fileNames.isEmpty())
        return;
    const QSet<QString> kept(fileNames.begin(), fileNames.end());
    settings.beginGroup(QStringLiteral("recordings/names"));
    const QStringList named = settings.childKeys();
    for (const QString &fileName : named) {
        if (!kept.contains(fileName))
            settings.remove(fileName);
    }
    settings.endGroup();
}

QString exportFileName(const QString &fileName, const QString &name)
{
    static const QRegularExpression unsafe(QStringLiteral("[^\\p{L}\\p{M}\\p{N}.,()-]+"));
    static const QRegularExpression ends(QStringLiteral("^[-.,]+|[-.,]+$"));
    QString safe = name;
    safe.replace(unsafe, QStringLiteral("-"));
    safe.remove(ends);
    const QStringList parts = fileName.split(QLatin1Char('_'));
    if (safe.isEmpty() || parts.size() < 4) // obd_<yyyyMMdd>_<HHmmss>_<connection>.csv
        return fileName;
    return parts.mid(0, 3).join(QLatin1Char('_')) + QLatin1Char('_') + safe + QStringLiteral(".csv");
}

} // namespace recordingnames
