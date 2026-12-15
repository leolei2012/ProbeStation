import QtQuick

QtObject {
    readonly property bool dark: station.dark

    // Base surfaces — harmonized with C++ QPalette::Window (#191919 / #f7f8fa) and Base/Plot (#212121 / #ffffff)
    readonly property color bg: dark ? "#191919" : "#f7f8fa"
    readonly property color railBg: dark ? "#151517" : "#f1f4f8"
    readonly property color inset: dark ? "#1b1c1f" : "#f3f5f8"
    readonly property color surface: dark ? "#212121" : "#ffffff"
    readonly property color raised: dark ? "#2a2b30" : "#f5f7fb"
    readonly property color hover: dark ? "#33353c" : "#e9eef5"
    readonly property color stroke: dark ? "#33363d" : "#dce2ea"
    readonly property color strokeSubtle: dark ? "#2a2c32" : "#e9edf3"

    // Typography
    readonly property color text: dark ? "#f1f3f6" : "#1d2229"
    readonly property color textSecondary: dark ? "#c2c8d3" : "#4b5563"
    readonly property color muted: dark ? "#8c94a3" : "#647082"

    // Accent & semantic palette
    readonly property color accent: dark ? "#4d8ff7" : "#1a73e8"
    readonly property color accentHover: dark ? "#65a0f9" : "#155ec2"
    readonly property color accentPressed: dark ? "#3b7be0" : "#124da3"
    readonly property color accentText: "#ffffff"
    readonly property color accentSoft: dark ? "#1d2c42" : "#e8f0fe"
    readonly property color accentStroke: dark ? "#355585" : "#b4cdfa"

    readonly property color good: dark ? "#34d399" : "#15803d"
    readonly property color goodSoft: dark ? "#172d25" : "#e6f7ed"
    readonly property color goodStroke: dark ? "#255240" : "#a7e3be"

    readonly property color bad: dark ? "#f87171" : "#c82a36"
    readonly property color badSoft: dark ? "#341e22" : "#fdebec"
    readonly property color badStroke: dark ? "#693239" : "#f4b8be"

    readonly property color warn: dark ? "#fbbf24" : "#b45309"
    readonly property color warnSoft: dark ? "#332917" : "#fef5e0"
    readonly property color warnStroke: dark ? "#664e22" : "#f3d58d"

    readonly property color overlayDim: dark ? "#88000000" : "#3d101828"
}
