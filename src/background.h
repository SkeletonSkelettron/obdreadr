#pragma once

#include <QString>

#include <functional>

// Keeps the app running while the phone's screen is off or another app is
// open: on Android, a foreground service with an ongoing notification and a
// partial wake lock (android/src/.../ObdService.java). Elsewhere it does nothing.
namespace background {

bool supported();

// Starts the service, or updates its notification if it runs already;
// with `location` it may also use the location (the GPS) in the background,
// when the app has the location permission.
void start(const QString &title, const QString &text, bool location = false);
void update(const QString &title, const QString &text);
void stop();

// The notification's Disconnect button: its label, and what it does (run
// on Qt's thread). Out of the car the connection otherwise goes on, or
// keeps reconnecting, until the app is opened.
void setDisconnectLabel(const QString &label);
void onDisconnectRequested(std::function<void()> handler);

// A notification that sounds and shows over other apps, for alerts while
// driving (its own high-importance channel).
void alert(const QString &title, const QString &text);

// The screen's brightness for this app's window, 0..1; -1 for the user's.
void setBrightness(double level);

// The car's Bluetooth device whose connection posts "Car connected – tap to
// start reading" (an address; empty for none), and the paired devices to
// pick it from, as [{name, address}].
void setReminderDevice(const QString &address);
QString pairedDevicesJson();

// Android's share sheet with a text (subject for e-mail apps).
void shareText(const QString &subject, const QString &text);

// Whether the phone's location (the Location switch in its quick settings)
// is on; true where that cannot be told.
bool locationEnabled();

// Keeps the phone's screen from turning off (the activity window's
// FLAG_KEEP_SCREEN_ON) while `on`.
void keepScreenOn(bool on);

// Android's battery optimization may still stop an app in the background on
// some phones; this asks the user to exempt it.
bool batteryRestricted();
void requestUnrestricted();

} // namespace background
