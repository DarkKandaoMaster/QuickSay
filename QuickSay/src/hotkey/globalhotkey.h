#pragma once

#include "hotkey/hotkeyspec.h"

#include <QObject>
#include <QString>
#include <QVector>

#include <initializer_list>

class QHotkey;
class QListWidget;

// 全局快捷键。快捷键字符串的格式见 hotkeyspec.h。
//
// 普通模式按键位分三条路注册：
//   普通键：原样交给 QHotkey（底层 RegisterHotKey）
//   小键盘数字/运算键：QHotkey 会把它们映射成主键盘的 VK，所以换成小键盘专用 VK 后再交给 QHotkey
//   方向键、Home/End/PgUp/PgDn/Ins/Del、回车：主键盘和小键盘 VK 相同、只差扩展位，RegisterHotKey 分不清，
//     改由低级键盘钩子自己核对扩展位（见 HotkeyHook）
// 点按、分左右、两段这些只有增强模式才认的快捷键，普通模式下保留数据、不注册。
//
// 增强模式（设置里的“增强快捷键”）：全部快捷键都由 HotkeyHook 里的 EnhancedHotkeyMatcher 处理，不用 RegisterHotKey，
// 一律松开时触发。
class GlobalHotkey : public QObject {
    Q_OBJECT

  public:
    GlobalHotkey(const QString &hotkey, bool autoRegister, QObject *parent = nullptr);
    ~GlobalHotkey() override;

    // 切换全局模式只改标志。已注册的快捷键还留在原来那条路上，调用方要先全部注销、切换、再全部注册（HotkeyRegistry::setEnhancedMode）
    static void setEnhancedMode(bool enhanced);
    static bool enhancedMode();

    // 用户录入的原样快捷键（查重靠它）
    QString hotkey() const;
    const HotkeySpec &spec() const;
    // 按当前全局模式注册。普通模式下只有增强模式才认的快捷键返回 false
    bool setRegistered(bool registered);
    bool setShortcut(const QString &hotkey, bool autoRegister);

    // 普通模式的钩子用：VK、扩展位和四个修饰键全部精确相等才算命中（RegisterHotKey 也是精确匹配）
    bool matches(quint32 vk, bool extended, bool ctrl, bool shift, bool alt, bool meta) const;
    // 键盘浏览钩子用：走 RegisterHotKey 且已注册成功、VK 和四个修饰键全部相等
    bool matchesSystemHotkey(quint32 vk, bool ctrl, bool shift, bool alt, bool meta) const;

  signals:
    void activated();

  private:
    enum class Registration {
        None,
        QHotkey, // 普通模式，RegisterHotKey
        Hook, // 普通模式，钩子核对扩展位
        Enhanced, // 增强模式
    };

    QString hotkey_;
    HotkeySpec spec_;
    QHotkey *qhotkey_ = nullptr; // 普通模式走 RegisterHotKey 时才建
    Registration registration_ = Registration::None;
};

// 用户快捷键专用的低级键盘钩子：普通模式下只认走钩子那条路的快捷键，增强模式下认全部快捷键。和主窗口键盘浏览的钩子是两回事。
// 增强模式下有点按快捷键时还会挂一个低级鼠标钩子，点鼠标、滚滚轮都让正在跟踪的点按作废（Ctrl+滚轮不算 Ctrl 点按）；
// 鼠标钩子随快捷键增删自动装卸。
namespace HotkeyHook {

// 程序启动时装一次，必须先于键盘浏览钩子：低级钩子后装的先执行，浏览钩子排在前面，
// 主窗口显示时方向键、回车才会先归键盘浏览处理。
void install();

// 回调超时（主线程被 UAC 等待、COM 之类卡住）时 Windows 会悄悄摘掉钩子，句柄看着还在，所以定期卸掉重装（鼠标钩子一起）。
// 重装后它排到了浏览钩子前面，调用方要紧接着重装浏览钩子。
void reinstall();

// 锁屏、注销、会话断开、睡眠时调：这期间的松开消息到不了钩子，进行中的点按、等第二段、吞着的键都作废
void resetState();

// 键盘浏览钩子吞掉一次按下后调（它排在前面，这次按下快捷键钩子收不到）：增强模式下让正在跟踪的点按作废，
// 免得按住 RCtrl、按一下方向键、先松 RCtrl 被当成 RCtrl 点按
void noteSwallowedKeyDown(quint32 vk, bool extended, quint32 time);

} // namespace HotkeyHook

// 呼出主窗口的全局快捷键 + “把选中的文字存为新短语”的快捷键 + 每条短语自己的快捷键。
// 短语快捷键和列表行号一一对应（没设快捷键的行是 nullptr），所以任何增删改、拖动排序之后都要 rebuild。
class HotkeyRegistry : public QObject {
  public:
    using QObject::QObject;

    void setShowHotkey(GlobalHotkey *hotkey);
    GlobalHotkey *showHotkey() const;
    // “把选中的文字存为新短语”。没启用时对象也在，只是快捷键为空、没注册
    void setCaptureHotkey(GlobalHotkey *hotkey);
    GlobalHotkey *captureHotkey() const;

    void rebuildPhraseHotkeys(QListWidget &list);
    GlobalHotkey *phraseHotkeyAt(int row) const;
    void setPhraseHotkeysRegistered(bool registered);

    // 切换增强快捷键：全部注销、切换全局模式、按启动时的顺序（短语、呼出、存短语）全部重新注册
    void setEnhancedMode(bool enhanced);

    // 有没有别的短语已经用了这个快捷键（不查呼出快捷键）
    bool isUsedByPhrase(const QString &hotkey, const GlobalHotkey *except) const;
    // 全部快捷键（呼出、存短语、短语），跳过 excluded 里的和空的
    QVector<HotkeyUse> uses(std::initializer_list<const GlobalHotkey *> excluded) const;
    // 第 row 行短语给用户看的归属（短语“你好”），上次 rebuild 时记下的；没有快捷键的行是空串
    QString phraseOwner(int row) const;

    // 这个按键组合是不是某个走 RegisterHotKey 的全局快捷键（呼出、存短语、短语快捷键）
    bool isSystemHotkey(quint32 vk, bool ctrl, bool shift, bool alt, bool meta) const;
    // 键盘浏览钩子用：这次按下要不要让给用户快捷键。浏览钩子后装、先执行，它吞掉的键 RegisterHotKey 和快捷键钩子都收不到。
    // 普通模式就是 isSystemHotkey；增强模式问快捷键钩子的状态机会不会吞这个键，但第一段落在方向键、Home/End、回车上的
    // 不让（和普通模式下走钩子的那些一样，主窗口显示时归键盘浏览）。正在等第二段时命中第二段的一律让
    bool yieldsToHotkey(quint32 vk, bool extended, quint32 time) const;

  private:
    GlobalHotkey *showHotkey_ = nullptr;
    GlobalHotkey *captureHotkey_ = nullptr;
    QVector<GlobalHotkey *> phraseHotkeys_;
    QVector<QString> phraseNames_; // 和 phraseHotkeys_ 一一对应，校验时告诉用户和哪条短语冲突
};
