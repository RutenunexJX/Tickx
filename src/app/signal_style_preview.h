#pragma once

class QWidget;

namespace wave {
class SignalStyleEditor;
struct Project;

QWidget* createSignalStylePreviewPage(SignalStyleEditor* editor, QWidget* parent);
QWidget* createSignalStylePreviewPage(SignalStyleEditor* editor, const Project& project, QWidget* parent);
}
