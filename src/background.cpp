#include "background.h"

#ifdef Q_OS_ANDROID

#include <QCoreApplication>
#include <QJniEnvironment>
#include <QJniObject>
#include <QtCore/qcoreapplication_platform.h>

namespace background {

namespace {

constexpr char kClass[] = "io/github/skeletonskelettron/obdreadr/ObdBackground";

QJniObject context()
{
    return QNativeInterface::QAndroidApplication::context();
}

void notify(const char *method, const QString &title, const QString &text)
{
    const QJniObject ctx = context();
    if (!ctx.isValid())
        return;
    const QJniObject jTitle = QJniObject::fromString(title);
    const QJniObject jText = QJniObject::fromString(text);
    QJniObject::callStaticMethod<void>(kClass, method,
                                       "(Landroid/content/Context;Ljava/lang/String;Ljava/lang/String;)V",
                                       ctx.object(), jTitle.object<jstring>(), jText.object<jstring>());
}

std::function<void()> &disconnectHandler()
{
    static std::function<void()> handler;
    return handler;
}

// ObdBackground.disconnectRequested(), called on Android's main thread.
void JNICALL disconnectRequested(JNIEnv *, jclass)
{
    if (!QCoreApplication::instance())
        return; // quitting
    QMetaObject::invokeMethod(QCoreApplication::instance(), [] {
        if (disconnectHandler())
            disconnectHandler()();
    }, Qt::QueuedConnection);
}

} // namespace

bool supported()
{
    return true;
}

void setDisconnectLabel(const QString &label)
{
    const QJniObject jLabel = QJniObject::fromString(label);
    QJniObject::callStaticMethod<void>(kClass, "setDisconnectLabel", "(Ljava/lang/String;)V",
                                       jLabel.object<jstring>());
}

void onDisconnectRequested(std::function<void()> handler)
{
    disconnectHandler() = std::move(handler);
    static bool registered = false;
    if (registered)
        return;
    const JNINativeMethod methods[] = {
        {"disconnectRequested", "()V", reinterpret_cast<void *>(disconnectRequested)}};
    QJniEnvironment env;
    registered = env.registerNativeMethods(kClass, methods, 1);
}

void start(const QString &title, const QString &text, bool location)
{
    const QJniObject ctx = context();
    if (!ctx.isValid())
        return;
    const QJniObject jTitle = QJniObject::fromString(title);
    const QJniObject jText = QJniObject::fromString(text);
    QJniObject::callStaticMethod<void>(kClass, "start",
                                       "(Landroid/content/Context;Ljava/lang/String;Ljava/lang/String;Z)V",
                                       ctx.object(), jTitle.object<jstring>(), jText.object<jstring>(),
                                       jboolean(location));
}

void update(const QString &title, const QString &text)
{
    notify("update", title, text);
}

void stop()
{
    const QJniObject ctx = context();
    if (ctx.isValid())
        QJniObject::callStaticMethod<void>(kClass, "stop", "(Landroid/content/Context;)V", ctx.object());
}

void alert(const QString &title, const QString &text)
{
    notify("alert", title, text);
}

void shareText(const QString &subject, const QString &text)
{
    notify("shareText", subject, text);
}

void setReminderDevice(const QString &address)
{
    const QJniObject ctx = context();
    if (!ctx.isValid())
        return;
    const QJniObject jAddress = QJniObject::fromString(address);
    QJniObject::callStaticMethod<void>(kClass, "setReminderDevice", "(Landroid/content/Context;Ljava/lang/String;)V",
                                       ctx.object(), jAddress.object<jstring>());
}

QString pairedDevicesJson()
{
    const QJniObject ctx = context();
    if (!ctx.isValid())
        return QStringLiteral("[]");
    return QJniObject::callStaticObjectMethod(kClass, "bondedDevices", "(Landroid/content/Context;)Ljava/lang/String;",
                                              ctx.object())
        .toString();
}

void setBrightness(double level)
{
    const QJniObject ctx = context();
    if (ctx.isValid())
        QJniObject::callStaticMethod<void>(kClass, "setBrightness", "(Landroid/content/Context;F)V", ctx.object(),
                                           jfloat(level));
}

void keepScreenOn(bool on)
{
    const QJniObject ctx = context();
    if (ctx.isValid())
        QJniObject::callStaticMethod<void>(kClass, "keepScreenOn", "(Landroid/content/Context;Z)V", ctx.object(),
                                           jboolean(on));
}

bool locationEnabled()
{
    const QJniObject ctx = context();
    return !ctx.isValid()
           || QJniObject::callStaticMethod<jboolean>(kClass, "locationEnabled", "(Landroid/content/Context;)Z",
                                                     ctx.object());
}

bool batteryRestricted()
{
    const QJniObject ctx = context();
    return ctx.isValid()
           && QJniObject::callStaticMethod<jboolean>(kClass, "batteryRestricted", "(Landroid/content/Context;)Z",
                                                     ctx.object());
}

void requestUnrestricted()
{
    const QJniObject ctx = context();
    if (ctx.isValid())
        QJniObject::callStaticMethod<void>(kClass, "requestUnrestricted", "(Landroid/content/Context;)V", ctx.object());
}

} // namespace background

#else

namespace background {

bool supported() { return false; }
void start(const QString &, const QString &, bool) {}
void update(const QString &, const QString &) {}
void stop() {}
void setDisconnectLabel(const QString &) {}
void onDisconnectRequested(std::function<void()>) {}
void alert(const QString &, const QString &) {}
void shareText(const QString &, const QString &) {}
void setReminderDevice(const QString &) {}
QString pairedDevicesJson() { return QStringLiteral("[]"); }
void setBrightness(double) {}
void keepScreenOn(bool) {}
bool locationEnabled() { return true; }
bool batteryRestricted() { return false; }
void requestUnrestricted() {}

} // namespace background

#endif
