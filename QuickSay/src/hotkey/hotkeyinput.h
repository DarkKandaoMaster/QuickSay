#pragma once

#include "hotkey/globalhotkey.h"

#include <QElapsedTimer>
#include <QLineEdit>
#include <QStringList>
#include <QTimer>
#include <QVector>

#include <functional>

class QWidget;

// 检查快捷键是否可用，不可用时弹警告。enhanced 是按哪种模式校验（设置窗口里按复选框当前的勾选状态，别处按全局模式）。
//   - 写法规则见 hotkeyRuleError：每段要么是普通组合，要么是点按，最多两段。mustWorkNow（只有用户录呼出快捷键时）普通模式下
//     不收只有增强模式才认的写法，否则主窗口叫不出来；别的快捷键、切模式换出来的呼出快捷键照收，存下来不注册、显示为已失效
//   - 不能和别的短语重复（except 是正在修改的那条短语自己的快捷键）
//   - 不能和 others 里的任何一个构成前缀（单段的等于两段的第一段），也不能被同一串按键同时触发（Ctrl 点按和 RCtrl 点按）。
//     不分模式都查：普通模式下休眠着的增强快捷键，一开增强模式就会和它一起触发
// 被别的程序占用的组合在录入时就录不进来，不用在这里管。
bool validateHotkey(const QString &hotkey, bool enhanced, bool mustWorkNow, const HotkeyRegistry &registry, QWidget *parent, const GlobalHotkey *except = nullptr, const QVector<HotkeyUse> &others = {});

// 快捷键输入框，替代 QKeySequenceEdit：
//   - 普通模式：按下一个组合（或单独的键）立即定格并让出焦点，不等第二段；单独按修饰键不记录
//   - 增强模式：录完一段等 kSecondStrokeMs 看有没有第二段，录满两段或超时后定格；单独点一下修饰键记成点按（一律分左右）
//   - 自己录小键盘按键（Qt 6.5 的 QKeySequenceEdit 会丢掉 KeypadModifier，小键盘 4 会录成 "4"）
//   - 获得焦点时注销全部短语快捷键（以及 alsoSuspend 指向的快捷键），失去焦点、并且录入的键都松开之后才恢复，让用户能自由录入
// 只用于短语快捷键输入框时 alsoSuspend 传 nullptr。
class HotkeyEdit : public QLineEdit {
    Q_OBJECT

  public:
    static constexpr int kSecondStrokeMs = 600;

    HotkeyEdit(HotkeyRegistry &registry, GlobalHotkey *alsoSuspend, QWidget *parent = nullptr);

    QString hotkey() const;
    void setHotkey(const QString &hotkey); // 值变了才发 hotkeyChanged
    void clear();
    void setEnhancedMode(bool enhanced); // 换模式时丢掉录了一半的
    // 失去焦点时立即调用，快捷键这时还没恢复（设置窗口用它校验）
    void setFocusOutHandler(std::function<void()> handler);
    // 这次获得焦点以来用户有没有真的录过：勾选框切模式时换上去的写法不算录入，失焦时不按录入校验
    bool recordedSinceFocus() const {
        return recorded_;
    }

  signals:
    void hotkeyChanged(const QString &hotkey);

  protected:
    bool event(QEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void keyReleaseEvent(QKeyEvent *event) override;
    void focusInEvent(QFocusEvent *event) override;
    void focusOutEvent(QFocusEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;
    void inputMethodEvent(QInputMethodEvent *event) override;

  private:
    void addStroke(const QString &stroke);
    void finishRecording(bool releaseFocus);
    void refreshText();
    void restoreHotkeysWhenKeysReleased();

    HotkeyRegistry &registry_;
    GlobalHotkey *alsoSuspend_;
    std::function<void()> focusOutHandler_;
    bool enhanced_ = false;
    bool recorded_ = false;
    QString hotkey_;
    QStringList strokes_; // 增强模式下录了一半的
    QTimer secondStrokeTimer_;
    // 正在跟踪的修饰键点按：按下时记下是哪一侧，期间碰了别的键或鼠标就作废
    QString tapToken_;
    QElapsedTimer tapTimer_;
    bool tapClean_ = false;
    // 失去焦点后等录入的键都松开再恢复快捷键
    QTimer restoreTimer_;
    QElapsedTimer restoreWait_;
};
