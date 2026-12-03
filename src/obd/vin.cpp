#include "obd/vin.h"

#include <QCoreApplication>
#include <QHash>
#include <QRegularExpression>

namespace vin {

namespace {

// World manufacturer identifiers, the three-character ones first; a
// two-character one covers the maker's other plants.
const QHash<QString, QString> &makers()
{
    static const QHash<QString, QString> kMakers = [] {
        static const char *const kList[][2] = {
            // Japan
            {"JA3", "Mitsubishi"}, {"JA4", "Mitsubishi"}, {"JA7", "Mitsubishi"}, {"JMB", "Mitsubishi"},
            {"JMY", "Mitsubishi"}, {"JA", "Isuzu"}, {"JD", "Daihatsu"}, {"JF", "Subaru"},
            {"JH4", "Acura"}, {"JH", "Honda"}, {"JM", "Mazda"}, {"JNK", "Infiniti"}, {"JNR", "Infiniti"},
            {"JNX", "Infiniti"}, {"JN", "Nissan"}, {"JS", "Suzuki"}, {"JTH", "Lexus"}, {"JTJ", "Lexus"},
            {"JT6", "Lexus"}, {"JT8", "Lexus"}, {"JT", "Toyota"},
            // Korea
            {"KL", "Chevrolet"}, {"KMT", "Genesis"}, {"KMU", "Genesis"}, {"KM", "Hyundai"},
            {"KNM", "Renault Samsung"}, {"KN", "Kia"}, {"KP", "SsangYong"},
            // China
            {"LBV", "BMW"}, {"LE4", "Mercedes-Benz"}, {"LFV", "Volkswagen"}, {"LSV", "Volkswagen"},
            {"LVS", "Ford"}, {"LHG", "Honda"}, {"LVG", "Toyota"}, {"LTV", "Toyota"}, {"LRW", "Tesla"},
            {"LSG", "Chevrolet"}, {"L6T", "Geely"}, {"LB3", "Geely"}, {"LGX", "BYD"}, {"LC0", "BYD"},
            {"LVV", "Chery"}, {"LGW", "Great Wall"},
            // India, Thailand, Turkey
            {"MA1", "Mahindra"}, {"MA3", "Suzuki"}, {"MAL", "Hyundai"}, {"MAJ", "Ford"}, {"MAT", "Tata"},
            {"MBH", "Suzuki"}, {"MBJ", "Toyota"}, {"MR0", "Toyota"}, {"MR1", "Toyota"}, {"MR2", "Toyota"},
            {"MMA", "Mitsubishi"}, {"MMB", "Mitsubishi"}, {"MMC", "Mitsubishi"}, {"MNB", "Ford"},
            {"MRH", "Honda"}, {"MM8", "Mazda"}, {"MPA", "Isuzu"}, {"NMT", "Toyota"}, {"NM0", "Ford"},
            {"NM4", "Fiat"}, {"NLH", "Hyundai"}, {"NLA", "Honda"},
            // United Kingdom
            {"SAL", "Land Rover"}, {"SAJ", "Jaguar"}, {"SAD", "Jaguar"}, {"SAR", "Rover"},
            {"SCC", "Lotus"}, {"SCA", "Rolls-Royce"}, {"SCB", "Bentley"}, {"SCF", "Aston Martin"},
            {"SB1", "Toyota"}, {"SHH", "Honda"}, {"SHS", "Honda"}, {"SJN", "Nissan"}, {"SFA", "Ford"},
            {"SKF", "Vauxhall"}, {"W0V", "Opel"},
            // Rest of Europe
            {"TMB", "Skoda"}, {"TMA", "Hyundai"}, {"TRU", "Audi"}, {"TSM", "Suzuki"}, {"TCC", "Smart"},
            {"U5Y", "Kia"}, {"U6Y", "Kia"}, {"UU1", "Dacia"}, {"VF1", "Renault"}, {"VF3", "Peugeot"},
            {"VF7", "Citroen"}, {"VR1", "DS"}, {"VR3", "Peugeot"}, {"VR7", "Citroen"}, {"VNK", "Toyota"},
            {"VSS", "SEAT"}, {"VS6", "Ford"}, {"VS7", "Citroen"}, {"VSK", "Nissan"}, {"VSX", "Opel"},
            {"VWV", "Volkswagen"}, {"VSA", "Mercedes-Benz"}, {"WAU", "Audi"}, {"WA1", "Audi"},
            {"WUA", "Audi"}, {"WBS", "BMW"}, {"WBX", "BMW"}, {"WBY", "BMW"}, {"WB", "BMW"},
            {"WMW", "MINI"}, {"WME", "Smart"}, {"WD", "Mercedes-Benz"}, {"W1", "Mercedes-Benz"},
            {"WP", "Porsche"}, {"WV", "Volkswagen"}, {"W0", "Opel"}, {"WF", "Ford"}, {"WMA", "MAN"},
            {"XTA", "Lada"}, {"XTT", "UAZ"}, {"XTH", "GAZ"}, {"X7L", "Renault"}, {"XW8", "Volkswagen"},
            {"Z94", "Hyundai"}, {"Z8N", "Nissan"}, {"YV", "Volvo"}, {"YS3", "Saab"}, {"YK1", "Saab"},
            {"ZFA", "Fiat"}, {"ZFF", "Ferrari"}, {"ZAR", "Alfa Romeo"}, {"ZLA", "Lancia"},
            {"ZAM", "Maserati"}, {"ZHW", "Lamborghini"}, {"ZAC", "Jeep"}, {"ZCF", "Iveco"},
            // North America
            {"1FA", "Ford"}, {"1F", "Ford"}, {"2F", "Ford"}, {"3F", "Ford"}, {"1LN", "Lincoln"},
            {"5LM", "Lincoln"}, {"3LN", "Lincoln"}, {"1ME", "Mercury"}, {"1G4", "Buick"}, {"2G4", "Buick"},
            {"1G6", "Cadillac"}, {"1GY", "Cadillac"}, {"1G2", "Pontiac"}, {"2G2", "Pontiac"},
            {"1GM", "Pontiac"}, {"1G3", "Oldsmobile"}, {"1GT", "GMC"}, {"1GK", "GMC"}, {"1G8", "Saturn"},
            {"1G", "Chevrolet"}, {"2G", "Chevrolet"}, {"3G", "Chevrolet"}, {"1C6", "Ram"},
            {"3C6", "Ram"}, {"1B", "Dodge"}, {"2B", "Dodge"}, {"1D", "Dodge"}, {"2D", "Dodge"},
            {"1J", "Jeep"}, {"1P", "Plymouth"}, {"1C", "Chrysler"}, {"2C", "Chrysler"}, {"3C", "Chrysler"},
            {"2A", "Chrysler"}, {"19U", "Acura"}, {"5J8", "Acura"}, {"1H", "Honda"}, {"2H", "Honda"},
            {"3H", "Honda"}, {"5FN", "Honda"}, {"5J6", "Honda"}, {"19X", "Honda"}, {"1N", "Nissan"},
            {"3N", "Nissan"}, {"5N1", "Nissan"}, {"4T", "Toyota"}, {"5T", "Toyota"}, {"2T2", "Lexus"},
            {"2T", "Toyota"}, {"3TM", "Toyota"}, {"4S", "Subaru"}, {"4US", "BMW"}, {"5UX", "BMW"},
            {"4JG", "Mercedes-Benz"}, {"5YJ", "Tesla"}, {"7SA", "Tesla"}, {"5NP", "Hyundai"},
            {"5NM", "Hyundai"}, {"5XY", "Kia"}, {"5XX", "Kia"}, {"3KP", "Kia"}, {"3VW", "Volkswagen"},
            {"1V", "Volkswagen"}, {"1YV", "Mazda"}, {"3MZ", "Mazda"}, {"3MV", "Mazda"},
        };
        QHash<QString, QString> map;
        for (const auto &entry : kList)
            map.insert(QString::fromLatin1(entry[0]), QString::fromLatin1(entry[1]));
        return map;
    }();
    return kMakers;
}

// The second character's place in the order the country ranges use.
int order(QChar c)
{
    static const QString kOrder = QStringLiteral("ABCDEFGHIJKLMNOPQRSTUVWXYZ1234567890");
    return int(kOrder.indexOf(c));
}

struct Range {
    char first;
    char from;
    char to;
    const char *country;
};

const Range kCountries[] = {
    {'A', 'A', 'H', QT_TRANSLATE_NOOP("Vin", "South Africa")},
    {'J', 'A', '0', QT_TRANSLATE_NOOP("Vin", "Japan")},
    {'K', 'L', 'R', QT_TRANSLATE_NOOP("Vin", "South Korea")},
    {'L', 'A', '0', QT_TRANSLATE_NOOP("Vin", "China")},
    {'M', 'A', 'E', QT_TRANSLATE_NOOP("Vin", "India")},
    {'M', 'F', 'K', QT_TRANSLATE_NOOP("Vin", "Indonesia")},
    {'M', 'L', 'R', QT_TRANSLATE_NOOP("Vin", "Thailand")},
    {'N', 'A', 'E', QT_TRANSLATE_NOOP("Vin", "Iran")},
    {'N', 'L', 'R', QT_TRANSLATE_NOOP("Vin", "Turkey")},
    {'P', 'L', 'R', QT_TRANSLATE_NOOP("Vin", "Malaysia")},
    {'R', 'F', 'K', QT_TRANSLATE_NOOP("Vin", "Taiwan")},
    {'S', 'A', 'M', QT_TRANSLATE_NOOP("Vin", "United Kingdom")},
    {'S', 'N', 'T', QT_TRANSLATE_NOOP("Vin", "Germany")},
    {'S', 'U', 'Z', QT_TRANSLATE_NOOP("Vin", "Poland")},
    {'T', 'A', 'H', QT_TRANSLATE_NOOP("Vin", "Switzerland")},
    {'T', 'J', 'P', QT_TRANSLATE_NOOP("Vin", "Czech Republic")},
    {'T', 'R', 'V', QT_TRANSLATE_NOOP("Vin", "Hungary")},
    {'T', 'W', '1', QT_TRANSLATE_NOOP("Vin", "Portugal")},
    {'U', 'U', 'Z', QT_TRANSLATE_NOOP("Vin", "Romania")},
    {'U', '5', '7', QT_TRANSLATE_NOOP("Vin", "Slovakia")},
    {'V', 'A', 'E', QT_TRANSLATE_NOOP("Vin", "Austria")},
    {'V', 'F', 'R', QT_TRANSLATE_NOOP("Vin", "France")},
    {'V', 'S', 'W', QT_TRANSLATE_NOOP("Vin", "Spain")},
    {'W', 'A', '0', QT_TRANSLATE_NOOP("Vin", "Germany")},
    {'X', 'L', 'R', QT_TRANSLATE_NOOP("Vin", "Netherlands")},
    {'X', 'S', 'W', QT_TRANSLATE_NOOP("Vin", "Russia")},
    {'X', '3', '0', QT_TRANSLATE_NOOP("Vin", "Russia")},
    {'Y', 'A', 'E', QT_TRANSLATE_NOOP("Vin", "Belgium")},
    {'Y', 'F', 'K', QT_TRANSLATE_NOOP("Vin", "Finland")},
    {'Y', 'S', 'W', QT_TRANSLATE_NOOP("Vin", "Sweden")},
    {'Z', 'A', 'R', QT_TRANSLATE_NOOP("Vin", "Italy")},
    {'Z', '6', '0', QT_TRANSLATE_NOOP("Vin", "Russia")},
    {'1', 'A', '0', QT_TRANSLATE_NOOP("Vin", "United States")},
    {'4', 'A', '0', QT_TRANSLATE_NOOP("Vin", "United States")},
    {'5', 'A', '0', QT_TRANSLATE_NOOP("Vin", "United States")},
    {'2', 'A', '0', QT_TRANSLATE_NOOP("Vin", "Canada")},
    {'3', 'A', 'W', QT_TRANSLATE_NOOP("Vin", "Mexico")},
    {'6', 'A', '0', QT_TRANSLATE_NOOP("Vin", "Australia")},
    {'7', 'A', 'E', QT_TRANSLATE_NOOP("Vin", "New Zealand")},
    {'8', 'A', 'E', QT_TRANSLATE_NOOP("Vin", "Argentina")},
    {'9', 'A', 'E', QT_TRANSLATE_NOOP("Vin", "Brazil")},
};

} // namespace

bool isValid(const QString &vin)
{
    static const QRegularExpression kVin(QStringLiteral("^[A-HJ-NPR-Z0-9]{17}$"));
    return kVin.match(vin).hasMatch();
}

QString make(const QString &vin)
{
    if (!isValid(vin))
        return {};
    const QString three = makers().value(vin.left(3));
    return three.isEmpty() ? makers().value(vin.left(2)) : three;
}

QString country(const QString &vin)
{
    if (!isValid(vin))
        return {};
    const int second = order(vin.at(1));
    for (const Range &r : kCountries) {
        if (vin.at(0) == QLatin1Char(r.first) && second >= order(QLatin1Char(r.from))
            && second <= order(QLatin1Char(r.to)))
            return QCoreApplication::translate("Vin", r.country);
    }
    return {};
}

int year(const QString &vin, int currentYear)
{
    if (!isValid(vin))
        return 0;
    // 1980 to 2000 and 2010 to 2030 by letter, 2001 to 2009 and 2031 to
    // 2039 by digit; I, O, Q, U, Z and 0 are never years.
    static const QString kCodes = QStringLiteral("ABCDEFGHJKLMNPRSTVWXY123456789");
    const int index = int(kCodes.indexOf(vin.at(9)));
    if (index < 0)
        return 0;
    const int early = 1980 + index;
    const int late = early + 30;
    return late <= currentYear + 1 ? late : early;
}

} // namespace vin
