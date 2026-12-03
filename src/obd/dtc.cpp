#include "obd/dtc.h"

#include "obd/elmparser.h"

#include <QByteArray>
#include <QFile>
#include <QHash>
#include <QList>
#include <QRegularExpression>

namespace dtc {

namespace {

struct Codes {
    QHash<QString, QString> generic;               // code -> text
    QHash<QString, QHash<QString, QString>> makes; // code -> make key -> text
};

// data/dtc_codes.tsv, read once: "CODE<TAB>MAKE<TAB>TEXT", MAKE empty for generic.
const Codes &codes()
{
    static const Codes kCodes = [] {
        Codes c;
        QFile file(QStringLiteral(":/data/dtc_codes.tsv"));
        if (!file.open(QIODevice::ReadOnly))
            return c;
        const QByteArray data = file.readAll();
        for (const QByteArray &line : data.split('\n')) {
            const QList<QByteArray> fields = line.split('\t');
            if (fields.size() != 3)
                continue;
            const QString code = QString::fromLatin1(fields.at(0));
            const QString text = QString::fromUtf8(fields.at(2));
            if (fields.at(1).isEmpty())
                c.generic.insert(code, text);
            else
                c.makes[code].insert(QString::fromLatin1(fields.at(1)), text);
        }
        return c;
    }();
    return kCodes;
}

// Makes that share a maker's codes, the car's own first.
QStringList family(const QString &key)
{
    static const QList<QStringList> kGroups = {
        {QStringLiteral("GM"), QStringLiteral("CHEVY"), QStringLiteral("GMC"), QStringLiteral("BUICK"),
         QStringLiteral("CADILLAC"), QStringLiteral("PONTIAC"), QStringLiteral("OLDSMOBILE"),
         QStringLiteral("SATURN"), QStringLiteral("GEO")},
        {QStringLiteral("FORD"), QStringLiteral("LINCOLN"), QStringLiteral("MERCURY")},
        {QStringLiteral("CHRYSLER"), QStringLiteral("DODGE"), QStringLiteral("JEEP"), QStringLiteral("PLYMOUTH")},
        {QStringLiteral("TOYOTA"), QStringLiteral("LEXUS")},
        {QStringLiteral("HONDA"), QStringLiteral("ACURA")},
        {QStringLiteral("NISSAN"), QStringLiteral("INFINITI")},
        {QStringLiteral("VOLKSWAGEN"), QStringLiteral("AUDI")},
        {QStringLiteral("KIA"), QStringLiteral("HYUNDAI")},
    };
    for (const QStringList &group : kGroups) {
        if (group.contains(key)) {
            QStringList keys = {key};
            for (const QString &other : group)
                if (other != key)
                    keys << other;
            return keys;
        }
    }
    return {key};
}

QString makeLabel(const QString &key)
{
    static const QHash<QString, QString> kLabels = {
        {QStringLiteral("CHEVY"), QStringLiteral("Chevrolet")}, {QStringLiteral("GM"), QStringLiteral("GM")},
        {QStringLiteral("GMC"), QStringLiteral("GMC")},         {QStringLiteral("BMW"), QStringLiteral("BMW")},
    };
    const QString label = kLabels.value(key);
    return label.isEmpty() ? key.left(1) + key.mid(1).toLower() : label;
}

QString category(const QString &code)
{
    if (code.size() != 5)
        return QString();
    const QChar system = code.at(0);
    const QChar group = code.at(1);
    if (group == QLatin1Char('1') || (system != QLatin1Char('P') && group == QLatin1Char('2')))
        return QStringLiteral("Manufacturer-specific code");
    if (system == QLatin1Char('B'))
        return QStringLiteral("Body");
    if (system == QLatin1Char('C'))
        return QStringLiteral("Chassis");
    if (system == QLatin1Char('U'))
        return QStringLiteral("Network communication");
    if (group == QLatin1Char('3'))
        return QStringLiteral("Powertrain (manufacturer-specific or extended)");
    switch (code.at(2).toLatin1()) {
    case '0':
    case '1':
    case '2': return QStringLiteral("Fuel and air metering");
    case '3': return QStringLiteral("Ignition system or misfire");
    case '4': return QStringLiteral("Auxiliary emission controls");
    case '5': return QStringLiteral("Vehicle speed, idle control or auxiliary inputs");
    case '6': return QStringLiteral("Computer or output circuits");
    case '7':
    case '8':
    case '9': return QStringLiteral("Transmission");
    case 'A':
    case 'B':
    case 'C': return QStringLiteral("Hybrid propulsion");
    default: return QStringLiteral("Powertrain");
    }
}

} // namespace

QString fromBytes(quint8 a, quint8 b)
{
    static const char kSystems[] = {'P', 'C', 'B', 'U'};
    return QStringLiteral("%1%2%3%4")
        .arg(QLatin1Char(kSystems[a >> 6]))
        .arg(int((a >> 4) & 0x3))
        .arg(int(a & 0xF), 1, 16)
        .arg(int(b), 2, 16, QLatin1Char('0'))
        .toUpper();
}

QStringList parse(const QStringList &lines, quint8 service)
{
    const auto reply = char(service + 0x40);
    QStringList codes;
    for (const QByteArray &message : elm::messages(lines)) {
        if (message.isEmpty() || message.at(0) != reply)
            continue;
        QByteArray data = message.mid(1);
        // CAN answers start with the number of codes, which makes the data
        // length odd; the older protocols send pairs only.
        if (data.size() % 2 == 1) {
            const int count = quint8(data.at(0));
            data = data.mid(1, count * 2);
        }
        for (qsizetype i = 0; i + 1 < data.size(); i += 2) {
            const auto a = quint8(data.at(i));
            const auto b = quint8(data.at(i + 1));
            if (a == 0 && b == 0)
                continue;
            const QString code = fromBytes(a, b);
            if (!codes.contains(code))
                codes << code;
        }
    }
    return codes;
}

QString normalize(const QString &text)
{
    static const QRegularExpression kCode(QStringLiteral("^[PBCU][0-3][0-9A-F]{3}$"));
    const QString code = text.trimmed().toUpper();
    return kCode.match(code).hasMatch() ? code : QString();
}

bool isMakerSpecific(const QString &code)
{
    if (code.size() != 5)
        return false;
    const QChar system = code.at(0);
    const QChar group = code.at(1);
    if (system == QLatin1Char('P'))
        return group == QLatin1Char('1') || (group == QLatin1Char('3') && code.at(2) <= QLatin1Char('3'));
    return group == QLatin1Char('1') || group == QLatin1Char('2');
}

QString makeKey(const QString &make)
{
    QString key = make.toUpper();
    key.remove(QRegularExpression(QStringLiteral("[^A-Z]")));
    static const QHash<QString, QString> kAliases = {
        {QStringLiteral("CHEVROLET"), QStringLiteral("CHEVY")},
        {QStringLiteral("MERCEDESBENZ"), QStringLiteral("MERCEDES")},
        {QStringLiteral("VW"), QStringLiteral("VOLKSWAGEN")},
        {QStringLiteral("GENERALMOTORS"), QStringLiteral("GM")},
    };
    return kAliases.value(key, key);
}

Definition lookup(const QString &code, const QString &make)
{
    Definition d;
    const QString c = normalize(code);
    if (c.isEmpty())
        return d;
    d.makerSpecific = isMakerSpecific(c);
    const Codes &list = codes();
    const QString generic = list.generic.value(c);
    // A generic code means the same on every car; the list's maker rows
    // for those are often causes rather than the meaning.
    if (!d.makerSpecific && !generic.isEmpty()) {
        d.text = generic;
        return d;
    }
    const QString key = makeKey(make);
    if (!key.isEmpty()) {
        const QHash<QString, QString> byMake = list.makes.value(c);
        for (const QString &k : family(key)) {
            const QString text = byMake.value(k);
            if (!text.isEmpty()) {
                d.text = text;
                d.make = makeLabel(k);
                return d;
            }
        }
    }
    d.text = generic;
    return d;
}

QString describe(const QString &code, const QString &make)
{
    const Definition d = lookup(code, make);
    return d.text.isEmpty() ? category(normalize(code)) : d.text;
}

} // namespace dtc
