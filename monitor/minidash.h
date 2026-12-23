#pragma once

#include <QWidget>
#include <QLabel>
#include <QTimer>
#include <QElapsedTimer>
#include <QVector>
#include <QPair>
#include <QColor>
#include <QPointF>
#include <QPushButton>
#include <QFile>
#include <QTextStream>
#include <QStringList>
#include <QPointer>
#include <QThread>
#include "vescinterface.h"

class QTabBar;
class QStackedWidget;
class QHBoxLayout;
class QDoubleSpinBox;

// ---------------------------------------------------------------------------
// Biểu tượng cáp / jack USB có hoạt ảnh
// ---------------------------------------------------------------------------
class UsbIndicator : public QWidget
{
public:
    enum State { Scanning, Connected, Lost, Demo };

    explicit UsbIndicator(QWidget *parent = nullptr);
    void setState(State s) { mState = s; update(); }

protected:
    void paintEvent(QPaintEvent *) override;

private:
    State mState;
    double mPhase;
    QTimer mTimer;
};

// ---------------------------------------------------------------------------
// Đồng hồ cung tròn. Màu lấy theo "vai trò" (role) để đổi được nền sáng/tối.
// ---------------------------------------------------------------------------
class ArcGauge : public QWidget
{
public:
    ArcGauge(const QString &title, const QString &unit, double max, int decimals,
             int role, QWidget *parent = nullptr);
    void setTitle(const QString &t) { mTitle = t; update(); }
    void setUnit(const QString &u) { mUnit = u; update(); }
    void setValue(double v);
    void setBaseMax(double max);
    void resetScale();
    // true: vùng cuối thang chuyển đỏ
    void setHighIsBad(bool b) { mHighBad = b; }
    // role dùng khi giá trị âm (-1: giữ màu chính)
    void setNegativeRole(int role) { mNegRole = role; }
    void setSubText(const QString &s);
    // Vạch mốc trên cung (giá trị, role)
    void setMarks(const QVector<QPair<double, int> > &marks) { mMarks = marks; update(); }

protected:
    void paintEvent(QPaintEvent *) override;

private:
    QString mTitle;
    QString mUnit;
    QString mSub;
    double mBase;
    double mMax;
    double mTarget;
    double mShown;
    int mDec;
    int mRole;
    int mNegRole;
    bool mHighBad;
    QVector<QPair<double, int> > mMarks;
    QTimer mTimer;
};

// ---------------------------------------------------------------------------
// Đồ thị chạy realtime (cửa sổ thời gian trượt)
// ---------------------------------------------------------------------------
class ScopePlot : public QWidget
{
public:
    ScopePlot(const QString &title, const QString &unit, QWidget *parent = nullptr);
    void setTitle(const QString &t) { mTitle = t; update(); }
    void setUnit(const QString &u) { mUnit = u; update(); }
    void addSeries(const QString &name, int role);
    void addHLine(double value, int role, const QString &label);
    void clearHLines() { mHLines.clear(); update(); }
    void push(int series, double value);
    void clear();
    void setRange(double lo, double hi) { mFixed = true; mLo = lo; mHi = hi; }
    void setSampleDt(double dtSec) { mDt = dtSec; }
    void setLegendDecimals(int d) { mLegDec = d; }

protected:
    void paintEvent(QPaintEvent *) override;

private:
    struct Series {
        QString name;
        int role;
        QVector<double> data;
    };
    struct HLine {
        double value;
        int role;
        QString label;
    };

    QVector<Series> mSeries;
    QVector<HLine> mHLines;
    QString mTitle;
    QString mUnit;
    int mMaxPts;
    bool mFixed;
    double mLo;
    double mHi;
    double mDt;
    int mLegDec;
};

// ---------------------------------------------------------------------------
// Thanh đo ngang: màu theo vùng giá trị, có vạch ngưỡng kèm nhãn
// ---------------------------------------------------------------------------
class BarMeter : public QWidget
{
public:
    BarMeter(const QString &title, const QString &unit, double lo, double hi,
             int decimals = 1, QWidget *parent = nullptr);
    void setTitle(const QString &t) { mTitle = t; update(); }
    void setUnit(const QString &u) { mUnit = u; update(); }
    void setLimits(double lo, double hi) { mLo = lo; mHi = hi; update(); }
    void clearZones() { mZones.clear(); mMarks.clear(); update(); }
    void addZone(double from, double to, int role);
    void addMark(double value, const QString &label);
    void setValue(double v) { mTarget = v; }

protected:
    void paintEvent(QPaintEvent *) override;

private:
    struct Zone {
        double from;
        double to;
        int role;
    };
    struct Mark {
        double value;
        QString label;
    };

    QString mTitle;
    QString mUnit;
    double mLo;
    double mHi;
    int mDec;
    double mTarget;
    double mShown;
    QVector<Zone> mZones;
    QVector<Mark> mMarks;
    QTimer mTimer;
};

// ---------------------------------------------------------------------------
// Thanh giai đoạn điều khiển: NGHỈ > ĐỊNH VỊ > VÒNG HỞ > VÒNG KÍN
// ---------------------------------------------------------------------------
class StageBar : public QWidget
{
public:
    explicit StageBar(QWidget *parent = nullptr);
    void setStages(const QStringList &names, const QVector<int> &roles);
    void setCurrent(int idx);
    void setFault(bool f);
    QSize sizeHint() const override { return QSize(480, 34); }
    QSize minimumSizeHint() const override { return QSize(430, 34); }

protected:
    void paintEvent(QPaintEvent *) override;

private:
    QStringList mNames;
    QVector<int> mRoles;
    int mCur;
    bool mFault;
};

// ---------------------------------------------------------------------------
// Mặt đồng hồ góc điện rotor 0–360° (kim chỉ góc ước lượng θ̂ của bộ quan sát)
// ---------------------------------------------------------------------------
class RotorDial : public QWidget
{
public:
    explicit RotorDial(QWidget *parent = nullptr);
    void setAngle(double deg) { mAngle = deg; mValid = true; update(); }
    void clear() { mValid = false; update(); }
    QSize sizeHint() const override { return QSize(150, 150); }
    QSize minimumSizeHint() const override { return QSize(150, 150); }

protected:
    void paintEvent(QPaintEvent *) override;

private:
    double mAngle;
    bool mValid;
};

// ---------------------------------------------------------------------------
// Trang nội dung: GIÁM SÁT (khi chạy) và BẢO TRÌ (thông số motor, detect, log, demo)
// ---------------------------------------------------------------------------
class DashPage : public QWidget
{
    Q_OBJECT
public:
    explicit DashPage(VescInterface *vesc, QWidget *parent = nullptr);
    ~DashPage() override;
    // Đóng file log (gọi khi tắt app)
    void finish();

signals:
    void themeChanged();
    void languageChanged();

protected:
    void paintEvent(QPaintEvent *) override;
    void closeEvent(QCloseEvent *e) override;

private slots:
    void onValues(MC_VALUES v, unsigned int mask);
    void onTick();
    void onRecToggled(bool on);
    void onOpenFolder();
    void onChooseFolder();
    void onConfUpdated();
    void onRLReceived(double r, double l, double ldlq);
    void onDetectAllDone(int res);
    void onAck(QString ackType);
    void onDetectRL();
    void onDetectAll();
    void onReadConf();
    void onRestoreConf();
    void onEstop();
    void onDetTimeout();
    void onRotorPos(double pos);

private:
    enum Link { LinkScanning, LinkWaiting, LinkConnected, LinkLost, LinkDemo };
    enum Stage { StIdle, StAlign, StOpenLoop, StClosed, StHall, StObserver, StRunning };
    enum DetStage { DetIdle, DetBackup, DetRunning, DetReading, DetRestoring, DetRL };
    enum DetMsg {
        DetMsgReady = 0, DetMsgLost, DetMsgNoConn, DetMsgBackupFail, DetMsgRunning,
        DetMsgDone, DetMsgReading, DetMsgMeasRL, DetMsgRLFail, DetMsgRLOk,
        DetMsgBackingUp, DetMsgDetectDone, DetMsgReadXmlFail, DetMsgRestoring,
        DetMsgRestored, DetMsgEstop, DetMsgTimeout
    };

    // Thông số lấy từ cấu hình motor trong ESC (mcconf)
    struct Cfg {
        bool valid = false;
        QString readAt;
        int poles = 14;
        double lambda = 0.0;
        double r = 0.0;
        double l = 0.0;
        int sensorMode = 0;
        double iMax = 20.0;
        double iMin = -20.0;
        double inMax = 10.0;
        double inMin = -5.0;
        double tFetStart = 70.0;
        double tFetEnd = 90.0;
        double vMin = 28.0;      // pin 36 V (10S)
        double vMax = 45.0;
        double cutStart = 33.0;  // 3,3 V/cell
        double cutEnd = 30.0;    // 3,0 V/cell
        double tLock = 0.0;
        double tRamp = 0.1;
        double tConst = 0.05;
        double hyst = 0.1;
        double olRpm = 1500.0;
        double olRpmLow = 0.0;
        double slErpm = 2500.0;
    };

    // Dựng giao diện
    QWidget *buildMonitorPage();
    QWidget *buildMaintPage();
    QHBoxLayout *buildFooter();
    void applyTheme();
    void applyLanguage();

    // Cấu hình và đại lượng suy ra
    void loadCfgFromEsc();
    void setDemoCfg();
    void applyCfgToUi();
    void updateHeaderInfo();
    double polePairs() const;
    double rpmFromErpm(double erpm) const;
    int battNominal() const;
    double ratedCurrent() const;
    double thermalFactor(double tFet) const;

    // Kết nối và xử lý số liệu
    void startPortScan();
    void onPortScanDone(const QStringList &escPorts, const QStringList &otherPorts);
    void setLink(Link l);
    void updateLinkUi();
    void applyValues(const MC_VALUES &v);
    void refreshLiveSubText();
    void refreshThermVoltUi();
    void refreshFaultUi();
    void resetDisplay();
    void resetStats();
    void resetSession();
    void demoTick();
    void setFault(int level, const QString &text);
    void addEvent(const QString &text, int level);
    void updateStage(const MC_VALUES &v);
    void setStageUi();
    void updateProtection(const MC_VALUES &v);

    // Ghi log
    void startLog();
    void stopLog();
    void logSample(const MC_VALUES &v, double rpm, double iabs);
    void updateLogInfo();

    // Thiết lập motor
    void fillConfig();
    void setDetStatus(const QString &text, int role);
    void setDetMsg(DetMsg msg, int role, int arg = 0);
    void refreshRLUi();
    void setDetBusy(bool busy);

    // Vị trí rotor
    void setRotorPos(bool on);

    VescInterface *mVesc;
    QTimer *mTimer;
    QElapsedTimer mClock;
    qint64 mLastDataMs;
    double mRateHz;
    Link mLink;
    bool mWasConnected;        // đã từng nhận số liệu thật từ ESC (không phải chỉ mở được cổng)
    bool mScanBusy;            // đang liệt kê cổng ở luồng nền
    qint64 mScanNextMs;        // thời điểm được dò lại
    int mScanTry;              // luân phiên khi có nhiều cổng mang mã USB của ESC
    QPointer<QThread> mScanThread;
    QString mScanNote;         // ghi chú khi có cổng COM nhưng không phải của ESC
    QStringList mOtherPorts;
    double mDemoT;
    double mDemoErpm;
    double mDemoTheta; // góc điện giả lập cho DEMO (độ)
    bool mPosOn;       // đang hiển thị vị trí rotor
    int mFaultLevel;
    QString mFaultText;

    Cfg mCfg;          // đang dùng để hiển thị
    Cfg mCfgEsc;       // đọc từ ESC
    bool mCfgRequested;
    qint64 mCfgReqMs;
    int mCfgTries;

    // Số liệu tức thời
    double mMaxRpmSeen;

    // Giai đoạn điều khiển (suy ra từ dòng, tốc độ và thời gian cài đặt)
    Stage mStage;
    qint64 mStageT0;
    qint64 mQuietSinceMs;
    qint64 mSlowSinceMs;
    bool mStageFault;

    // Bảo vệ (thống kê ghi vào file tổng kết của log)
    int mLastFault;
    QString mCurFaultRaw;
    int mThermLevel;
    int mVoltLevel;
    bool mHasLive;
    MC_VALUES mLastVal;
    bool mHasLastFaultEvt;
    QString mLastFaultEvtTime;
    int mLastFaultEvtCode;
    QString mLastFaultEvtRaw;
    double mLastFaultEvtV;
    double mLastFaultEvtI;
    double mLastFaultEvtT;
    double mMaxTempFet;
    double mMinVin;
    double mMaxVin;
    int mFaultCount;
    int mOtCount;
    int mVoltCount;
    QStringList mEvents;

    // Log
    QFile mLogFile;
    QTextStream mLogStream;
    QString mLogPath;
    QElapsedTimer mLogClock;
    qint64 mLogRows;
    bool mRecAuto;
    bool mLogIsDemo;
    int mLogInfoState;   // 0=folder, 1=recording, 2=saved, 3=openFail
    QString mLogInfoName;
    qint64 mLogInfoRows;

    // Thiết lập motor (detect)
    DetStage mDetStage;
    DetMsg mDetMsg;
    int mDetMsgRole;
    int mDetMsgArg;
    int mRLState;        // 0=none, 1=measuring, 2=failed, 3=ok
    double mLastR;
    double mLastL;
    QString mBackupPath;
    QTimer *mDetTimer;

    // Giao diện chung
    UsbIndicator *mUsb;
    QLabel *mStatus;
    QLabel *mSub;
    QLabel *mInfo;
    QLabel *mFault;
    QLabel *mLogInfo;
    QPushButton *mLangBtn;
    QPushButton *mThemeBtn;
    QPushButton *mEstopBtn;
    QPushButton *mRecBtn;
    QTabBar *mTabBar;
    QStackedWidget *mStack;
    StageBar *mStageBar;

    // Trang GIÁM SÁT
    ArcGauge *mGRpm;
    ArcGauge *mGIph;
    ArcGauge *mGP;
    ScopePlot *mPlotRpm;
    ScopePlot *mPlotI;
    BarMeter *mTFet;
    BarMeter *mVBar;
    QLabel *mThermState;
    QLabel *mVoltState;
    QLabel *mThermInfo;
    QLabel *mVoltInfo;
    QLabel *mLastFaultL;

    // Trang BẢO TRÌ
    QLabel *mCfgPoles;
    QLabel *mCfgR;
    QLabel *mCfgL;
    QLabel *mCfgLambda;
    QLabel *mCfgSensor;
    QLabel *mCfgLock;
    QLabel *mCfgRamp;
    QLabel *mCfgOl;
    QLabel *mCfgOlRpm;
    QLabel *mCfgImax;
    QLabel *mCfgIin;
    QLabel *mCfgTemp;
    QLabel *mCfgVolt;
    QLabel *mCfgCut;
    QLabel *mCfgSrc;
    QLabel *mRLres;
    QLabel *mDetStatus;
    QLabel *mSetInfo;
    QPushButton *mBtnRead;
    QPushButton *mBtnRL;
    QPushButton *mBtnAll;
    QPushButton *mBtnRestore;
    QPushButton *mOpenBtn;
    QPushButton *mFolderBtn;
    QPushButton *mDemoBtn;
    QPushButton *mBtnPos;
    RotorDial *mDial;
    QDoubleSpinBox *mSpLoss;
    QDoubleSpinBox *mSpIinMin;
    QDoubleSpinBox *mSpIinMax;
    QDoubleSpinBox *mSpOpenRpm;
    QDoubleSpinBox *mSpSlErpm;
};

// ---------------------------------------------------------------------------
// Cửa sổ chính: tự co giãn toàn bộ giao diện cho vừa khít cửa sổ / màn hình
// ---------------------------------------------------------------------------
class QGraphicsView;
class QGraphicsScene;
class QGraphicsProxyWidget;

class MiniDash : public QWidget
{
public:
    explicit MiniDash(VescInterface *vesc, QWidget *parent = nullptr);
    ~MiniDash() override;

protected:
    void resizeEvent(QResizeEvent *e) override;
    void closeEvent(QCloseEvent *e) override;
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    void relayout();

    QGraphicsView *mView;
    QGraphicsScene *mScene;
    DashPage *mPage;
    QGraphicsProxyWidget *mProxy;
    QSize mLastNeed;
};
