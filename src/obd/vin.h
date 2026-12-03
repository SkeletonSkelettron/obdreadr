#pragma once

#include <QString>

// What a vehicle identification number tells without a database: the maker
// (its first two or three characters, the WMI), the country it was built in
// and the model year.
namespace vin {

// 17 digits and letters other than I, O and Q.
bool isValid(const QString &vin);

// The make ("Toyota", "Mercedes-Benz"), or empty when the WMI is not known.
QString make(const QString &vin);

// The country the car was built in (translated), or empty.
QString country(const QString &vin);

// The model year from the 10th character: of the two years each character
// stands for (T is 1996 or 2026), the later one not after currentYear + 1;
// 0 when the character is no year. Only North American VINs must carry the
// year there; most others do.
int year(const QString &vin, int currentYear);

} // namespace vin
