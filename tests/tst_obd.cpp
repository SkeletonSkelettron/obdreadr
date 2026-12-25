#include "accel.h"
#include "alerts.h"
#include "battery.h"
#include "cars.h"
#include "derived.h"
#include "dtchistory.h"
#include "report.h"
#include "service.h"
#include "drivestyle.h"
#include "customsensors.h"
#include "obd/batching.h"
#include "obd/dtc.h"
#include "obd/elmparser.h"
#include "obd/pids.h"
#include "fuel.h"
#include "fuelmeter.h"
#include "health.h"
#include "obd/monitors.h"
#include "obd/simecu.h"
#include "obd/vin.h"
#include "gps.h"
#include "recorder.h"
#include "recording.h"
#include "recordingnames.h"
#include "sensorseries.h"

#include <algorithm>
#include <functional>

#include <QDir>
#include <QFileInfo>
#include <QSettings>
#include <QTemporaryDir>
#include <QtTest>

namespace {

// Runs a command against the simulator and returns the cleaned answer lines.
QStringList ask(SimEcu &ecu, const QString &command, double t = 10)
{
    const QByteArray raw = ecu.handle(command.toLatin1(), t);
    const qsizetype prompt = raw.indexOf('>');
    return elm::cleanLines(elm::splitLines(raw.left(prompt)), command);
}

} // namespace

class TestObd : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        // The fuel meter keeps its figures in QSettings; not the user's.
        QVERIFY(m_settingsDir.isValid());
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_settingsDir.path());
        QCoreApplication::setOrganizationName(QStringLiteral("obdreadr-tests"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_obd"));
    }

    void splitsAndCleansLines()
    {
        const QByteArray raw("010C\r\rSEARCHING...\r41 0c 1a f8 \r\r");
        const QStringList lines = elm::cleanLines(elm::splitLines(raw), QStringLiteral("010C"));
        QCOMPARE(lines, QStringList{QStringLiteral("41 0C 1A F8")});
    }

    void findsErrors()
    {
        QCOMPARE(elm::errorIn({QStringLiteral("NO DATA")}), QStringLiteral("NO DATA"));
        QCOMPARE(elm::errorIn({QStringLiteral("UNABLE TO CONNECT")}), QStringLiteral("UNABLE TO CONNECT"));
        QCOMPARE(elm::errorIn({QStringLiteral("?")}), QStringLiteral("?"));
        QCOMPARE(elm::errorIn({QStringLiteral("BUS INIT: ...ERROR")}), QStringLiteral("BUS INIT ERROR"));
        QCOMPARE(elm::errorIn({QStringLiteral("410C1AF8")}), QString());
    }

    void readsSupportMaskFromSeveralEcus()
    {
        const QStringList lines = {QStringLiteral("4100BE3EA813"), QStringLiteral("41 00 80 00 00 01")};
        const auto mask = elm::supportedMask(lines, 0x00);
        QVERIFY(mask);
        QCOMPARE(*mask, 0xBE3EA813u | 0x80000001u);

        const QList<quint8> pids = obd::pidsFromMask(*mask, 0x00);
        QVERIFY(pids.contains(0x01));
        QVERIFY(pids.contains(0x0C));
        QVERIFY(pids.contains(0x0D));
        QVERIFY(pids.contains(0x20));
        QVERIFY(!pids.contains(0x02));
    }

    void ignoresAnswersForOtherPids()
    {
        QVERIFY(!elm::mode01Payload({QStringLiteral("410D32")}, 0x0C));
        QVERIFY(!elm::mode01Payload({QStringLiteral("NO DATA")}, 0x0C));
        const auto payload = elm::mode01Payload({QStringLiteral("410C1AF8")}, 0x0C);
        QVERIFY(payload);
        QCOMPARE(*payload, QByteArray::fromHex("1AF8"));
    }

    void decodesCommonPids()
    {
        QCOMPARE(*obd::decode(0x0C, QByteArray::fromHex("1AF8")), 1726.0);
        QCOMPARE(*obd::decode(0x0D, QByteArray::fromHex("32")), 50.0);
        QCOMPARE(*obd::decode(0x05, QByteArray::fromHex("7B")), 83.0);
        QCOMPARE(*obd::decode(0x11, QByteArray::fromHex("FF")), 100.0);
        QCOMPARE(*obd::decode(0x06, QByteArray::fromHex("80")), 0.0);
        QCOMPARE(*obd::decode(0x42, QByteArray::fromHex("3A98")), 15.0);
        QCOMPARE(*obd::decode(0x32, QByteArray::fromHex("FFFC")), -1.0);
        QCOMPARE(*obd::decode(0xA6, QByteArray::fromHex("0001E240")), 12345.6);
        QVERIFY(!obd::decode(0x0C, QByteArray::fromHex("1A"))); // too short
        QVERIFY(!obd::decode(0x01, QByteArray::fromHex("00000000"))); // bit field
    }

    void parsesCanVin()
    {
        const QStringList lines = {
            QStringLiteral("014"),
            QStringLiteral("0: 49 02 01 31 44 34"),
            QStringLiteral("1: 47 50 30 30 52 35 35"),
            QStringLiteral("2: 42 31 32 33 34 35 36"),
        };
        QCOMPARE(elm::parseVin(lines), QStringLiteral("1D4GP00R55B123456"));
    }

    void parsesLegacyVin()
    {
        const QStringList lines = {
            QStringLiteral("49 02 01 00 00 00 31"),
            QStringLiteral("49 02 02 44 34 47 50"),
            QStringLiteral("49 02 03 30 30 52 35"),
            QStringLiteral("49 02 04 35 42 31 32"),
            QStringLiteral("49 02 05 33 34 35 36"),
        };
        QCOMPARE(elm::parseVin(lines), QStringLiteral("1D4GP00R55B123456"));
    }

    void parsesVoltageAndProtocol()
    {
        QCOMPARE(*elm::parseVoltage({QStringLiteral("12.6V")}), 12.6);
        QVERIFY(!elm::parseVoltage({QStringLiteral("?")}));
        QCOMPARE(elm::protocolName(QStringLiteral("A6")), QStringLiteral("CAN 11 bit, 500 kbaud"));
        QCOMPARE(elm::protocolName(QStringLiteral("3")), QStringLiteral("ISO 9141-2"));
    }

    // The same steps ObdSession takes, against the simulated car.
    void discoversSimulatedCar()
    {
        SimEcu ecu;
        QVERIFY(ask(ecu, QStringLiteral("ATZ")).join(QLatin1Char(' ')).contains(QLatin1String("ELM327")));
        for (const char *command : {"ATE0", "ATL0", "ATS0", "ATH0", "ATSP0"})
            QCOMPARE(ask(ecu, QString::fromLatin1(command)), QStringList{QStringLiteral("OK")});

        QSet<quint8> supported;
        for (quint8 base = 0x00;; base += 0x20) {
            const auto mask = elm::supportedMask(ask(ecu, QStringLiteral("01") + obd::hex2(base)), base);
            QVERIFY2(mask, qPrintable(QStringLiteral("no mask for %1").arg(base)));
            for (quint8 pid : obd::pidsFromMask(*mask, base))
                supported.insert(pid);
            if (!(*mask & 1u))
                break;
        }
        for (quint8 pid : {0x04, 0x05, 0x0C, 0x0D, 0x0F, 0x10, 0x11, 0x42, 0x5C, 0x5E})
            QVERIFY2(supported.contains(pid), qPrintable(obd::hex2(pid)));
        QVERIFY(!supported.contains(0x0A));
        QVERIFY(supported.contains(0x40));

        for (quint8 pid : std::as_const(supported)) {
            if (obd::isSupportMaskPid(pid) || !obd::findPid(pid))
                continue;
            const auto payload = elm::mode01Payload(ask(ecu, QStringLiteral("01") + obd::hex2(pid)), pid);
            QVERIFY2(payload, qPrintable(obd::hex2(pid)));
            QVERIFY2(obd::decode(pid, *payload), qPrintable(obd::hex2(pid)));
        }

        const auto rpm = obd::decode(0x0C, *elm::mode01Payload(ask(ecu, QStringLiteral("010C"), 42), 0x0C));
        QVERIFY(*rpm > 500 && *rpm < 8000);

        QCOMPARE(elm::errorIn(ask(ecu, QStringLiteral("010A"))), QStringLiteral("NO DATA"));
        QCOMPARE(elm::parseVin(ask(ecu, QStringLiteral("0902"))), SimEcu::vin());
        QCOMPARE(*elm::parseVoltage(ask(ecu, QStringLiteral("ATRV"))), 14.1);
    }

    void decodesTroubleCodes()
    {
        QCOMPARE(dtc::fromBytes(0x01, 0x33), QStringLiteral("P0133"));
        QCOMPARE(dtc::fromBytes(0x44, 0x20), QStringLiteral("C0420"));
        QCOMPARE(dtc::fromBytes(0x9A, 0xBC), QStringLiteral("B1ABC"));
        QCOMPARE(dtc::fromBytes(0xC1, 0x00), QStringLiteral("U0100"));
    }

    void parsesTroubleCodeAnswers()
    {
        // CAN, one frame: count byte, then pairs.
        QCOMPARE(dtc::parse({QStringLiteral("43 02 01 33 04 20")}, 0x03),
                 (QStringList{QStringLiteral("P0133"), QStringLiteral("P0420")}));
        QCOMPARE(dtc::parse({QStringLiteral("4300")}, 0x03), QStringList());
        // CAN, multi-frame, with padding after the last code.
        const QStringList multi = {
            QStringLiteral("00A"),
            QStringLiteral("0: 43 04 01 33 04 20"),
            QStringLiteral("1: 01 71 03 01 55 55 55"),
        };
        QCOMPARE(dtc::parse(multi, 0x03),
                 (QStringList{QStringLiteral("P0133"), QStringLiteral("P0420"), QStringLiteral("P0171"),
                              QStringLiteral("P0301")}));
        // Older protocols: three codes per line, zero padded; two ECUs.
        const QStringList legacy = {
            QStringLiteral("43 01 33 04 20 00 00"),
            QStringLiteral("43 01 33 00 00 00 00"),
        };
        QCOMPARE(dtc::parse(legacy, 0x03), (QStringList{QStringLiteral("P0133"), QStringLiteral("P0420")}));
        // Pending codes answer with 47, not 43.
        QCOMPARE(dtc::parse({QStringLiteral("47 01 01 71")}, 0x07), QStringList{QStringLiteral("P0171")});
        QCOMPARE(dtc::parse({QStringLiteral("47 01 01 71")}, 0x03), QStringList());
        QCOMPARE(dtc::parse({QStringLiteral("NO DATA")}, 0x0A), QStringList());
    }

    void describesTroubleCodes()
    {
        QCOMPARE(dtc::describe(QStringLiteral("P0420")), QStringLiteral("Catalyst System Efficiency Below Threshold Bank 1"));
        QCOMPARE(dtc::describe(QStringLiteral("P0304")), QStringLiteral("Cylinder 4 Misfire Detected"));
        QCOMPARE(dtc::describe(QStringLiteral("P0599")), QStringLiteral("Thermostat Heater Control Circuit High"));
        // A maker's code without the make: only its category.
        QCOMPARE(dtc::describe(QStringLiteral("P1234")), QStringLiteral("Manufacturer-specific code"));
        QCOMPARE(dtc::describe(QStringLiteral("U0100")).isEmpty(), false);
    }

    void looksUpCodesByMake()
    {
        QCOMPARE(dtc::normalize(QStringLiteral(" p0420 ")), QStringLiteral("P0420"));
        QVERIFY(dtc::normalize(QStringLiteral("P0X20")).isEmpty());
        QVERIFY(dtc::normalize(QStringLiteral("P04200")).isEmpty());

        QVERIFY(dtc::isMakerSpecific(QStringLiteral("P1234")));
        QVERIFY(dtc::isMakerSpecific(QStringLiteral("P3300")));
        QVERIFY(!dtc::isMakerSpecific(QStringLiteral("P3400")));
        QVERIFY(!dtc::isMakerSpecific(QStringLiteral("P0420")));
        QVERIFY(dtc::isMakerSpecific(QStringLiteral("B1000")));
        QVERIFY(dtc::isMakerSpecific(QStringLiteral("C2000")));
        QVERIFY(!dtc::isMakerSpecific(QStringLiteral("U0100")));
        QVERIFY(!dtc::isMakerSpecific(QStringLiteral("B3000")));

        QCOMPARE(dtc::makeKey(QStringLiteral("Mercedes-Benz")), QStringLiteral("MERCEDES"));
        QCOMPARE(dtc::makeKey(QStringLiteral("vw")), QStringLiteral("VOLKSWAGEN"));
        QCOMPARE(dtc::makeKey(QStringLiteral("Chevrolet")), QStringLiteral("CHEVY"));

        // A generic code means the same on every car, whatever the make.
        dtc::Definition d = dtc::lookup(QStringLiteral("P0420"), QStringLiteral("Audi"));
        QCOMPARE(d.text, QStringLiteral("Catalyst System Efficiency Below Threshold Bank 1"));
        QVERIFY(d.make.isEmpty());
        QVERIFY(!d.makerSpecific);

        // The same maker's code differs between makes.
        d = dtc::lookup(QStringLiteral("P1100"), QStringLiteral("Toyota"));
        QCOMPARE(d.text, QStringLiteral("BARO Sensor Circuit"));
        QCOMPARE(d.make, QStringLiteral("Toyota"));
        QVERIFY(d.makerSpecific);
        d = dtc::lookup(QStringLiteral("p1100"), QStringLiteral("LEXUS"));
        QCOMPARE(d.text, QStringLiteral("BARO Sensor Circuit Malfunction"));
        QCOMPARE(d.make, QStringLiteral("Lexus"));
        QCOMPARE(dtc::lookup(QStringLiteral("P1690"), QStringLiteral("Chevrolet")).text, QStringLiteral("ECM Loop Overrun"));

        // A make the list lacks borrows from its group's other make.
        d = dtc::lookup(QStringLiteral("P1102"), QStringLiteral("Hyundai"));
        QCOMPARE(d.text, QStringLiteral("HO2S11 Heater Circuit High Voltage"));
        QCOMPARE(d.make, QStringLiteral("Kia"));

        // No definition for this make: nothing borrowed from other makers.
        d = dtc::lookup(QStringLiteral("P1100"), QStringLiteral("Chevrolet"));
        QVERIFY(d.text.isEmpty());
        QVERIFY(d.makerSpecific);
        QCOMPARE(dtc::describe(QStringLiteral("P1100"), QStringLiteral("Chevrolet")),
                 QStringLiteral("Manufacturer-specific code"));
        QVERIFY(dtc::lookup(QStringLiteral("P1100")).text.isEmpty());
        QVERIFY(dtc::lookup(QStringLiteral("nonsense")).text.isEmpty());
    }

    void decodesVins()
    {
        QVERIFY(vin::isValid(QStringLiteral("WVWZZZ1KZAW000001")));
        QVERIFY(!vin::isValid(SimEcu::vin())); // has an O
        QVERIFY(!vin::isValid(QStringLiteral("WVWZZZ1KZAW00000")));

        QCOMPARE(vin::make(QStringLiteral("WVWZZZ1KZAW000001")), QStringLiteral("Volkswagen"));
        QCOMPARE(vin::country(QStringLiteral("WVWZZZ1KZAW000001")), QStringLiteral("Germany"));
        QCOMPARE(vin::year(QStringLiteral("WVWZZZ1KZAW000001"), 2026), 2010);

        QCOMPARE(vin::make(QStringLiteral("JTDKB20U093123456")), QStringLiteral("Toyota"));
        QCOMPARE(vin::make(QStringLiteral("JTHBK1GG0E2123456")), QStringLiteral("Lexus"));
        QCOMPARE(vin::country(QStringLiteral("JTDKB20U093123456")), QStringLiteral("Japan"));
        QCOMPARE(vin::year(QStringLiteral("JTDKB20U093123456"), 2026), 2009);
        QCOMPARE(vin::year(QStringLiteral("JTHBK1GG0E2123456"), 2026), 2014);

        QCOMPARE(vin::make(QStringLiteral("KMHD841CBHU123456")), QStringLiteral("Hyundai"));
        QCOMPARE(vin::country(QStringLiteral("KMHD841CBHU123456")), QStringLiteral("South Korea"));
        QCOMPARE(vin::make(QStringLiteral("1G1ZT51816F123456")), QStringLiteral("Chevrolet"));
        QCOMPARE(vin::country(QStringLiteral("1G1ZT51816F123456")), QStringLiteral("United States"));
        QCOMPARE(vin::year(QStringLiteral("1G1ZT51816F123456"), 2026), 2006);

        // T is 1996 or 2026: the later one unless it is still to come.
        QCOMPARE(vin::year(QStringLiteral("WVWZZZ1KZTW000001"), 2026), 2026);
        QCOMPARE(vin::year(QStringLiteral("WVWZZZ1KZTW000001"), 2020), 1996);
        QCOMPARE(vin::year(QStringLiteral("WDB2030460A000001"), 2026), 0); // 0 is no year
        QVERIFY(vin::make(QStringLiteral("OBDREADRSIM000001")).isEmpty());
    }

    void readsVehicleInformation()
    {
        // Older protocols: four bytes a line.
        const QStringList legacy = {QStringLiteral("49 04 01 53 49 4D 45"), QStringLiteral("49 04 02 43 4D 2D 31"),
                                    QStringLiteral("49 04 03 32 33 34 00"), QStringLiteral("49 04 04 00 00 00 00")};
        const QList<QByteArray> ids = elm::mode09Items(legacy, 0x04, 16);
        QCOMPARE(ids.size(), 1);
        QCOMPARE(elm::printable(ids.first()), QStringLiteral("SIMECM-1234"));

        // CAN, without and with headers: two ECUs, the engine with two calibrations.
        for (const bool headers : {false, true}) {
            SimEcu ecu;
            for (const char *command : {"ATE0", "ATS0"})
                ask(ecu, QString::fromLatin1(command));
            if (headers)
                ask(ecu, QStringLiteral("ATH1"));
            const auto askCar = [&](const QString &command) {
                const QStringList lines = ask(ecu, command);
                return headers ? elm::stripCanHeaders(lines, 3) : lines;
            };
            QStringList names;
            for (const QByteArray &item : elm::mode09Items(askCar(QStringLiteral("090A")), 0x0A, 20))
                names << elm::printable(item);
            QCOMPARE(names, (QStringList{QStringLiteral("ECM-EngineControl"), QStringLiteral("TCM-TransmissionCtl")}));
            QStringList calibrations;
            for (const QByteArray &item : elm::mode09Items(askCar(QStringLiteral("0904")), 0x04, 16))
                calibrations << elm::printable(item);
            QCOMPARE(calibrations, (QStringList{QStringLiteral("SIMECM-1234"), QStringLiteral("SIMOBD-0042"),
                                                QStringLiteral("SIMTCM-0007")}));
            QStringList cvns;
            for (const QByteArray &item : elm::mode09Items(askCar(QStringLiteral("0906")), 0x06, 4))
                cvns << QString::fromLatin1(item.toHex()).toUpper();
            QCOMPARE(cvns, (QStringList{QStringLiteral("1A2B3C4D"), QStringLiteral("00001234"), QStringLiteral("CAFE0001")}));
        }

        QCOMPARE(obd::standardName(6), QStringLiteral("EOBD (Europe)"));
        QCOMPARE(obd::standardName(7), QStringLiteral("EOBD, OBD-II"));
        QVERIFY(obd::standardName(14).isEmpty());
        QVERIFY(obd::standardName(200).isEmpty());
        QCOMPARE(obd::fuelTypeName(1), QStringLiteral("Petrol"));
        QCOMPARE(obd::fuelTypeName(4), QStringLiteral("Diesel"));
        QVERIFY(obd::fuelTypeName(0).isEmpty());
    }

    void readsAndClearsSimulatedCodes()
    {
        SimEcu ecu;
        ask(ecu, QStringLiteral("ATE0"));
        ask(ecu, QStringLiteral("ATS0"));
        const auto status = elm::mode01Payload(ask(ecu, QStringLiteral("0101")), 0x01);
        QVERIFY(status);
        QCOMPARE(quint8(status->at(0)), quint8(0x82)); // light on, two codes
        QCOMPARE(dtc::parse(ask(ecu, QStringLiteral("03")), 0x03),
                 (QStringList{QStringLiteral("P0133"), QStringLiteral("P0420")}));
        QCOMPARE(dtc::parse(ask(ecu, QStringLiteral("07")), 0x07), QStringList{QStringLiteral("P0171")});

        QCOMPARE(ask(ecu, QStringLiteral("04")), QStringList{QStringLiteral("44")});
        QCOMPARE(dtc::parse(ask(ecu, QStringLiteral("03")), 0x03), QStringList());
        QCOMPARE(dtc::parse(ask(ecu, QStringLiteral("0A")), 0x0A), QStringList{QStringLiteral("P0420")});
        QCOMPARE(quint8(elm::mode01Payload(ask(ecu, QStringLiteral("0101")), 0x01)->at(0)), quint8(0x00));
    }

    void pacesSensors()
    {
        QCOMPARE(obd::pace(0x0C), obd::Pace::Fast);
        QCOMPARE(obd::pace(0x15), obd::Pace::Fast);
        QCOMPARE(obd::pace(0x05), obd::Pace::Slow);
        QCOMPARE(obd::pace(0x2F), obd::Pace::Slow);
        QCOMPARE(obd::pace(0x42), obd::Pace::Medium);
    }

    void recordsCsv()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Recorder recorder;
        const QDateTime start(QDate(2026, 11, 17), QTime(14, 0, 0));
        const QStringList columns = {QStringLiteral("Engine speed [rpm]"), QStringLiteral("Trim, bank \"1\" [%]")};
        QVERIFY(recorder.start(dir.path(), QStringLiteral("Demo car"), columns, start));
        QVERIFY(recorder.isRecording());
        recorder.record(0, 1.5, 1726.25);
        recorder.record(1, 2.0, -3.125);
        recorder.record(5, 2.5, 1.0); // no such column: ignored
        recorder.stop();

        const QFileInfo info(recorder.filePath());
        QVERIFY(info.fileName().startsWith(QLatin1String("obd_")));
        QVERIFY(info.fileName().endsWith(QLatin1String("_Demo-car.csv")));
        QFile file(info.absoluteFilePath());
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QList<QByteArray> lines = file.readAll().split('\n');
        QCOMPARE(lines.size(), 4); // header, two rows, final newline
        QCOMPARE(lines[0], QByteArray("time_s,timestamp,\"Engine speed [rpm]\",\"Trim, bank \"\"1\"\" [%]\""));
        QCOMPARE(lines[1], QByteArray("1.500,2026-11-17 14:00:01.500,1726.25,"));
        QCOMPARE(lines[2], QByteArray("2.000,2026-11-17 14:00:02.000,,-3.125"));
    }

    void gpsDistanceAndSpeed()
    {
        // A degree of latitude is about 111.2 km; Tbilisi to Sagarejo is
        // about 50 km as the crow flies.
        QVERIFY(qAbs(gps::distanceMeters(41.0, 44.0, 42.0, 44.0) - 111195) < 50);
        QVERIFY(qAbs(gps::distanceMeters(41.6938, 44.8015, 41.7340, 45.3300) / 1000 - 44.1) < 0.5);
        QCOMPARE(gps::distanceMeters(41.7, 44.8, 41.7, 44.8), 0.0);

        // 25 m in one second is 90 km/h.
        const double metresPerDegree = gps::distanceMeters(41.0, 44.0, 42.0, 44.0);
        gps::Fix a{10.0, 41.7, 44.8, 5};
        gps::Fix b{11.0, 41.7 + 25 / metresPerDegree, 44.8, 5};
        QVERIFY(qAbs(gps::speedKmh(a, b) - 90) < 0.1);
        gps::Fix late = b;
        late.t = 25; // over 10 s after the last fix
        QCOMPARE(gps::speedKmh(a, late), -1.0);
        gps::Fix rough = b;
        rough.accuracy = 60;
        QCOMPARE(gps::speedKmh(a, rough), -1.0);
        QCOMPARE(gps::speedKmh(b, a), -1.0); // time going back

        QCOMPARE(gps::pidByName(QStringLiteral("GPS speed")), gps::kSpeedPid);
        QCOMPARE(gps::pidByName(QStringLiteral("Altitude")), gps::kAltitudePid);
        QCOMPARE(gps::pidByName(QStringLiteral("Engine speed")), -2);
        QVERIFY(gps::isPosition(gps::kLatitudePid));
        QVERIFY(!gps::isPosition(gps::kSpeedPid));
    }

    void watchesLocationSwitch()
    {
        // 6 Dec 2026: the phone's Location was off for a whole drive and
        // nothing said so. A warning once per time it is off, a restart of
        // the GPS when it comes back.
        using A = gps::LocationWatch::Action;
        gps::LocationWatch watch;
        QCOMPARE(watch.report(true), A::None);
        QCOMPARE(watch.report(false), A::Warn);
        QCOMPARE(watch.report(false), A::None);
        QCOMPARE(watch.report(true), A::Restart);
        QCOMPARE(watch.report(true), A::None);
        QCOMPARE(watch.report(false), A::Warn);

        gps::LocationWatch offAtStart;
        QCOMPARE(offAtStart.report(false), A::Warn);
        // An automatic reconnect keeps the watch: still off, no new warning.
        QCOMPARE(offAtStart.report(false), A::None);
        offAtStart.reset(); // a connection the user starts
        QCOMPARE(offAtStart.report(false), A::Warn);
    }

    void keepsCarsApart()
    {
        // 6 Dec 2026: a Jetta's odometer (150652 km) became the owner's
        // car's for the service reminders. Each car keeps its own now.
        QSettings s(m_settingsDir.filePath(QStringLiteral("cars.ini")), QSettings::IniFormat);
        s.clear();
        const QString mine = QStringLiteral("WAUZZZ8V0JA000001");
        const QString jetta = QStringLiteral("3VWZZZ16ZFM000002");
        s.setValue(QStringLiteral("cars/current"), mine);
        s.setValue(QStringLiteral("service/odometer"), 98000.0);
        s.setValue(QStringLiteral("service/items"), QStringLiteral("[mine]"));
        s.setValue(QStringLiteral("fuel/total/km"), 1234.5);
        s.setValue(QStringLiteral("fuel/drives"), QVariantList{1, 2});
        s.setValue(QStringLiteral("fuel/drive/started"), QStringLiteral("x"));
        s.setValue(QStringLiteral("fuel/price"), 3.1); // the same for every car
        s.setValue(QStringLiteral("car/make"), QStringLiteral("Audi"));
        s.setValue(QStringLiteral("car/vin"), mine);   // not a car's own: the last seen

        QVERIFY(cars::isPerCar(QStringLiteral("fuel/drive/started")));
        QVERIFY(cars::isPerCar(QStringLiteral("fuel/drives")));
        QVERIFY(cars::isPerCar(QStringLiteral("service/notifiedOn")));
        QVERIFY(!cars::isPerCar(QStringLiteral("fuel/price")));
        QVERIFY(!cars::isPerCar(QStringLiteral("cars/current")));

        cars::swap(s, mine, jetta); // a car not seen before: nothing of its own
        QCOMPARE(cars::current(s), jetta);
        QVERIFY(!s.contains(QStringLiteral("service/odometer")));
        QVERIFY(!s.contains(QStringLiteral("fuel/total/km")));
        QVERIFY(!s.contains(QStringLiteral("car/make")));
        QCOMPARE(s.value(QStringLiteral("fuel/price")).toDouble(), 3.1);
        QCOMPARE(s.value(QStringLiteral("car/vin")).toString(), mine);
        s.setValue(QStringLiteral("service/odometer"), 150652.4);
        s.setValue(QStringLiteral("car/make"), QStringLiteral("Volkswagen"));

        const QVariantList known = cars::list(s);
        QCOMPARE(known.size(), 2);
        QCOMPARE(known[0].toMap().value(QStringLiteral("id")).toString(), jetta);
        QVERIFY(known[0].toMap().value(QStringLiteral("current")).toBool());
        QCOMPARE(known[1].toMap().value(QStringLiteral("make")).toString(), QStringLiteral("Audi"));

        cars::swap(s, jetta, mine); // back: everything as it was
        QCOMPARE(s.value(QStringLiteral("service/odometer")).toDouble(), 98000.0);
        QCOMPARE(s.value(QStringLiteral("service/items")).toString(), QStringLiteral("[mine]"));
        QCOMPARE(s.value(QStringLiteral("fuel/total/km")).toDouble(), 1234.5);
        QCOMPARE(s.value(QStringLiteral("fuel/drives")).toList().size(), 2);
        QCOMPARE(s.value(QStringLiteral("fuel/drive/started")).toString(), QStringLiteral("x"));
        QCOMPARE(s.value(QStringLiteral("car/make")).toString(), QStringLiteral("Audi"));
        QVERIFY(!s.contains(QStringLiteral("cars/") + mine + QStringLiteral("/service/odometer")));
        QCOMPARE(s.value(QStringLiteral("cars/") + jetta + QStringLiteral("/service/odometer")).toDouble(), 150652.4);

        cars::forget(s, mine); // the one in use stays
        QCOMPARE(cars::list(s).size(), 2);
        cars::forget(s, jetta);
        QCOMPARE(cars::list(s).size(), 1);
        QVERIFY(!s.contains(QStringLiteral("cars/") + jetta + QStringLiteral("/service/odometer")));
    }

    void recordsGpsPosition()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Recorder recorder;
        recorder.setPositionColumns(true);
        const QDateTime start(QDate(2026, 12, 5), QTime(10, 0, 0));
        const QStringList columns = {QStringLiteral("Vehicle speed [km/h]"), QStringLiteral("GPS speed [km/h]")};
        QVERIFY(recorder.start(dir.path(), QStringLiteral("OBDII"), columns, start));
        recorder.record(0, 1.0, 50);                  // before any fix: no position
        recorder.setPosition(41.7151377, 44.8270960, 512.4);
        recorder.record(1, 2.0, 47.5);
        recorder.record(0, 2.5, 51);                  // the same position on every row
        recorder.setPosition(41.7152, 44.8272, qQNaN()); // a fix without altitude
        recorder.record(0, 3.0, 52);
        recorder.clearPosition();                     // the fix went stale
        recorder.record(0, 20.0, 0);
        recorder.stop();

        QFile file(recorder.filePath());
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray csv = file.readAll();
        const QList<QByteArray> lines = csv.split('\n');
        QCOMPARE(lines.size(), 7);
        QCOMPARE(lines[0], QByteArray("time_s,timestamp,\"Vehicle speed [km/h]\",\"GPS speed [km/h]\","
                                      "\"Latitude\",\"Longitude\",\"Altitude [m]\""));
        QCOMPARE(lines[1], QByteArray("1.000,2026-12-05 10:00:01.000,50,,,,"));
        QCOMPARE(lines[2], QByteArray("2.000,2026-12-05 10:00:02.000,,47.5,41.715138,44.827096,512"));
        QCOMPARE(lines[3], QByteArray("2.500,2026-12-05 10:00:02.500,51,,41.715138,44.827096,512"));
        QCOMPARE(lines[4], QByteArray("3.000,2026-12-05 10:00:03.000,52,,41.715200,44.827200,"));
        QCOMPARE(lines[5], QByteArray("20.000,2026-12-05 10:00:20.000,0,,,,"));

        // Read back: the GPS columns are known, the position keeps only its changes.
        const auto data = recording::parse(csv);
        QVERIFY(data);
        QCOMPARE(data->columns.size(), 5);
        QCOMPARE(data->columns[1].pid, gps::kSpeedPid);
        QCOMPARE(data->columns[2].pid, gps::kLatitudePid);
        QCOMPARE(data->columns[3].pid, gps::kLongitudePid);
        QCOMPARE(data->columns[4].pid, gps::kAltitudePid);
        QCOMPARE(data->columns[4].unit, QStringLiteral("m"));
        QCOMPARE(int(data->columns[2].points.size()), 2); // two positions, three rows with one
        QCOMPARE(int(data->columns[4].points.size()), 1);
    }

    void summarizesGpsDistance()
    {
        // A minute standing (the GPS wandering under 3 km/h), then ten
        // minutes at a steady 100 km/h by the GPS, the car showing 105,
        // with one faster moment.
        QByteArray csv = "time_s,timestamp,\"Vehicle speed [km/h]\",\"GPS speed [km/h]\"\n";
        for (int s = 0; s <= 660; ++s) {
            const bool moving = s >= 60;
            const int car = !moving ? 0 : s == 300 ? 112 : 105;
            const double byGps = !moving ? (s % 2 ? 2.5 : 0.2) : s == 300 ? 106 : 100;
            csv += QByteArray::number(s) + ".000,2026-12-05 10:00:00.000," + QByteArray::number(car) + ",\n";
            csv += QByteArray::number(s) + ".500,2026-12-05 10:00:00.500,," + QByteArray::number(byGps) + "\n";
        }
        const auto data = recording::parse(csv);
        QVERIFY(data);
        const auto summary = recording::summarize(*data, {});
        const auto value = [&](const QString &label) {
            for (const auto &pair : summary) {
                if (pair.first == label)
                    return pair.second;
            }
            return QString();
        };
        QCOMPARE(value(QStringLiteral("Distance (car)")), QStringLiteral("17.5 km"));
        QCOMPARE(value(QStringLiteral("Distance (GPS)")), QStringLiteral("16.7 km"));
        QCOMPARE(value(QStringLiteral("Time moving (car)")), QStringLiteral("0:10:01"));
        QCOMPARE(value(QStringLiteral("Time moving (GPS)")), QStringLiteral("0:10:01"));
        QCOMPARE(value(QStringLiteral("Average speed while moving (car)")), QStringLiteral("104.9 km/h"));
        QCOMPARE(value(QStringLiteral("Average speed while moving (GPS)")), QStringLiteral("99.9 km/h")); // with the second pulling away
        QCOMPARE(value(QStringLiteral("Car's speed against GPS")), QStringLiteral("+5.0 %"));
        QCOMPARE(value(QStringLiteral("Top speed (car)")), QStringLiteral("112 km/h"));
        QCOMPARE(value(QStringLiteral("Top speed (GPS)")), QStringLiteral("106 km/h"));
        QCOMPARE(value(QStringLiteral("Over 120 km/h (car)")), QStringLiteral("0 %"));
        QCOMPARE(value(QStringLiteral("Over 120 km/h (GPS)")), QStringLiteral("0 %"));
    }

    void summarizesTheDrive()
    {
        // Connected with the engine off, started at 3.2 s, ten minutes at
        // 60 km/h with a minute of coasting on a cut-off, a minute standing.
        const QStringList columns = {QStringLiteral("Battery voltage (adapter) [V]"), QStringLiteral("Engine speed [rpm]"),
                                     QStringLiteral("Vehicle speed [km/h]"), QStringLiteral("Mass air flow [g/s]"),
                                     QStringLiteral("O2 sensor 1 lambda [λ]"), QStringLiteral("Coolant temperature [°C]"),
                                     QStringLiteral("Fuel tank level [%]"), QStringLiteral("Altitude [m]")};
        struct Reading {
            double t;
            int column;
            double v;
        };
        std::vector<Reading> readings;
        for (int i = 0; i < 8; ++i) { // resting: engine speed and voltage in turn
            readings.push_back({i * 0.4, 1, 0});
            readings.push_back({i * 0.4 + 0.2, 0, 12.5});
        }
        readings.push_back({3.0, 0, 12.4}); // after the last 0 rpm: the starter's already
        readings.push_back({3.2, 1, 150});
        readings.push_back({3.4, 0, 10.8});
        readings.push_back({3.6, 1, 900});
        for (int i = 0; i <= 8; ++i)
            readings.push_back({9.0 + i * 0.5, 0, 14.4});
        for (int t = 0; t <= 680; ++t) {
            const bool moving = t >= 20 && t < 620;
            readings.push_back({t + 0.1, 2, moving ? 60.0 : 0.0});
            if (t >= 20) {
                readings.push_back({t + 0.2, 1, moving ? 1500.0 : 800.0});
                readings.push_back({t + 0.3, 4, t >= 300 && t < 360 ? 1.375 : 1.0});
                readings.push_back({t + 0.4, 3, 10});
            }
            if (t % 10 == 0) {
                readings.push_back({t + 0.5, 5, 60 + t / 680.0 * 30});
                // The level sloshes around 50 % at first and 40 % at the end.
                readings.push_back({t + 0.6, 6, (t < 340 ? 50.0 : 40.0) + (t % 30 == 0 ? 1 : t % 30 == 10 ? -1 : 0)});
                readings.push_back({t + 0.7, 7, t == 100 ? 480 : t == 600 ? 720 : 500 + t / 680.0 * 200});
            }
        }
        std::stable_sort(readings.begin(), readings.end(), [](const Reading &a, const Reading &b) { return a.t < b.t; });
        QByteArray csv = "time_s,timestamp";
        for (const QString &c : columns)
            csv += ",\"" + c.toUtf8() + "\"";
        csv += "\n";
        for (const Reading &r : readings) {
            csv += QByteArray::number(r.t, 'f', 3) + ",2026-12-11 17:52:40.000";
            for (int i = 0; i < int(columns.size()); ++i)
                csv += "," + (i == r.column ? QByteArray::number(r.v) : QByteArray());
            csv += "\n";
        }
        const auto data = recording::parse(csv);
        QVERIFY(data);
        QHash<QString, QString> summary;
        for (const auto &item : recording::summarize(*data, {}))
            summary.insert(item.first, item.second);
        QCOMPARE(summary.value(QStringLiteral("Distance (car)")), QStringLiteral("10.0 km"));
        QCOMPARE(summary.value(QStringLiteral("Time moving (car)")), QStringLiteral("0:10:01"));
        QCOMPARE(summary.value(QStringLiteral("Average speed while moving (car)")), QStringLiteral("59.9 km/h"));
        QVERIFY(!summary.contains(QStringLiteral("Distance (GPS)"))); // no GPS in this one
        QVERIFY(!summary.contains(QStringLiteral("Top speed (GPS)")));
        QCOMPARE(summary.value(QStringLiteral("Coasting with the fuel cut off")), QStringLiteral("0:01:00"));
        QCOMPARE(summary.value(QStringLiteral("Fuel tank level")), QStringLiteral("50.0 → 40.0 %"));
        QCOMPARE(summary.value(QStringLiteral("Altitude")), QStringLiteral("500 → 700 m (480–720)"));
        QCOMPARE(summary.value(QStringLiteral("Coolant at the start")), QStringLiteral("60 °C"));
        QCOMPARE(summary.value(QStringLiteral("Battery before the start")), QStringLiteral("12.5 V"));
        QCOMPARE(summary.value(QStringLiteral("Battery while cranking")), QStringLiteral("10.8 V"));
        QCOMPARE(summary.value(QStringLiteral("Charging after the start")), QStringLiteral("14.4 V"));
        // The position (altitude here) is no reading from the car.
        const auto fromCar = std::count_if(readings.begin(), readings.end(), [](const Reading &r) { return r.column != 7; });
        QCOMPARE(summary.value(QStringLiteral("Readings")),
                 QStringLiteral("%1 (%2 a second)").arg(fromCar).arg(QLocale::c().toString(fromCar / (data->lastTime - data->firstTime), 'f', 1)));

        // Running from the first reading: no start to measure.
        const QByteArray running = "time_s,timestamp,\"Battery voltage (adapter) [V]\",\"Engine speed [rpm]\"\n"
                                   "0.000,2026-12-11 17:52:40.000,14.2,\n"
                                   "0.200,2026-12-11 17:52:40.200,,780\n"
                                   "0.400,2026-12-11 17:52:40.400,14.3,\n";
        const auto warm = recording::parse(running);
        QVERIFY(warm);
        for (const auto &item : recording::summarize(*warm, {}))
            QVERIFY(!item.first.startsWith(QStringLiteral("Battery")));
    }

    void keepsNewestRecordings()
    {
        QTemporaryDir dir;
        Recorder recorder;
        for (int i = 0; i < 4; ++i) {
            QVERIFY(recorder.start(dir.path(), QStringLiteral("car"), {QStringLiteral("x")}, QDateTime::currentDateTime(), 2));
            recorder.stop();
        }
        QCOMPARE(QDir(dir.path()).entryList({QStringLiteral("obd_*.csv")}, QDir::Files).size(), 2);
    }

    void namesRecordings()
    {
        QSettings s(m_settingsDir.filePath(QStringLiteral("names.ini")), QSettings::IniFormat);
        const QString first = QStringLiteral("obd_20261211_175240_OBDII.csv");
        const QString second = QStringLiteral("obd_20261211_185904_OBDII.csv");
        QVERIFY(recordingnames::name(s, first).isEmpty());

        recordingnames::setName(s, first, QStringLiteral("  თბილისი –  საგარეჯო "));
        recordingnames::setName(s, second, QStringLiteral("Home"));
        QCOMPARE(recordingnames::name(s, first), QStringLiteral("თბილისი – საგარეჯო"));
        QCOMPARE(recordingnames::name(s, second), QStringLiteral("Home"));

        // Read back from the file, Georgian and all.
        s.sync();
        const QSettings again(s.fileName(), QSettings::IniFormat);
        QCOMPARE(recordingnames::name(again, first), QStringLiteral("თბილისი – საგარეჯო"));

        // Blank removes the name; a missing file name touches none.
        recordingnames::setName(s, second, QStringLiteral("   "));
        QVERIFY(recordingnames::name(s, second).isEmpty());
        recordingnames::setName(s, QString(), QString());
        QVERIFY(!recordingnames::name(s, first).isEmpty());

        // Cut to length, never through the middle of an emoji.
        const QString car = QStringLiteral("🚗");
        recordingnames::setName(s, second, QString(recordingnames::kMaxLength - 1, QLatin1Char('a')) + car);
        QCOMPARE(recordingnames::name(s, second), QString(recordingnames::kMaxLength - 1, QLatin1Char('a')));

        // Names go with their recordings, but not with a folder that came back empty.
        recordingnames::keepOnly(s, {});
        QVERIFY(!recordingnames::name(s, first).isEmpty());
        recordingnames::keepOnly(s, {first});
        QVERIFY(!recordingnames::name(s, first).isEmpty());
        QVERIFY(recordingnames::name(s, second).isEmpty());
    }

    void namesExportedRecordings()
    {
        const QString file = QStringLiteral("obd_20261211_175240_OBDII.csv");
        QCOMPARE(recordingnames::exportFileName(file, {}), file);
        QCOMPARE(recordingnames::exportFileName(file, QStringLiteral("თბილისი – საგარეჯო")),
                 QStringLiteral("obd_20261211_175240_თბილისი-საგარეჯო.csv"));
        QCOMPARE(recordingnames::exportFileName(file, QStringLiteral("100% / a:b #2?")),
                 QStringLiteral("obd_20261211_175240_100-a-b-2.csv"));
        QCOMPARE(recordingnames::exportFileName(file, QStringLiteral("🚗 ../")), file); // nothing usable
    }

    void readsReadinessMonitors()
    {
        // Spark ignition, continuous monitors complete; catalyst, EVAP, O2 and
        // O2 heater supported, EVAP not complete.
        const QList<obd::Monitor> monitors = obd::readiness(QByteArray::fromHex("82076504"));
        const auto find = [&](const QString &name) {
            return *std::find_if(monitors.begin(), monitors.end(), [&](const obd::Monitor &m) { return m.name == name; });
        };
        QVERIFY(find(QStringLiteral("Misfire")).supported);
        QVERIFY(find(QStringLiteral("Misfire")).complete);
        QVERIFY(find(QStringLiteral("Catalyst")).supported);
        QVERIFY(find(QStringLiteral("Catalyst")).complete);
        QVERIFY(find(QStringLiteral("Evaporative system")).supported);
        QVERIFY(!find(QStringLiteral("Evaporative system")).complete);
        QVERIFY(!find(QStringLiteral("EGR / VVT")).supported);
        // Diesel: byte B bit 3 switches to the compression ignition names.
        const QList<obd::Monitor> diesel = obd::readiness(QByteArray::fromHex("000F4000"));
        QVERIFY(std::any_of(diesel.begin(), diesel.end(),
                            [](const obd::Monitor &m) { return m.name == QLatin1String("Particulate filter") && m.supported; }));
    }

    void parsesTestResults()
    {
        // Two records for monitor 01 in one multi-frame answer.
        const QStringList lines = {
            QStringLiteral("013"),
            QStringLiteral("0: 46 01 05 10 00 46"),
            QStringLiteral("1: 00 00 00 96 01 06 10"),
            QStringLiteral("2: 00 C8 00 00 00 96 00"),
        };
        const QList<obd::TestResult> results = obd::parseTests(lines);
        QCOMPARE(results.size(), 2);
        QCOMPARE(results[0].mid, quint8(0x01));
        QCOMPARE(results[0].tid, quint8(0x05));
        QCOMPARE(results[0].value, 70.0);
        QCOMPARE(results[0].max, 150.0);
        QCOMPARE(results[0].unit, QStringLiteral("ms"));
        QVERIFY(results[0].passed);
        QCOMPARE(results[1].value, 200.0);
        QVERIFY(!results[1].passed);
        QCOMPARE(obd::monitorName(0x01), QStringLiteral("O2 sensor, bank 1 sensor 1"));
        QCOMPARE(obd::monitorName(0x46), QStringLiteral("O2 sensor heater, bank 2 sensor 2"));
        QCOMPARE(obd::monitorName(0xA4), QStringLiteral("Misfire, cylinder 3"));
        QCOMPARE(obd::testName(0x01, 0x05), QStringLiteral("Rich to lean switch time"));
        // Signed temperature with a negative value.
        const QList<obd::TestResult> signedTemp = obd::parseTests({QStringLiteral("46 3D 81 96 FF 9C FE 0C 01 F4")});
        QCOMPARE(signedTemp.size(), 1);
        QCOMPARE(signedTemp[0].value, -10.0);
        QVERIFY(signedTemp[0].passed);
    }

    void readsSimulatedTestsAndReadiness()
    {
        SimEcu ecu;
        ask(ecu, QStringLiteral("ATE0"));
        ask(ecu, QStringLiteral("ATS0"));
        QList<quint8> mids;
        for (quint8 base = 0x00;; base += 0x20) {
            const auto mask = elm::supportedMask(ask(ecu, QStringLiteral("06") + obd::hex2(base)), base, 0x06);
            QVERIFY(mask);
            for (quint8 mid : obd::pidsFromMask(*mask, base)) {
                if (!obd::isSupportMaskPid(mid))
                    mids << mid;
            }
            if (!(*mask & 1u))
                break;
        }
        QCOMPARE(mids, (QList<quint8>{0x01, 0x21, 0xA2, 0xA3, 0xA4, 0xA5}));
        const QList<obd::TestResult> misfires = obd::parseTests(ask(ecu, QStringLiteral("06A4")));
        QCOMPARE(misfires.size(), 2);
        QCOMPARE(misfires[1].value, 31.0);
        QVERIFY(!misfires[1].hasLimits);

        const auto status = elm::mode01Payload(ask(ecu, QStringLiteral("0101")), 0x01);
        QVERIFY(status);
        const QList<obd::Monitor> before = obd::readiness(*status);
        ask(ecu, QStringLiteral("04"));
        const QList<obd::Monitor> after = obd::readiness(*elm::mode01Payload(ask(ecu, QStringLiteral("0101")), 0x01));
        const auto incomplete = [](const QList<obd::Monitor> &list) {
            return int(std::count_if(list.begin(), list.end(), [](const obd::Monitor &m) { return m.supported && !m.complete; }));
        };
        QCOMPARE(incomplete(before), 1);
        QCOMPARE(incomplete(after), 4);
        QVERIFY(elm::isCanProtocol(QStringLiteral("A6")));
        QVERIFY(!elm::isCanProtocol(QStringLiteral("3")));
    }

    void checksHealth()
    {
        // A warm engine idling unsteadily with lean trims and a weak alternator.
        SensorSeries rpm(QStringLiteral("rpm"), QString(), 0, 0, 8000, Qt::white, nullptr);
        SensorSeries speed(QStringLiteral("speed"), QString(), 0, 0, 255, Qt::white, nullptr);
        SensorSeries coolant(QStringLiteral("coolant"), QString(), 0, -40, 215, Qt::white, nullptr);
        SensorSeries shortTrim(QStringLiteral("stft"), QString(), 1, -100, 100, Qt::white, nullptr);
        SensorSeries longTrim(QStringLiteral("ltft"), QString(), 1, -100, 100, Qt::white, nullptr);
        SensorSeries volts(QStringLiteral("voltage"), QString(), 2, 0, 16, Qt::white, nullptr);
        for (int i = 0; i < 60; ++i) {
            const double t = i;
            rpm.append(t, i % 2 ? 700 : 860);
            speed.append(t, 0);
            coolant.append(t, 90);
            shortTrim.append(t, 4);
            longTrim.append(t, 14);
            volts.append(t, 12.8);
        }
        const health::Lookup lookup = [&](int pid) -> const SensorSeries * {
            switch (pid) {
            case 0x0C: return &rpm;
            case 0x0D: return &speed;
            case 0x05: return &coolant;
            case 0x06: return &shortTrim;
            case 0x07: return &longTrim;
            case 0x42: return &volts;
            default: return nullptr;
            }
        };
        const QList<health::Check> checks = health::evaluate(lookup, 59);
        const auto status = [&](const QString &title) {
            for (const health::Check &c : checks) {
                if (c.title == title)
                    return c.status;
            }
            return health::Status::NoData;
        };
        // 12.8 V running for a minute: maybe smart charging resting, wait and see.
        QCOMPARE(status(QStringLiteral("Battery and charging")), health::Status::Info);
        QCOMPARE(status(QStringLiteral("Fuel trim, bank 1")), health::Status::Bad);     // +18 %
        QCOMPARE(status(QStringLiteral("Idle")), health::Status::Bad);                  // 700/860 rpm
        QCOMPARE(status(QStringLiteral("Engine temperature")), health::Status::Ok);
        QCOMPARE(status(QStringLiteral("Air flow at idle")), health::Status::NoData);   // no MAF
        // Bank 2 is absent, so it has no check at all.
        QVERIFY(std::none_of(checks.begin(), checks.end(),
                             [](const health::Check &c) { return c.title == QLatin1String("Fuel trim, bank 2"); }));
    }

    void checksSmartCharging()
    {
        // 15 minutes of a running engine; `volts(t)` gives the voltage.
        const auto verdict = [](const std::function<double(int)> &volts) {
            SensorSeries rpm(QStringLiteral("rpm"), QString(), 0, 0, 8000, Qt::white, nullptr);
            SensorSeries voltage(QStringLiteral("voltage"), QString(), 2, 0, 16, Qt::white, nullptr);
            for (int t = 0; t <= 900; t += 2) {
                rpm.append(t, 1200);
                voltage.append(t, volts(t));
            }
            const health::Lookup lookup = [&](int pid) -> const SensorSeries * {
                return pid == 0x0C ? &rpm : pid == 0x42 ? &voltage : nullptr;
            };
            for (const health::Check &c : health::evaluate(lookup, 900)) {
                if (c.title == QLatin1String("Battery and charging"))
                    return c.status;
            }
            return health::Status::NoData;
        };
        // As on the owner's car on 18 Nov 2026: charging while coasting, 12.1 V between.
        const auto smart = [](double rest) {
            return [rest](int t) { return t % 300 < 60 ? 14.4 : rest; };
        };
        QCOMPARE(verdict(smart(12.1)), health::Status::Ok);
        QCOMPARE(verdict(smart(11.8)), health::Status::Warn); // the battery sags while resting
        QCOMPARE(verdict(smart(11.2)), health::Status::Bad);  // drained
        QCOMPARE(verdict([](int) { return 12.1; }), health::Status::Warn); // never charges
        QCOMPARE(verdict([](int) { return 13.2; }), health::Status::Ok);   // lowered voltage
        QCOMPARE(verdict([](int) { return 14.3; }), health::Status::Ok);
        QCOMPARE(verdict([](int) { return 15.6; }), health::Status::Bad);
    }

    void estimatesFuelFlow()
    {
        // 10 g/s of air at 14.7:1 is 0.68 g/s of petrol, 3.31 L/h at 740 g/L.
        QCOMPARE(qRound(fuel::litersPerHour(10, fuel::Kind::Petrol) * 100), 331);
        // A rich mixture burns more; a nonsense lambda is ignored.
        QVERIFY(fuel::litersPerHour(10, fuel::Kind::Petrol, 0.85) > 3.8);
        QCOMPARE(fuel::litersPerHour(10, fuel::Kind::Petrol, 0), fuel::litersPerHour(10, fuel::Kind::Petrol));
        // 2.0 L at 3000 rpm, 100 kPa and 25 °C: 0.05 m³/s, 2.02 mol/s, 49.7 g/s at 85 %.
        QCOMPARE(qRound(fuel::speedDensityAir(100, 3000, 25, 2.0) * 10), 497);
        QCOMPARE(fuel::speedDensityAir(100, 0, 25, 2.0), 0.0);
    }

    void choosesFuelMethod()
    {
        using fuel::Kind;
        using fuel::Method;
        QCOMPARE(fuel::chooseMethod({0x0D, 0x10, 0x5E}, Kind::Petrol), Method::FuelRate);
        QCOMPARE(fuel::chooseMethod({0x0D, 0x10, 0x0B, 0x0C}, Kind::Petrol), Method::Maf);
        QCOMPARE(fuel::chooseMethod({0x0D, 0x0B, 0x0C}, Kind::Lpg), Method::SpeedDensity);
        QCOMPARE(fuel::chooseMethod({0x0D, 0x10}, Kind::Diesel), Method::None);
        QCOMPARE(fuel::chooseMethod({0x0D, 0x5E}, Kind::Diesel), Method::FuelRate);
        QCOMPARE(fuel::chooseMethod({0x10, 0x5E}, Kind::Petrol), Method::None); // no speed
        QCOMPARE(fuel::inputs(Method::Maf, {0x0D, 0x10, 0x0C}), (QList<int>{0x10, 0x0D}));
        QCOMPARE(fuel::inputs(Method::SpeedDensity, {0x0B, 0x0C, 0x0D, 0x0F}), (QList<int>{0x0B, 0x0C, 0x0F, 0x0D}));
        QCOMPARE(fuel::inputs(Method::None, {0x0D, 0x10}), QList<int>{0x0D});
    }

    void integratesWithGaps()
    {
        fuel::Integrator integrator(10);
        QCOMPARE(integrator.add(0, 60).area, 0.0);
        QCOMPARE(integrator.add(1, 80).area, 70.0);   // trapezoid
        QCOMPARE(integrator.add(2, 80).seconds, 1.0);
        QCOMPARE(integrator.add(30, 80).area, 0.0);   // a gap adds nothing
        QCOMPARE(integrator.add(31, 40).area, 60.0);
        integrator.reset();
        QCOMPARE(integrator.add(32, 40).area, 0.0);
    }

    void measuresFuelOverATrip()
    {
        {
            FuelMeter meter(nullptr);
            meter.resetTotal();
            meter.clearHistory();
            meter.setCorrection(100);
            meter.startSession({0x0D, 0x5E, 0x10}, true);
            QCOMPARE(meter.method(), fuel::Method::FuelRate);
            QCOMPARE(meter.inputs(), (QList<int>{0x5E, 0x0D}));

            // 30 s before the measurement, then 60 s at 60 km/h burning 6 L/h.
            for (int t = 0; t <= 90; ++t) {
                meter.addSample(0x0D, t, 60);
                meter.addSample(0x5E, t, 6);
                meter.addSample(0x10, t, 99); // not the method: ignored
                if (t == 30)
                    meter.startTrip();
            }
            meter.stopTrip();
            QCOMPARE(qRound(meter.tripTotals().km * 1000), 1000);       // 1 km
            QCOMPARE(qRound(meter.tripTotals().liters * 1000), 100);    // 0.1 L
            QCOMPARE(qRound(meter.tripTotals().per100km() * 10), 100);  // 10 L/100 km
            QCOMPARE(qRound(meter.driveTotals().km * 1000), 1500);
            QVERIFY(!meter.tripRunning());
            QCOMPARE(meter.history().size(), 1);
            QCOMPARE(meter.trip().value(QStringLiteral("average")).toString(), QStringLiteral("10.0"));

            // Samples after the measurement count for the drive only; a long
            // gap counts for nothing.
            meter.addSample(0x0D, 120, 60);
            meter.addSample(0x0D, 121, 60);
            QCOMPARE(qRound(meter.driveTotals().km * 10000), 15167);
            QCOMPARE(qRound(meter.tripTotals().km * 1000), 1000);

            meter.setCorrection(110); // shown figures only
            QCOMPARE(meter.trip().value(QStringLiteral("average")).toString(), QStringLiteral("11.0"));
            meter.setCorrection(100);
            meter.endSession();
            QVERIFY(!meter.connected());
            meter.addSample(0x0D, 130, 60); // not connected: ignored
        }
        // The total and the measurements are still there after a restart.
        FuelMeter restarted(nullptr);
        QCOMPARE(qRound(restarted.totalTotals().km * 10000), 15167);
        QCOMPARE(qRound(restarted.tripTotals().liters * 1000), 100);
        QCOMPARE(restarted.history().size(), 1);
        restarted.startSession({0x0D, 0x5E}, false);
        QCOMPARE(qRound(restarted.driveTotals().km), 0); // a new process starts a new drive
    }

    void keepsDrivesWithCost()
    {
        {
            FuelMeter meter(nullptr);
            meter.clearDrives();
            meter.setCorrection(100);
            meter.setPrice(3.0);
            meter.startSession({0x0D, 0x5E}, true);
            // 10 minutes at 60 km/h burning 6 L/h: 10 km, 1 L.
            for (int t = 0; t <= 600; ++t) {
                meter.addSample(0x0D, t, 60);
                meter.addSample(0x5E, t, 6);
            }
            QCOMPARE(meter.drive().value(QStringLiteral("cost")).toString(), QStringLiteral("3.00 ₾"));
            meter.endSession();
            meter.finishDrive();
            QCOMPARE(meter.drives().size(), 1);
            QCOMPARE(meter.drives().first().toMap().value(QStringLiteral("distance")).toString(),
                     QStringLiteral("10.0 km"));
            QCOMPARE(qRound(meter.driveTotals().km), 0);

            // A connection too short to count is not kept.
            meter.startSession({0x0D, 0x5E}, true);
            meter.addSample(0x0D, 700, 30);
            meter.addSample(0x0D, 701, 30);
            meter.finishDrive();
            QCOMPARE(meter.drives().size(), 1);

            // A drive the app was stopped in is finished at the next start.
            meter.startSession({0x0D, 0x5E}, true);
            for (int t = 800; t <= 1100; ++t)
                meter.addSample(0x0D, t, 36);
            meter.save();
        }
        FuelMeter restarted(nullptr);
        QCOMPARE(restarted.drives().size(), 2);
        QCOMPARE(restarted.drives().first().toMap().value(QStringLiteral("distance")).toString(),
                 QStringLiteral("3.00 km"));
        restarted.setPrice(0);
        QCOMPARE(restarted.drives().first().toMap().value(QStringLiteral("cost")).toString(), QString());
    }

    void estimatesFuelOnSimulatedCar()
    {
        // The demo car reports both its fuel rate and its air flow; the
        // estimate from air flow should agree with the fuel rate.
        SimEcu ecu;
        ask(ecu, QStringLiteral("ATE0"));
        ask(ecu, QStringLiteral("ATS0"));
        FuelMeter byRate(nullptr);
        FuelMeter byAir(nullptr);
        byRate.startSession({0x0D, 0x5E}, true);
        byAir.startSession({0x0D, 0x10}, true);
        QCOMPARE(byAir.method(), fuel::Method::Maf);
        for (double t = 0; t <= 600; t += 0.5) {
            for (quint8 pid : {quint8(0x0D), quint8(0x10), quint8(0x5E)}) {
                const auto payload = elm::mode01Payload(ask(ecu, QStringLiteral("01") + obd::hex2(pid), t), pid);
                QVERIFY(payload);
                const double value = *obd::decode(pid, *payload);
                byRate.addSample(pid, t, value);
                byAir.addSample(pid, t, value);
            }
        }
        const fuel::Totals rate = byRate.driveTotals();
        const fuel::Totals air = byAir.driveTotals();
        QVERIFY(rate.km > 5);
        QCOMPARE(qRound(rate.km * 1000), qRound(air.km * 1000));
        QVERIFY2(std::abs(rate.liters - air.liters) / rate.liters < 0.01,
                 qPrintable(QStringLiteral("%1 L vs %2 L").arg(rate.liters).arg(air.liters)));
        const double average = rate.per100km();
        QVERIFY2(average > 3 && average < 20, qPrintable(QString::number(average)));
    }

    void stripsCanHeaders()
    {
        // Two ECUs answer PID 00 in one frame each.
        const QStringList masks = elm::stripCanHeaders(
            {QStringLiteral("7E8 06 41 00 BE 3F A8 13"), QStringLiteral("7E9 06 41 00 00 08 00 00")}, 3);
        QCOMPARE(masks, (QStringList{QStringLiteral("4100BE3FA813"), QStringLiteral("410000080000")}));
        QCOMPARE(*elm::supportedMask(masks, 0x00), 0xBE3FA813u | 0x00080000u);

        // The engine's two frames with the transmission's frame between them;
        // the padding of the last frame is dropped.
        const QStringList interleaved = {
            QStringLiteral("7E8 10 0B 41 0C 1A F8 0D 32"),
            QStringLiteral("7E9 03 41 0D 32"),
            QStringLiteral("7E8 21 10 01 2C 11 40 00 00"),
        };
        QCOMPARE(elm::stripCanHeaders(interleaved, 3),
                 (QStringList{QStringLiteral("410C1AF80D3210012C1140"), QStringLiteral("410D32")}));
        // Without spaces, and 29-bit identifiers.
        QCOMPARE(elm::stripCanHeaders({QStringLiteral("7E804410C1AF8")}, 3), QStringList{QStringLiteral("410C1AF8")});
        QCOMPARE(elm::stripCanHeaders({QStringLiteral("18 DA F1 10 04 41 0C 1A F8")}, 8),
                 QStringList{QStringLiteral("410C1AF8")});
        // Errors and header-less lines pass; a frame out of sequence spoils its message.
        QCOMPARE(elm::stripCanHeaders({QStringLiteral("NO DATA")}, 3), QStringList{QStringLiteral("NO DATA")});
        QCOMPARE(elm::stripCanHeaders({QStringLiteral("410C1AF8")}, 3), QStringList{QStringLiteral("410C1AF8")});
        QCOMPARE(elm::stripCanHeaders({QStringLiteral("7E8 10 0B 41 0C 1A F8 0D 32"),
                                       QStringLiteral("7E8 22 10 01 2C 11 40 00 00")}, 3),
                 QStringList());
        QCOMPARE(elm::canHeaderLength(QStringLiteral("A6")), 3);
        QCOMPARE(elm::canHeaderLength(QStringLiteral("9")), 8);
        QCOMPARE(elm::canHeaderLength(QStringLiteral("A3")), 0);
    }

    void splitsMultiPidAnswers()
    {
        const QHash<quint8, int> lengths = {{0x0C, 2}, {0x0D, 1}, {0x10, 2}, {0x11, 1}};
        const QStringList lines = {QStringLiteral("410C1AF80D3210012C1140"), QStringLiteral("410D33")};
        const QHash<quint8, QByteArray> values = elm::mode01Values(lines, lengths);
        QCOMPARE(values.size(), 4);
        QCOMPARE(values.value(0x0C), QByteArray::fromHex("1AF8"));
        QCOMPARE(values.value(0x0D), QByteArray::fromHex("32")); // the first ECU's
        QCOMPARE(values.value(0x10), QByteArray::fromHex("012C"));
        QCOMPARE(values.value(0x11), QByteArray::fromHex("40"));
        // The header-less multi-frame format works the same way.
        const QStringList framed = {QStringLiteral("00B"), QStringLiteral("0: 41 0C 1A F8 0D 32"),
                                    QStringLiteral("1: 10 01 2C 11 40 00 00")};
        QCOMPARE(elm::mode01Values(framed, lengths).size(), 4);
        // A message that does not split exactly is not trusted at all.
        QVERIFY(elm::mode01Values({QStringLiteral("410C1AF80D")}, lengths).isEmpty());
        QVERIFY(elm::mode01Values({QStringLiteral("410C1AF805")}, lengths).isEmpty()); // 05: length unknown
        QVERIFY(elm::mode01Values({QStringLiteral("NO DATA")}, lengths).isEmpty());
    }

    void readsSeveralPidsFromSimulatedCar()
    {
        SimEcu ecu;
        for (const char *command : {"ATE0", "ATS0", "ATH1"})
            ask(ecu, QString::fromLatin1(command));
        const auto askCan = [&](const QString &command, double t) {
            return elm::stripCanHeaders(ask(ecu, command, t), 3);
        };
        // Both ECUs answer; the transmission reports the speed too.
        const QStringList raw = ask(ecu, QStringLiteral("010D"), 30);
        QCOMPARE(raw.size(), 2);
        QVERIFY(raw[1].startsWith(QLatin1String("7E9")));

        // Lengths from single requests, then one request for six PIDs.
        const QList<quint8> pids = {0x0C, 0x0D, 0x10, 0x11, 0x05, 0x5E};
        QHash<quint8, int> lengths;
        QHash<quint8, double> single;
        for (quint8 pid : pids) {
            const auto payload = elm::mode01Payload(askCan(QStringLiteral("01") + obd::hex2(pid), 30), pid);
            QVERIFY2(payload, qPrintable(obd::hex2(pid)));
            lengths.insert(pid, int(payload->size()));
            single.insert(pid, *obd::decode(pid, *payload));
        }
        QString command = QStringLiteral("01");
        for (quint8 pid : pids)
            command += obd::hex2(pid);
        const QStringList frames = ask(ecu, command, 30);
        QVERIFY(frames.size() >= 3); // first frame, the transmission's, consecutive frames
        QVERIFY(frames[1].startsWith(QLatin1String("7E9")));
        const QHash<quint8, QByteArray> values = elm::mode01Values(elm::stripCanHeaders(frames, 3), lengths);
        QCOMPARE(values.size(), pids.size());
        for (quint8 pid : pids)
            QCOMPARE(*obd::decode(pid, values.value(pid)), single.value(pid));

        // A PID the car lacks is left out; one it has none of is NO DATA.
        QCOMPARE(elm::mode01Values(askCan(QStringLiteral("010C0A"), 30), lengths).size(), 1);
        QCOMPARE(elm::errorIn(askCan(QStringLiteral("010A"), 30)), QStringLiteral("NO DATA"));
        // Everything else still reads through the header stripping.
        QCOMPARE(elm::parseVin(askCan(QStringLiteral("0902"), 30)), SimEcu::vin());
        QCOMPARE(dtc::parse(askCan(QStringLiteral("03"), 30), 0x03),
                 (QStringList{QStringLiteral("P0133"), QStringLiteral("P0420")}));
        QCOMPARE(obd::parseTests(askCan(QStringLiteral("06A4"), 30)).size(), 2);
        QVERIFY(elm::supportedMask(askCan(QStringLiteral("0100"), 30), 0x00));
    }

    void countsResponses()
    {
        SimEcu ecu;
        for (const char *command : {"ATE0", "ATS0", "ATH1"})
            ask(ecu, QString::fromLatin1(command));
        const auto askCan = [&](const QString &command) {
            return elm::stripCanHeaders(ask(ecu, command, 30), 3);
        };
        // Both ECUs answer PID 00 and the speed, only the engine the rpm.
        QCOMPARE(elm::mode01Responders(askCan(QStringLiteral("0100")), 0x00), 2);
        QCOMPARE(elm::mode01Responders(askCan(QStringLiteral("010D")), 0x0D), 2);
        QCOMPARE(elm::mode01Responders(askCan(QStringLiteral("010C")), 0x0C), 1);
        QCOMPARE(elm::mode01Responders({QStringLiteral("NO DATA")}, 0x0C), 0);

        // The probe: one answer when the adapter keeps to the count.
        QVERIFY(!elm::takesResponseCount(askCan(QStringLiteral("0100"))));
        QVERIFY(elm::takesResponseCount(askCan(QStringLiteral("01001"))));
        QVERIFY(!elm::takesResponseCount({QStringLiteral("?")}));
        QVERIFY(!elm::takesResponseCount({QStringLiteral("NO DATA")}));
        // "01 00 10": the digit read as part of the request.
        QVERIFY(!elm::takesResponseCount({QStringLiteral("4100BE1FA813"), QStringLiteral("4110")}));
        QVERIFY(!elm::takesResponseCount({QStringLiteral("4100BE1FA81310FFFF")}));

        // A request with a count reads the same, up to that many answers.
        const auto speed = elm::mode01Payload(askCan(QStringLiteral("010D1")), 0x0D);
        QVERIFY(speed);
        QCOMPARE(*speed, *elm::mode01Payload(askCan(QStringLiteral("010D")), 0x0D));
        QCOMPARE(elm::mode01Responders(askCan(QStringLiteral("010D1")), 0x0D), 1);
        QCOMPARE(elm::mode01Responders(askCan(QStringLiteral("010D2")), 0x0D), 2);
        QCOMPARE(elm::errorIn(ask(ecu, QStringLiteral("010D0"))), QStringLiteral("?"));
    }

    void keepsCombinedAnswersToOneFrame()
    {
        // 41, then each PID and its data: seven bytes fit in one CAN frame.
        QCOMPARE(elm::mode01AnswerBytes({2}), 4);
        QCOMPARE(elm::mode01AnswerBytes({2, 1}), 6);
        QCOMPARE(elm::mode01AnswerBytes({1, 1, 1}), elm::kSingleFrameBytes);
        QVERIFY(elm::mode01AnswerBytes({2, 2}) <= elm::kSingleFrameBytes);
        QVERIFY(elm::mode01AnswerBytes({2, 1, 1}) > elm::kSingleFrameBytes);

        // Such a request comes back as single frames: no flow control needed.
        SimEcu ecu;
        for (const char *command : {"ATE0", "ATS0", "ATH1"})
            ask(ecu, QString::fromLatin1(command));
        const QStringList frames = ask(ecu, QStringLiteral("010C0D2"), 30);
        QCOMPARE(frames.size(), 2); // engine and transmission, one frame each
        for (const QString &frame : frames)
            QVERIFY2(!frame.mid(3, 1).startsWith(QLatin1Char('1')), qPrintable(frame)); // no first frame
        const QHash<quint8, QByteArray> values =
            elm::mode01Values(elm::stripCanHeaders(frames, 3), {{0x0C, 2}, {0x0D, 1}});
        QCOMPARE(values.size(), 2);
    }

    void learnsHowManyPidsGoInOneRequest()
    {
        using Step = obd::Batching::Step;
        obd::Batching b;
        b.start(false);
        QVERIFY(!b.on());
        QCOMPARE(b.failed(2), Step::None);

        // The owner's adapter on 30 Nov 2026: long requests get no answer,
        // pairs answer, triples in one frame never do. The pairs' answers
        // must not hide the triples' failures.
        b.start(true);
        QVERIFY(b.on() && !b.singleFrame());
        QCOMPARE(b.maxPids(), obd::Batching::kMaxPids);
        QCOMPARE(b.failed(6), Step::None);
        b.answered(2);
        QCOMPARE(b.failed(5), Step::None);
        b.answered(2);
        QCOMPARE(b.failed(6), Step::SingleFrame);
        QVERIFY(b.singleFrame());
        QCOMPARE(b.maxPids(), obd::Batching::kMaxPids);
        QCOMPARE(b.failed(3), Step::None);
        b.answered(2);
        QCOMPARE(b.failed(3), Step::None);
        b.answered(2);
        b.answered(2);
        QCOMPARE(b.failed(3), Step::FewerPids);
        QCOMPARE(b.maxPids(), 2);
        QVERIFY(b.on());

        // A rare failure among working pairs is forgiven by the next answer.
        for (int i = 0; i < 10; ++i) {
            QCOMPARE(b.failed(2), Step::None);
            b.answered(2);
        }
        QVERIFY(b.on());
        // Three in a row turn combining off.
        QCOMPARE(b.failed(2), Step::None);
        QCOMPARE(b.failed(2), Step::None);
        QCOMPARE(b.failed(2), Step::Off);
        QVERIFY(!b.on());
        QCOMPARE(b.maxPids(), 1);

        // An answer as large as the failed requests does clear them.
        b.start(true);
        QCOMPARE(b.failed(6), Step::None);
        QCOMPARE(b.failed(6), Step::None);
        b.answered(6);
        QCOMPARE(b.failed(6), Step::None);
        QCOMPARE(b.failed(6), Step::None);
        QCOMPARE(b.failed(6), Step::SingleFrame);
        // Triples failing, then a pair failing too: no smaller size is left.
        QCOMPARE(b.failed(3), Step::None);
        QCOMPARE(b.failed(2), Step::None);
        QCOMPARE(b.failed(3), Step::Off);
        QVERIFY(!b.on());
    }

    void remembersHowManyPidsTheAdapterTakes()
    {
        using Step = obd::Batching::Step;
        obd::Batching b;
        // Limits that held are reported once each, at their first answer
        // for several PIDs.
        b.start(true);
        QVERIFY(!b.answered(6)); // nothing lowered
        for (int i = 0; i < 3; ++i)
            b.failed(6);
        QVERIFY(b.singleFrame());
        QVERIFY(!b.answered(1));
        QVERIFY(b.answered(2));
        QVERIFY(!b.answered(2));
        b.failed(3);
        b.failed(3);
        QCOMPARE(b.failed(3), Step::FewerPids);
        QVERIFY(b.answered(2));
        const obd::Batching::Limits held = b.limits();
        QCOMPARE(held.maxPids, 2);
        QVERIFY(held.singleFrame);

        // The next connection to that adapter starts from them: pairs in
        // one frame, with no failed requests first.
        b.start(true, held);
        QVERIFY(b.on() && b.singleFrame());
        QCOMPARE(b.maxPids(), 2);
        QVERIFY(!b.answered(2)); // nothing new to remember
        // Another car that takes no pairs turns combining off as before.
        b.failed(2);
        b.failed(2);
        QCOMPARE(b.failed(2), Step::Off);
        QVERIFY(!b.on());

        // Off stays off, whatever was remembered.
        b.start(false, held);
        QVERIFY(!b.on() && !b.singleFrame());
        b.start(true, {40, false});
        QCOMPARE(b.maxPids(), obd::Batching::kMaxPids);
    }

    void blamesNoDataOnTheCarFirst()
    {
        using Step = obd::Batching::Step;
        obd::Batching b;
        // The end of the drive of 11 Dec 2026: pairs worked until the engine
        // was switched off, then the car answered NO DATA to everything.
        b.start(true, {2, true});
        for (int i = 0; i < 10; ++i) {
            b.noData(2);
            QVERIFY(b.waiting()); // the next request goes alone
            QCOMPARE(b.single(false), Step::None);
            QVERIFY(!b.waiting());
        }
        QVERIFY(b.on());
        QCOMPARE(b.maxPids(), 2);
        QVERIFY(b.singleFrame());

        // A car answering PIDs alone but NO DATA to several: those count.
        b.start(true);
        for (int i = 0; i < 2; ++i) {
            b.noData(6);
            QCOMPARE(b.single(true), Step::None);
        }
        b.noData(6);
        QCOMPARE(b.single(true), Step::SingleFrame);
        // A single request with nothing waiting changes nothing.
        QCOMPARE(b.single(true), Step::None);

        // Not combining: nothing to wait for.
        b.start(false);
        b.noData(2);
        QVERIFY(!b.waiting());
        // A new connection forgets a pending one.
        b.start(true);
        b.noData(2);
        b.start(true);
        QVERIFY(!b.waiting());
    }

    void readsSimulatedFreezeFrame()
    {
        SimEcu ecu;
        ask(ecu, QStringLiteral("ATE0"));
        ask(ecu, QStringLiteral("ATS0"));
        const auto mask = elm::mode02Payload(ask(ecu, QStringLiteral("020000")), 0x00, 0);
        QVERIFY(mask);
        QCOMPARE(mask->size(), 4);
        const quint32 bits = quint32(quint8(mask->at(0))) << 24 | quint32(quint8(mask->at(1))) << 16
                             | quint32(quint8(mask->at(2))) << 8 | quint32(quint8(mask->at(3)));
        const QList<quint8> pids = obd::pidsFromMask(bits, 0x00);
        QVERIFY(pids.contains(0x02));
        QVERIFY(pids.contains(0x0C));
        QVERIFY(!(bits & 1u)); // no PIDs past 20

        const auto code = elm::mode02Payload(ask(ecu, QStringLiteral("020200")), 0x02, 0);
        QVERIFY(code);
        QCOMPARE(dtc::fromBytes(quint8(code->at(0)), quint8(code->at(1))), QStringLiteral("P0133"));
        const auto rpm = elm::mode02Payload(ask(ecu, QStringLiteral("020C00")), 0x0C, 0);
        QVERIFY(rpm);
        QCOMPARE(*obd::decode(0x0C, *rpm), 2240.0);
        QCOMPARE(*obd::decode(0x0D, *elm::mode02Payload(ask(ecu, QStringLiteral("020D00")), 0x0D, 0)), 64.0);
        QCOMPARE(*obd::decode(0x05, *elm::mode02Payload(ask(ecu, QStringLiteral("020500")), 0x05, 0)), 91.0);
        // A live answer does not pass for a frame, and the frame goes with the codes.
        QVERIFY(!elm::mode02Payload(ask(ecu, QStringLiteral("010C")), 0x0C, 0));
        ask(ecu, QStringLiteral("04"));
        QCOMPARE(elm::errorIn(ask(ecu, QStringLiteral("020200"))), QStringLiteral("NO DATA"));
    }

    void readsRecordingsBack()
    {
        // A recording as Recorder writes it: speed, fuel rate, coolant and
        // the adapter's voltage; a 30 s gap in the middle.
        QTemporaryDir dir;
        Recorder recorder;
        const QStringList columns = {QStringLiteral("Vehicle speed [km/h]"), QStringLiteral("Engine fuel rate [L/h]"),
                                     QStringLiteral("Coolant temperature [°C]"),
                                     obd::adapterVoltageName() + QStringLiteral(" [V]"), QStringLiteral("Mystery")};
        QVERIFY(recorder.start(dir.path(), QStringLiteral("car"), columns, QDateTime(QDate(2026, 11, 18), QTime(9, 0))));
        for (int t = 0; t <= 600; ++t) {
            if (t > 300 && t < 330)
                continue;
            recorder.record(0, t, 60);
            recorder.record(1, t + 0.5, 6);
            recorder.record(2, t + 0.5, 85 + t / 100.0);
            if (t % 10 == 0)
                recorder.record(3, t, 14.0 + (t % 20 ? 0.2 : 0));
        }
        recorder.stop();
        QFile file(recorder.filePath());
        QVERIFY(file.open(QIODevice::ReadOnly));
        QString error;
        const auto data = recording::parse(file.readAll(), &error);
        QVERIFY2(data, qPrintable(error));
        QCOMPARE(data->columns.size(), 5);
        QCOMPARE(data->columns[0].pid, 0x0D);
        QCOMPARE(data->columns[0].unit, QStringLiteral("km/h"));
        QCOMPARE(data->columns[1].pid, 0x5E);
        QCOMPARE(data->columns[2].name, QStringLiteral("Coolant temperature"));
        QCOMPARE(data->columns[3].pid, -1);
        QCOMPARE(data->columns[4].pid, -2);
        QVERIFY(data->columns[4].points.empty());
        QCOMPARE(data->start, QDateTime(QDate(2026, 11, 18), QTime(9, 0)));

        recording::FuelSettings settings;
        settings.price = 3;
        QHash<QString, QString> summary;
        for (const auto &item : recording::summarize(*data, settings))
            summary.insert(item.first, item.second);
        QCOMPARE(summary.value(QStringLiteral("Duration")), QStringLiteral("0:10:00"));
        QCOMPARE(summary.value(QStringLiteral("Gaps")), QStringLiteral("1 gap(s), 0:00:30 without data"));
        QCOMPARE(summary.value(QStringLiteral("Distance (car)")), QStringLiteral("9.50 km")); // 570 s at 60 km/h
        QCOMPARE(summary.value(QStringLiteral("Fuel")), QStringLiteral("0.95 L"));
        QCOMPARE(summary.value(QStringLiteral("Average")), QStringLiteral("10.0 L/100 km"));
        QCOMPARE(summary.value(QStringLiteral("Cost")), QStringLiteral("2.85 ₾"));
        QCOMPARE(summary.value(QStringLiteral("Top speed (car)")), QStringLiteral("60 km/h"));
        QCOMPARE(summary.value(QStringLiteral("Highest coolant temperature")), QStringLiteral("91 °C"));
        QCOMPARE(summary.value(QStringLiteral("Voltage")), QStringLiteral("14.0–14.2 V"));

        QVERIFY(!recording::parse("not,a,recording\n1,2,3"));
        QCOMPARE(obd::pidByName(QStringLiteral("Engine speed")), 0x0C);
        QCOMPARE(obd::pidByName(QStringLiteral("Nothing")), -2);
    }

    void readsCustomSensors()
    {
        // The answer to 22 11 05 (mode 22, DID 1105) carries one data byte.
        const auto payload = elm::customPayload({QStringLiteral("62 11 05 7B")}, QStringLiteral("221105"));
        QVERIFY(payload);
        QCOMPARE(*payload, QByteArray::fromHex("7B"));
        QVERIFY(!elm::customPayload({QStringLiteral("7F 22 31")}, QStringLiteral("221105")));
        QVERIFY(!elm::customPayload({QStringLiteral("62 11 06 7B")}, QStringLiteral("221105")));

        custom::Evaluator evaluator;
        const int temp = evaluator.compile(QStringLiteral("A-40"));
        const int rpm = evaluator.compile(QStringLiteral("(A*256+B)/4"));
        QCOMPARE(*evaluator.evaluate(temp, *payload), 83.0);
        QCOMPARE(*evaluator.evaluate(rpm, QByteArray::fromHex("1AF8")), 1726.0);
        QString error;
        QCOMPARE(evaluator.compile(QStringLiteral("A +* 2"), &error), -1);
        QVERIFY(!error.isEmpty());

        custom::Sensor sensor;
        sensor.name = QStringLiteral("Gearbox temperature");
        sensor.command = QStringLiteral("221105");
        sensor.header = QStringLiteral("7E1");
        sensor.formula = QStringLiteral("A-40");
        sensor.max = 150;
        QCOMPARE(custom::validate(sensor), QString());
        sensor.command = QStringLiteral("22110");
        QVERIFY(!custom::validate(sensor).isEmpty());
        sensor.command = QStringLiteral("221105");
        sensor.header = QStringLiteral("7E");
        QVERIFY(!custom::validate(sensor).isEmpty());
        QCOMPARE(custom::Sensor::fromMap(sensor.toMap()).command, QStringLiteral("221105"));

        // The demo car's transmission answers it, also with headers on.
        SimEcu ecu;
        ask(ecu, QStringLiteral("ATE0"));
        ask(ecu, QStringLiteral("ATS0"));
        ask(ecu, QStringLiteral("ATSH7E1"));
        const auto answer = elm::customPayload(ask(ecu, QStringLiteral("221105")), QStringLiteral("221105"));
        QVERIFY(answer);
        QCOMPARE(*evaluator.evaluate(temp, *answer), 83.0);
        ask(ecu, QStringLiteral("ATSH7E0"));
        QCOMPARE(elm::errorIn(ask(ecu, QStringLiteral("221105"))), QStringLiteral("NO DATA"));
        ask(ecu, QStringLiteral("ATSH7DF"));
        ask(ecu, QStringLiteral("ATH1"));
        const auto withHeaders = elm::customPayload(elm::stripCanHeaders(ask(ecu, QStringLiteral("221105")), 3),
                                                    QStringLiteral("221105"));
        QVERIFY(withHeaders);
        QCOMPARE(*withHeaders, QByteArray::fromHex("7B"));
    }

    void timesZeroToHundred()
    {
        accel::Timer timer;
        timer.addSpeed(0, 30);                  // moving: not armed
        QCOMPARE(timer.state(), accel::State::Idle);
        timer.addSpeed(1, 0);
        timer.addSpeed(2, 0);
        QCOMPARE(timer.state(), accel::State::Ready);
        // 10 km/h per second from t = 2, read every 0.5 s.
        for (double t = 2.5; t <= 12.6; t += 0.5)
            timer.addSpeed(t, (t - 2) * 10);
        QCOMPARE(timer.state(), accel::State::Done);
        QCOMPARE(qRound(*timer.time60() * 100), 600);
        QCOMPARE(qRound(*timer.time100() * 100), 1000);
        QCOMPARE(qRound(timer.elapsed(100) * 100), 1000);

        // Interpolated between readings a second apart: 55 -> 65 crosses 60
        // half way.
        accel::Timer coarse;
        coarse.addSpeed(0, 0);
        coarse.addSpeed(1, 20);
        coarse.addSpeed(2, 55);
        coarse.addSpeed(3, 65);
        QCOMPARE(*coarse.time60(), 2.5);

        // Slowing down aborts; standing again re-arms.
        coarse.addSpeed(4, 50);
        QCOMPARE(coarse.state(), accel::State::Aborted);
        coarse.addSpeed(10, 0);
        QCOMPARE(coarse.state(), accel::State::Ready);
    }

    void testsTheBattery()
    {
        // 12.6 V at rest, a dip to 10.2 V while cranking, 14.2 V running.
        battery::Test test(100);
        double t = 100;
        for (; t < 103; t += 0.2) {
            test.addVolts(t, 12.6);
            test.addRpm(t + 0.1, 0);
        }
        test.tick(103);
        QCOMPARE(test.phase(), battery::Phase::Crank);
        for (; t < 106; t += 0.2) {
            test.addVolts(t, t < 104 ? 12.5 : 10.2 + (t - 104));
            test.addRpm(t + 0.1, t < 105.5 ? 200 : 900);
        }
        QCOMPARE(test.phase(), battery::Phase::Running);
        QVERIFY(test.engineStarted());
        for (; t < 120; t += 0.2) {
            test.addVolts(t, 14.2);
            test.addRpm(t + 0.1, 800);
        }
        QCOMPARE(test.phase(), battery::Phase::Done);
        QCOMPARE(test.rest(), 12.6);
        QCOMPARE(qRound(test.cranking() * 10), 102);
        QCOMPARE(test.charging(), 14.2);
        QCOMPARE(battery::Test::restVerdict(test.rest()), battery::Verdict::Ok);
        QCOMPARE(battery::Test::crankVerdict(test.cranking()), battery::Verdict::Ok);
        QCOMPARE(battery::Test::chargeVerdict(test.charging()), battery::Verdict::Ok);
        QCOMPARE(battery::Test::restVerdict(12.3), battery::Verdict::Watch);
        QCOMPARE(battery::Test::crankVerdict(9.4), battery::Verdict::Bad);
        QCOMPARE(battery::Test::chargeVerdict(13.2), battery::Verdict::Watch);
        QCOMPARE(battery::Test::chargeVerdict(-1), battery::Verdict::None);

        // Already running: stops at once. Never started: gives up after a minute.
        battery::Test running(0);
        running.addRpm(0.5, 800);
        QCOMPARE(running.phase(), battery::Phase::Done);
        QVERIFY(running.engineWasRunning());
        battery::Test idle(0);
        idle.addVolts(1, 12.4);
        idle.tick(70);
        QCOMPARE(idle.phase(), battery::Phase::Done);
        QVERIFY(!idle.engineStarted());
        QCOMPARE(idle.rest(), 12.4);
        QCOMPARE(idle.cranking(), -1.0);
    }

    void alertsOnOverheating()
    {
        alerts::Monitor monitor;
        QVERIFY(monitor.addReading(0x05, 0, 100).isEmpty());
        const QList<alerts::Alert> hot = monitor.addReading(0x05, 1, 108);
        QCOMPARE(hot.size(), 1);
        QCOMPARE(hot[0].key, QStringLiteral("coolant"));
        QVERIFY(monitor.addReading(0x05, 2, 110).isEmpty()); // still the same episode
        QVERIFY(monitor.addReading(0x05, 3, 104).isEmpty()); // not yet cleared
        QVERIFY(monitor.addReading(0x05, 4, 102).isEmpty()); // cleared
        QVERIFY(monitor.addReading(0x05, 5, 109).isEmpty()); // within the cooldown
        QCOMPARE(monitor.addReading(0x05, 400, 109).size(), 1);
    }

    void alertsOnHotCatalyst()
    {
        // The Jetta of 6 Dec 2026 idled at 400-430 °C; past 950 °C for 10 s
        // the converter is being damaged.
        alerts::Monitor monitor;
        QVERIFY(monitor.addReading(0x3C, 0, 430).isEmpty());
        QVERIFY(monitor.addReading(0x3C, 2, 960).isEmpty());
        QVERIFY(monitor.addReading(0x3C, 8, 970).isEmpty());  // not 10 s yet
        QVERIFY(monitor.addReading(0x3C, 9, 940).isEmpty());  // a dip starts it over
        QVERIFY(monitor.addReading(0x3C, 10, 960).isEmpty());
        const QList<alerts::Alert> hot = monitor.addReading(0x3C, 20, 975);
        QCOMPARE(hot.size(), 1);
        QCOMPARE(hot[0].key, QStringLiteral("catalyst"));
        QVERIFY(hot[0].text.contains(QLatin1String("975")));
        QVERIFY(monitor.addReading(0x3C, 40, 990).isEmpty()); // the same episode
        QVERIFY(monitor.addReading(0x3E, 41, 700).isEmpty()); // another sensor of its own
        QVERIFY(monitor.addReading(0x3C, 50, 880).isEmpty()); // cleared
        QVERIFY(monitor.addReading(0x3C, 60, 960).isEmpty());
        QVERIFY(monitor.addReading(0x3C, 75, 960).isEmpty()); // within the cooldown
        QCOMPARE(monitor.addReading(0x3C, 400, 960).size(), 1); // hot since 60 s, cooldown over
    }

    void worksOutTorquePowerAndLambda()
    {
        QCOMPARE(derived::torqueNm(40, 250), 100.0);
        QCOMPARE(derived::torqueNm(-5, 280), 0.0); // engine braking
        QVERIFY(qAbs(derived::powerKw(100, 3000) - 31.42) < 0.01);
        QCOMPARE(derived::powerKw(200, 0), 0.0);
        QCOMPARE(derived::lambdaPidFor(0x34), 0x24);
        QCOMPARE(derived::lambdaPidFor(0x3B), 0x2B);
        QCOMPARE(derived::lambdaPidFor(0x24), -1);
        QCOMPARE(derived::pidByName(QStringLiteral("Engine power")), derived::kPowerPid);
        QCOMPARE(derived::pidByName(QStringLiteral("Engine speed")), -2);

        // A car like the Jetta: lambda only with a current (34), torque.
        SimEcu ecu;
        ecu.addSupported({0x34, 0x3C, 0x60, 0x62, 0x63});
        const auto mask40 = elm::supportedMask(ask(ecu, QStringLiteral("0140")), 0x40);
        QVERIFY(mask40 && (*mask40 & 1u)); // 60 supported: the next mask exists
        const auto mask60 = elm::supportedMask(ask(ecu, QStringLiteral("0160")), 0x60);
        QVERIFY(mask60);
        const QList<quint8> torquePids = obd::pidsFromMask(*mask60, 0x60);
        QVERIFY(torquePids.contains(0x62) && torquePids.contains(0x63));

        const auto o2 = elm::mode01Payload(ask(ecu, QStringLiteral("0134")), 0x34);
        QVERIFY(o2);
        QVERIFY(qAbs(*obd::decode(0x24, *o2) - 1.0) < 0.001); // the lambda, as PID 24 has it
        QVERIFY(qAbs(*obd::decode(0x34, *o2) - 0.25) < 0.001); // the current
        const auto reference = elm::mode01Payload(ask(ecu, QStringLiteral("0163")), 0x63);
        QVERIFY(reference);
        QCOMPARE(*obd::decode(0x63, *reference), 250.0);
        const auto actual = elm::mode01Payload(ask(ecu, QStringLiteral("0162")), 0x62);
        QVERIFY(actual && *obd::decode(0x62, *actual) > 0);
        const auto catalyst = elm::mode01Payload(ask(ecu, QStringLiteral("013C")), 0x3C);
        QVERIFY(catalyst && *obd::decode(0x3C, *catalyst) > 400);
    }

    void measuresEveryStart()
    {
        // The automatic test waits as long as the engine is off.
        battery::Test test(0, true);
        for (int i = 0; i < 40; ++i)
            test.addVolts(i * 0.5, 12.5);
        test.addRpm(15, 0);
        test.tick(600);
        QCOMPARE(test.phase(), battery::Phase::Crank);
        test.addVolts(600.2, 10.4);
        test.addRpm(600.5, 180);
        test.addVolts(600.7, 10.1);
        test.addRpm(601.2, 800);
        for (int i = 0; i < 24; ++i) // the charging voltage from 5 to 10 s after the start
            test.addVolts(601.5 + i * 0.5, 14.3);
        QCOMPARE(test.phase(), battery::Phase::Done);
        QCOMPARE(test.rest(), 12.5);
        QCOMPARE(test.cranking(), 10.1);
        QCOMPARE(test.charging(), 14.3);

        // The manual one still gives up after a minute.
        battery::Test manual(0);
        manual.tick(battery::Test::kRestSeconds + battery::Test::kGiveUpSeconds + 1);
        QCOMPARE(manual.phase(), battery::Phase::Done);
    }

    void measuresAStartThatCameEarly()
    {
        // The owner's car on 7 Dec 2026 (new battery, coolant 8 °C): the
        // test began at 3.93 s with rpm 0 and the starter turned a second
        // later, inside the resting phase; then the adapter was silent from
        // 7 to 21 s, past the charging window.
        battery::Test test(3.93, true);
        test.addRpm(3.93, 0);
        test.addVolts(3.95, 12.2);
        test.addVolts(4.24, 12.2);
        test.addVolts(4.52, 12.2);
        test.addVolts(4.78, 10.9);
        QCOMPARE(test.phase(), battery::Phase::Crank);
        test.addRpm(4.90, 113.25);
        test.addVolts(5.05, 11.1);
        test.addRpm(5.17, 113);
        test.addVolts(5.31, 10.9);
        test.addRpm(5.44, 226.5);
        test.addVolts(5.60, 12.0);
        test.addRpm(5.73, 1539);
        QCOMPARE(test.phase(), battery::Phase::Running);
        QVERIFY(test.engineStarted());
        QVERIFY(!test.engineWasRunning());
        test.addVolts(7.12, 12.1); // too soon for the charging voltage
        test.addRpm(21.54, 1468);
        QCOMPARE(test.phase(), battery::Phase::Running); // still waiting for it
        test.addVolts(25.45, 14.5);
        test.tick(25.7);
        QCOMPARE(test.phase(), battery::Phase::Done);
        QCOMPARE(test.rest(), 12.2);
        QCOMPARE(test.cranking(), 10.9);
        QCOMPARE(test.charging(), 14.5);

        // Engine speed alone shows the starter too; with no charging
        // reading at all the test ends half a minute after the start.
        battery::Test quick(0, true);
        quick.addVolts(0.1, 12.4);
        quick.addRpm(0.5, 150);
        QCOMPARE(quick.phase(), battery::Phase::Crank);
        quick.addRpm(1.0, 900);
        QVERIFY(quick.engineStarted());
        quick.tick(1.0 + battery::Test::kChargeGiveUp - 1);
        QCOMPARE(quick.phase(), battery::Phase::Running);
        quick.tick(1.0 + battery::Test::kChargeGiveUp);
        QCOMPARE(quick.phase(), battery::Phase::Done);
        QCOMPARE(quick.charging(), -1.0);

        // The 11 Dec 2026 start: the test began on rpm 0 as the key turned,
        // so its first voltage was the starter's. It is the crank's, not a
        // resting voltage of 10.9 V that called the battery weak.
        battery::Test underWay(10.687, true);
        underWay.addRpm(10.687, 0);
        underWay.addVolts(10.852, 10.9);
        underWay.addRpm(10.970, 113.25);
        QCOMPARE(underWay.phase(), battery::Phase::Crank);
        underWay.addVolts(11.146, 11.3);
        underWay.addRpm(11.269, 203);
        underWay.addVolts(11.407, 11.4);
        underWay.addRpm(11.571, 1363.25);
        underWay.addVolts(11.708, 12.3);
        for (int i = 0; i < 10; ++i)
            underWay.addVolts(16.6 + i * 0.5, 14.3);
        underWay.tick(21.6);
        QCOMPARE(underWay.phase(), battery::Phase::Done);
        QCOMPARE(underWay.rest(), -1.0);
        QCOMPARE(underWay.cranking(), 10.9);
        QCOMPARE(underWay.charging(), 14.3);
        battery::Record record;
        record.rest = underWay.rest();
        record.crank = underWay.cranking();
        record.charge = underWay.charging();
        record.coolant = 79;
        QVERIFY(!battery::weak(record));
        // The same day's first start: resting readings between engine
        // speeds at rest stay resting voltages.
        battery::Test waited(11.185, true);
        for (int i = 0; i < 6; ++i) {
            waited.addRpm(11.185 + i * 0.4, 0);
            waited.addVolts(11.31 + i * 0.4, 12.5);
        }
        waited.addRpm(13.642, 113.25);
        waited.addVolts(13.890, 11.0);
        QCOMPARE(waited.rest(), 12.5);
        QCOMPARE(waited.cranking(), 11.0);

        // The manual test still takes a running engine for one that was
        // running before it began.
        battery::Test manual(0);
        manual.addRpm(0.5, 700);
        QVERIFY(manual.engineWasRunning());
        QCOMPARE(manual.phase(), battery::Phase::Done);
    }

    void keepsBatteryHistory()
    {
        QList<battery::Record> history;
        for (int i = 0; i < 105; ++i) {
            battery::Record r;
            r.time = QDateTime(QDate(2026, 12, 3), QTime(8, 0)).addDays(i);
            r.rest = 12.4 + i * 0.001;
            r.crank = i % 2 ? 10.2 : -1;
            r.coolant = i % 3 ? 15 : battery::Record::kUnknownCoolant;
            r.automatic = i % 2;
            battery::addRecord(history, r);
        }
        QCOMPARE(history.size(), 100);                          // the newest 100
        QCOMPARE(history.first().time.date(), QDate(2026, 12, 3).addDays(104));
        const QList<battery::Record> back = battery::historyFromJson(battery::historyToJson(history));
        QCOMPARE(back.size(), 100);
        QCOMPARE(back.first().time, history.first().time);
        QCOMPARE(back.first().rest, 12.5);                      // rounded to 0.01 V
        QCOMPARE(back[1].crank, history[1].crank);
        QCOMPARE(back[0].crank, -1.0);                          // not measured stays so
        QCOMPARE(back[0].coldKnown(), history[0].coldKnown());
        QCOMPARE(back[1].automatic, history[1].automatic);
        QVERIFY(battery::historyFromJson(QStringLiteral("not json")).isEmpty());

        // Weak: a cold start under 9.6 V, or resting under 12.2 V.
        battery::Record cold;
        cold.coolant = 5;
        cold.rest = 12.5;
        cold.crank = 9.4;
        QVERIFY(battery::weak(cold));
        battery::Record warm = cold;
        warm.coolant = 85;
        QVERIFY(!battery::weak(warm));                          // a warm start may dip more
        warm.rest = 12.1;
        QVERIFY(battery::weak(warm));
        battery::Record restOnly;
        restOnly.rest = 12.6;
        QVERIFY(!battery::weak(restOnly));
    }

    void simulatorStartsTheEngine()
    {
        SimEcu ecu;
        ecu.setEngineStart(12);
        ask(ecu, QStringLiteral("ATE0"));
        ask(ecu, QStringLiteral("ATS0"));
        const auto rpm = [&](double t) { return *obd::decode(0x0C, *elm::mode01Payload(ask(ecu, QStringLiteral("010C"), t), 0x0C)); };
        const auto volts = [&](double t) { return *elm::parseVoltage(ask(ecu, QStringLiteral("ATRV"), t)); };
        QCOMPARE(rpm(5), 0.0);
        QCOMPARE(volts(5), 12.5);
        QVERIFY(rpm(12.5) > 100 && rpm(12.5) < 400);           // the starter
        QCOMPARE(volts(12.5), 10.2);
        QVERIFY(rpm(14) > 600);
        QCOMPARE(volts(14), 14.3);
        QCOMPARE(*obd::decode(0x0D, *elm::mode01Payload(ask(ecu, QStringLiteral("010D"), 14), 0x0D)), 0.0); // idling first
    }

    void simulatorSwitchesTheIgnitionOff()
    {
        SimEcu ecu;
        ecu.setIgnitionOff(20, 45);
        ask(ecu, QStringLiteral("ATE0"));
        ask(ecu, QStringLiteral("ATS0"));
        const auto rpm = [&](double t) { return *obd::decode(0x0C, *elm::mode01Payload(ask(ecu, QStringLiteral("010C"), t), 0x0C)); };
        const auto silent = [&](const char *command, double t) {
            return ask(ecu, QString::fromLatin1(command), t).join(QLatin1Char(' ')).contains(QLatin1String("NO DATA"));
        };
        QVERIFY(rpm(10) > 600);
        QVERIFY(silent("010C", 30));
        QVERIFY(silent("010D", 30));
        QVERIFY(silent("0105", 44));
        QCOMPARE(*elm::parseVoltage(ask(ecu, QStringLiteral("ATRV"), 30)), 12.5);
        QVERIFY(rpm(45.5) > 100 && rpm(45.5) < 400);           // started again
        QCOMPARE(*elm::parseVoltage(ask(ecu, QStringLiteral("ATRV"), 45.5)), 10.2);
        QVERIFY(rpm(47) > 600);
        QVERIFY(elm::mode01Payload(ask(ecu, QStringLiteral("010D"), 47), 0x0D));
    }

    void watchesTheEngine()
    {
        using Change = battery::EngineWatch::Change;
        battery::EngineWatch watch;
        QVERIFY(!watch.ran());
        QCOMPARE(watch.rpm(800), Change::None);                 // running from the start
        QVERIFY(!watch.off());
        QVERIFY(watch.ran());
        QCOMPARE(watch.noData(), Change::Stopped);              // the key turned off
        QVERIFY(watch.off());
        QCOMPARE(watch.noData(), Change::None);
        QCOMPARE(watch.rpm(200), Change::None);                 // the starter
        QVERIFY(watch.off());
        QCOMPARE(watch.rpm(750), Change::Started);
        QCOMPARE(watch.rpm(750), Change::None);
        QCOMPARE(watch.rpm(0), Change::Stopped);                // stalled, ignition on
        QVERIFY(watch.ran());
        watch.reset();
        QVERIFY(!watch.off() && !watch.ran());
        QCOMPARE(watch.rpm(300), Change::None);                 // cranking is not running
        QVERIFY(!watch.ran());
    }

    void keepsFaultCodeHistory()
    {
        using namespace dtchistory;
        const QDateTime day(QDate(2026, 12, 1), QTime(20, 0));
        const auto at = [](double km, double sinceClear = -1) {
            Distance d;
            d.odometer = km;
            d.appDistance = true;
            d.sinceClear = sinceClear;
            return d;
        };
        QList<Entry> list;
        QList<Code> fresh = addRead(list, {{"P0300", "pending", "Misfire"}}, day, at(100));
        QCOMPARE(fresh.size(), 1);
        fresh = addRead(list, {{"P0300", "pending", "Misfire"}}, day.addSecs(600), at(110));
        QVERIFY(fresh.isEmpty());                                   // the same episode
        fresh = addRead(list, {{"P0300", "stored", "Misfire"}, {"P0171", "stored", "Lean"}}, day.addSecs(900), at(115));
        QCOMPARE(fresh.size(), 1);                                  // pending -> stored is no news
        QCOMPARE(fresh[0].code, QStringLiteral("P0171"));
        QCOMPARE(list.size(), 3);
        QCOMPARE(list[0].times, 2);

        addClear(list, day.addDays(1), at(150));
        fresh = addRead(list, {{"P0300", "stored", "Misfire"}}, day.addDays(3), at(230, 78));
        QCOMPARE(fresh.size(), 1);                                  // back after the clear

        const QList<Summary> summary = summarize(list);
        QCOMPARE(summary.size(), 2);
        QCOMPARE(summary[0].code, QStringLiteral("P0300"));         // newest first
        QCOMPARE(summary[0].times, 4);
        QCOMPARE(summary[0].kinds, (QStringList{"pending", "stored"}));
        QCOMPARE(summary[0].first, day);
        QCOMPARE(summary[0].cleared.size(), 1);
        QCOMPARE(summary[0].cameBackKm, QList<double>{78});         // PID 31 after the clear
        QCOMPARE(summary[1].code, QStringLiteral("P0171"));
        QCOMPARE(summary[1].cleared.size(), 1);
        QVERIFY(summary[1].cameBackKm.isEmpty());

        // A permanent code outlives a clear: the same episode, no return.
        QList<Entry> perm;
        addRead(perm, {{"P0420", "permanent", ""}}, day, at(10));
        addClear(perm, day.addDays(1), at(20));
        QVERIFY(addRead(perm, {{"P0420", "permanent", ""}}, day.addDays(2), at(30)).isEmpty());
        QCOMPARE(perm.size(), 2);
        QVERIFY(summarize(perm)[0].cameBackKm.isEmpty());
        QVERIFY(summarize(perm)[0].cleared.isEmpty());

        // Without PID 31 the odometer difference.
        QList<Entry> other;
        addRead(other, {{"P0420", "stored", ""}}, day, at(1000));
        addClear(other, day.addDays(1), at(1010));
        addRead(other, {{"P0420", "stored", ""}}, day.addDays(9), at(1310));
        QCOMPARE(summarize(other)[0].cameBackKm, QList<double>{300});

        // One list per car; the cap; JSON.
        QHash<QString, QList<Entry>> cars{{carKey(QStringLiteral(" 1hgcm82633a004352 ")), list}, {carKey(QString()), other}};
        QVERIFY(cars.contains(QStringLiteral("1HGCM82633A004352")));
        QVERIFY(cars.contains(QStringLiteral("unknown")));
        const QHash<QString, QList<Entry>> back = fromJson(toJson(cars));
        QCOMPARE(back.size(), 2);
        QCOMPARE(back.value(QStringLiteral("unknown")).size(), 3);
        const QList<Summary> again = summarize(back.value(QStringLiteral("1HGCM82633A004352")));
        QCOMPARE(again[0].times, 4);
        QCOMPARE(again[0].cameBackKm, QList<double>{78});
        QList<Entry> many;
        for (int i = 0; i < kMaxEntries + 20; ++i)
            addClear(many, day.addSecs(i), at(i));
        QCOMPARE(many.size(), kMaxEntries);
        QCOMPARE(many.first().first, day.addSecs(20));              // the oldest went
    }

    void writesMechanicReport()
    {
        report::Data d;
        d.time = QDateTime(QDate(2026, 12, 3), QTime(19, 40));
        d.make = QStringLiteral("Hyundai");
        d.model = QStringLiteral("Elantra");
        d.year = 2017;
        d.vin = QStringLiteral("KMHD841CAHU000001");
        d.distances = {{QStringLiteral("Distance since codes cleared"), QStringLiteral("37288 km")}};
        d.codesRead = true;
        d.checkEngine = 1;
        d.codes = {{QStringLiteral("P0300"), QStringLiteral("stored"), QStringLiteral("Random misfire")},
                   {QStringLiteral("P0171"), QStringLiteral("pending"), QStringLiteral("System too lean")}};
        d.freezeCode = QStringLiteral("P0300");
        d.freezeFrame = {{QStringLiteral("Engine speed"), QStringLiteral("2240 rpm")}};
        d.history = {QStringLiteral("P0300: first seen 1 Dec")};
        d.readiness = {{QStringLiteral("Catalyst"), QStringLiteral("complete")}};
        d.health = {{QStringLiteral("Fuel trim, bank 1"), QStringLiteral("bad"), QStringLiteral("+18 %"), QStringLiteral("Running lean")},
                    {QStringLiteral("Idle"), QStringLiteral("ok"), QStringLiteral("650 rpm"), QStringLiteral("Steady")}};
        d.battery = QStringLiteral("3 Dec: at rest 12.10 V");
        d.testsRead = true;
        d.testsCount = 12;
        d.testsOutside = {{QStringLiteral("Catalyst, bank 1"), QStringLiteral("Efficiency"), QStringLiteral("0.42"), QStringLiteral("limits 0 … 0.30")}};
        d.ecus = {QStringLiteral("ECM-EngineControl")};
        d.calibrations = {QStringLiteral("CAL123")};
        const QString text = report::build(d);
        for (const char *part : {"Hyundai Elantra 2017", "KMHD841CAHU000001", "37288 km", "Check engine light: ON",
                                 "Stored:", "P0300  Random misfire", "Pending:", "P0171", "Freeze frame (P0300)",
                                 "2240 rpm", "History:", "Catalyst: complete", "[Problem] Fuel trim, bank 1: +18 %",
                                 "Running lean", "[OK] Idle: 650 rpm", "at rest 12.10 V", "Efficiency: 0.42",
                                 "ECM-EngineControl", "CAL123"})
            QVERIFY2(text.contains(QLatin1String(part)), part);
        QVERIFY(!text.contains(QLatin1String("Steady"))); // details only for problems

        // Nothing read yet says so instead of staying silent.
        const QString empty = report::build(report::Data{});
        QVERIFY(empty.count(QLatin1String("Not read.")) >= 4);
        QVERIFY(empty.contains(QLatin1String("No test yet.")));
    }

    void remindsOfService()
    {
        using service::State;
        const QDate today(2026, 12, 3);
        service::Item oil;
        oil.name = QStringLiteral("Oil");
        oil.everyKm = 10000;
        oil.everyMonths = 12;
        QCOMPARE(service::due(oil, 50000, today).state, State::Unknown); // never done
        oil.lastKm = 45000;
        oil.lastDate = QDate(2026, 6, 3);
        service::Due d = service::due(oil, 50000, today);
        QCOMPARE(d.state, State::Ok);
        QCOMPARE(d.kmLeft, 5000.0);
        QCOMPARE(d.daysLeft, int(today.daysTo(QDate(2027, 6, 3))));
        QCOMPARE(service::due(oil, 54200, today).state, State::Soon);    // 92 % of the km
        QCOMPARE(service::due(oil, 55000, today).state, State::Due);     // by km
        QCOMPARE(service::due(oil, 46000, QDate(2027, 5, 10)).state, State::Soon); // 93 % of the time
        QCOMPARE(service::due(oil, 46000, QDate(2027, 6, 3)).state, State::Due);   // by months, first
        QCOMPARE(service::due(oil, -1, QDate(2027, 7, 1)).state, State::Due);      // odometer unknown

        service::Item fluid;                                             // time only
        fluid.everyMonths = 24;
        fluid.lastDate = QDate(2025, 6, 1);
        QCOMPARE(service::due(fluid, 1, today).state, State::Ok);
        QVERIFY(!service::due(fluid, 1, today).hasKm);

        // The odometer: the car's, else typed plus the app's distance since.
        QCOMPARE(service::odometer(81234, 80000, 10, 20), 81234.0);
        QCOMPARE(service::odometer(-1, 80000, 100, 350), 80250.0);
        QCOMPARE(service::odometer(-1, 80000, 100, 40), 80040.0);        // the app total was reset
        QCOMPARE(service::odometer(-1, -1, 0, 0), -1.0);

        // JSON keeps edits; broken text gives the defaults.
        QList<service::Item> items = service::defaults();
        QCOMPARE(items.size(), 5);
        items[0].lastKm = 45000;
        items[0].lastDate = QDate(2026, 6, 3);
        const QList<service::Item> back = service::fromJson(service::toJson(items));
        QCOMPARE(back.size(), 5);
        QCOMPARE(back[0].lastKm, 45000.0);
        QCOMPARE(back[0].lastDate, QDate(2026, 6, 3));
        QCOMPARE(back[3].everyKm, 0);
        QCOMPARE(service::fromJson(QStringLiteral("{")).size(), 5);
    }

    void judgesDrivingStyle()
    {
        // A trace at `step` seconds per reading; speed(t), rpm(t), L/h(t).
        const auto drive = [](double seconds, double step, const std::function<double(double)> &speed,
                              const std::function<double(double)> &rpm, const std::function<double(double)> &rate) {
            drivestyle::Tracker tracker;
            for (double t = 0; t <= seconds; t += step) {
                tracker.addSpeed(t, speed(t));
                tracker.addRpm(t, rpm(t));
                tracker.addFuelRate(t, rate(t));
            }
            return tracker.result();
        };
        const auto engine = [](double) { return 1500.0; };
        const auto flow = [](double) { return 3.0; };
        for (double step : {1.0, 0.5}) {
            // 0 to 50 km/h in 4 s: 3.5 m/s², harsh; in 10 s: gentle.
            QCOMPARE(drive(20, step, [](double t) { return std::clamp(t - 5, 0.0, 4.0) * 12.5; }, engine, flow).harshAccel, 1);
            QCOMPARE(drive(30, step, [](double t) { return std::clamp(t - 5, 0.0, 10.0) * 5.0; }, engine, flow).harshAccel, 0);
            // 60 to 0 in 4 s: -4.2 m/s², harsh braking, once.
            const drivestyle::Result stop = drive(20, step, [](double t) { return 60 - std::clamp(t - 5, 0.0, 4.0) * 15; }, engine, flow);
            QCOMPARE(stop.harshBrake, 1);
            QCOMPARE(stop.harshAccel, 0);
        }
        // Two harsh starts with a gentle stop between them: two events.
        const drivestyle::Result twice = drive(40, 0.5, [](double t) {
            return t < 15 ? std::clamp(t - 2, 0.0, 4.0) * 12.5             // 0 -> 50 in 4 s
                 : t < 25 ? std::max(0.0, 50 - (t - 15) * 5)               // 50 -> 0 in 10 s
                          : std::clamp(t - 27, 0.0, 4.0) * 12.5;           // 0 -> 50 in 4 s
        }, engine, flow);
        QCOMPARE(twice.harshAccel, 2);
        QCOMPARE(twice.harshBrake, 0);

        // Idling: two minutes at 700 rpm burning 0.9 L/h, then a minute's drive.
        const drivestyle::Result idle = drive(180, 1, [](double t) { return t < 120 ? 0.0 : 40.0; },
                                              [](double t) { return t < 120 ? 700.0 : 1800.0; },
                                              [](double t) { return t < 120 ? 0.9 : 4.0; });
        QCOMPARE(qRound(idle.idleSeconds), 120);
        QCOMPARE(qRound(idle.idleLiters * 1000), 30);           // 0.9 L/h for 2 minutes
        QCOMPARE(qRound(idle.drivingSeconds), 180);
        QCOMPARE(idle.fastShare(), 0.0);

        // Over 120 km/h half the time; a long gap adds nothing.
        drivestyle::Tracker fast;
        for (double t = 0; t <= 120; t += 1) {
            fast.addSpeed(t, t < 60 ? 100 : 130);
            fast.addRpm(t, 2500);
        }
        fast.addSpeed(500, 130);
        QCOMPARE(qRound(fast.result().fastShare() * 100), 50);
        QCOMPARE(qRound(fast.result().drivingSeconds), 120);

        // Kept with a drive and read back.
        const drivestyle::Result back = drivestyle::fromMap(drivestyle::toMap(idle));
        QCOMPARE(qRound(back.idleSeconds), 120);
        QCOMPARE(qRound(back.idleLiters * 1000), 30);
    }

    void countsNoFuelInCutOff()
    {
        using fuel::CutSignal;
        QCOMPARE(fuel::cutOff({0x24, 0x0C, 0x04, 0x03, 0x15}).signal, CutSignal::Wideband);
        QCOMPARE(fuel::cutOff({0x24, 0x0C}).pid, 0x24);
        QCOMPARE(fuel::cutOff({0x03, 0x04, 0x0C, 0x15}).signal, CutSignal::Status);
        QCOMPARE(fuel::cutOff({0x04, 0x0C, 0x15}).pid, 0x15);
        QCOMPARE(fuel::cutOff({0x15}).signal, CutSignal::None);       // needs load and rpm
        QVERIFY(fuel::fuelCut(CutSignal::Wideband, 1.375, 1500, -1));  // the owner's car
        QVERIFY(!fuel::fuelCut(CutSignal::Wideband, 1.375, 700, -1));  // idling lean is no cut
        QVERIFY(!fuel::fuelCut(CutSignal::Wideband, 1.02, 1500, -1));
        QVERIFY(fuel::fuelCut(CutSignal::Status, 4, 1500, 0));
        QVERIFY(!fuel::fuelCut(CutSignal::Status, 4, 3000, 95));       // 4 at full load: enrichment
        QVERIFY(!fuel::fuelCut(CutSignal::Status, 2, 1500, 0));
        QVERIFY(fuel::fuelCut(CutSignal::Narrowband, 0.04, 1600, 3));
        QVERIFY(!fuel::fuelCut(CutSignal::Narrowband, 0.04, 900, 3));
        QVERIFY(!fuel::fuelCut(CutSignal::Narrowband, -1, 1600, 3));   // not read
        const QList<int> in = fuel::inputs(fuel::Method::Maf, {0x0D, 0x10, 0x24, 0x0C});
        QVERIFY(in.contains(0x24) && in.contains(0x0C) && in.count(0x0C) == 1);
        QVERIFY(!fuel::inputs(fuel::Method::FuelRate, {0x0D, 0x5E, 0x24, 0x0C}).contains(0x24)); // 5E knows

        // A minute at 10 g/s, coasting with the fuel cut off for its second half.
        const auto liters = [](bool cutOff) {
            FuelMeter meter(nullptr);
            meter.startSession({0x0D, 0x10, 0x24, 0x0C}, true);
            for (double t = 0; t <= 60; t += 0.5) {
                meter.addSample(0x0D, t, 50);
                meter.addSample(0x0C, t, 1500);
                meter.addSample(0x24, t, cutOff && t >= 30 ? 1.375 : 1.0);
                meter.addSample(0x10, t, 10);
            }
            return meter.driveTotals().liters;
        };
        const double all = liters(false);
        const double cut = liters(true);
        QCOMPARE(qRound(all * 1000), 55);                              // 3.31 L/h for a minute
        QVERIFY2(std::abs(cut / all - 0.5) < 0.02, qPrintable(QString::number(cut / all)));
    }

    void alertsOnCharging()
    {
        // Engine speed every 3 s, the voltage every 27 s, as on the owner's car.
        const auto drive = [](alerts::Monitor &monitor, int seconds, const std::function<double(int)> &volts) {
            QList<alerts::Alert> raised;
            for (int t = 0; t <= seconds; t += 3) {
                raised << monitor.addReading(0x0C, t, 1200);
                if (t % 27 == 0)
                    raised << monitor.addReading(0x42, t, volts(t));
            }
            return raised;
        };
        // Smart charging (the 18 Nov 2026 morning): 14.4 V while coasting,
        // 12.1 V between, for an hour: no alert.
        alerts::Monitor smart;
        QVERIFY(drive(smart, 3600, [](int t) { return t % 600 < 60 ? 14.4 : 12.1; }).isEmpty());

        // Never charging: once, after 15 minutes.
        alerts::Monitor dead;
        QList<alerts::Alert> raised = drive(dead, 1800, [](int) { return 12.2; });
        QCOMPARE(raised.size(), 1);
        QCOMPARE(raised[0].key, QStringLiteral("charging"));
        // The adapter's reading is ignored once the car reports its voltage.
        QVERIFY(dead.addReading(-1, 1801, 16.0).isEmpty());

        // Drained under 11.5 V: after 20 s, even with smart charging.
        alerts::Monitor drained;
        raised = drive(drained, 120, [](int) { return 11.2; });
        QCOMPARE(raised.size(), 1);
        QCOMPARE(raised[0].key, QStringLiteral("battery"));

        // With the engine off a low voltage is no alert.
        alerts::Monitor parked;
        for (int t = 0; t <= 30; ++t)
            QVERIFY(parked.addReading(-1, t, 12.1).isEmpty());

        // Overcharging after 10 s.
        alerts::Monitor high;
        raised.clear();
        for (int t = 0; t <= 12; ++t)
            raised << high.addReading(-1, t, 15.6);
        QCOMPARE(raised.size(), 1);
        QCOMPARE(raised[0].key, QStringLiteral("overcharging"));
    }

    void alertsOnCheckEngineRpmAndFuel()
    {
        alerts::Monitor monitor;
        QVERIFY(monitor.setCheckEngine(0, false, 0).isEmpty()); // baseline
        QCOMPARE(monitor.setCheckEngine(60, true, 1).size(), 1);
        QVERIFY(monitor.setCheckEngine(120, true, 1).isEmpty());
        QCOMPARE(monitor.setCheckEngine(180, true, 2).size(), 1);

        // A light already on at connection is the baseline, not an alert.
        alerts::Monitor lit;
        QVERIFY(lit.setCheckEngine(0, true, 1).isEmpty());

        monitor.setRpmLimit(4000);
        QVERIFY(monitor.addReading(0x0C, 0, 3900).isEmpty());
        QCOMPARE(monitor.addReading(0x0C, 1, 4100).size(), 1);
        QVERIFY(monitor.addReading(0x0C, 2, 4200).isEmpty());
        QVERIFY(monitor.addReading(0x0C, 3, 3700).isEmpty()); // cleared
        QVERIFY(monitor.addReading(0x0C, 10, 4100).isEmpty()); // cooldown
        QCOMPARE(monitor.addReading(0x0C, 40, 4100).size(), 1);

        // The level sloshes (1 Dec 2026: 8.6-22 % around 16 %): low readings
        // among normal ones are no alert, a minute's average below the
        // limit is, once per connection.
        QVERIFY(monitor.addReading(0x2F, 0, 16).isEmpty());
        for (int t = 10; t <= 180; t += 10)
            QVERIFY(monitor.addReading(0x2F, t, t % 30 == 0 ? 8.6 : 16).isEmpty());
        monitor.reset();
        QCOMPARE(monitor.rpmLimit(), 4000.0); // the limit is a setting, kept
        QVERIFY(monitor.addReading(0x2F, 0, 9).isEmpty());
        QVERIFY(monitor.addReading(0x2F, 30, 9).isEmpty()); // not a minute yet
        const QList<alerts::Alert> low = monitor.addReading(0x2F, 60, 9);
        QCOMPARE(low.size(), 1);
        QCOMPARE(low.first().key, QStringLiteral("fuel"));
        QVERIFY(monitor.addReading(0x2F, 70, 8).isEmpty()); // once per connection
    }

    void simulatorEchoesUntilTurnedOff()
    {
        SimEcu ecu;
        const QByteArray withEcho = ecu.handle("ATI", 0);
        QVERIFY(withEcho.startsWith("ATI\r"));
        QVERIFY(withEcho.endsWith('>'));
        ecu.handle("ATE0", 0);
        QVERIFY(!ecu.handle("ATI", 0).startsWith("ATI"));
    }

private:
    QTemporaryDir m_settingsDir;
};

QTEST_GUILESS_MAIN(TestObd)
#include "tst_obd.moc"
