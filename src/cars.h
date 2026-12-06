#pragma once

#include <QSettings>
#include <QString>
#include <QVariantList>

// Several cars on one phone: the settings that belong to a car (its service
// reminders and odometer, fuel figures and drives, battery tests, make and
// model, custom sensors, best 0–100 time) stay at their usual keys for the
// car in use, and every other car's are kept under cars/<id>/, the id being
// its VIN. Connecting to another car swaps them. Pure apart from the
// QSettings it is given, so the tests drive it directly.
namespace cars {

// The car whose settings are at the usual keys (setting `cars/current`).
QString current(const QSettings &settings);

// Whether `key` is one of a car's own settings.
bool isPerCar(const QString &key);

// Moves the per-car settings at the usual keys under cars/<from>/ and
// those kept for `to` (none for a car not seen before) back to the usual
// keys; `to` becomes the current car.
void swap(QSettings &settings, const QString &from, const QString &to);

// The cars known: [{id, make, model, year, current}], the current one first.
QVariantList list(const QSettings &settings);

// Forgets a car that is not the current one, with everything kept for it.
void forget(QSettings &settings, const QString &id);

} // namespace cars
