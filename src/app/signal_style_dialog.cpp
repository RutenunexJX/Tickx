#include "signal_style_dialog.h"
#include "signal_style_preview.h"

#include <QAbstractButton>
#include <QLabel>
#include <QScreen>
#include <QScrollArea>
#include <QTabWidget>
#include <QToolButton>
#include <QTimer>
#include <QVBoxLayout>

namespace wave {
namespace {
class StyleCommand final : public EditCommand {
public:
    StyleCommand(Project& project, const SignalStyleSettings& settings)
        : project_(project), before_(project.extensions), after_(before_)
    {
        if (signalStyleSettings(before_) != settings) storeSignalStyleSettings(after_, settings);
    }
    void redo() override { project_.extensions = after_; }
    void undo() override { project_.extensions = before_; }
    std::string description() const override { return "Change signal style defaults"; }
    bool hasEffect() const noexcept override { return before_ != after_; }
private:
    Project& project_;
    JsonExtensions before_, after_;
};
}

SignalStyleDialog::SignalStyleDialog(const Project& project, bool compact, QWidget* parent)
    : ui::Dialog(parent)
{
    if (parent) {
        setPalette(parent->palette());
        setFont(parent->font());
    }
    setObjectName(QStringLiteral("SignalStyleDefaultsDialog"));
    setWindowTitle(compact ? tr("Wave style") : tr("Signal and background styles"));
    auto* layout = new QVBoxLayout(this);
    editor_ = new SignalStyleEditor(signalStyleSettings(project.extensions), false, this);
    // Legacy projects display a fallback preset without writing it on an unchanged OK.
    initial_ = editor_->settings();
    if (compact) {
        auto* scroll = new QScrollArea(this);
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setWidgetResizable(true);
        auto* body = new QWidget(scroll);
        body->setPalette(palette());
        scroll->setPalette(palette());
        auto* bodyLayout = new QVBoxLayout(body);
        bodyLayout->setContentsMargins(0, 0, 0, 0);
        bodyLayout->addWidget(editor_);
        editor_->setDetailsVisible(false);
        auto* details = ui::toolButton(body);
        details->setObjectName(QStringLiteral("SignalStyleDetails"));
        details->setText(tr("Details"));
        details->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        details->setArrowType(Qt::RightArrow);
        details->setCheckable(true);
        bodyLayout->addWidget(details, 0, Qt::AlignLeft);
        connect(details, &QToolButton::toggled, this, [this, details](bool visible) {
            editor_->setDetailsVisible(visible);
            details->setArrowType(visible ? Qt::DownArrow : Qt::RightArrow);
        });
        bodyLayout->addWidget(createSignalStylePreviewPage(editor_, project, body), 1);
        scroll->setWidget(body);
        body->setAutoFillBackground(false);
        scroll->viewport()->setAutoFillBackground(false);
        layout->addWidget(scroll, 1);
    } else {
        auto* pages = ui::tabs(this);
        pages->setObjectName(QStringLiteral("SignalStylePages"));
        auto* settingsPage = new QWidget(pages);
        auto* settingsLayout = new QVBoxLayout(settingsPage);
        settingsLayout->addWidget(editor_);
        settingsLayout->addStretch();
        pages->addTab(settingsPage, tr("Settings"));
        pages->addTab(createSignalStylePreviewPage(editor_, pages), tr("Preview"));
        layout->addWidget(pages, 1);
    }
    auto* error = ui::text(tr("Use line width 0 (preset) or 0.75–4, and a valid fill color."), this);
    error->setObjectName(QStringLiteral("SignalStyleError"));
    error->setProperty("waveState", "error");
    error->setWordWrap(true);
    error->hide();
    layout->addWidget(error);
    auto* buttons = ui::buttonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(buttons, &QDialogButtonBox::accepted, this, [this, error] {
        if (editor_->valid()) accept();
        else error->show();
    });
    const auto available = screen()->availableGeometry().size() - QSize(40, 60);
    resize((compact ? QSize(680, 450) : QSize(860, 650)).boundedTo(available));
}

void SignalStyleDialog::showEvent(QShowEvent* event)
{
    ui::Dialog::showEvent(event);
    // Qt may polish children after showEvent; apply the resolved local palette last.
    QTimer::singleShot(0, this, [this] {
        for (auto* label : findChildren<QLabel*>()) label->setPalette(palette());
        for (auto* box : findChildren<QDialogButtonBox*>())
            for (auto* button : box->buttons()) button->setPalette(palette());
    });
}

SignalStyleSettings SignalStyleDialog::settings() const { return editor_->settings(); }
bool SignalStyleDialog::hasChanges() const { return editor_->settings() != initial_; }

std::unique_ptr<EditCommand> signalStyleDefaultsCommand(Project& project, const SignalStyleSettings& settings)
{
    return std::make_unique<StyleCommand>(project, settings);
}
} // namespace wave
