#pragma once

#include "signal_style.h"
#include "ui_controls.h"
#include "wave/commands.h"

#include <memory>

namespace wave {
class WAVEWIDGETS_API SignalStyleDialog final : public ui::Dialog {
public:
    SignalStyleDialog(const Project& project, bool compact, QWidget* parent = nullptr);
    [[nodiscard]] SignalStyleSettings settings() const;
    [[nodiscard]] bool hasChanges() const;
protected:
    void showEvent(QShowEvent* event) override;
private:
    SignalStyleEditor* editor_;
    SignalStyleSettings initial_;
};

[[nodiscard]] WAVEWIDGETS_API std::unique_ptr<EditCommand> signalStyleDefaultsCommand(
    Project& project, const SignalStyleSettings& settings);
} // namespace wave
