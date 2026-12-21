// backend.h: the bridge between the QML settings window and the engine + store.
//
// QML reads and writes simple settings through `S` (a SettingsMap: one property per Config
// field, so a binding wakes only when its own field changes) and everything else through
// `App` (Backend). Writes land in g_cfg / g_maps under g_mutex at once (the engine picks
// them up on its next event), and are saved to disk coalesced, on a worker thread.
#pragma once
#include <QUrl>
#include <QAbstractListModel>
#include <QObject>
#include <QQmlPropertyMap>
#include <QStringList>
#include <QTimer>
#include <QVariantMap>
#include <algorithm>
#include <atomic>
#include <memory>
#include <string>
#include "engine.h"

class Backend;

class SettingsMap : public QQmlPropertyMap {
    Q_OBJECT
public:
    explicit SettingsMap(Backend* b);
    void refresh();                                    // re-read g_cfg; notifies only fields that changed
    void set(const QString& key, int v) { insert(key, updateValue(key, v)); }   // a write from C++ (tray)
protected:
    QVariant updateValue(const QString& key, const QVariant& input) override;
private:
    Backend* b_;
};

// The Buttons table: one header row per registered button, then one row per trigger that
// does something (Click always), then an "add" row. Value edits emit dataChanged for that
// row only; adding or removing triggers rebuilds the (tiny) row list.
class ButtonsModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int buttonCount READ buttonCount NOTIFY structureChanged)
public:
    enum Roles { KindRole = Qt::UserRole + 1, MapRole, SlotRole, TitleRole, ValueRole, ValueTextRole,
                 ListRole, DetailRole, NeedsKeyRole, NeedsTextRole, TextRole, FirstRole, LastRole, RepeatRole };
    explicit ButtonsModel(Backend* b);
    int rowCount(const QModelIndex& = {}) const override { return (int)rows_.size(); }
    QVariant data(const QModelIndex& idx, int role) const override;
    QHash<int, QByteArray> roleNames() const override;
    int buttonCount() const;

    Q_INVOKABLE QVariantList addableTriggers(int map) const;   // [{slot, title}]
    Q_INVOKABLE void addTrigger(int map, int slot);
    Q_INVOKABLE void removeTrigger(int map, int slot);
    Q_INVOKABLE void setValue(int map, int slot, int value);
    Q_INVOKABLE void setKey(int map, int slot, int packed);
    Q_INVOKABLE void setText(int map, int slot, const QString& text);
    Q_INVOKABLE void removeButton(int map);
    Q_INVOKABLE void renameButton(int map, const QString& name);
    Q_INVOKABLE QString buttonName(int map) const;
    Q_INVOKABLE QVariantMap buttonOptions(int map) const;      // holdDly, dblSpd, rep
    Q_INVOKABLE void setButtonOption(int map, const QString& key, int value);
    Q_INVOKABLE void restoreDefaults();

    void rebuild();
    Q_INVOKABLE void addCaptured(int code);                     // button | mods<<4 | with<<8
    // A press the "+" field received from the window although the engine should have taken
    // it first (Qt::MouseButton and Qt::KeyboardModifiers as QML reports them).
    Q_INVOKABLE void addFromWindow(int qtButton, int qtMods, bool missed);
signals:
    void structureChanged();
    void message(const QString& text);
private:
    struct Row { int kind; int map; int slot; };               // kind 0 header · 1 trigger · 2 add
    std::vector<Row> rows_;
    Backend* b_;
    void applyRows(std::vector<Row> rows, int mapShift);
    void changedRow(int map, int slot);
    // The gesture being performed in the "+" field: the press, how many clicks so far, and
    // whether it is still down. Clicks wait out the double-click window; a long press is
    // Press and Hold; travel or the wheel while down is Click and Drag / Click and Scroll.
    int capCode_ = 0, capClicks_ = 0; bool capDown_ = false;
    QTimer capClickTimer_, capHoldTimer_;
    void capCommit(int code, int slot);
};

class AppsModel : public QAbstractListModel {
    Q_OBJECT
public:
    enum Roles { PatternRole = Qt::UserRole + 1, ModeRole, ModeTextRole, KindRole };
    explicit AppsModel(Backend* b) : b_(b) {}
    int rowCount(const QModelIndex& = {}) const override;
    QVariant data(const QModelIndex& idx, int role) const override;
    QHash<int, QByteArray> roleNames() const override;
    Q_INVOKABLE QStringList modeChoices() const;               // kExclModes, then "Use <profile>", then whole notch and smooth
    Q_INVOKABLE void setMode(int row, int choice);
    Q_INVOKABLE void remove(int row);
    Q_INVOKABLE QString add(const QString& pattern, int mode = 0);   // "" or why not
    void reset();
    void resetIfChanged();                                     // only when the list or the profile names changed
private:
    Backend* b_;
    std::wstring shown_;                                       // what the rows were built from
    std::wstring signature() const;
    int choiceFor(int mode, int profId) const;
};

class Backend : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString platform READ platform CONSTANT)
    Q_PROPERTY(QString version READ version CONSTANT)
    Q_PROPERTY(QVariantMap caps READ caps CONSTANT)
    Q_PROPERTY(bool isMac READ isMac CONSTANT)
    Q_PROPERTY(bool dark READ dark NOTIFY darkChanged)
    Q_PROPERTY(QString engineError READ engineError NOTIFY engineErrorChanged)
    // {text, command, canFix, relogin}: the engine runs but can't do its job (engine.h).
    Q_PROPERTY(QVariantMap engineProblem READ engineProblem NOTIFY engineProblemChanged)
    Q_PROPERTY(bool fixingAccess READ fixingAccess NOTIFY fixingAccessChanged)
    Q_PROPERTY(QStringList profiles READ profiles NOTIFY profilesChanged)
    Q_PROPERTY(int editProfile READ editProfile WRITE setEditProfile NOTIFY editProfileChanged)
    Q_PROPERTY(int activeProfile READ activeProfile NOTIFY profilesChanged)
    Q_PROPERTY(QString cursorTheme READ cursorTheme WRITE setCursorTheme NOTIFY cursorThemeChanged)
    Q_PROPERTY(int cursorThemesRevision READ cursorThemesRevision NOTIFY cursorThemesListChanged)
    // What smooly is doing to make the chosen cursor theme ready ("Drawing Onyx…",
    // "Downloading Amber… 40 %"); empty when nothing.
    Q_PROPERTY(QString pendingTheme READ pendingTheme NOTIFY pendingThemeChanged)
    Q_PROPERTY(QString cursorWork READ cursorWork NOTIFY cursorWorkChanged)
    Q_PROPERTY(QString frontApp READ frontApp NOTIFY frontAppChanged)
    Q_PROPERTY(bool capturing READ capturing WRITE setCapturing NOTIFY capturingChanged)
    // Height of the macOS title bar the toolbar is drawn under (0 where there is a separate one).
    Q_PROPERTY(int titleBarInset READ titleBarInset NOTIFY titleBarInsetChanged)
    Q_PROPERTY(int lastSeen READ lastSeen NOTIFY seen)
    Q_PROPERTY(QObject* buttons READ buttons CONSTANT)
    Q_PROPERTY(QObject* apps READ apps CONSTANT)
public:
    explicit Backend(QObject* parent = nullptr);
    ~Backend() override;

    bool startEngine();
    void stopEngine();
    smooly::Engine* engine() const { return engine_.get(); }
    SettingsMap* settings() const { return settings_; }

    QString platform() const;
    QString version() const;
    QVariantMap caps() const;
    bool supportsWholeNotches() const { return caps_.value("wholeNotch").toBool(); }
    bool isMac() const;
    bool dark() const;
    QString engineError() const;
    QVariantMap engineProblem() const;
    bool fixingAccess() const { return fixing_; }
    // What the tray shows: the start error, else the problem, else "".
    QString trouble() const { return !engineError_.isEmpty() ? engineError_ : problem_.value("text").toString(); }
    QStringList profiles() const;
    int editProfile() const;
    void setEditProfile(int k);
    int activeProfile() const;
    QString cursorTheme() const;
    void setCursorTheme(const QString& t);
    QString frontApp() const { return frontApp_; }            // the key Apps rules match
    QString frontAppName() const { return frontAppName_; }    // what the tray menu shows
    bool capturing() const { return capturing_; }
    void setCapturing(bool on);
    // The "+" field's place on screen (global coordinates), so the engine captures only
    // presses inside it.
    Q_INVOKABLE void setCaptureRect(qreal x, qreal y, qreal w, qreal h);
    int lastSeen() const { return lastSeen_; }
    int titleBarInset() const { return titleBarInset_; }
    void setTitleBarInset(int px) { if (px != titleBarInset_) { titleBarInset_ = px; emit titleBarInsetChanged(); } }
    QObject* buttons() const { return buttons_; }
    QObject* apps() const { return apps_; }

    Q_INVOKABLE QStringList choices(const QString& key) const;
    QString actionLabel(int action) const;   // a kButtonActions entry, in this platform's words
    QString scrollLabel(int action) const;   // kScrollActions
    QString dragLabel(int action) const;     // kDragActions
    QString platformWords(const QString& s) const;
    Q_INVOKABLE QStringList cursorThemes() const;
    Q_INVOKABLE QStringList cursorThemeLabels(const QStringList& themes) const;
    // Copy a cursor pack folder the user picks (Windows .cur/.ani, or an svg theme) into
    // their own themes folder, then switch to it. Returns at once; the copy runs off the GUI thread.
    Q_INVOKABLE void addCursorPack();
    int cursorThemesRevision() const { return themesRev_; }
    QString pendingTheme() const { return pendingTheme_; }
    QString cursorWork() const { return cursorWork_; }
    Q_INVOKABLE QVariantList mice() const;                     // [{name, id, grabbed}]
    Q_INVOKABLE QStringList runningApps() const;
    Q_INVOKABLE QString status() const;
    Q_INVOKABLE QString engineDetails() const;
    Q_INVOKABLE QString diagnostics() const;
    Q_INVOKABLE QString keyLabel(int packed) const;
    Q_INVOKABLE int packKey(int qtKey, int qtModifiers, quint32 nativeVirtualKey) const;
    Q_INVOKABLE bool isModifierKey(int qtKey) const;
    Q_INVOKABLE bool createProfile(const QString& name);
    Q_INVOKABLE void renameProfile(const QString& name);
    Q_INVOKABLE void deleteProfile();
    Q_INVOKABLE void pinProfile(int k);                        // -1 = follow the Apps list
    Q_INVOKABLE int pinnedProfile() const;
    Q_INVOKABLE QString exportSettings(const QUrl& file);      // "" = ok, else an error
    Q_INVOKABLE QString importSettings(const QUrl& file);
    Q_INVOKABLE QString resetAllSettings();                     // "" = ok, else an error
    // The system's own save / open panel for a settings backup; an empty URL = cancelled.
    Q_INVOKABLE QUrl pickSettingsFile(bool saving);
    Q_INVOKABLE void openUrl(const QString& url);
    Q_INVOKABLE void checkForUpdates();
    Q_INVOKABLE void setStartup(bool on);
    Q_INVOKABLE bool retryEngine();
    Q_INVOKABLE void fixAccess();                               // Linux: run the problem's fix through pkexec
    Q_INVOKABLE void copyText(const QString& text);
    Q_INVOKABLE void setWindowInFront(bool front);
    Q_INVOKABLE void previewPointerSpeed(int v);

    // Called by SettingsMap / models after they changed g_cfg / g_maps.
    void touched(bool structural = false);
    void buttonsTouched();
    void suggestionClicked(const QString& shown);   // `shown`: the tray message that was clicked

signals:
    void engineErrorChanged();
    void engineProblemChanged();
    void fixingAccessChanged();
    void profilesChanged();
    void editProfileChanged();
    void cursorThemeChanged();
    void cursorThemesListChanged();
    void cursorWorkChanged();
    void pendingThemeChanged();
    void frontAppChanged();
    void capturingChanged();
    void titleBarInsetChanged();
    void seen();
    void notify(const QString& text);                          // the tray shows it
    void showSettingsRequested();
    void masterChanged();
    void devicesChanged();
    void darkChanged();
    void languageChanged();                                    // Config::lang changed (main.cpp applies it)

private:
    void applyCursors();          // Linux: build and switch to the chosen theme when it changed
    QString cursorsApplied_;      // theme|size last handed to cursors::apply
    int themesRev_ = 0;           // bumped when a pack is added, so QML re-reads the theme list
    // Windows: draw or download a theme in the cache (cursorcache.h), then select it (a
    // pick) or apply it again (the theme in use, at start). A newer call cancels an older one.
    void prepareTheme(const QString& theme, bool select);
    void setCursorWork(const QString& w) { if (w != cursorWork_) { cursorWork_ = w; emit cursorWorkChanged(); } }
    void setPendingTheme(const QString& t) {
        if (pendingTheme_ != t) { pendingTheme_ = t; emit pendingThemeChanged(); }
    }
    QString pendingTheme_;
    bool cursorsStarted_ = false;
    QString cursorWork_;
    std::shared_ptr<std::atomic<int>> cursorGen_ = std::make_shared<std::atomic<int>>(0);

    std::unique_ptr<smooly::Engine> engine_;
    SettingsMap* settings_ = nullptr;
    ButtonsModel* buttons_ = nullptr;
    AppsModel* apps_ = nullptr;
    QVariantMap caps_;
    QString engineError_, frontApp_, frontAppName_;
    bool capturing_ = false;
    int lastSeen_ = 0;
    int titleBarInset_ = 0;
    QTimer saveTimer_;
    // While the engine can't start: try again every 2 s (granting access needs no click).
    // macOS: also every 3 s while running, to notice Accessibility being switched off.
    QTimer healthTimer_;
    QVariantMap problem_;
    QString problemScript_;
    bool fixing_ = false;
    void setEngineError(const QString& e);
    void refreshProblem();
    void syncHealth();
    std::wstring suggestPattern_; int suggestMode_ = 0; QString suggestText_;
    void saveNow();
    void onEngineSettingsChanged();
};
