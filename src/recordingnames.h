#pragma once

#include <QSettings>
#include <QString>
#include <QStringList>

// The names the user gives to recordings, kept by file name in the settings
// (`recordings/names/<file name>`) and not in the file or its name: the CSV
// stays as it was recorded, and the one being written can be named too.
// Pure apart from the QSettings it is given, so the tests drive it directly.
namespace recordingnames {

constexpr int kMaxLength = 60;

// Empty for a recording without a name.
QString name(const QSettings &settings, const QString &fileName);

// Spaces are tidied and long names cut; an empty name removes it.
void setName(QSettings &settings, const QString &fileName, const QString &name);

// Forgets the names of recordings that are gone (only the newest files are
// kept). An empty list changes nothing: more likely a folder that could not
// be read than every recording gone.
void keepOnly(QSettings &settings, const QStringList &fileNames);

// What an exported recording is called: obd_<date>_<time>_<name>.csv, the
// name in place of the adapter's, without characters that files or URLs
// cannot have. The file's own name when the recording has no usable one.
QString exportFileName(const QString &fileName, const QString &name);

} // namespace recordingnames
