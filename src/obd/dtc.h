#pragma once

#include <QString>
#include <QStringList>

// Diagnostic trouble codes (SAE J2012) from modes 03, 07 and 0A.
namespace dtc {

// Two data bytes to a code: 01 33 -> "P0133".
QString fromBytes(quint8 a, quint8 b);

// The codes in an answer to `service` (0x03 stored, 0x07 pending,
// 0x0A permanent), without duplicates. Handles one or more ECUs, CAN
// answers (with a count byte, possibly multi-frame) and the older
// protocols (three codes per line, padded with zeros).
QStringList parse(const QStringList &lines, quint8 service);

// A code typed by hand ("p0420 ") in its usual form ("P0420"), or an
// empty string when it is not one.
QString normalize(const QString &text);

// Codes whose meaning SAE J2012 leaves to each maker: P1xxx, P30xx-P33xx,
// B1/B2, C1/C2 and U1/U2.
bool isMakerSpecific(const QString &code);

// A make as the code list names it ("Chevrolet" -> "CHEVY"), or empty.
QString makeKey(const QString &make);

// What a code means, from the dtc-database list (data/dtc_codes.tsv,
// MIT): the generic definition, or for a maker's range the definition of
// the car's make, or else of a make of the same group (Lexus -> Toyota).
struct Definition {
    QString text;           // empty when the list does not have it
    QString make;           // whose definition it is ("Toyota"), empty for generic
    bool makerSpecific = false;
};
Definition lookup(const QString &code, const QString &make = {});

// The definition's text, or the code's category when there is none.
QString describe(const QString &code, const QString &make = {});

} // namespace dtc
