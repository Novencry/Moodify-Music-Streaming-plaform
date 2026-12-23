#include "Theme.h"

#include "Track.h"

#include <QGuiApplication>
#include <QHash>
#include <QPainter>
#include <QStringList>
#include <QSvgRenderer>

namespace Theme {
namespace {
const QHash<QString, QString> &svgIcons()
{
    static const QHash<QString, QString> icons = [] {
        QHash<QString, QString> map;
        const QString open = QStringLiteral("<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 24 24'>");
        const QString close = QStringLiteral("</svg>");
        auto add = [&](const QString &name, const QString &body) {
            map.insert(name, open + body + close);
        };

        add(QStringLiteral("home"),
            QStringLiteral("<path fill='%1' d='M12 3 2.5 11h2.8v9h5.1v-6h3.2v6h5.1v-9h2.8z'/>"));
        add(QStringLiteral("search"),
            QStringLiteral("<circle cx='10.5' cy='10.5' r='6.3' fill='none' stroke='%1' stroke-width='1.9'/>"
                           "<path d='M15.4 15.4 21 21' stroke='%1' stroke-width='1.9' stroke-linecap='round'/>"));
        add(QStringLiteral("library"),
            QStringLiteral("<path fill='%1' d='M3 4h3v16H3zM8.5 4h3v16h-3zM14 5.2l3-.8 4 15.1-3 .8z'/>"));
        add(QStringLiteral("plus"),
            QStringLiteral("<path fill='%1' d='M11 4h2v7h7v2h-7v7h-2v-7H4v-2h7z'/>"));
        add(QStringLiteral("minus"),
            QStringLiteral("<path fill='%1' d='M4 11h16v2H4z'/>"));
        add(QStringLiteral("check"),
            QStringLiteral("<path d='M4.5 12.5 9.5 17.5 19.5 6.5' fill='none' stroke='%1' stroke-width='2.2' "
                           "stroke-linecap='round' stroke-linejoin='round'/>"));
        add(QStringLiteral("chevron-left"),
            QStringLiteral("<path d='M15 4 7 12l8 8' fill='none' stroke='%1' stroke-width='2.2' "
                           "stroke-linecap='round' stroke-linejoin='round'/>"));
        add(QStringLiteral("chevron-right"),
            QStringLiteral("<path d='M9 4l8 8-8 8' fill='none' stroke='%1' stroke-width='2.2' "
                           "stroke-linecap='round' stroke-linejoin='round'/>"));
        add(QStringLiteral("chevron-down"),
            QStringLiteral("<path d='M5 9l7 7 7-7' fill='none' stroke='%1' stroke-width='2.1' "
                           "stroke-linecap='round' stroke-linejoin='round'/>"));
        add(QStringLiteral("bell"),
            QStringLiteral("<path d='M12 3a6 6 0 0 0-6 6v4l-2 4h16l-2-4V9a6 6 0 0 0-6-6z' fill='none' "
                           "stroke='%1' stroke-width='1.7' stroke-linejoin='round'/>"
                           "<path d='M9.6 19a2.4 2.4 0 0 0 4.8 0' fill='none' stroke='%1' stroke-width='1.7'/>"));
        add(QStringLiteral("friends"),
            QStringLiteral("<circle cx='9' cy='8' r='3' fill='none' stroke='%1' stroke-width='1.7'/>"
                           "<path d='M3.5 19.5c0-3 2.5-5 5.5-5s5.5 2 5.5 5' fill='none' stroke='%1' stroke-width='1.7'/>"
                           "<circle cx='17' cy='9' r='2.2' fill='none' stroke='%1' stroke-width='1.6'/>"
                           "<path d='M15.5 14.2c2.7.2 4.5 2 4.5 4.8' fill='none' stroke='%1' stroke-width='1.6'/>"));
        add(QStringLiteral("user"),
            QStringLiteral("<circle cx='12' cy='8' r='4' fill='none' stroke='%1' stroke-width='1.8'/>"
                           "<path d='M4 21c0-4 3.6-6.5 8-6.5S20 17 20 21' fill='none' stroke='%1' stroke-width='1.8'/>"));
        add(QStringLiteral("shuffle"),
            QStringLiteral("<path d='M3 7h3.4c4.2 0 6.2 10 10.2 10H20M3 17h3.4c1.8 0 3.2-1.9 4.6-4M20 7h-3.4c-1.8 0-3.2 1.9-4.6 4' "
                           "fill='none' stroke='%1' stroke-width='1.8' stroke-linecap='round'/>"
                           "<path d='M17 4l3 3-3 3M17 14l3 3-3 3' fill='none' stroke='%1' stroke-width='1.8' "
                           "stroke-linecap='round' stroke-linejoin='round'/>"));
        add(QStringLiteral("prev"),
            QStringLiteral("<path fill='%1' d='M6 5h2v14H6zM19 5v14L9 12z'/>"));
        add(QStringLiteral("next"),
            QStringLiteral("<path fill='%1' d='M16 5h2v14h-2zM5 5v14l10-7z'/>"));
        add(QStringLiteral("play"),
            QStringLiteral("<path fill='%1' d='M8 5v14l11-7z'/>"));
        add(QStringLiteral("pause"),
            QStringLiteral("<path fill='%1' d='M6 5h4v14H6zM14 5h4v14h-4z'/>"));
        add(QStringLiteral("radio"),
            QStringLiteral("<circle cx='12' cy='12' r='2' fill='%1'/>"
                           "<path d='M8.5 8.5a5 5 0 0 0 0 7M15.5 8.5a5 5 0 0 1 0 7M5.6 5.6a9 9 0 0 0 0 12.8M18.4 5.6a9 9 0 0 1 0 12.8' "
                           "fill='none' stroke='%1' stroke-width='1.8' stroke-linecap='round'/>"));
        add(QStringLiteral("video"),
            QStringLiteral("<path fill='%1' d='M4 5.5h10a1 1 0 0 1 1 1v11a1 1 0 0 1-1 1H4z'/>"
                           "<path fill='%1' d='M15 10.2 20.5 6.8v10.4L15 13.8z'/>"));
        add(QStringLiteral("podcast"),
            QStringLiteral("<circle cx='12' cy='11' r='2.2' fill='%1'/>"
                           "<path d='M8.2 14.6a5.2 5.2 0 0 0 7.6 0M5.4 11.4a9 9 0 0 1 13.2 0M12 16.5v3' "
                           "fill='none' stroke='%1' stroke-width='1.8' stroke-linecap='round'/>"));
        add(QStringLiteral("share"),
            QStringLiteral("<path d='M12 3v10M8.5 6.2 12 2.8l3.5 3.4' fill='none' stroke='%1' "
                           "stroke-width='1.9' stroke-linecap='round' stroke-linejoin='round'/>"
                           "<path d='M5 11v8a2 2 0 0 0 2 2h10a2 2 0 0 0 2-2v-8' fill='none' stroke='%1' "
                           "stroke-width='1.9' stroke-linecap='round'/>"));
        add(QStringLiteral("ban"),
            QStringLiteral("<circle cx='12' cy='12' r='8.5' fill='none' stroke='%1' stroke-width='1.9'/>"
                           "<path d='M6 6l12 12' stroke='%1' stroke-width='1.9' stroke-linecap='round'/>"));
        add(QStringLiteral("radar"),
            QStringLiteral("<g transform='translate(4 4) scale(1.5)'><path fill='%1' d='M6.634 1.135A7 7 0 0 1 15 8a.5.5 0 0 1-1 0 6 6 0 1 0-6.5 5.98v-1.005A5 5 0 1 1 13 8a.5.5 0 0 1-1 0 4 4 0 1 0-4.5 3.969v-1.011A2.999 2.999 0 1 1 11 8a.5.5 0 0 1-1 0 2 2 0 1 0-2.5 1.936v-1.07a1 1 0 1 1 1 0V15.5a.5.5 0 0 1-1 0v-.518a7 7 0 0 1-.866-13.847'/></g>"));
        add(QStringLiteral("repeat"),
            QStringLiteral("<path d='M17 4l3 3-3 3M20 7H8a4 4 0 0 0-4 4M7 20l-3-3 3-3M4 17h12a4 4 0 0 0 4-4' "
                           "fill='none' stroke='%1' stroke-width='1.8' stroke-linecap='round' stroke-linejoin='round'/>"));
        add(QStringLiteral("repeat-one"),
            QStringLiteral("<path d='M17 4l3 3-3 3M20 7H8a4 4 0 0 0-4 4M7 20l-3-3 3-3M4 17h12a4 4 0 0 0 4-4' "
                           "fill='none' stroke='%1' stroke-width='1.8' stroke-linecap='round' stroke-linejoin='round'/>"
                           "<path fill='%1' d='M11 10h1.5v5H11zm.75-1.6a1 1 0 1 1 0 2 1 1 0 0 1 0-2z'/>"));
        add(QStringLiteral("heart"),
            QStringLiteral("<path d='M12 20s-7.5-4.6-7.5-10A4.2 4.2 0 0 1 12 7a4.2 4.2 0 0 1 7.5 3c0 5.4-7.5 10-7.5 10z' "
                           "fill='none' stroke='%1' stroke-width='1.8' stroke-linejoin='round'/>"));
        add(QStringLiteral("heart-filled"),
            QStringLiteral("<path d='M12 20s-7.5-4.6-7.5-10A4.2 4.2 0 0 1 12 7a4.2 4.2 0 0 1 7.5 3c0 5.4-7.5 10-7.5 10z' fill='%1'/>"));
        add(QStringLiteral("more"),
            QStringLiteral("<circle cx='5' cy='12' r='1.8' fill='%1'/><circle cx='12' cy='12' r='1.8' fill='%1'/>"
                           "<circle cx='19' cy='12' r='1.8' fill='%1'/>"));
        add(QStringLiteral("queue"),
            QStringLiteral("<path stroke='%1' stroke-width='1.8' stroke-linecap='round' d='M4 6h10M4 12h10M4 18h7'/>"
                           "<path fill='%1' d='M17 10v8.2a2.3 2.3 0 1 1-1.6-2.2V8l5-1v7.2a2.3 2.3 0 1 1-1.6-2.2V7.4z'/>"));
        add(QStringLiteral("mic"),
            QStringLiteral("<rect x='9' y='3' width='6' height='11' rx='3' fill='none' stroke='%1' stroke-width='1.8'/>"
                           "<path d='M5.5 11a6.5 6.5 0 0 0 13 0M12 17.5V21M8.5 21h7' fill='none' stroke='%1' stroke-width='1.8' "
                           "stroke-linecap='round'/>"));
        add(QStringLiteral("volume"),
            QStringLiteral("<path fill='%1' d='M4 9h3l4-3.5v13L7 15H4z'/>"
                           "<path d='M14.5 8.5a5 5 0 0 1 0 7M17.2 6a8.5 8.5 0 0 1 0 12' fill='none' stroke='%1' "
                           "stroke-width='1.7' stroke-linecap='round'/>"));
        add(QStringLiteral("mute"),
            QStringLiteral("<path fill='%1' d='M4 9h3l4-3.5v13L7 15H4z'/>"
                           "<path d='M14.5 9.5l5 5M19.5 9.5l-5 5' stroke='%1' stroke-width='1.8' stroke-linecap='round'/>"));
        add(QStringLiteral("fullscreen"),
            QStringLiteral("<path d='M4 9V4h5M20 9V4h-5M4 15v5h5M20 15v5h-5' fill='none' stroke='%1' "
                           "stroke-width='1.9' stroke-linecap='round' stroke-linejoin='round'/>"));
        add(QStringLiteral("minimize"),
            QStringLiteral("<path d='M5 12h14' stroke='%1' stroke-width='1.6'/>"));
        add(QStringLiteral("maximize"),
            QStringLiteral("<rect x='5' y='5' width='14' height='14' fill='none' stroke='%1' stroke-width='1.6'/>"));
        add(QStringLiteral("pip"),
            QStringLiteral("<rect x='3' y='5' width='18' height='14' rx='2.5' fill='none' stroke='%1' stroke-width='1.7'/>"
                           "<path fill='%1' d='M14 12.5h5v5h-5z'/>"));
        add(QStringLiteral("globe"),
            QStringLiteral("<circle cx='12' cy='12' r='8.5' fill='none' stroke='%1' stroke-width='1.7'/>"
                           "<path d='M3.6 12h16.8M12 3.5c2.4 2.3 3.6 5.2 3.6 8.5s-1.2 6.2-3.6 8.5c-2.4-2.3-3.6-5.2-3.6-8.5s1.2-6.2 3.6-8.5z' "
                           "fill='none' stroke='%1' stroke-width='1.6'/>"));
        add(QStringLiteral("restore"),
            QStringLiteral("<rect x='5' y='8' width='11' height='11' fill='none' stroke='%1' stroke-width='1.6'/>"
                           "<path d='M8 8V5h11v11h-3' fill='none' stroke='%1' stroke-width='1.6'/>"));
        add(QStringLiteral("close"),
            QStringLiteral("<path d='M6 6l12 12M18 6 6 18' stroke='%1' stroke-width='1.7' stroke-linecap='round'/>"));
        add(QStringLiteral("pin"),
            QStringLiteral("<path d='M9 3h6l-1 6 4 4v2h-5v6h-2v-6H6v-2l4-4z' fill='%1'/>"));
        add(QStringLiteral("edit"),
            QStringLiteral("<path d='M12 20h9' fill='none' stroke='%1' stroke-width='1.8' "
                           "stroke-linecap='round'/>"
                           "<path d='M16.5 3.5a2.12 2.12 0 0 1 3 3L7 19l-4 1 1-4z' fill='none' "
                           "stroke='%1' stroke-width='1.8' stroke-linecap='round' stroke-linejoin='round'/>"));
        add(QStringLiteral("clock"),
            QStringLiteral("<circle cx='12' cy='12' r='8.5' fill='none' stroke='%1' stroke-width='1.7'/>"
                           "<path d='M12 7v5.5l3.5 2' fill='none' stroke='%1' stroke-width='1.7' stroke-linecap='round'/>"));
        add(QStringLiteral("music"),
            QStringLiteral("<path fill='%1' d='M9 18.5a2.8 2.8 0 1 1-1.6-2.5V5.5L20 3v13.2a2.8 2.8 0 1 1-1.6-2.5V6.4L9 8.2z'/>"));
        add(QStringLiteral("moon"),
            QStringLiteral("<path fill='%1' d='M20.4 13.6A8.1 8.1 0 1 1 10.4 3.6a6.6 6.6 0 0 0 10 10z'/>"));
        add(QStringLiteral("sun"),
            QStringLiteral("<circle cx='12' cy='12' r='4' fill='none' stroke='%1' stroke-width='1.8'/>"
                           "<path d='M12 2.5v2.2M12 19.3v2.2M2.5 12h2.2M19.3 12h2.2M5 5l1.6 1.6M17.4 17.4 19 19M19 5l-1.6 1.6M6.6 17.4 5 19' "
                           "stroke='%1' stroke-width='1.8' stroke-linecap='round'/>"));
        add(QStringLiteral("contrast"),
            QStringLiteral("<circle cx='12' cy='12' r='8.5' fill='none' stroke='%1' stroke-width='1.8'/>"
                           "<path fill='%1' d='M12 3.5a8.5 8.5 0 0 1 0 17z'/>"));
        add(QStringLiteral("sliders"),
            QStringLiteral("<path d='M4 21v-7M4 10V3M12 21v-9M12 8V3M20 21v-5M20 12V3M1 14h6M9 8h6M17 16h6' "
                           "fill='none' stroke='%1' stroke-width='2' stroke-linecap='round'/>"));
        add(QStringLiteral("power"),
            QStringLiteral("<path d='M12 3v8' fill='none' stroke='%1' stroke-width='2' "
                           "stroke-linecap='round'/>"
                           "<path d='M6.2 6.6a8 8 0 1 0 11.6 0' fill='none' stroke='%1' "
                           "stroke-width='2' stroke-linecap='round'/>"));
        add(QStringLiteral("external"),
            QStringLiteral("<path d='M14 4h6v6M20 4l-9 9' fill='none' stroke='%1' stroke-width='1.7' "
                           "stroke-linecap='round' stroke-linejoin='round'/>"
                           "<path d='M18 14v5a1 1 0 0 1-1 1H5a1 1 0 0 1-1-1V7a1 1 0 0 1 1-1h5' fill='none' "
                           "stroke='%1' stroke-width='1.7' stroke-linecap='round'/>"));
        add(QStringLiteral("folder"),
            QStringLiteral("<path d='M3 5a2 2 0 0 1 2-2h4l2 2h8a2 2 0 0 1 2 2v11a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2z' fill='%1'/>"));
        add(QStringLiteral("sparkles"),
            QStringLiteral("<path d='M11 3l1.7 5L18 9.7l-5.3 1.7L11 16.5l-1.7-5.1L4 9.7l5.3-1.7z' fill='%1'/>"
                           "<path d='M18.5 14.5l.8 2.2 2.2.8-2.2.8-.8 2.2-.8-2.2-2.2-.8 2.2-.8z' fill='%1'/>"));
        add(QStringLiteral("trash"),
            QStringLiteral("<path d='M4 7h16M9 7V4h6v3M6.5 7l1 13h9l1-13M10 11v5M14 11v5' fill='none' stroke='%1' "
                           "stroke-width='1.7' stroke-linecap='round' stroke-linejoin='round'/>"));
        add(QStringLiteral("download"),
            QStringLiteral("<path d='M12 3v11M7.5 10.5 12 15l4.5-4.5M4 18v2h16v-2' fill='none' stroke='%1' "
                           "stroke-width='1.8' stroke-linecap='round' stroke-linejoin='round'/>"));
        add(QStringLiteral("spotify"),
            QStringLiteral("<circle cx='12' cy='12' r='10' fill='%1'/>"
                           "<path d='M7 9.2c3.8-1.1 7.4-.7 10 1M7.6 12.4c3-.8 5.8-.5 7.9.9M8.2 15.4c2.3-.6 4.4-.3 6 .8' "
                           "fill='none' stroke='#000000' stroke-width='1.6' stroke-linecap='round'/>"));
        add(QStringLiteral("settings"),
            QStringLiteral("<circle cx='12' cy='12' r='3' fill='none' stroke='%1' stroke-width='1.7'/>"
                           "<path d='M19.4 15a1.65 1.65 0 0 0 .33 1.82l.06.06a2 2 0 0 1 0 2.83 2 2 0 0 1-2.83 0l-.06-.06a1.65 1.65 0 0 0-1.82-.33 1.65 1.65 0 0 0-1 1.51V21a2 2 0 0 1-4 0v-.09A1.65 1.65 0 0 0 9 19.4a1.65 1.65 0 0 0-1.82.33l-.06.06a2 2 0 0 1-2.83 0 2 2 0 0 1 0-2.83l.06-.06a1.65 1.65 0 0 0 .33-1.82 1.65 1.65 0 0 0-1.51-1H3a2 2 0 0 1-2-2 2 2 0 0 1 2-2h.09A1.65 1.65 0 0 0 4.6 9a1.65 1.65 0 0 0-.33-1.82l-.06-.06a2 2 0 0 1 0-2.83 2 2 0 0 1 2.83 0l.06.06a1.65 1.65 0 0 0 1.82.33H9a1.65 1.65 0 0 0 1-1.51V3a2 2 0 0 1 4 0v.09a1.65 1.65 0 0 0 1 1.51 1.65 1.65 0 0 0 1.82-.33l.06-.06a2 2 0 0 1 2.83 0 2 2 0 0 1 0 2.83l-.06.06a1.65 1.65 0 0 0-.33 1.82V9a1.65 1.65 0 0 0 1.51 1H21a2 2 0 0 1 2 2 2 2 0 0 1-2 2h-.09a1.65 1.65 0 0 0-1.51 1z' fill='none' stroke='%1' stroke-width='1.7' stroke-linejoin='round'/>"));
        add(QStringLiteral("trending"),
            QStringLiteral("<path d='M23 6l-9.5 9.5-5-5L1 18' fill='none' stroke='%1' stroke-width='1.8' "
                           "stroke-linecap='round' stroke-linejoin='round'/>"
                           "<path d='M17 6h6v6' fill='none' stroke='%1' stroke-width='1.8' "
                           "stroke-linecap='round' stroke-linejoin='round'/>"));
        add(QStringLiteral("contact"),
            QStringLiteral("<rect x='2.5' y='5' width='19' height='14' rx='2.5' fill='none' stroke='%1' stroke-width='1.7'/>"
                           "<circle cx='8.3' cy='10.8' r='2' fill='none' stroke='%1' stroke-width='1.6'/>"
                           "<path d='M5.4 16.2c.9-1.7 4.9-1.7 5.8 0M14.3 9.6h4.9M14.3 13h4.9' fill='none' "
                           "stroke='%1' stroke-width='1.6' stroke-linecap='round'/>"));
        return map;
    }();
    return icons;
}

// The player bar's icons again, drawn for 20 px: straight lines are two
// pixels wide and sit on whole pixels, where the 24-unit art blurs.
constexpr int kFittedSize = 20;

const QHash<QString, QString> &fittedIcons()
{
    const auto stroke = [](const char *d) {
        return QStringLiteral("<path d='%2' fill='none' stroke='%1' stroke-width='2' "
                              "stroke-linecap='round' stroke-linejoin='round'/>")
            .replace(QStringLiteral("%2"), QLatin1String(d));
    };
    const auto fill = [](const char *d) {
        return QStringLiteral("<path d='%2' fill='%1'/>").replace(QStringLiteral("%2"), QLatin1String(d));
    };
    static const QHash<QString, QString> icons{
        {QStringLiteral("music"), fill("M6 3h12v10a3 3 0 1 1-2-2.83V6H8v9a3 3 0 1 1-2-2.83z")},
        {QStringLiteral("mic"), stroke("M10 3a3 3 0 0 1 3 3v3a3 3 0 0 1-6 0V6a3 3 0 0 1 3-3zM4 9a6 6 0 0 0 12 0M10 15v3M7 18h6")},
        {QStringLiteral("queue"), stroke("M3 4h8M3 9h8M3 14h4M15 14V4h3")
             + fill("M13.5 12a2.5 2.5 0 1 1 0 5 2.5 2.5 0 0 1 0-5z")},
        {QStringLiteral("friends"), stroke("M7 3a3 3 0 1 1 0 6 3 3 0 0 1 0-6zM2 17v-1a4 4 0 0 1 4-4h2a4 4 0 0 1 4 4v1M13 3.2a3 3 0 0 1 0 5.6M15 12.3a4 4 0 0 1 3 3.7v1")},
        {QStringLiteral("volume"), fill("M2 7h3l5-4v14l-5-4H2z")
             + stroke("M13 7.5a4 4 0 0 1 0 5M15.5 4.5a8 8 0 0 1 0 11")},
        {QStringLiteral("mute"), fill("M2 7h3l5-4v14l-5-4H2z")
             + stroke("M13 8l4 4M17 8l-4 4")},
        {QStringLiteral("sliders"), stroke("M4 17v-4M4 9V3M10 17v-6M10 7V3M16 17v-3M16 10V3M2 13h4M8 7h4M14 14h4")},
        {QStringLiteral("fullscreen"), stroke("M3 7V3h4M13 3h4v4M17 13v4h-4M7 17H3v-4")},
        {QStringLiteral("pip"), stroke("M4 4h12a2 2 0 0 1 2 2v8a2 2 0 0 1-2 2H4a2 2 0 0 1-2-2V6a2 2 0 0 1 2-2z")
             + fill("M10 10h6v4h-6z")},
        {QStringLiteral("share"), stroke("M10 12V3M6 7l4-4 4 4M4 11v6h12v-6")},
        {QStringLiteral("shuffle"), stroke("M2 5h2c4.5 0 6.5 10 12 10h1M2 15h2c1.6 0 2.9-1.2 4-3M17 5h-1c-1.8 0-3.1 1.2-4.2 3M15 2l3 3-3 3M15 12l3 3-3 3")},
        {QStringLiteral("prev"), fill("M4 4h2v12H4zM16 4v12l-9-6z")},
        {QStringLiteral("next"), fill("M14 4h2v12h-2zM4 4v12l9-6z")},
        {QStringLiteral("repeat"), stroke("M3 9V8a3 3 0 0 1 3-3h11M14 2l3 3-3 3M17 11v1a3 3 0 0 1-3 3H3M6 12l-3 3 3 3")},
        {QStringLiteral("repeat-one"), stroke("M3 9V8a3 3 0 0 1 3-3h11M14 2l3 3-3 3M17 11v1a3 3 0 0 1-3 3H3M6 12l-3 3 3 3")
             + fill("M9 7h2v6H9zM8 8h1v2H8z")},
        {QStringLiteral("heart"), stroke("M10 17S3 12.5 3 7.5A3.5 3.5 0 0 1 10 6a3.5 3.5 0 0 1 7 1.5C17 12.5 10 17 10 17z")},
        {QStringLiteral("heart-filled"), fill("M10 17S3 12.5 3 7.5A3.5 3.5 0 0 1 10 6a3.5 3.5 0 0 1 7 1.5C17 12.5 10 17 10 17z")},
    };
    return icons;
}

} // namespace
QPixmap iconPixmap(const QString &name, const QColor &color, int size)
{
    static QHash<QString, QPixmap> cache;
    const QString cacheKey = name + QLatin1Char('|') + color.name(QColor::HexArgb)
        + QLatin1Char('|') + QString::number(size);
    const auto cached = cache.constFind(cacheKey);
    if (cached != cache.constEnd())
        return cached.value();

    const auto &icons = svgIcons();
    const auto it = icons.constFind(name);
    QPixmap pixmap(size, size);
    pixmap.fill(Qt::transparent);
    if (it != icons.constEnd()) {
        const bool fitted = size % kFittedSize == 0 && fittedIcons().contains(name);
        // Cache the parsed renderer per (icon, ink): a pixmap-cache
        // miss used to re-parse the SVG document every time, and a
        // theme toggle re-renders every icon with the other ink in
        // the middle of one repaint pass.
        static QHash<QString, QSvgRenderer *> renderers;
        const QString rendererKey =
            name + QLatin1Char('|') + color.name(QColor::HexRgb)
            + (fitted ? QStringLiteral("|fitted") : QString());
        auto rit = renderers.constFind(rendererKey);
        if (rit == renderers.constEnd()) {
            while (renderers.size() > 1024) {
                auto oldest = renderers.begin();
                delete oldest.value();
                renderers.remove(oldest.key());
            }
            QString svg = fitted ? QStringLiteral("<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 20 20'>")
                                       + fittedIcons().value(name) + QStringLiteral("</svg>")
                                 : it.value();
            svg.replace(QStringLiteral("%1"), color.name(QColor::HexRgb));
            rit = renderers.insert(rendererKey, new QSvgRenderer(svg.toUtf8()));
        }
        QPainter painter(&pixmap);
        painter.setRenderHint(QPainter::Antialiasing);
        rit.value()->render(&painter, QRectF(0, 0, size, size));
    }
    // Gradual trim, not clear-all: crossing 512 during a paint pass
    // (a theme toggle repaints everything at once) used to drop
    // every cached icon and re-render them all in that same frame.
    while (cache.size() > 512)
        cache.remove(cache.begin().key());
    cache.insert(cacheKey, pixmap);
    return pixmap;
}

QIcon icon(const QString &name, const QColor &color, int size)
{
    QIcon icon(iconPixmap(name, color, size));
    // A scaled display would otherwise stretch the small pixmap.
    if (qApp->devicePixelRatio() > 1.0) {
        QPixmap large = iconPixmap(name, color, size * 2);
        large.setDevicePixelRatio(2.0);
        icon.addPixmap(large);
    }
    return icon;
}

QString initials(const QString &key)
{
    const QString text = key.section(kCoverKeyArtistSeparator, 0, 0);
    const QStringList words = text.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    QString result;
    for (const QString &word : words) {
        if (word.isEmpty())
            continue;
        const QChar c = word.at(0);
        if (c.isLetterOrNumber()) {
            result.append(c.toUpper());
            if (result.size() == 2)
                break;
        }
    }
    if (result.isEmpty() && !text.isEmpty())
        result = text.left(1).toUpper();
    return result;
}
}
