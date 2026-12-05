// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <QColor>
#include <QRegularExpression>
#include <QWidget>
#include <algorithm>

// These colors belong to the application chrome. Model, plot, and document
// colors are resolved independently by the drawing preferences.
struct StudioTheme {
    const char* id;
    QRgb page, field, chrome, hover, selected, border;
    QRgb text, secondary, icon, accent, disabled;
};

inline constexpr StudioTheme studioLight{
    "StudioLight", 0xf6f9f7, 0xfafcfa, 0xe0ece8, 0xe7f2fc, 0xcce8ff, 0x8dcaff,
    0x1e3532, 0x526f66, 0x315f56, 0x007e74, 0x7c8b85
};
inline constexpr StudioTheme studioThemes[]{
    {"Default", 0xf2f2f2, 0xfafafa, 0xe0e1e3, 0xe6e9ed, 0xd4dce6, 0x8291a4,
     0x252a31, 0x58616e, 0x414c5a, 0x425b76, 0x727a84},
    {"builtin/copper", 0xfaf3eb, 0xfffaf5, 0xefdfd1, 0xf6e7da, 0xf2d4c3, 0xbf8870,
     0x39251f, 0x6c5145, 0x7c3f32, 0x963f28, 0x866f64},
    {"builtin/cobalt", 0xf1f6fb, 0xf8fbff, 0xdce8f3, 0xe5eff9, 0xd1e3f6, 0x83a7ce,
     0x1c3047, 0x49647e, 0x2b527d, 0x235fa3, 0x697989},
    {"builtin/pine", 0xf0f4ea, 0xf8faf3, 0xdfe8d6, 0xe6efdd, 0xd4e5c5, 0x8ca879,
     0x273525, 0x52684a, 0x355735, 0x3d6a37, 0x697d61},
};

inline const StudioTheme& studioThemeFor(const QString& id){
    if(id.compare("Original",Qt::CaseInsensitive)==0)return studioThemes[0];
    for(const auto& theme:studioThemes)
        if(id.compare(QLatin1String(theme.id),Qt::CaseInsensitive)==0)return theme;
    return studioLight;
}

inline const StudioTheme*& studioThemeStorage(){
    static const StudioTheme* current=&studioLight;
    return current;
}
inline const StudioTheme& studioTheme(){return *studioThemeStorage();}
inline bool studioHasCustomChrome(){return &studioTheme()!=&studioLight;}

inline QColor studioBlend(QRgb a,QRgb b,qreal amount){
    const auto mix=[amount](int left,int right){return qRound(left+(right-left)*amount);};
    return QColor(mix(qRed(a),qRed(b)),mix(qGreen(a),qGreen(b)),mix(qBlue(a),qBlue(b)));
}

// Map the original StudioLight steps to equivalent shades in the selected
// theme. Only Studio chrome opts in, so user color swatches and plots do not
// pass through this mapping. Saturated status and axis colors stay distinct.
inline QColor studioColor(QRgb rgb){
    const auto source=QColor::fromRgb(rgb);
    if(!studioHasCustomChrome())return source;
    const auto& theme=studioTheme();
    switch(rgb&0xffffff){
    case 0xf6f9f7: case 0xf7f8f4: return QColor::fromRgb(theme.page);
    case 0xfafcfa: case 0xf9fbfa: case 0xf8fbf9: case 0xf7faf7: return QColor::fromRgb(theme.field);
    case 0xe0ece7: case 0xe0ece8: return QColor::fromRgb(theme.chrome);
    // The four toolbar groups retain their separation within each theme.
    case 0xedf4f8: return studioBlend(theme.field,theme.chrome,.22);
    case 0xf8f3e8: return studioBlend(theme.field,theme.chrome,.44);
    case 0xe5efdf: return studioBlend(theme.field,theme.selected,.30);
    case 0xf1ebf3: return studioBlend(theme.field,theme.chrome,.62);
    case 0xe7f2fc: case 0xd7e7e0: case 0xe0efe9: return QColor::fromRgb(theme.hover);
    case 0xcce8ff: case 0xdcebe3: case 0xe2eee7: case 0xd6ebe2: return QColor::fromRgb(theme.selected);
    case 0x8dcaff: case 0xabd5f5: case 0x84aa9c: return QColor::fromRgb(theme.border);
    case 0x007e74: case 0x00675d: case 0x25806b: case 0x398474: return QColor::fromRgb(theme.accent);
    case 0x1e3532: case 0x173b37: case 0x143d34: return QColor::fromRgb(theme.text);
    case 0x526f66: return QColor::fromRgb(theme.secondary);
    case 0x315f56: case 0x274b45: case 0x2c6259: case 0x245c4b: return QColor::fromRgb(theme.icon);
    case 0x88938f: case 0x929b96: case 0x91a29b: case 0x8c9b96: return QColor::fromRgb(theme.disabled);
    default: break;
    }
    const double light=source.lightnessF();
    const int hue=source.hsvHue();
    // Leave pure white/black and colored drawing or format details alone.
    if(light<.08||light>.99||
       (source.hslSaturationF()>.16&&(hue<65||hue>195)))return source;
    if(light>=.88)return studioBlend(theme.chrome,theme.field,std::clamp((light-.88)/.11,0.,1.));
    if(light>=.61)return studioBlend(theme.border,theme.chrome,(light-.61)/.27);
    if(light>=.36)return studioBlend(theme.secondary,theme.border,(light-.36)/.25);
    return studioBlend(theme.text,theme.icon,(light-.08)/.28);
}

inline QString studioThemeStyleSheet(const QString& sheet){
    if(!studioHasCustomChrome())return sheet;
    static const QRegularExpression hex(QStringLiteral("#[0-9a-fA-F]{6}(?![0-9a-fA-F])"));
    QString result;
    qsizetype start=0;
    auto match=hex.globalMatch(sheet);
    while(match.hasNext()){
        const auto color=match.next();
        result+=QStringView(sheet).mid(start,color.capturedStart()-start);
        result+=studioColor(color.capturedView().mid(1).toUInt(nullptr,16)).name();
        start=color.capturedEnd();
    }
    result+=QStringView(sheet).mid(start);
    return result;
}

inline constexpr auto studioStyleSource="studio_style_source";

inline void refreshStudioStyle(QWidget* widget,const QString& sheet){
    const auto resolved=studioThemeStyleSheet(sheet);
    if(widget->styleSheet()!=resolved)widget->setStyleSheet(resolved);
}

inline void setStudioStyle(QWidget* widget,const QString& sheet){
    widget->setProperty(studioStyleSource,sheet);
    refreshStudioStyle(widget,sheet);
}
