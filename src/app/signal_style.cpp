#include "signal_style.h"
#include "ui_controls.h"

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QLineEdit>
#include <QLabel>

#include <algorithm>

namespace wave {
QStringList signalStylePresetIds() { return appearance::presetIds(); }
QStringList signalStylePresetNames() { return appearance::presetNames(); }
SignalStyleSettings signalStyleSettings(const JsonExtensions& extensions) { return appearance::settings(extensions); }
void storeSignalStyleSettings(JsonExtensions& extensions, const SignalStyleSettings& settings)
{
    appearance::storeSettings(extensions, settings);
}
SignalStyle resolvedSignalStyle(const Project* project, const Lane& lane, WaveformColorScheme scheme)
{
    return appearance::signal(project, lane, scheme);
}
SignalBackgroundStyle resolvedSignalBackground(const Project* project, WaveformColorScheme scheme)
{
    return appearance::background(project, scheme);
}

SignalStyleEditor::SignalStyleEditor(const SignalStyleSettings& initial, bool allowInherit, QWidget* parent)
    : QWidget(parent), initial_(initial)
{
    setObjectName("SignalStyleEditor");
    auto* layout = new ui::FormLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    preset_ = ui::comboBox(this);
    preset_->setObjectName("SignalStylePreset");
    if (allowInherit) preset_->addItem(tr("Project default"), "inherit");
    const auto ids = signalStylePresetIds(), names = signalStylePresetNames();
    for (int i=0; i<ids.size(); ++i) preset_->addItem(names[i], ids[i]);
    preset_->setCurrentIndex(std::max(0, preset_->findData(initial.preset == "inherit" && !allowInherit ? "engineering" : initial.preset)));
    layout->addRow(allowInherit ? tr("Color / line preset") : tr("Signal + background"), preset_);
    if (!allowInherit) preset_->setToolTip(tr("Pairs the workspace background, clock-cycle shading, grid and selection with the signal style. Individual signal overrides do not change the background."));
    const auto option = [this, layout](const QString& name, const QString& objectName,
                            const QStringList& labels, const QStringList& values, const QString& current) {
        auto* combo = ui::comboBox(this);
        combo->setObjectName(objectName);
        for (int i=0; i<labels.size(); ++i) combo->addItem(labels[i], values[i]);
        combo->setCurrentIndex(std::max(0, combo->findData(current)));
        layout->addRow(name, combo);
        return combo;
    };
    const auto inheritedLabel = allowInherit ? tr("Project / style default") : tr("From style");
    if (allowInherit) {
        layout->addRow(tr("Edges / corners"), ui::text(tr("Canvas style"), this));
        preset_->setToolTip(tr("Changes signal colors and line width. Edges and corners follow the canvas style."));
    } else {
        edge_ = option(tr("Waveform edges"), "SignalStyleEdge", {inheritedLabel,tr("Square"),tr("Trapezoid")}, {"preset","square","trapezoid"}, initial.edge);
        corners_ = option(tr("Corners"), "SignalStyleCorners", {inheritedLabel,tr("Rounded"),tr("Sharp")}, {"preset","round","sharp"}, initial.corners);
        edge_->setToolTip(tr("Applies to normal clocks, bits and bus values. Special waveforms retain their own shapes."));
    }
    palette_ = option(tr("Palette"), "SignalStylePalette",
        allowInherit ? QStringList{tr("Project default"),tr("Style colors"),tr("Signal color")} : QStringList{tr("Style colors"),tr("Signal color")},
        allowInherit ? QStringList{"inherit","preset","signal"} : QStringList{"preset","signal"}, initial.palette);
    stroke_ = ui::doubleSpinBox(this);
    stroke_->setObjectName("SignalStyleStroke");
    stroke_->setRange(0, 4);
    stroke_->setSingleStep(.25);
    stroke_->setSpecialValueText(inheritedLabel);
    stroke_->setValue(initial.stroke);
    layout->addRow(tr("Line width"), stroke_);
    fill_ = ui::lineEdit(this);
    fill_->setObjectName("SignalStyleFill");
    fill_->setPlaceholderText(inheritedLabel);
    if (initial.fill.isValid()) fill_->setText(initial.fill.name(QColor::HexRgb));
    layout->addRow(tr("Opaque fill"), ui::colorField(fill_, this));
}

SignalStyleSettings SignalStyleEditor::settings() const
{
    return {preset_->currentData().toString(),edge_ ? edge_->currentData().toString() : initial_.edge,
        corners_ ? corners_->currentData().toString() : initial_.corners,
        palette_->currentData().toString(),stroke_->value(),QColor(fill_->text().trimmed())};
}

void SignalStyleEditor::setDetailsVisible(bool visible)
{
    auto* form = static_cast<QFormLayout*>(layout());
    for (int row = 1; row < form->rowCount(); ++row) form->setRowVisible(row, visible);
}

bool SignalStyleEditor::valid() const
{
    return (stroke_->value() == 0 || stroke_->value() >= .75)
        && (fill_->text().trimmed().isEmpty() || QColor(fill_->text().trimmed()).isValid());
}
} // namespace wave
