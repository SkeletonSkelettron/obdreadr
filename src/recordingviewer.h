#pragma once

#include <QList>
#include <QObject>
#include <QString>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

#include <cstdint>

class SensorSeries;

// Opens a recording for the recording page: one series per sensor with
// readings, for the charts, and a summary of the drive.
class RecordingViewer : public QObject
{
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(QString path READ path WRITE setPath NOTIFY pathChanged)
    Q_PROPERTY(bool loaded READ loaded NOTIFY loadedChanged)
    Q_PROPERTY(QString error READ error NOTIFY loadedChanged)
    Q_PROPERTY(QString title READ title NOTIFY loadedChanged)
    Q_PROPERTY(QString date READ date NOTIFY loadedChanged)
    Q_PROPERTY(QList<QObject *> series READ series NOTIFY loadedChanged)
    Q_PROPERTY(double startTime READ startTime NOTIFY loadedChanged)
    Q_PROPERTY(double endTime READ endTime NOTIFY loadedChanged)
    Q_PROPERTY(QVariantList summary READ summary NOTIFY loadedChanged)

public:
    explicit RecordingViewer(QObject *parent = nullptr);

    QString path() const { return m_path; }
    void setPath(const QString &path);
    bool loaded() const { return m_loaded; }
    QString error() const { return m_error; }
    // The name the user gave the recording, else its date.
    QString title() const { return m_name.isEmpty() ? m_date : m_name; }
    QString date() const { return m_date; }
    QList<QObject *> series() const { return m_series; }
    double startTime() const { return m_startTime; }
    double endTime() const { return m_endTime; }
    // [{label, value}]
    QVariantList summary() const { return m_summary; }

signals:
    void pathChanged();
    void loadedChanged();

private:
    void load();

    QString m_path;
    bool m_loaded = false;
    QString m_error;
    QString m_name;
    QString m_date;
    QList<QObject *> m_series;
    double m_startTime = 0;
    double m_endTime = 0;
    QVariantList m_summary;
};

// Only the summary of a recording, for the Statistics button of the
// recording list: worked out off the UI thread (a long recording takes a
// moment to read), with no series for charts.
class RecordingSummary : public QObject
{
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(bool loading READ loading NOTIFY summaryChanged)
    Q_PROPERTY(QString error READ error NOTIFY summaryChanged)
    Q_PROPERTY(QVariantList summary READ summary NOTIFY summaryChanged)

public:
    explicit RecordingSummary(QObject *parent = nullptr);

    // Reads the file again each time, so a recording still being written
    // shows what it has so far.
    Q_INVOKABLE void load(const QString &path);

    bool loading() const { return m_loading; }
    QString error() const { return m_error; }
    // [{label, value}]
    QVariantList summary() const { return m_summary; }

signals:
    void summaryChanged();

private:
    std::uint64_t m_generation = 0;
    bool m_loading = false;
    QString m_error;
    QVariantList m_summary;
};
