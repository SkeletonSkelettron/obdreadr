#include "recordingviewer.h"

#include "derived.h"
#include "gps.h"
#include "obd/pids.h"
#include "recording.h"
#include "recordingnames.h"
#include "sensorseries.h"

#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QLocale>
#include <QPointer>
#include <QSettings>
#include <QThreadPool>

#include <algorithm>
#include <limits>

namespace {

// The summary uses the fuel settings of the Fuel tab.
recording::FuelSettings fuelSettings()
{
    const QSettings settings;
    recording::FuelSettings fuel;
    fuel.kind = fuel::Kind(std::clamp(settings.value(QStringLiteral("fuel/type"), 0).toInt(), 0, 2));
    fuel.engineLiters = settings.value(QStringLiteral("fuel/engineLiters"), 1.6).toDouble();
    fuel.correction = settings.value(QStringLiteral("fuel/correction"), 100).toInt() / 100.0;
    fuel.price = settings.value(QStringLiteral("fuel/price"), 0.0).toDouble();
    return fuel;
}

QVariantList toVariant(const QList<QPair<QString, QString>> &summary)
{
    QVariantList list;
    for (const auto &item : summary)
        list << QVariantMap{{QStringLiteral("label"), item.first}, {QStringLiteral("value"), item.second}};
    return list;
}

} // namespace

RecordingViewer::RecordingViewer(QObject *parent)
    : QObject(parent)
{
}

void RecordingViewer::setPath(const QString &path)
{
    if (m_path == path)
        return;
    m_path = path;
    emit pathChanged();
    load();
}

void RecordingViewer::load()
{
    qDeleteAll(m_series);
    m_series.clear();
    m_summary.clear();
    m_loaded = false;
    m_error.clear();
    m_name = recordingnames::name(QSettings(), QFileInfo(m_path).fileName());
    m_date.clear();

    QFile file(m_path);
    if (!file.open(QIODevice::ReadOnly)) {
        m_error = tr("Cannot open the recording: %1").arg(file.errorString());
        emit loadedChanged();
        return;
    }
    QString error;
    const std::optional<recording::Data> data = recording::parse(file.readAll(), &error);
    if (!data) {
        m_error = error;
        emit loadedChanged();
        return;
    }

    m_startTime = data->firstTime;
    m_endTime = data->lastTime;
    if (data->start.isValid())
        m_date = QLocale().toString(data->start.addMSecs(qint64(data->firstTime * 1000)), QLocale::ShortFormat);

    int index = 0;
    for (const recording::Column &column : data->columns) {
        // The position is no chart; GPS speed is.
        if (column.points.empty() || gps::isPosition(column.pid))
            continue;
        const obd::PidInfo *info = column.pid >= 0 ? obd::findPid(quint8(column.pid)) : nullptr;
        double lo = std::numeric_limits<double>::max();
        double hi = std::numeric_limits<double>::lowest();
        for (const recording::Point &p : column.points) {
            lo = std::min(lo, p.v);
            hi = std::max(hi, p.v);
        }
        // Shown in the UI language; the file has the English names.
        const QString name = info                ? obd::displayName(*info)
                             : column.pid == -1 ? QCoreApplication::translate("ObdSession", "Battery voltage (adapter)")
                             : column.pid == gps::kSpeedPid ? QCoreApplication::translate("ObdSession", "GPS speed")
                             : column.pid == derived::kTorquePid ? QCoreApplication::translate("ObdSession", "Engine torque")
                             : column.pid == derived::kPowerPid ? QCoreApplication::translate("ObdSession", "Engine power")
                                                : column.name;
        auto *series = new SensorSeries(name, column.unit, info ? info->decimals : (column.pid == -1 ? 2 : 1),
                                        info ? info->min : lo, info ? info->max : hi,
                                        SensorSeries::paletteColor(index++), nullptr, this);
        series->setRetention(std::numeric_limits<double>::max());
        for (const recording::Point &p : column.points)
            series->append(p.t, p.v);
        m_series << series;
    }

    m_summary = toVariant(recording::summarize(*data, fuelSettings()));

    m_loaded = true;
    emit loadedChanged();
}

RecordingSummary::RecordingSummary(QObject *parent)
    : QObject(parent)
{
}

void RecordingSummary::load(const QString &path)
{
    const std::uint64_t generation = ++m_generation;
    m_loading = true;
    m_error.clear();
    m_summary.clear();
    emit summaryChanged();

    const recording::FuelSettings fuel = fuelSettings();
    QPointer<RecordingSummary> self(this);
    QThreadPool::globalInstance()->start([self, generation, path, fuel] {
        QString error;
        QList<QPair<QString, QString>> summary;
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) {
            error = RecordingViewer::tr("Cannot open the recording: %1").arg(file.errorString());
        } else if (const std::optional<recording::Data> data = recording::parse(file.readAll(), &error)) {
            summary = recording::summarize(*data, fuel);
        }
        // Back on the UI thread, where the object may be gone or loading
        // another recording by then.
        QMetaObject::invokeMethod(QCoreApplication::instance(), [self, generation, error, summary] {
            if (!self || self->m_generation != generation)
                return;
            self->m_loading = false;
            self->m_error = error;
            self->m_summary = toVariant(summary);
            emit self->summaryChanged();
        }, Qt::QueuedConnection);
    });
}
