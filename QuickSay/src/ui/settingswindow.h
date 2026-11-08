#pragma once

#include "hotkey/globalhotkey.h"

#include <QSize>
#include <QVector>
#include <QWidget>

class HotkeyEdit;
class HotkeyRegistry;
class MainWindow;
class QCheckBox;
class QLabel;
class QPushButton;
class QSpinBox;
class QTabWidget;
class QuickSayApp;

// 设置窗口，外观照着 TrafficMonitor 的设置对话框做：四个页签、每页独立滚动、底部固定“确定/取消/应用”。
// 用普通 QWidget 而不是 QDialog：QDialog 自带回车=确定、Esc=取消，这里要求任何按键都不触发这三个按钮。
// 界面上的修改要点“应用”或“确定”才生效；“取消”或关闭窗口会丢弃未应用的修改。
class SettingsWindow : public QWidget {
  public:
    SettingsWindow(QuickSayApp *app, MainWindow *mainWindow, HotkeyRegistry &hotkeys);

    // 重复打开只把窗口拉到前台，不重新填值，免得冲掉还没应用的修改
    void open();

  protected:
    void showEvent(QShowEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void moveEvent(QMoveEvent *event) override;
    void closeEvent(QCloseEvent *event) override;

  private:
    void buildMainWindowPage(QTabWidget *tabs);
    void buildInputPage(QTabWidget *tabs);
    void buildGeneralPage(QTabWidget *tabs);
    void buildExperimentPage(QTabWidget *tabs);
    void buildAboutPage(QTabWidget *tabs);
    void connectChangeTracking();

    void loadValues();
    bool hasUnappliedChanges() const;
    void updateApplyButton();
    bool apply();
    void updateGroupPanelDelayVisibility();

    void exportBackup();
    void importBackup();

    // 窗口外框（含标题栏和透明拖拽边）的逻辑像素尺寸
    QSize outerSize();
    // 按窗口样式和 DPI 算出来的外框比客户区多出的尺寸
    QSize computedBorder();
    // “把选中的文字存为新短语”快捷键能不能用：空的表示不启用，算合规；不合规时已经弹过警告。
    // summon、phraseHotkeys 是拿来比的呼出快捷键和各行短语快捷键（切换模式时是转换后的写法）
    bool validateCaptureHotkey(const QString &hotkey, const QString &summon, const QStringList &phraseHotkeys);
    // 校验呼出（forSummon）或存短语快捷键时拿来查冲突的其它快捷键：另一个快捷键（otherValue）+ 各行短语快捷键
    QVector<HotkeyUse> otherHotkeyUses(bool forSummon, const QString &otherValue, const QStringList &phraseHotkeys) const;
    QStringList currentPhraseHotkeys() const; // 按行号排，没设的是空串
    void updateEnhancedOnlyHint();
    void fitToTargetSize(const QSize &border);

    QuickSayApp *app_;
    MainWindow *mainWindow_;
    HotkeyRegistry &hotkeys_;

    QSpinBox *widthSpin_ = nullptr;
    QSpinBox *heightSpin_ = nullptr;
    QCheckBox *alwaysOnTopCheck_ = nullptr;
    QCheckBox *searchOnSummonCheck_ = nullptr;
    QSpinBox *toolTipDelaySpin_ = nullptr;
    QSpinBox *itemHeightSpin_ = nullptr;
    QSpinBox *paddingHorizontalSpin_ = nullptr;
    QSpinBox *paddingVerticalSpin_ = nullptr;
    QCheckBox *badgeTopLeftCheck_ = nullptr;
    QCheckBox *groupPanelAlwaysVisibleCheck_ = nullptr;
    QCheckBox *groupPanelHoverSwitchCheck_ = nullptr;
    QWidget *groupPanelDelayLabel_ = nullptr;
    QSpinBox *groupPanelDelaySpin_ = nullptr;
    QSpinBox *groupPanelSafeAreaSpin_ = nullptr;
    QCheckBox *selectFirstCheck_ = nullptr;
    QSpinBox *scrollStepSpin_ = nullptr;
    QSpinBox *safeAreaSpin_ = nullptr;
    QSpinBox *outputDelaySpin_ = nullptr;
    QCheckBox *stopOnSwitchCheck_ = nullptr;
    QCheckBox *badgePassthroughCheck_ = nullptr;
    QCheckBox *badgeCtrlCheck_ = nullptr;
    QWidget *badgeCtrlRow_ = nullptr;
    QCheckBox *enterPassthroughCheck_ = nullptr;
    QCheckBox *enterCtrlCheck_ = nullptr;
    QWidget *enterCtrlRow_ = nullptr;
    QCheckBox *arrowPassthroughCheck_ = nullptr;
    QCheckBox *arrowCtrlCheck_ = nullptr;
    QWidget *arrowCtrlRow_ = nullptr;
    HotkeyEdit *hotkeyEdit_ = nullptr;
    HotkeyEdit *captureHotkeyEdit_ = nullptr;
    QCheckBox *enhancedHotkeyCheck_ = nullptr;
    QLabel *enhancedOnlyHint_ = nullptr;
    QCheckBox *autoStartCheck_ = nullptr;
    QCheckBox *runAsAdminCheck_ = nullptr;
    QCheckBox *checkUpdatesCheck_ = nullptr;
    QPushButton *applyButton_ = nullptr;

    QObject *wheelFilter_ = nullptr;
    bool sizeInitialized_ = false;
    QSize targetOuterSize_;
};
