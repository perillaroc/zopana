#pragma once
#include "settingsstore.h"
#include <QDialog>
#include <QSet>
#include <array>
#include <functional>
class PlayerActions;
class QLineEdit;
class QComboBox;
class QCheckBox;
class QTableWidget;
class QKeySequenceEdit;
class QLabel;
class QPushButton;
class QSpinBox;
class QStackedWidget;
class QTreeWidget;
class QTreeWidgetItem;

struct SettingsEdits {
    QSet<QString> shortcuts;
    bool captureDirectory = false, audioLanguages = false, subtitleLanguages = false;
    bool recordHistory = false, resumePolicy = false;
    bool relatedVideoMode = false;
    bool seekSmallSeconds = false, seekMediumSeconds = false, seekLargeSeconds = false;
    bool skipEnabled = false, introEnabled = false, outroEnabled = false;
    bool introSeconds = false, outroSeconds = false;
    bool userRotationDeg = false, resetViewOnOpen = false;
    bool sizePolicy = false, lastVideoScale = false;
    bool resetAll = false;
};

class SettingsDialog final : public QDialog
{
    Q_OBJECT
public:
    SettingsDialog(const Preferences &preferences, PlayerActions &actions,
                   std::function<bool(const Preferences &, const SettingsEdits &)> apply,
                   std::function<void()> clear, QWidget *parent);
    SettingsPage page() const;
    void showPage(SettingsPage page);
private:
    QWidget *addPage(SettingsPage page, QTreeWidgetItem *parent, const QString &title, const QString &description, const char *name);
    void apply(bool close);
    void resetPage();
    void resetAll();
    void resetFields(SettingsPage page, const Preferences &defaults);
    void populate();
    void select();
    void bind();
    Preferences draft_;
    SettingsEdits edits_;
    PlayerActions &actions_;
    std::function<bool(const Preferences &, const SettingsEdits &)> apply_;
    QTreeWidget *tree_;
    QStackedWidget *pages_;
    std::array<QTreeWidgetItem *, int(SettingsPage::Shortcuts) + 1> pageItems_{};
    QLineEdit *capture_,*audio_,*sub_,*filter_;
    QCheckBox *history_;
    QComboBox *resume_;
    QComboBox *relatedVideoMode_;
    QSpinBox *seekSmall_, *seekMedium_, *seekLarge_;
    std::array<QLabel *, 3> seekBindings_{};
    QCheckBox *skipEnabled_, *introEnabled_, *outroEnabled_;
    QSpinBox *introSeconds_, *outroSeconds_;
    QComboBox *rotation_, *sizePolicy_, *videoScale_;
    QCheckBox *resetViewOnOpen_;
    QTableWidget *table_;
    QKeySequenceEdit *first_,*second_;
    QPushButton *setBinding_, *clearBinding_, *restoreBinding_;
    QPushButton *applyButton_;
    QLabel *message_;
};
