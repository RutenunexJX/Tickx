#include "wave/appearance.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QLineF>
#include <QObject>

#include <algorithm>
#include <array>

namespace wave {

WaveformTheme appearance::theme(const WaveformColorScheme scheme)
{
    if (scheme == WaveformColorScheme::Dark) {
        static const WaveformTheme dark{
            QColor(QStringLiteral("#0B1020")),
            QColor(QStringLiteral("#0F172A")),
            QColor(QStringLiteral("#151F33")),
            QColor(QStringLiteral("#1D2940")),
            QColor(QStringLiteral("#3B4A64")),
            QColor(QStringLiteral("#273650")),
            QColor(QStringLiteral("#3B4A64")),
            QColor(QStringLiteral("#F1F5FB")),
            QColor(QStringLiteral("#A8B4C7")),
            QColor(QStringLiteral("#47D18C")),
            QColor(QStringLiteral("#4FA3FF")),
            QColor(QStringLiteral("#A99EFF")),
            QColor(QStringLiteral("#FFC857")),
            QColor(QStringLiteral("#47D18C")),
            QColor(QStringLiteral("#69B8FF")),
            QColor(QStringLiteral("#FF7A90")),
            QColor(QStringLiteral("#FFC857")),
            QColor(QStringLiteral("#332E6B")),
            QColor(QStringLiteral("#A99EFF")),
            QColor(QStringLiteral("#47D18C")),
            QColor(QStringLiteral("#FF7A90")),
            QColor(QStringLiteral("#8B7CFF")),
            QColor(QStringLiteral("#4FA3FF")),
            QColor(QStringLiteral("#FFFFFF")),
            QColor(QStringLiteral("#47D18C")),
            QColor(QStringLiteral("#FFC857")),
            QColor(QStringLiteral("#FF7A90")),
            QColor(QStringLiteral("#69B8FF")),
            QColor(QStringLiteral("#12392C")),
            QColor(QStringLiteral("#44330F")),
            QColor(QStringLiteral("#47202A")),
            QColor(QStringLiteral("#173451")),
        };
        return dark;
    }
    static const WaveformTheme light{
        QColor(QStringLiteral("#EFF2F8")),
        QColor(QStringLiteral("#FBFCFF")),
        QColor(QStringLiteral("#F3F5FA")),
        QColor(QStringLiteral("#FFFFFF")),
        QColor(QStringLiteral("#C6CFDE")),
        QColor(QStringLiteral("#DCE3ED")),
        QColor(QStringLiteral("#C6CFDE")),
        QColor(QStringLiteral("#1C2433")),
        QColor(QStringLiteral("#59667A")),
        QColor(QStringLiteral("#18794E")),
        QColor(QStringLiteral("#2368D8")),
        QColor(QStringLiteral("#5B4DD6")),
        QColor(QStringLiteral("#8A5A00")),
        QColor(QStringLiteral("#18794E")),
        QColor(QStringLiteral("#165DA8")),
        QColor(QStringLiteral("#B4233A")),
        QColor(QStringLiteral("#8A5A00")),
        QColor(QStringLiteral("#E4E1FF")),
        QColor(QStringLiteral("#5141CF")),
        QColor(QStringLiteral("#18794E")),
        QColor(QStringLiteral("#B4233A")),
        QColor(QStringLiteral("#5B4DD6")),
        QColor(QStringLiteral("#2368D8")),
        QColor(QStringLiteral("#18152E")),
        QColor(QStringLiteral("#18794E")),
        QColor(QStringLiteral("#8A5A00")),
        QColor(QStringLiteral("#B4233A")),
        QColor(QStringLiteral("#165DA8")),
        QColor(QStringLiteral("#E2F5EB")),
        QColor(QStringLiteral("#FFF1CC")),
        QColor(QStringLiteral("#FDE8EC")),
        QColor(QStringLiteral("#E2F0FF")),
    };
    return light;
}

WaveformColorScheme appearance::colorScheme(const QPalette& palette)
{
    return palette.color(QPalette::Window).lightnessF() < 0.45
        ? WaveformColorScheme::Dark
        : WaveformColorScheme::Light;
}

namespace {
constexpr auto key = "waveWorkbench.signalAppearance";
struct Preset {
    double stroke, bevel;
    bool trapezoid, rounded;
    const char* light[3];
    const char* dark[3];
    const char* lightFill;
    const char* darkFill;
};
const std::array<Preset, 10> presets{{
    {1.3,7,false,false,{"#34495d","#34495d","#34495d"},{"#c7d6e5","#c7d6e5","#c7d6e5"},"#f4f6f8","#232d39"},
    {2.3,4,true,true,{"#b24d72","#7954b2","#358378"},{"#eda1be","#c4a4ef","#91d3c5"},"#f0faf7","#263b38"},
    {1.2,3,false,false,{"#6a7485","#414b5d","#586478"},{"#a7b0be","#d8dfeb","#bcc7d8"},"#fafbfe","#161b23"},
    {1.8,7,false,false,{"#986518","#285f96","#327767"},{"#e7bd71","#8ebbe8","#87cbb8"},"#eff7f4","#213932"},
    {1.35,10,true,false,{"#427aa5","#275f94","#386f9d"},{"#86bce3","#b0d1ef","#94c0e4"},"#eef6ff","#1c3045"},
    {1.5,0,false,false,{"#28774c","#28774c","#28774c"},{"#83d99d","#83d99d","#83d99d"},"#f0f8f1","#183124"},
    {1.6,5,true,true,{"#916609","#237e62","#297594"},{"#f0cb74","#82dfb9","#83cce7"},"#eff8fa","#18343e"},
    {1.7,8,true,true,{"#806248","#675765","#697245"},{"#d5ba91","#d6b8c9","#c6d29b"},"#fbf7eb","#363528"},
    {2.8,8,false,false,{"#18202c","#114c9c","#66277f"},{"#edf2f9","#88c1ff","#e3a5ff"},"#ffffff","#17202a"},
    {1.7,14,true,false,{"#7952a4","#216e9e","#784598"},{"#c7a5ef","#8ac8ed","#d6a0ef"},"#f7f0fc","#32213e"},
}};

struct BackgroundPalette {
    const char *canvas, *band, *panel, *raised, *major, *minor;
    const char *text, *muted, *selection, *accent;
};
struct BackgroundPreset {
    BackgroundPalette light, dark;
    Qt::PenStyle minorGrid;
    SignalBackgroundStyle::Ruling ruling;
};
using Ruling = SignalBackgroundStyle::Ruling;
const std::array<BackgroundPreset, 10> backgrounds{{
    // Paper-white, pastel, bare, technical, blueprint, phosphor, graticule, warm paper, contrast, facet.
    {{"#fcfcfa","#f1f3f1","#e9eeec","#ffffff","#b4bfbd","#dee3e0","#263934","#51665f","#dce8e3","#416e5e"},
     {"#20282b","#252f32","#2c383b","#202a2d","#56696b","#354446","#e0ebe7","#b2c6bd","#344f47","#a2c7b6"}, Qt::SolidLine,Ruling::Ruled},
    {{"#fffafd","#f9eff8","#f2e8f1","#fffdfd","#d2bcd7","#eddfef","#4d3456","#74567e","#ebdcf4","#965ba7"},
     {"#291f30","#302638","#392d41","#302335","#695370","#44334d","#f4e4f6","#cfb2d4","#52355f","#dab1e8"}, Qt::DotLine,Ruling::None},
    {{"#ffffff","#f8f9fa","#f0f2f4","#ffffff","#d2d6dc","#eceef1","#292f38","#5c6573","#e3e8ee","#506078"},
     {"#16191e","#1c2026","#232830","#1a1e24","#424a56","#282f38","#e3e8ef","#acb6c5","#323e50","#abc1df"}, Qt::NoPen,Ruling::None},
    {{"#f7fafc","#edf2f6","#e4ecf2","#fcfdff","#b7c7d5","#d6e1e9","#233d50","#4b6578","#d5e6f3","#357ca8"},
     {"#17232d","#1e2c36","#253643","#1a2934","#466175","#2c4050","#e1edf5","#aac3d5","#2c4e66","#8dc1e6"}, Qt::SolidLine,Ruling::Graph},
    {{"#edf5fe","#e2edf9","#d8e7f5","#f3f8ff","#8daecf","#c5d8eb","#24466a","#406080","#ccdff6","#2966a8"},
     {"#112b46","#173552","#1e3e5d","#16304b","#4c759c","#284e6d","#e2f0ff","#adcce9","#284e76","#a0d0ff"}, Qt::SolidLine,Ruling::Graph},
    {{"#f3faf3","#e9f3e9","#e1ede2","#f8fdf8","#aac9ae","#d0e2d2","#284b32","#456a4e","#d0e7d5","#347c48"},
     {"#102118","#152b1d","#1c3424","#12291b","#3d6a49","#244532","#d5f2dc","#a1ccad","#285237","#8ddaa4"}, Qt::DotLine,Ruling::Ruled},
    {{"#f1f9fa","#e7f2f3","#ddecee","#f7fcfc","#9fc3c9","#cae0e4","#244b51","#41646b","#cde6e9","#287a86"},
     {"#10272b","#153136","#1d3b40","#142d32","#3e6d75","#254b52","#d6f2f4","#9dcbd0","#28535c","#83d3de"}, Qt::DotLine,Ruling::Crosses},
    {{"#fcf7ea","#f4ecda","#eae0cd","#fffbf2","#c5b497","#e2d7bf","#4c402e","#695b42","#e7dcc0","#856638"},
     {"#2c2820","#342e24","#3d3529","#312c22","#72634a","#4a402f","#f0e6d1","#cabc9e","#54452c","#d9bd85"}, Qt::SolidLine,Ruling::Ruled},
    {{"#fdfefe","#f0f2f4","#e5e9ee","#ffffff","#8793a5","#c0c9d4","#101c2c","#374860","#d3e2f5","#134fa0"},
     {"#080e17","#141d2a","#1d2a3c","#0e1724","#657d9d","#32455f","#ffffff","#cfdef0","#234b7e","#abd4ff"}, Qt::DashLine,Ruling::None},
    {{"#f6f2fc","#eee7f8","#e4dcf0","#fbf9ff","#bda7d4","#daccec","#49315f","#6c4e80","#e1d2f2","#8050a7"},
     {"#241a33","#2c213e","#362849","#2a1f3b","#685383","#443254","#eadcf7","#c5aedc","#513568","#cf9ff2"}, Qt::DashDotLine,Ruling::Crosses},
}};
}

QStringList appearance::presetIds()
{
    static const QStringList ids{"academic", "cute", "minimal", "engineering", "blueprint",
                                 "terminal", "scope", "paper", "contrast", "facet"};
    return ids;
}

QStringList appearance::presetNames()
{
    return {QObject::tr("Academic"),QObject::tr("Cute"),QObject::tr("Minimal"),
        QObject::tr("Engineering"),QObject::tr("Blueprint"),QObject::tr("Retro terminal"),
        QObject::tr("Oscilloscope"),QObject::tr("Paper"),QObject::tr("High contrast"),
        QObject::tr("Faceted tech")};
}

SignalStyleSettings appearance::settings(const JsonExtensions& extensions)
{
    SignalStyleSettings result;
    const auto found = extensions.find(key);
    if (found == extensions.end()) return result;
    const auto object = QJsonDocument::fromJson(QByteArray::fromStdString(found->second)).object();
    const auto preset = object.value("preset").toString();
    if (presetIds().contains(preset)) result.preset = preset;
    const auto edge = object.value("edge").toString();
    if (edge == "square" || edge == "trapezoid") result.edge = edge;
    const auto corners = object.value("corners").toString();
    if (corners == "round" || corners == "sharp") result.corners = corners;
    const auto palette = object.value("palette").toString();
    if (palette == "signal" || palette == "preset") result.palette = palette;
    const auto stroke = object.value("stroke").toDouble();
    if (stroke >= .75 && stroke <= 4) result.stroke = stroke;
    const QColor fill(object.value("fill").toString());
    if (fill.isValid()) { result.fill = fill; result.fill.setAlpha(255); }
    return result;
}

void appearance::storeSettings(JsonExtensions& extensions, const SignalStyleSettings& settings)
{
    QJsonObject object;
    if (const auto found = extensions.find(key); found != extensions.end())
        object = QJsonDocument::fromJson(QByteArray::fromStdString(found->second)).object();
    object.insert("preset", settings.preset);
    object.insert("edge", settings.edge);
    object.insert("corners", settings.corners);
    object.insert("palette", settings.palette);
    object.insert("stroke", settings.stroke);
    if (settings.fill.isValid()) object.insert("fill", settings.fill.name(QColor::HexRgb));
    else object.remove("fill");
    extensions[key] = QJsonDocument(object).toJson(QJsonDocument::Compact).toStdString();
}

SignalStyle appearance::signal(const Project* project, const Lane& lane, WaveformColorScheme scheme)
{
    auto settings = appearance::settings(lane.extensions);
    const auto defaults = project ? appearance::settings(project->extensions) : SignalStyleSettings{};
    auto canvasIndex = presetIds().indexOf(defaults.preset);
    if (canvasIndex < 0) canvasIndex = 3;
    const auto& canvasPreset = presets.at(static_cast<std::size_t>(canvasIndex));
    const auto legacy = !lane.extensions.contains(key) && (!project || !project->extensions.contains(key));
    if (settings.preset == "inherit") {
        settings.preset = defaults.preset;
    }
    if (settings.palette == "inherit") settings.palette = defaults.palette;
    if (settings.stroke == 0) settings.stroke = defaults.stroke;
    if (!settings.fill.isValid()) settings.fill = defaults.fill;
    auto index = presetIds().indexOf(settings.preset);
    if (index < 0) index = 3;
    const auto& preset = presets.at(static_cast<std::size_t>(index));
    const auto colorIndex = lane.kind == LaneKind::Clock ? 0 : lane.kind == LaneKind::Bit ? 1 : 2;
    const auto dark = scheme == WaveformColorScheme::Dark;
    SignalStyle result;
    result.color = QColor(dark ? preset.dark[colorIndex] : preset.light[colorIndex]);
    if (settings.palette == "signal" || legacy) {
        const QColor color(QString::fromStdString(lane.color));
        if (color.isValid()) result.color = color;
    }
    result.fill = settings.fill.isValid() ? settings.fill : QColor(dark ? preset.darkFill : preset.lightFill);
    result.fill.setAlpha(255);
    result.stroke = settings.stroke > 0 ? settings.stroke : preset.stroke;
    // Geometry belongs to the canvas, including documents with old per-lane overrides.
    result.trapezoid = defaults.edge == "trapezoid" || (defaults.edge == "preset" && canvasPreset.trapezoid);
    result.bevel = result.trapezoid ? std::max(3.0, canvasPreset.bevel) : 0.0;
    result.rounded = defaults.corners == "round" || (defaults.corners == "preset" && canvasPreset.rounded);
    result.doubleOutline = canvasIndex == 4;
    result.facets = canvasIndex == 9;
    result.halo = canvasIndex == 6;
    result.pixel = canvasIndex == 5;
    result.ramp = result.facets ? 4.5 : 3;
    return result;
}

SignalBackgroundStyle appearance::background(const Project* project, WaveformColorScheme scheme)
{
    SignalBackgroundStyle result;
    result.theme = appearance::theme(scheme);
    const auto index = project ? presetIds().indexOf(settings(project->extensions).preset) : -1;
    // Unstyled/invalid documents and per-lane overrides do not recolor the whole workspace.
    if (index < 0) return result;
    const auto& preset = backgrounds.at(static_cast<std::size_t>(index));
    const auto& colors = scheme == WaveformColorScheme::Dark ? preset.dark : preset.light;
    auto& theme = result.theme;
    theme.canvas = QColor(colors.canvas); theme.panel = QColor(colors.panel);
    theme.raised = QColor(colors.raised); theme.gridMajor = QColor(colors.major);
    theme.gridMinor = QColor(colors.minor); theme.border = theme.gridMajor;
    theme.text = QColor(colors.text); theme.mutedText = QColor(colors.muted);
    theme.selection = QColor(colors.selection); theme.selectionText = theme.text;
    theme.accent = QColor(colors.accent); theme.accentSecondary = theme.accent;
    theme.focus = theme.accent;
    result.cycleBand = QColor(colors.band);
    result.minorGrid = preset.minorGrid;
    result.ruling = preset.ruling;
    return result;
}

QPainterPath appearance::valuePath(const SignalStyle& style, const QRectF& rect)
{
    QPainterPath path;
    if (rect.isEmpty()) return path;
    const auto cut = style.trapezoid ? std::min(style.bevel, rect.width() / 3.0) : 0.0;
    const QPolygonF polygon = cut > 0
        ? QPolygonF{{rect.left(), rect.center().y()}, {rect.left()+cut, rect.top()},
            {rect.right()-cut, rect.top()}, {rect.right(), rect.center().y()},
            {rect.right()-cut, rect.bottom()}, {rect.left()+cut, rect.bottom()}}
        : QPolygonF{rect.topLeft(), rect.topRight(), rect.bottomRight(), rect.bottomLeft()};
    if (style.rounded) {
        for (int i=0; i<polygon.size(); ++i) {
            const auto corner = polygon[i];
            const auto previous = polygon[(i+polygon.size()-1)%polygon.size()];
            const auto next = polygon[(i+1)%polygon.size()];
            const auto incoming = QLineF(corner,previous).length();
            const auto outgoing = QLineF(corner,next).length();
            const auto radius = std::min({3.5,incoming/2,outgoing/2});
            const auto before = incoming > 0 ? corner+(previous-corner)*(radius/incoming) : corner;
            const auto after = outgoing > 0 ? corner+(next-corner)*(radius/outgoing) : corner;
            if (i==0) path.moveTo(before); else path.lineTo(before);
            path.quadTo(corner,after);
        }
    } else path.addPolygon(polygon);
    path.closeSubpath();
    return path;
}

} // namespace wave
