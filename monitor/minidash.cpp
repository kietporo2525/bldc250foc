#include "minidash.h"

#include <QPainter>
#include <QPainterPath>
#include <QLinearGradient>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGridLayout>
#include <QFrame>
#include <QFontMetrics>
#include <QCloseEvent>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>
#include <QDesktopServices>
#include <QUrl>
#include <QSignalBlocker>
#include <QPixmap>
#include <QPolygonF>
#include <QIcon>
#include <QGuiApplication>
#include <QCoreApplication>
#include <QGraphicsView>
#include <QGraphicsScene>
#include <QGraphicsProxyWidget>
#include <QFileDialog>
#include <QSettings>
#include <QResizeEvent>
#include <QTabBar>
#include <QStackedWidget>
#include <QDoubleSpinBox>
#include <QAbstractSpinBox>
#include <QComboBox>
#include <QMessageBox>
#include <QSerialPortInfo>
#include <cmath>
#include <memory>

namespace {

const double kPI = 3.14159265358979323846;

// ---- Vận hành app ----
const int kPollMs = 50;              // chu kỳ hỏi số liệu ESC (50 ms = 20 Hz)
const int kScanMs = 1000;            // chu kỳ dò cổng USB khi chưa kết nối
const bool kAutoLog = true;          // tự ghi log khi có kết nối thật

// Cổng COM ảo của ESC: USB CDC của firmware VESC (VID 0483, PID 5740, xem comm_usb_serial.c).
// Chỉ mở cổng mang đúng mã này. Không thử cổng của thiết bị khác (Bluetooth, modem...):
// mở các cổng đó có thể treo nhiều giây, và thiết bị dội lại lệnh sẽ bị nhận nhầm là ESC.
// Hàm chạy ở luồng nền vì liệt kê cổng trên Windows có thể chậm.
struct PortScan {
    QStringList esc;      // đường dẫn hệ thống của cổng ESC
    QStringList others;   // tên các cổng khác (chỉ để báo, không mở)
};

PortScan findEscPorts()
{
    PortScan r;
    const QList<QSerialPortInfo> all = QSerialPortInfo::availablePorts();
    for (const QSerialPortInfo &p : all) {
        if (p.hasVendorIdentifier() && p.vendorIdentifier() == 0x0483
                && p.hasProductIdentifier() && p.productIdentifier() == 0x5740) {
            r.esc << p.systemLocation();
        } else {
            r.others << p.portName();
        }
    }
    return r;
}

// ---- Thông số theo đề cương PL6 (không có trong cấu hình ESC) ----
const double kRatedPowerW = 250.0;   // công suất định mức
const int kBattNominalV = 36;        // pin Li-ion 36 V (10S)
const double kRatedI = 7.0;          // dòng pin định mức 250 W / 36 V (mục 3.1)
const double kFetTempTarget = 80.0;  // nhiệt MOSFET mục tiêu khi chạy định mức

// ---- Nhận biết giai đoạn khởi động ----
const double kIdleErpm = 60.0;       // ERPM: dưới mức này coi là đứng yên
const double kStartTrigA = 1.5;      // A: dòng vượt mức này coi là bắt đầu cấp dòng
const double kKeepA = 0.3;           // A: dòng dưới mức này coi là không còn cấp dòng
const double kNtcMin = -30.0;        // °C: dưới mức này coi cảm biến NTC hở mạch
const double kNtcMax = 150.0;        // °C: trên mức này coi cảm biến NTC chập mạch

// ===========================================================================
// Bảng màu sáng / tối
// ===========================================================================
enum Role { RText = 0, RDim, RCyan, RBlue, RGreen, ROrange, RRed, RPurple, RYellow, RFaint };

struct Theme {
    bool dark;
    QColor bgTop, bgBottom, gridLine, panel, field, border, track, tick, axis;
    QColor text, dim, faint;
    QColor cyan, blue, green, orange, red, purple, yellow;
};

Theme makeDarkTheme()
{
    Theme t;
    t.dark = true;
    t.bgTop = QColor(7, 11, 17);
    t.bgBottom = QColor(13, 20, 30);
    t.gridLine = QColor(255, 255, 255, 9);
    t.panel = QColor(14, 20, 28);
    t.field = QColor(10, 15, 22);
    t.border = QColor(34, 46, 60);
    t.track = QColor(34, 44, 56);
    t.tick = QColor(70, 84, 100);
    t.axis = QColor(90, 110, 130);
    t.text = QColor(230, 241, 255);
    t.dim = QColor(138, 160, 184);
    t.faint = QColor(61, 75, 92);
    t.cyan = QColor(0, 229, 255);
    t.blue = QColor(64, 156, 255);
    t.green = QColor(0, 230, 118);
    t.orange = QColor(255, 171, 0);
    t.red = QColor(255, 82, 82);
    t.purple = QColor(179, 136, 255);
    t.yellow = QColor(255, 214, 0);
    return t;
}

Theme makeLightTheme()
{
    Theme t;
    t.dark = false;
    t.bgTop = QColor(247, 249, 252);
    t.bgBottom = QColor(234, 239, 245);
    t.gridLine = QColor(0, 0, 0, 10);
    t.panel = QColor(255, 255, 255);
    t.field = QColor(248, 250, 252);
    t.border = QColor(200, 209, 220);
    t.track = QColor(225, 231, 238);
    t.tick = QColor(170, 180, 192);
    t.axis = QColor(120, 132, 146);
    t.text = QColor(18, 26, 36);
    t.dim = QColor(84, 98, 116);
    t.faint = QColor(184, 193, 204);
    t.cyan = QColor(0, 131, 143);
    t.blue = QColor(21, 101, 192);
    t.green = QColor(46, 125, 50);
    t.orange = QColor(230, 81, 0);
    t.red = QColor(198, 40, 40);
    t.purple = QColor(106, 27, 154);
    t.yellow = QColor(170, 120, 0);
    return t;
}

Theme gTheme = makeDarkTheme();
bool gLangEn = false;

QString trT(const char *vi, const char *en)
{
    return QString::fromUtf8(gLangEn ? en : vi);
}

void bindTipTr(QWidget *w, const char *vi, const char *en)
{
    w->setProperty("trTipVi", QString::fromUtf8(vi));
    w->setProperty("trTipEn", QString::fromUtf8(en));
    w->setToolTip(trT(vi, en));
}

const Theme &th()
{
    return gTheme;
}

QColor rc(int role)
{
    const Theme &t = th();
    switch (role) {
    case RDim: return t.dim;
    case RCyan: return t.cyan;
    case RBlue: return t.blue;
    case RGreen: return t.green;
    case ROrange: return t.orange;
    case RRed: return t.red;
    case RPurple: return t.purple;
    case RYellow: return t.yellow;
    case RFaint: return t.faint;
    default: return t.text;
    }
}

QColor withAlpha(QColor c, int a)
{
    c.setAlpha(a);
    return c;
}

// ===========================================================================
// Cài đặt lưu trên máy
// ===========================================================================
QSettings *newSettings()
{
    return new QSettings("ESC_Monitor", "ESC_Monitor");
}

QVariant settingValue(const QString &key, const QVariant &def)
{
    QSettings *st = newSettings();
    const QVariant v = st->value(key, def);
    delete st;
    return v;
}

void setSettingValue(const QString &key, const QVariant &v)
{
    QSettings *st = newSettings();
    st->setValue(key, v);
    delete st;
}

// ===========================================================================
// Font, nhãn, nút, khung
// ===========================================================================
QFont uiFont(int pt, bool bold = false, double spacing = 0.0)
{
    QFont f("Roboto", pt);
    f.setBold(bold);
    if (spacing > 0.0) {
        f.setLetterSpacing(QFont::AbsoluteSpacing, spacing);
    }
    return f;
}

QFont monoFont(int pt, bool bold = true)
{
    QFont f("Roboto Mono", pt);
    f.setStyleHint(QFont::Monospace);
    f.setBold(bold);
    return f;
}

void styleLabel(QLabel *l, int role)
{
    l->setProperty("role", role);
    l->setStyleSheet(QString("color: %1; background: transparent;").arg(rc(role).name()));
}

QLabel *mkLabel(const QString &text, const QFont &font, int role)
{
    QLabel *l = new QLabel(text);
    l->setFont(font);
    styleLabel(l, role);
    return l;
}

QLabel *mkTrLabel(const char *vi, const char *en, const QFont &font, int role)
{
    QLabel *l = mkLabel(trT(vi, en), font, role);
    l->setProperty("trVi", QString::fromUtf8(vi));
    l->setProperty("trEn", QString::fromUtf8(en));
    return l;
}

void setBadge(QLabel *l, const QString &text, int role)
{
    const QColor c = rc(role);
    l->setText(text);
    l->setProperty("badgeRole", role);
    l->setStyleSheet(
        QString("color: %1; background: rgba(%2,%3,%4,%5);"
                " border: 1px solid rgba(%2,%3,%4,120);"
                " border-radius: 8px; padding: 6px 10px;")
            .arg(c.name()).arg(c.red()).arg(c.green()).arg(c.blue()).arg(th().dark ? 28 : 22));
}

void restyleLabel(QLabel *l)
{
    const QVariant b = l->property("badgeRole");
    if (b.isValid()) {
        setBadge(l, l->text(), b.toInt());
        return;
    }
    const QVariant r = l->property("role");
    if (r.isValid()) {
        styleLabel(l, r.toInt());
    }
}

enum BtnKind { BtnBase = 0, BtnAccent, BtnDanger, BtnRec, BtnToggle };

QString btnCss(int kind)
{
    const Theme &t = th();
    const QString base = QString(
        "QPushButton { background: transparent; color: %1; border: 1px solid %2;"
        " border-radius: 6px; padding: 6px 12px; }"
        "QPushButton:hover { border-color: %3; color: %3; }"
        "QPushButton:disabled { color: %4; border-color: %4; }")
        .arg(t.dim.name(), t.border.name(), t.cyan.name(), t.faint.name());

    if (kind == BtnAccent || kind == BtnDanger) {
        const QColor c = (kind == BtnAccent) ? t.cyan : t.red;
        return QString(
            "QPushButton { background: transparent; color: %1; border: 1px solid %1;"
            " border-radius: 6px; padding: 6px 12px; font-weight: bold; }"
            "QPushButton:hover { background: %1; color: %2; }"
            "QPushButton:disabled { color: %3; border-color: %3; }")
            .arg(c.name(), t.panel.name(), t.faint.name());
    }
    if (kind == BtnRec) {
        return base + QString("QPushButton:checked { background: %1; color: %2; border-color: %1; }")
                .arg(t.red.name(), t.panel.name());
    }
    if (kind == BtnToggle) {
        return base + QString("QPushButton:checked { background: %1; color: %2; border-color: %1; }")
                .arg(t.cyan.name(), t.panel.name());
    }
    return base;
}

QPushButton *mkButton(const QString &text, int kind, bool checkable = false)
{
    QPushButton *b = new QPushButton(text);
    b->setCheckable(checkable);
    b->setCursor(Qt::PointingHandCursor);
    b->setFont(uiFont(8, true, 1));
    b->setProperty("btnKind", kind);
    b->setStyleSheet(btnCss(kind));
    return b;
}

void bindBtnTr(QPushButton *b, const char *vi, const char *en)
{
    b->setProperty("trVi", QString::fromUtf8(vi));
    b->setProperty("trEn", QString::fromUtf8(en));
    b->setText(trT(vi, en));
}

QString panelCss()
{
    const Theme &t = th();
    return QString("QFrame#panel { background: %1; border: 1px solid %2; border-radius: 12px; }")
            .arg(t.panel.name(), t.border.name());
}

QFrame *mkPanel()
{
    QFrame *f = new QFrame;
    f->setObjectName("panel");
    f->setStyleSheet(panelCss());
    return f;
}

QString tabCss()
{
    const Theme &t = th();
    return QString(
        "QTabBar { background: transparent; }"
        "QTabBar::tab { background: transparent; color: %1; border: 1px solid %2;"
        " border-radius: 8px; padding: 7px 14px; margin-right: 6px; font-weight: bold; font-size: 12px; }"
        "QTabBar::tab:hover { border-color: %3; color: %3; }"
        "QTabBar::tab:selected { background: %3; color: %4; border-color: %3; }")
        .arg(t.dim.name(), t.border.name(), t.cyan.name(), t.panel.name());
}

QString fieldCss()
{
    const Theme &t = th();
    return QString(
        "QDoubleSpinBox, QComboBox { background: %1; color: %2; border: 1px solid %3;"
        " border-radius: 6px; padding: 3px 6px; }"
        "QDoubleSpinBox:disabled, QComboBox:disabled { color: %4; }"
        "QComboBox QAbstractItemView { background: %5; color: %2;"
        " selection-background-color: %6; selection-color: %5; }")
        .arg(t.field.name(), t.text.name(), t.border.name(), t.faint.name(),
             t.panel.name(), t.cyan.name());
}

// ===========================================================================
// Thư mục log
// ===========================================================================
const QString kLogFolderName("ESC_Logs");
const QString kLogPrefix("esc_log_");

QString defaultLogDir()
{
    return QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)
            + "/" + kLogFolderName;
}

QString logDir()
{
    QString d = settingValue("logDir", defaultLogDir()).toString();
    if (!QDir().mkpath(d)) {
        d = defaultLogDir();
        QDir().mkpath(d);
    }
    return d;
}

QString elideLeft(const QString &t, int n)
{
    return t.length() > n ? QString("...") + t.right(n - 3) : t;
}

QString folderText()
{
    return trT("Thư mục log: ", "Log folder: ") + elideLeft(QDir::toNativeSeparators(logDir()), 34);
}

QString fmtDuration(qint64 sec)
{
    return QString("%1:%2:%3")
            .arg(sec / 3600, 2, 10, QChar('0'))
            .arg((sec / 60) % 60, 2, 10, QChar('0'))
            .arg(sec % 60, 2, 10, QChar('0'));
}

// Số có dấu phẩy thập phân kiểu Việt Nam (hoặc dấu chấm khi chọn tiếng Anh)
QString vn(double x, int dec)
{
    const QString s = QString::number(x, 'f', dec);
    return gLangEn ? s : QString(s).replace('.', ',');
}

// Làm tròn lên thành số "đẹp" (1, 2, 2.5, 5 x 10^n)
double niceCeil(double x)
{
    if (x <= 0.0) {
        return 1.0;
    }
    const double e = std::pow(10.0, std::floor(std::log10(x)));
    const double m = x / e;
    double n = 10.0;
    if (m <= 1.0) {
        n = 1.0;
    } else if (m <= 2.0) {
        n = 2.0;
    } else if (m <= 2.5) {
        n = 2.5;
    } else if (m <= 5.0) {
        n = 5.0;
    }
    return n * e;
}

// Logo: ưu tiên ":/mylogo.png" (nhúng vào exe), sau đó "logo.png" cạnh file exe
QPixmap loadLogo(int sizePx)
{
    const qreal dpr = qGuiApp->devicePixelRatio() * 2.0;
    const int px = int(sizePx * dpr);

    QPixmap src;
    const QStringList candidates = {
        ":/mylogo.png",
        QCoreApplication::applicationDirPath() + "/logo.png"
    };
    for (const QString &c : candidates) {
        if (QFile::exists(c) && src.load(c)) {
            break;
        }
    }

    QPixmap out;
    if (!src.isNull()) {
        out = src.scaled(px * 2, px, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    } else {
        out = QPixmap(px, px);
        out.fill(Qt::transparent);
        QPainter p(&out);
        p.setRenderHint(QPainter::Antialiasing);
        const double s = px;
        QLinearGradient g(0, 0, s, s);
        g.setColorAt(0, QColor(0, 229, 255));
        g.setColorAt(1, QColor(64, 156, 255));
        p.setPen(Qt::NoPen);
        p.setBrush(g);
        p.drawRoundedRect(QRectF(0, 0, s, s), s * 0.22, s * 0.22);
        QPolygonF bolt;
        bolt << QPointF(s * 0.56, s * 0.12) << QPointF(s * 0.26, s * 0.56)
             << QPointF(s * 0.47, s * 0.56) << QPointF(s * 0.40, s * 0.88)
             << QPointF(s * 0.74, s * 0.42) << QPointF(s * 0.52, s * 0.42);
        p.setBrush(QColor(6, 18, 26));
        p.drawPolygon(bolt);
    }

    out.setDevicePixelRatio(dpr);
    return out;
}

// ===========================================================================
// Mã lỗi (mc_fault_code của firmware VESC 6.06)
// ===========================================================================
bool isOtFault(int c) { return c == 5 || c == 6; }      // quá nhiệt MOSFET / motor
bool isVoltFault(int c) { return c == 1 || c == 2 || c == 7 || c == 8 || c == 9; }

QString faultVi(int c, const QString &fallback)
{
    switch (c) {
    case 0: return trT("Không có lỗi", "No fault");
    case 1: return trT("Quá áp bus DC", "DC bus over-voltage");
    case 2: return trT("Thấp áp bus DC", "DC bus under-voltage");
    case 3: return trT("Mạch lái DRV8323 báo lỗi", "Gate driver (DRV) fault");
    case 4: return trT("Firmware báo dòng vượt mức cắt tuyệt đối", "Firmware abs current cutoff");
    case 5: return trT("Quá nhiệt MOSFET - đã ngắt PWM", "MOSFET over-temp - PWM off");
    case 6: return trT("Quá nhiệt động cơ", "Motor over-temperature");
    case 7: return trT("Quá áp nguồn mạch lái", "Gate driver over-voltage");
    case 8: return trT("Thấp áp nguồn mạch lái", "Gate driver under-voltage");
    case 9: return trT("Thấp áp nguồn MCU", "MCU under-voltage");
    case 10: return trT("Khởi động lại do watchdog", "Watchdog reset");
    case 15: return trT("Offset cảm biến dòng pha 1 quá lớn", "Phase 1 current offset too high");
    case 16: return trT("Offset cảm biến dòng pha 2 quá lớn", "Phase 2 current offset too high");
    case 17: return trT("Offset cảm biến dòng pha 3 quá lớn", "Phase 3 current offset too high");
    case 18: return trT("Dòng 3 pha mất cân bằng", "3-phase current imbalance");
    case 19: return trT("PWM bị khóa qua chân BRK", "PWM locked via BRK pin");
    default: return fallback;
    }
}

QString thermStateStr(int lvl, int *roleOut = nullptr)
{
    int role = RDim;
    QString txt;
    switch (lvl) {
    case 0: txt = trT("BÌNH THƯỜNG", "NORMAL"); role = RGreen; break;
    case 1: txt = trT("MỨC 1 - ĐANG GIẢM DÒNG", "TIER 1 - DERATING CURRENT"); role = ROrange; break;
    case 2: txt = trT("MỨC 2 - ĐÃ NGẮT PWM", "TIER 2 - PWM DISABLED"); role = RRed; break;
    default: txt = trT("CẢM BIẾN NTC BẤT THƯỜNG (HỞ / CHẬP?)", "NTC SENSOR FAULT (OPEN / SHORT?)"); role = RRed; break;
    }
    if (roleOut) {
        *roleOut = role;
    }
    return txt;
}

QString voltStateStr(int vl, int *roleOut = nullptr)
{
    int role = RGreen;
    QString txt;
    switch (vl) {
    case 1: txt = trT("PIN YẾU - FIRMWARE GIẢM DÒNG", "LOW BATTERY - DERATING"); role = ROrange; break;
    case 2: txt = trT("THẤP ÁP", "UNDER-VOLTAGE"); role = RRed; break;
    case 3: txt = trT("QUÁ ÁP", "OVER-VOLTAGE"); role = RRed; break;
    default: txt = trT("BÌNH THƯỜNG", "NORMAL"); role = RGreen; break;
    }
    if (roleOut) {
        *roleOut = role;
    }
    return txt;
}

QString sensorModeVi(int m)
{
    switch (m) {
    case 0: return "Sensorless";
    case 1: return "Encoder";
    case 2: return trT("Cảm biến Hall", "Hall sensors");
    default: return "HFI";
    }
}

} // namespace

// ===========================================================================
// UsbIndicator
// ===========================================================================
UsbIndicator::UsbIndicator(QWidget *parent)
    : QWidget(parent), mState(Scanning), mPhase(0.0)
{
    setFixedSize(120, 46);
    mTimer.setInterval(33);
    connect(&mTimer, &QTimer::timeout, this, [this]() {
        mPhase += 0.09;
        update();
    });
    mTimer.start();
}

void UsbIndicator::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);

    const double w = width();
    const double h = height();
    const double cy = h / 2.0;
    const double sockW = 34, sockH = 28;
    const double plugW = 42, plugH = 17;
    const double gap = 32;
    const double sockX = w - sockW - 6;

    double insert = 0.0;
    QColor c = rc(ROrange);
    switch (mState) {
    case Connected:
        insert = 1.0;
        c = rc(RGreen);
        break;
    case Demo:
        insert = 1.0;
        c = rc(RCyan);
        break;
    case Lost:
        insert = 0.0;
        c = rc(RRed);
        break;
    default:
        insert = 0.75 * (0.5 + 0.5 * std::sin(mPhase * 2.0));
        c = rc(ROrange);
        break;
    }

    const double base = sockX + sockW - 6 - plugW;
    const double plugX = base - gap * (1.0 - insert);

    p.setPen(QPen(th().axis, 5, Qt::SolidLine, Qt::RoundCap));
    p.drawLine(QPointF(4, cy), QPointF(plugX + 6, cy));

    if (mState == Connected || mState == Demo) {
        p.setPen(Qt::NoPen);
        for (int i = 0; i < 4; ++i) {
            const double t = std::fmod(mPhase * 0.35 + i * 0.25, 1.0);
            QColor d = c;
            d.setAlpha(int(255 * (1.0 - t * 0.6)));
            p.setBrush(d);
            p.drawEllipse(QPointF(4 + t * plugX, cy), 2.6, 2.6);
        }
    }

    const QRectF sock(sockX, cy - sockH / 2.0, sockW, sockH);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(20, 26, 34));
    p.drawRoundedRect(sock, 5, 5);

    const QRectF body(plugX, cy - plugH / 2.0 - 3, 16, plugH + 6);
    p.setBrush(QColor(52, 62, 76));
    p.drawRoundedRect(body, 4, 4);

    const QRectF shell(plugX + 14, cy - plugH / 2.0, plugW - 14, plugH);
    QLinearGradient g(shell.topLeft(), shell.bottomLeft());
    g.setColorAt(0, QColor(210, 220, 232));
    g.setColorAt(1, QColor(130, 142, 158));
    p.setBrush(g);
    p.drawRoundedRect(shell, 2, 2);

    p.setBrush(QColor(30, 36, 46));
    p.drawRect(QRectF(shell.left() + 8, shell.top() + 4, shell.width() - 14, 3.5));
    p.drawRect(QRectF(shell.left() + 8, shell.bottom() - 7.5, shell.width() - 14, 3.5));

    int glowAlpha = 70;
    if (mState == Scanning) {
        glowAlpha = int(40 + 40 * (0.5 + 0.5 * std::sin(mPhase * 3.0)));
    }
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(withAlpha(c, glowAlpha), 6));
    p.drawRoundedRect(sock.adjusted(-2, -2, 2, 2), 7, 7);
    p.setPen(QPen(c, 2));
    p.drawRoundedRect(sock, 5, 5);
}

// ===========================================================================
// ArcGauge
// ===========================================================================
ArcGauge::ArcGauge(const QString &title, const QString &unit, double max, int decimals,
                   int role, QWidget *parent)
    : QWidget(parent), mTitle(title), mUnit(unit), mBase(max), mMax(max),
      mTarget(0.0), mShown(0.0), mDec(decimals), mRole(role), mNegRole(-1), mHighBad(true)
{
    setMinimumSize(140, 150);
    mTimer.setInterval(30);
    connect(&mTimer, &QTimer::timeout, this, [this]() {
        const double d = mTarget - mShown;
        if (std::fabs(d) < 0.002) {
            if (mShown != mTarget) {
                mShown = mTarget;
                update();
            }
            return;
        }
        mShown += d * 0.25;
        update();
    });
    mTimer.start();
}

void ArcGauge::setValue(double v)
{
    mTarget = v;
    const double a = std::fabs(v);
    if (a > mMax) {
        mMax = std::ceil(a / mBase) * mBase;
    }
}

void ArcGauge::setBaseMax(double max)
{
    if (max <= 0.0) {
        return;
    }
    mBase = max;
    mMax = max;
    const double a = std::fabs(mTarget);
    if (a > mMax) {
        mMax = std::ceil(a / mBase) * mBase;
    }
    update();
}

void ArcGauge::resetScale()
{
    mMax = mBase;
    mTarget = 0.0;
    mShown = 0.0;
    update();
}

void ArcGauge::setSubText(const QString &s)
{
    if (s != mSub) {
        mSub = s;
        update();
    }
}

void ArcGauge::paintEvent(QPaintEvent *)
{
    const Theme &t = th();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);

    p.setPen(QPen(t.border, 1));
    p.setBrush(t.panel);
    p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 12, 12);

    p.setFont(uiFont(8, true, 1.5));
    p.setPen(t.dim);
    p.drawText(QRectF(0, 8, width(), 18), Qt::AlignCenter, mTitle);

    const double top = 30;
    const double R = qMax(30.0, qMin((height() - top - 10 - 26) / 1.71, (width() - 36) / 2.0));
    const QPointF c(width() / 2.0, top + 10 + R);
    const QRectF r(c.x() - R, c.y() - R, 2 * R, 2 * R);
    const double pw = qBound(7.0, R / 9.0, 12.0);

    const double frac = qBound(0.0, std::fabs(mShown) / mMax, 1.0);
    QColor col = (mShown < 0 && mNegRole >= 0) ? rc(mNegRole) : rc(mRole);
    if (mHighBad && frac > 0.92) {
        col = rc(RRed);
    }

    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(t.track, pw, Qt::SolidLine, Qt::RoundCap));
    p.drawArc(r, 225 * 16, -270 * 16);

    if (frac > 0.002) {
        const int span = -int(270 * 16 * frac);
        p.setPen(QPen(withAlpha(col, t.dark ? 45 : 35), pw + 8, Qt::SolidLine, Qt::RoundCap));
        p.drawArc(r, 225 * 16, span);
        p.setPen(QPen(col, pw, Qt::SolidLine, Qt::RoundCap));
        p.drawArc(r, 225 * 16, span);
    }

    for (int i = 0; i <= 20; ++i) {
        const double a = (225.0 - 270.0 * i / 20.0) * kPI / 180.0;
        const bool major = (i % 5 == 0);
        const double r1 = R - pw - 4;
        const double r2 = r1 - (major ? 9 : 5);
        const bool lit = (i / 20.0) <= frac && frac > 0.002;
        p.setPen(QPen(lit ? col : t.tick, major ? 2 : 1));
        p.drawLine(QPointF(c.x() + r1 * std::cos(a), c.y() - r1 * std::sin(a)),
                   QPointF(c.x() + r2 * std::cos(a), c.y() - r2 * std::sin(a)));
    }

    // Vạch mốc (giới hạn, ngưỡng)
    for (int i = 0; i < mMarks.size(); ++i) {
        const double mf = std::fabs(mMarks.at(i).first) / mMax;
        if (mf <= 0.0 || mf > 1.0) {
            continue;
        }
        const double a = (225.0 - 270.0 * mf) * kPI / 180.0;
        const double r1 = R + pw / 2.0 + 3;
        const double r2 = R - pw / 2.0 - 3;
        p.setPen(QPen(rc(mMarks.at(i).second), 3, Qt::SolidLine, Qt::FlatCap));
        p.drawLine(QPointF(c.x() + r1 * std::cos(a), c.y() - r1 * std::sin(a)),
                   QPointF(c.x() + r2 * std::cos(a), c.y() - r2 * std::sin(a)));
    }

    {
        const double a = (225.0 - 270.0 * frac) * kPI / 180.0;
        const QPointF dot(c.x() + R * std::cos(a), c.y() - R * std::sin(a));
        p.setPen(QPen(col, 2));
        p.setBrush(t.dark ? QColor(255, 255, 255) : t.panel);
        p.drawEllipse(dot, pw * 0.6, pw * 0.6);
    }

    const int pt = qBound(11, int(R / 3.8), 28);
    p.setFont(monoFont(pt));
    p.setPen(t.text);
    p.drawText(QRectF(c.x() - R, c.y() - R * 0.45, 2 * R, R * 0.6), Qt::AlignCenter,
               QString::number(mShown, 'f', mDec));

    p.setFont(uiFont(9, true, 1));
    p.setPen(col);
    p.drawText(QRectF(c.x() - R, c.y() + R * 0.12, 2 * R, R * 0.3), Qt::AlignCenter, mUnit);

    if (!mSub.isEmpty()) {
        p.setFont(uiFont(8, true));
        p.setPen(t.dim);
        // Hẹp hơn khoảng giữa hai đầu cung để không đè lên chấm chỉ giá trị
        p.drawText(QRectF(c.x() - R * 0.62, c.y() + R * 0.40, 1.24 * R, R * 0.26),
                   Qt::AlignCenter, mSub);
    }

    // Nhãn 0 / max đặt thấp hơn chấm chỉ giá trị một chút để không chạm nhau
    p.setFont(monoFont(7, false));
    p.setPen(t.dim);
    p.drawText(QRectF(c.x() - R * 0.707 - 24, c.y() + R * 0.707 + 8, 48, 14),
               Qt::AlignCenter, "0");
    p.drawText(QRectF(c.x() + R * 0.707 - 24, c.y() + R * 0.707 + 8, 48, 14),
               Qt::AlignCenter, QString::number(mMax, 'f', 0));
}

// ===========================================================================
// ScopePlot
// ===========================================================================
ScopePlot::ScopePlot(const QString &title, const QString &unit, QWidget *parent)
    : QWidget(parent), mTitle(title), mUnit(unit), mMaxPts(600),
      mFixed(false), mLo(0.0), mHi(1.0), mDt(0.0), mLegDec(1)
{
    setMinimumHeight(76);
}

void ScopePlot::addSeries(const QString &name, int role)
{
    Series s;
    s.name = name;
    s.role = role;
    mSeries.append(s);
}

void ScopePlot::addHLine(double value, int role, const QString &label)
{
    HLine h;
    h.value = value;
    h.role = role;
    h.label = label;
    mHLines.append(h);
    update();
}

void ScopePlot::push(int series, double value)
{
    if (series < 0 || series >= mSeries.size()) {
        return;
    }

    QVector<double> &d = mSeries[series].data;
    d.append(value);
    if (d.size() > mMaxPts) {
        d.remove(0, d.size() - mMaxPts);
    }
    update();
}

void ScopePlot::clear()
{
    for (int i = 0; i < mSeries.size(); ++i) {
        mSeries[i].data.clear();
    }
    update();
}

void ScopePlot::paintEvent(QPaintEvent *)
{
    const Theme &t = th();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);

    p.setPen(QPen(t.border, 1));
    p.setBrush(t.panel);
    p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 10, 10);

    p.setFont(uiFont(8, true, 1.5));
    p.setPen(t.dim);
    p.drawText(QRectF(14, 5, width() * 0.6, 18), Qt::AlignLeft | Qt::AlignVCenter, mTitle);

    // Chú thích giá trị hiện tại (bên phải)
    p.setFont(monoFont(8));
    double xr = width() - 14;
    for (int si = mSeries.size() - 1; si >= 0; --si) {
        const Series &s = mSeries.at(si);
        const double last = s.data.isEmpty() ? 0.0 : s.data.last();
        const QString txt = QString("%1 %2 %3").arg(s.name).arg(last, 0, 'f', mLegDec).arg(mUnit);
        const int tw = p.fontMetrics().horizontalAdvance(txt);
        p.setPen(rc(s.role));
        p.drawText(QRectF(xr - tw, 5, tw, 18), Qt::AlignRight | Qt::AlignVCenter, txt);
        xr -= tw + 18;
    }

    const double bottomMargin = (mDt > 0.0) ? 24.0 : 10.0;
    const QRectF area(52, 28, width() - 52 - 14, height() - 28 - bottomMargin);
    if (area.width() < 20 || area.height() < 20) {
        return;
    }

    double lo = 0.0, hi = 1.0;
    if (mFixed) {
        lo = mLo;
        hi = mHi;
    } else {
        for (int si = 0; si < mSeries.size(); ++si) {
            const QVector<double> &d = mSeries.at(si).data;
            for (int i = 0; i < d.size(); ++i) {
                lo = qMin(lo, d.at(i));
                hi = qMax(hi, d.at(i));
            }
        }
        for (int i = 0; i < mHLines.size(); ++i) {
            lo = qMin(lo, mHLines.at(i).value);
            hi = qMax(hi, mHLines.at(i).value);
        }
        hi *= 1.15;
        if (lo < 0) {
            lo *= 1.15;
        }
        if (hi - lo < 1.0) {
            hi = lo + 1.0;
        }
    }

    auto mapY = [&](double v) {
        return area.bottom() - (v - lo) / (hi - lo) * area.height();
    };

    // Số mẫu tham chiếu cho trục thời gian
    const int nref = mMaxPts;

    // Lưới + nhãn trục tung: số vạch theo chiều cao vùng vẽ để nhãn không dính vào nhau,
    // nhãn luôn nằm trong vùng vẽ (không chạm tiêu đề phía trên / trục thời gian phía dưới)
    const int yd = (hi - lo) < 5.0 ? 1 : 0;
    const int ndiv = area.height() >= 110 ? 4 : (area.height() >= 50 ? 2 : 1);
    p.setFont(monoFont(7, false));
    for (int i = 0; i <= ndiv; ++i) {
        const double y = area.bottom() - area.height() * i / double(ndiv);
        p.setPen(QPen(t.border, 1, Qt::DotLine));
        p.drawLine(QPointF(area.left(), y), QPointF(area.right(), y));
        double yv = lo + (hi - lo) * i / double(ndiv);
        if (std::fabs(yv) < 0.5 * std::pow(10.0, -yd)) {
            yv = 0.0; // tránh hiện "-0"
        }
        // Số nhỏ không nguyên (ví dụ -0,6) giữ 1 chữ số lẻ thay vì làm tròn thành -1
        int d = yd;
        if (d == 0 && std::fabs(yv) < 10.0 && std::fabs(yv - std::floor(yv + 0.5)) > 0.05) {
            d = 1;
        }
        const double yl = qBound(area.top() + 6.0, y, area.bottom() - 6.0);
        p.setPen(t.dim);
        p.drawText(QRectF(2, yl - 7, 46, 14), Qt::AlignRight | Qt::AlignVCenter,
                   QString::number(yv, 'f', d));
    }

    if (lo < 0) {
        p.setPen(QPen(t.axis, 1));
        p.drawLine(QPointF(area.left(), mapY(0)), QPointF(area.right(), mapY(0)));
    }

    // Đường ngưỡng (nhãn vẽ sau dữ liệu; nhãn trùng chỗ thì dời sang trái)
    p.setFont(monoFont(7));
    QVector<QRectF> usedLabels;
    QStringList labelTexts;
    QVector<QColor> labelColors;
    for (int i = 0; i < mHLines.size(); ++i) {
        const HLine &h = mHLines.at(i);
        const double y = mapY(h.value);
        if (y < area.top() - 1 || y > area.bottom() + 1) {
            continue;
        }
        const QColor hc = rc(h.role);
        p.setPen(QPen(hc, 1.4, Qt::DashLine));
        p.drawLine(QPointF(area.left(), y), QPointF(area.right(), y));
        const QString txt = QString("%1 %2").arg(h.label).arg(h.value, 0, 'f', std::fabs(h.value) < 10 ? 1 : 0);
        const double tw = p.fontMetrics().horizontalAdvance(txt) + 6;
        QRectF lr(area.right() - tw, y - 14, tw, 13);
        for (int k = 0; k < usedLabels.size(); ++k) {
            if (lr.intersects(usedLabels.at(k))) {
                lr.moveRight(usedLabels.at(k).left() - 10);
                k = -1; // kiểm tra lại từ đầu
            }
        }
        usedLabels << lr;
        labelTexts << txt;
        labelColors << hc;
    }

    // Các đường dữ liệu
    p.save();
    p.setClipRect(area.adjusted(0, -2, 0, 2));
    const double baseY = mapY(lo < 0 ? 0.0 : lo);

    for (int si = 0; si < mSeries.size(); ++si) {
        const Series &s = mSeries.at(si);
        const int n = s.data.size();
        if (n < 2) {
            continue;
        }

        const double step = area.width() / double(mMaxPts - 1);
        QPainterPath path;
        for (int i = 0; i < n; ++i) {
            const double x = area.right() - (n - 1 - i) * step;
            const double y = mapY(s.data.at(i));
            if (i == 0) {
                path.moveTo(x, y);
            } else {
                path.lineTo(x, y);
            }
        }

        const QColor sc = rc(s.role);
        if (si == 0) {
            const double xFirst = area.right() - (n - 1) * step;
            const double xLast = area.right();
            QPainterPath fill = path;
            fill.lineTo(QPointF(xLast, baseY));
            fill.lineTo(QPointF(xFirst, baseY));
            fill.closeSubpath();

            QLinearGradient g(0, area.top(), 0, area.bottom());
            g.setColorAt(0, withAlpha(sc, t.dark ? 80 : 60));
            g.setColorAt(1, withAlpha(sc, 0));
            p.setPen(Qt::NoPen);
            p.setBrush(g);
            p.drawPath(fill);
        }

        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(sc, 1.7));
        p.drawPath(path);
    }
    p.restore();

    // Nhãn đường ngưỡng có nền để đọc được khi nằm trên đường dữ liệu
    p.setFont(monoFont(7));
    for (int i = 0; i < usedLabels.size(); ++i) {
        p.setPen(Qt::NoPen);
        p.setBrush(withAlpha(t.panel, 200));
        p.drawRect(usedLabels.at(i));
        p.setPen(labelColors.at(i));
        p.drawText(usedLabels.at(i), Qt::AlignRight | Qt::AlignVCenter, labelTexts.at(i));
    }

    // Trục thời gian
    if (mDt > 0.0 && nref > 1) {
        p.setFont(monoFont(7, false));
        p.setPen(t.dim);
        for (int k = 0; k <= 4; ++k) {
            const double frac = k / 4.0;
            const double tt = -(1.0 - frac) * (mMaxPts - 1) * mDt;
            const QString txt = QString::number(tt, 'f', (std::fabs(tt) < 0.05) ? 0 : 1) + " s";
            p.drawText(QRectF(area.left() + frac * area.width() - 28, area.bottom() + 4, 56, 14),
                       Qt::AlignCenter, txt);
        }
    }
}

// ===========================================================================
// BarMeter
// ===========================================================================
BarMeter::BarMeter(const QString &title, const QString &unit, double lo, double hi,
                   int decimals, QWidget *parent)
    : QWidget(parent), mTitle(title), mUnit(unit), mLo(lo), mHi(hi), mDec(decimals),
      mTarget(0.0), mShown(0.0)
{
    setFixedHeight(50);
    mTimer.setInterval(30);
    connect(&mTimer, &QTimer::timeout, this, [this]() {
        const double d = mTarget - mShown;
        if (std::fabs(d) < 0.01) {
            if (mShown != mTarget) {
                mShown = mTarget;
                update();
            }
            return;
        }
        mShown += d * 0.25;
        update();
    });
    mTimer.start();
}

void BarMeter::addZone(double from, double to, int role)
{
    Zone z;
    z.from = from;
    z.to = to;
    z.role = role;
    mZones.append(z);
    update();
}

void BarMeter::addMark(double value, const QString &label)
{
    Mark m;
    m.value = value;
    m.label = label;
    // Giữ thứ tự tăng dần để việc tránh chồng nhãn khi vẽ đúng từ trái sang phải
    int i = 0;
    while (i < mMarks.size() && mMarks.at(i).value <= value) {
        ++i;
    }
    mMarks.insert(i, m);
    update();
}

void BarMeter::paintEvent(QPaintEvent *)
{
    const Theme &t = th();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);

    p.setFont(uiFont(8, true, 1.2));
    p.setPen(t.dim);
    p.drawText(QRectF(0, 0, width() * 0.6, 16), Qt::AlignLeft | Qt::AlignVCenter, mTitle);

    p.setFont(monoFont(10));
    p.setPen(t.text);
    p.drawText(QRectF(0, 0, width(), 16), Qt::AlignRight | Qt::AlignVCenter,
               QString("%1 %2").arg(mShown, 0, 'f', mDec).arg(mUnit));

    const QRectF track(0, 22, width(), 8);
    p.setPen(Qt::NoPen);
    p.setBrush(t.track);
    p.drawRoundedRect(track, 4, 4);

    const double range = qMax(1e-6, mHi - mLo);
    const double frac = qBound(0.0, (mShown - mLo) / range, 1.0);
    QColor c = rc(RCyan);
    for (int i = 0; i < mZones.size(); ++i) {
        if (mShown >= mZones.at(i).from && mShown < mZones.at(i).to) {
            c = rc(mZones.at(i).role);
        }
    }

    if (frac > 0.002) {
        const QRectF f(track.left(), track.top(), qMax(8.0, track.width() * frac), track.height());
        QLinearGradient g(f.topLeft(), f.topRight());
        g.setColorAt(0, t.dark ? c.darker(170) : c.lighter(150));
        g.setColorAt(1, c);
        p.setBrush(g);
        p.drawRoundedRect(f, 4, 4);
    }

    // Vạch ngưỡng + nhãn (bỏ nhãn nếu chồng lên nhãn trước)
    p.setFont(monoFont(7, false));
    const QFontMetrics fm(p.font());
    double lastRight = -1e9;
    for (int i = 0; i < mMarks.size(); ++i) {
        const Mark &m = mMarks.at(i);
        if (m.value <= mLo || m.value >= mHi) {
            continue;
        }
        const double x = track.width() * (m.value - mLo) / range;
        p.setPen(QPen(withAlpha(t.text, 190), 1.5));
        p.drawLine(QPointF(x, track.top() - 3), QPointF(x, track.bottom() + 3));
        if (m.label.isEmpty()) {
            continue;
        }
        const int tw = fm.horizontalAdvance(m.label) + 4;
        double lx = qBound(0.0, x - tw / 2.0, width() - double(tw));
        if (lx < lastRight + 2) {
            continue;
        }
        p.setPen(t.dim);
        p.drawText(QRectF(lx, 34, tw, 14), Qt::AlignCenter, m.label);
        lastRight = lx + tw;
    }
}

// ===========================================================================
// StageBar
// ===========================================================================
StageBar::StageBar(QWidget *parent)
    : QWidget(parent), mCur(-1), mFault(false)
{
    setFixedHeight(34);
    setMinimumWidth(430);
    bindTipTr(this,
              "Giai đoạn điều khiển, suy ra từ dòng, tốc độ và thời gian khởi động cài trong ESC",
              "Control stage inferred from current, speed, and startup timing stored in ESC");
}

void StageBar::setStages(const QStringList &names, const QVector<int> &roles)
{
    mNames = names;
    mRoles = roles;
    update();
}

void StageBar::setCurrent(int idx)
{
    if (idx != mCur) {
        mCur = idx;
        update();
    }
}

void StageBar::setFault(bool f)
{
    if (f != mFault) {
        mFault = f;
        update();
    }
}

void StageBar::paintEvent(QPaintEvent *)
{
    const Theme &t = th();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setFont(uiFont(8, true, 1));
    const QFontMetrics fm(p.font());

    QStringList names = mNames;
    if (mFault) {
        names << trT("LỖI", "FAULT");
    }

    const double ph = 24;
    const double chev = 14;
    QVector<double> widths;
    double total = 0.0;
    for (int i = 0; i < names.size(); ++i) {
        const double w = fm.horizontalAdvance(names.at(i)) + 20;
        widths << w;
        total += w;
        if (i > 0) {
            total += chev;
        }
    }

    double x = qMax(0.0, width() - total - 2);
    const double y = (height() - ph) / 2.0;
    for (int i = 0; i < names.size(); ++i) {
        if (i > 0) {
            p.setPen(t.faint);
            p.drawText(QRectF(x, y, chev, ph), Qt::AlignCenter, QString::fromUtf8("›"));
            x += chev;
        }
        const QRectF r(x, y, widths.at(i), ph);
        const bool isFault = mFault && i == names.size() - 1;
        const bool cur = !mFault && i == mCur;
        if (isFault || cur) {
            const QColor c = isFault ? rc(RRed) : rc(i < mRoles.size() ? mRoles.at(i) : RCyan);
            p.setPen(Qt::NoPen);
            p.setBrush(c);
            p.drawRoundedRect(r, 7, 7);
            p.setPen(t.panel);
        } else {
            p.setPen(QPen(t.border, 1));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(r.adjusted(0.5, 0.5, -0.5, -0.5), 7, 7);
            p.setPen(t.dim);
        }
        p.drawText(r, Qt::AlignCenter, names.at(i));
        x += widths.at(i);
    }
}

// ===========================================================================
// RotorDial: 0° ở bên phải (trục α), góc tăng ngược chiều kim đồng hồ
// ===========================================================================
RotorDial::RotorDial(QWidget *parent)
    : QWidget(parent), mAngle(0.0), mValid(false)
{
}

void RotorDial::paintEvent(QPaintEvent *)
{
    const Theme &t = th();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);

    const double s = qMin(width(), height());
    const QPointF c(width() / 2.0, height() / 2.0);
    const double R = s / 2.0 - 24.0;   // chừa chỗ cho nhãn 0 / 90 / 180 / 270

    p.setPen(QPen(t.border, 1.2));
    p.setBrush(t.field);
    p.drawEllipse(c, R, R);

    p.setFont(monoFont(7, false));
    for (int k = 0; k < 12; ++k) {
        const double a = k * 30.0 * kPI / 180.0;
        const QPointF d(std::cos(a), -std::sin(a));
        const bool major = (k % 3 == 0);
        p.setPen(QPen(major ? t.dim : t.tick, major ? 1.6 : 1.0));
        p.drawLine(c + d * R, c + d * (R - (major ? 9.0 : 5.0)));
        if (major) {
            const QPointF lp = c + d * (R + 12.0);
            p.setPen(t.dim);
            p.drawText(QRectF(lp.x() - 14, lp.y() - 7, 28, 14), Qt::AlignCenter, QString::number(k * 30));
        }
    }

    if (mValid) {
        const double a = mAngle * kPI / 180.0;
        const QPointF d(std::cos(a), -std::sin(a));
        const QColor col = rc(RCyan);
        p.setPen(QPen(col, 3, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(c, c + d * (R - 12.0));
        p.setPen(Qt::NoPen);
        p.setBrush(col);
        p.drawEllipse(c + d * (R - 12.0), 4, 4);
    }
    p.setPen(QPen(t.border, 1));
    p.setBrush(t.panel);
    p.drawEllipse(c, 4, 4);

    p.setFont(monoFont(10));
    p.setPen(mValid ? t.text : t.dim);
    p.drawText(QRectF(c.x() - R, c.y() + R * 0.3, 2 * R, 18), Qt::AlignCenter,
               mValid ? vn(mAngle, 0) + "°" : QString("--"));
}

// ===========================================================================
// DashPage: dựng giao diện
// ===========================================================================
DashPage::DashPage(VescInterface *vesc, QWidget *parent)
    : QWidget(parent), mVesc(vesc), mTimer(nullptr), mLastDataMs(-100000), mRateHz(0.0),
      mLink(LinkLost), mWasConnected(false), mScanBusy(false), mScanNextMs(0), mScanTry(0), mDemoT(0.0), mDemoErpm(0.0), mDemoTheta(0.0), mPosOn(false),
      mFaultLevel(-1), mCfgRequested(false), mCfgReqMs(0), mCfgTries(0),
      mMaxRpmSeen(0.0),
      mStage(StIdle), mStageT0(0), mQuietSinceMs(-1), mSlowSinceMs(-1), mStageFault(false),
      mLastFault(0), mThermLevel(-1), mVoltLevel(-1),
      mHasLive(false), mLastVal(), mHasLastFaultEvt(false),
      mLastFaultEvtCode(0), mLastFaultEvtV(0.0), mLastFaultEvtI(0.0), mLastFaultEvtT(0.0),
      mMaxTempFet(0.0), mMinVin(0.0), mMaxVin(0.0), mFaultCount(0),
      mOtCount(0), mVoltCount(0), mLogRows(0), mRecAuto(true),
      mLogIsDemo(false), mLogInfoState(0), mLogInfoRows(0),
      mDetStage(DetIdle), mDetMsg(DetMsgReady), mDetMsgRole(RDim), mDetMsgArg(0),
      mRLState(0), mLastR(0.0), mLastL(0.0),
      mDetTimer(nullptr), mLangBtn(nullptr)
{
    gTheme = settingValue("darkTheme", true).toBool() ? makeDarkTheme() : makeLightTheme();
    gLangEn = settingValue("langEn", false).toBool();
    mClock.start();

    QVBoxLayout *root = new QVBoxLayout(this);
    root->setContentsMargins(18, 12, 18, 12);
    root->setSpacing(10);
    root->setSizeConstraint(QLayout::SetNoConstraint);

    // ----- Đầu trang -----
    QHBoxLayout *head = new QHBoxLayout;
    head->setSpacing(12);

    QVBoxLayout *brand = new QVBoxLayout;
    brand->setSpacing(2);
    QLabel *logo = new QLabel;
    logo->setPixmap(loadLogo(40));
    logo->setStyleSheet("background: transparent;");
    brand->addWidget(logo, 0, Qt::AlignLeft);
    brand->addWidget(mkLabel("Nguyễn Thành Đô - 22722501", uiFont(8, true), RDim));
    brand->addWidget(mkLabel("Lê Thành Được - 22726351", uiFont(8, true), RDim));
    head->addLayout(brand);
    head->addSpacing(8);

    QVBoxLayout *titleBox = new QVBoxLayout;
    titleBox->setSpacing(1);
    titleBox->addWidget(mkLabel("ESC MONITOR", uiFont(16, true, 4), RText));
    titleBox->addWidget(mkTrLabel("BLDC 250 W  •  FOC KHÔNG CẢM BIẾN",
                                  "BLDC 250 W  •  SENSORLESS FOC",
                                  uiFont(8, true, 2), RDim));
    mInfo = mkLabel("", uiFont(8, true), RCyan);
    mInfo->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    mInfo->setMinimumWidth(360);
    titleBox->addWidget(mInfo);
    head->addLayout(titleBox);
    head->setAlignment(titleBox, Qt::AlignVCenter);
    head->addStretch(1);

    QVBoxLayout *stBox = new QVBoxLayout;
    stBox->setSpacing(0);
    mStatus = mkLabel("", uiFont(12, true, 2), ROrange);
    mStatus->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    mSub = mkLabel("", uiFont(9), RDim);
    mSub->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    mStatus->setMinimumWidth(190);
    mSub->setMinimumWidth(190);
    stBox->addWidget(mStatus);
    stBox->addWidget(mSub);
    head->addLayout(stBox);
    head->setAlignment(stBox, Qt::AlignVCenter); // 2 dòng trạng thái đi liền nhau, canh giữa

    mUsb = new UsbIndicator;
    head->addWidget(mUsb);

    mLangBtn = mkButton(gLangEn ? "VI" : "EN", BtnBase);
    mLangBtn->setMinimumWidth(46);
    head->addWidget(mLangBtn);

    mThemeBtn = mkButton(th().dark ? trT("NỀN SÁNG", "LIGHT THEME") : trT("NỀN TỐI", "DARK THEME"), BtnBase);
    bindTipTr(mThemeBtn,
              "Đổi nền sáng / tối (nền sáng tiện chụp hình đưa vào báo cáo)",
              "Switch light / dark theme (light theme is convenient for report screenshots)");
    head->addWidget(mThemeBtn);

    mEstopBtn = mkButton(trT("DỪNG MOTOR", "STOP MOTOR"), BtnDanger);
    bindBtnTr(mEstopBtn, "DỪNG MOTOR", "STOP MOTOR");
    mEstopBtn->setFont(uiFont(9, true, 2));
    bindTipTr(mEstopBtn,
              "Gửi lệnh dừng: dòng motor về 0. Cách ngắt chắc chắn nhất vẫn là ngắt nguồn.",
              "Send stop command: set motor current to 0. Disconnecting power remains the safest shutoff.");
    head->addWidget(mEstopBtn);
    root->addLayout(head);

    // ----- 2 trang: GIÁM SÁT khi chạy, BẢO TRÌ (thông số motor, detect, log, demo) -----
    // Tự dựng hàng tab (QTabBar + QStackedWidget): không có đường kẻ nền của QTabWidget
    // chạy đè lên các tab, và thanh giai đoạn được canh giữa theo chiều dọc với tab.
    mTabBar = new QTabBar;
    mTabBar->setDrawBase(false);
    mTabBar->setExpanding(false);
    mTabBar->setUsesScrollButtons(false);
    mTabBar->setElideMode(Qt::ElideNone);
    mTabBar->setStyleSheet(tabCss());
    mStack = new QStackedWidget;
    mStack->addWidget(buildMonitorPage());
    mStack->addWidget(buildMaintPage());
    mTabBar->addTab("GIÁM SÁT");
    mTabBar->addTab("BẢO TRÌ");
    connect(mTabBar, &QTabBar::currentChanged, mStack, &QStackedWidget::setCurrentIndex);

    mStageBar = new StageBar;
    QHBoxLayout *tabRow = new QHBoxLayout;
    tabRow->setSpacing(10);
    tabRow->addWidget(mTabBar, 0, Qt::AlignVCenter);
    tabRow->addStretch(1);
    tabRow->addWidget(mStageBar, 0, Qt::AlignVCenter);

    QVBoxLayout *tabArea = new QVBoxLayout;
    tabArea->setSpacing(0);
    tabArea->addLayout(tabRow);
    tabArea->addWidget(mStack, 1);
    root->addLayout(tabArea, 1);

    root->addLayout(buildFooter());

    // ----- Kết nối tín hiệu -----
    connect(mVesc->commands(), &Commands::valuesReceived, this, &DashPage::onValues);
    connect(mVesc->mcConfig(), &ConfigParams::updated, this, &DashPage::onConfUpdated);
    connect(mVesc->commands(), &Commands::motorRLReceived, this, &DashPage::onRLReceived);
    connect(mVesc->commands(), &Commands::detectAllFocReceived, this, &DashPage::onDetectAllDone);
    connect(mVesc->commands(), &Commands::ackReceived, this, &DashPage::onAck);
    connect(mVesc->commands(), &Commands::rotorPosReceived, this, &DashPage::onRotorPos);
    connect(mRecBtn, &QPushButton::toggled, this, &DashPage::onRecToggled);
    connect(mRecBtn, &QPushButton::clicked, this, [this]() { mRecAuto = false; });
    connect(mOpenBtn, &QPushButton::clicked, this, &DashPage::onOpenFolder);
    connect(mFolderBtn, &QPushButton::clicked, this, &DashPage::onChooseFolder);
    connect(mEstopBtn, &QPushButton::clicked, this, &DashPage::onEstop);
    connect(mDemoBtn, &QPushButton::toggled, this, [this](bool on) {
        if (!on && mLogIsDemo && mRecBtn->isChecked()) {
            mRecBtn->setChecked(false);
        }
    });
    connect(mLangBtn, &QPushButton::clicked, this, [this]() {
        gLangEn = !gLangEn;
        setSettingValue("langEn", gLangEn);
        applyLanguage();
    });
    connect(mThemeBtn, &QPushButton::clicked, this, [this]() {
        const bool dark = !th().dark;
        gTheme = dark ? makeDarkTheme() : makeLightTheme();
        setSettingValue("darkTheme", dark);
        mThemeBtn->setText(dark ? trT("NỀN SÁNG", "LIGHT THEME") : trT("NỀN TỐI", "DARK THEME"));
        applyTheme();
    });

    mTimer = new QTimer(this);
    connect(mTimer, &QTimer::timeout, this, &DashPage::onTick);
    mTimer->start(kPollMs);

    resetSession();
    applyCfgToUi();
    setLink(LinkScanning);
    applyLanguage();
}

DashPage::~DashPage()
{
    if (mScanThread) {
        mScanThread->wait(3000);
    }
    stopLog();
}

void DashPage::finish()
{
    if (mScanThread) {
        mScanThread->wait(3000);
    }
    // Tắt chế độ gửi vị trí rotor trước khi thoát để ESC không gửi tiếp
    if (mPosOn && mVesc->isPortConnected()) {
        mVesc->commands()->setDetect(DISP_POS_MODE_NONE);
        mPosOn = false;
    }
    stopLog();
}

void DashPage::closeEvent(QCloseEvent *e)
{
    finish();
    QWidget::closeEvent(e);
}

void DashPage::paintEvent(QPaintEvent *)
{
    const Theme &t = th();
    QPainter p(this);
    QLinearGradient g(0, 0, 0, height());
    g.setColorAt(0, t.bgTop);
    g.setColorAt(1, t.bgBottom);
    p.fillRect(rect(), g);

    p.setPen(t.gridLine);
    for (int x = 0; x < width(); x += 32) {
        p.drawLine(x, 0, x, height());
    }
    for (int y = 0; y < height(); y += 32) {
        p.drawLine(0, y, width(), y);
    }
}

void DashPage::applyTheme()
{
    const QList<QLabel *> labels = findChildren<QLabel *>();
    for (QLabel *l : labels) {
        restyleLabel(l);
    }
    const QList<QPushButton *> btns = findChildren<QPushButton *>();
    for (QPushButton *b : btns) {
        const QVariant k = b->property("btnKind");
        if (k.isValid()) {
            b->setStyleSheet(btnCss(k.toInt()));
        }
    }
    const QList<QFrame *> frames = findChildren<QFrame *>("panel");
    for (QFrame *f : frames) {
        f->setStyleSheet(panelCss());
    }
    mTabBar->setStyleSheet(tabCss());
    const QList<QAbstractSpinBox *> spins = findChildren<QAbstractSpinBox *>();
    for (QAbstractSpinBox *s : spins) {
        s->setStyleSheet(fieldCss());
    }
    const QList<QComboBox *> combos = findChildren<QComboBox *>();
    for (QComboBox *c : combos) {
        c->setStyleSheet(fieldCss());
    }

    const QList<QWidget *> all = findChildren<QWidget *>();
    for (QWidget *w : all) {
        w->update();
    }
    update();
    emit themeChanged();
}

void DashPage::applyLanguage()
{
    const QList<QLabel *> labels = findChildren<QLabel *>();
    for (QLabel *l : labels) {
        const QVariant v = l->property(gLangEn ? "trEn" : "trVi");
        if (v.isValid()) {
            l->setText(v.toString());
        }
    }
    const QList<QPushButton *> btns = findChildren<QPushButton *>();
    for (QPushButton *b : btns) {
        const QVariant v = b->property(gLangEn ? "trEn" : "trVi");
        if (v.isValid()) {
            b->setText(v.toString());
        }
    }
    const QList<QWidget *> widgets = findChildren<QWidget *>();
    for (QWidget *w : widgets) {
        const QVariant v = w->property(gLangEn ? "trTipEn" : "trTipVi");
        if (v.isValid()) {
            w->setToolTip(v.toString());
        }
    }

    mLangBtn->setText(gLangEn ? "VI" : "EN");
    mLangBtn->setToolTip(trT("Chuyển giao diện sang tiếng Anh", "Switch interface to Vietnamese"));
    mThemeBtn->setText(th().dark ? trT("NỀN SÁNG", "LIGHT THEME") : trT("NỀN TỐI", "DARK THEME"));
    mTabBar->setTabText(0, trT("GIÁM SÁT", "MONITOR"));
    mTabBar->setTabText(1, trT("BẢO TRÌ", "MAINTENANCE"));

    mGRpm->setTitle(trT("TỐC ĐỘ ROTOR", "ROTOR SPEED"));
    mGRpm->setUnit(trT("vòng/phút", "rpm"));
    mGIph->setTitle(trT("DÒNG PHA", "PHASE CURRENT"));
    mGP->setTitle(trT("CÔNG SUẤT VÀO", "INPUT POWER"));
    mTFet->setTitle(trT("NHIỆT MOSFET", "MOSFET TEMP"));
    mVBar->setTitle(trT("ĐIỆN ÁP PIN", "BATTERY VOLTAGE"));
    mPlotRpm->setTitle(trT("TỐC ĐỘ ROTOR (ƯỚC LƯỢNG KHÔNG CẢM BIẾN)",
                           "ROTOR SPEED (SENSORLESS ESTIMATE)"));
    mPlotRpm->setUnit(trT("vòng/phút", "rpm"));
    mPlotI->setTitle(trT("DÒNG PHA", "PHASE CURRENT"));

    mRecBtn->setText(mRecBtn->isChecked() && mLogFile.isOpen()
                     ? trT("■  DỪNG GHI", "■  STOP LOG")
                     : trT("●  GHI LOG", "●  RECORD LOG"));
    mBtnPos->setText(mPosOn ? trT("TẮT HIỂN THỊ", "HIDE ANGLE") : trT("BẬT HIỂN THỊ", "SHOW ANGLE"));

    if (!mOtherPorts.isEmpty()) {
        mScanNote = trT("Chưa thấy cổng USB của ESC (bỏ qua %1)",
                        "No ESC USB port found (skipped %1)").arg(mOtherPorts.join(", "));
    } else {
        mScanNote.clear();
    }

    updateLinkUi();
    applyCfgToUi();
    refreshLiveSubText();
    refreshThermVoltUi();
    refreshFaultUi();
    refreshRLUi();
    setDetMsg(mDetMsg, mDetMsgRole, mDetMsgArg);

    if (mLogInfoState == 1 && mLogFile.isOpen()) {
        updateLogInfo();
    } else if (mLogInfoState == 2) {
        mLogInfo->setText(trT("Đã lưu: %1\n%2 mẫu", "Saved: %1\n%2 samples")
                          .arg(mLogInfoName).arg(mLogInfoRows));
    } else if (mLogInfoState == 3) {
        mLogInfo->setText(trT("Không tạo được file log: ", "Cannot create log file: ") + mLogInfoName);
    } else {
        mLogInfo->setText(folderText());
    }

    mStageBar->update();
    if (mDial) {
        mDial->update();
    }
    updateGeometry();
    update();
    emit languageChanged();
}

// ---------------------------------------------------------------------------
// Trang 1: GIÁM SÁT - mọi số liệu khi chạy nằm trên một màn hình
// ---------------------------------------------------------------------------
QWidget *DashPage::buildMonitorPage()
{
    QWidget *w = new QWidget;
    QVBoxLayout *v = new QVBoxLayout(w);
    v->setContentsMargins(0, 10, 0, 0);
    v->setSpacing(10);

    // ----- Hàng trên: 3 đồng hồ + bảng bảo vệ -----
    QHBoxLayout *top = new QHBoxLayout;
    top->setSpacing(10);
    mGRpm = new ArcGauge("TỐC ĐỘ ROTOR", "vòng/phút", 1000, 0, RGreen);
    mGRpm->setHighIsBad(false);
    mGIph = new ArcGauge("DÒNG PHA", "A", 25, 1, ROrange);
    mGIph->setNegativeRole(RGreen);
    mGP = new ArcGauge("CÔNG SUẤT VÀO", "W", 400, 0, RYellow);
    mGP->setHighIsBad(false);
    mGP->setNegativeRole(RGreen);
    top->addWidget(mGRpm, 1);
    top->addWidget(mGIph, 1);
    top->addWidget(mGP, 1);

    QFrame *pp = mkPanel();
    QGridLayout *pg = new QGridLayout(pp);
    pg->setContentsMargins(16, 10, 16, 10);
    pg->setHorizontalSpacing(18);
    pg->setVerticalSpacing(3);
    pg->setColumnStretch(0, 1);
    pg->setColumnStretch(1, 1);
    pg->addWidget(mkTrLabel("BẢO VỆ", "PROTECTION", uiFont(8, true, 1.5), RDim), 0, 0, 1, 2);
    auto prot = [&](int col, BarMeter *bar, QLabel **state, QLabel **info) {
        pg->addWidget(bar, 1, col);
        *state = mkLabel("--", uiFont(9, true, 1), RDim);
        (*state)->setWordWrap(true);
        pg->addWidget(*state, 2, col);
        *info = mkLabel("", uiFont(8), RDim);
        (*info)->setWordWrap(true);
        (*info)->setAlignment(Qt::AlignLeft | Qt::AlignTop);
        pg->addWidget(*info, 3, col);
    };
    mTFet = new BarMeter("NHIỆT MOSFET", "°C", 0, 120, 1);
    mVBar = new BarMeter("ĐIỆN ÁP PIN", "V", 0, 50, 1);
    prot(0, mTFet, &mThermState, &mThermInfo);
    prot(1, mVBar, &mVoltState, &mVoltInfo);
    pg->setRowMinimumHeight(4, 6);
    pg->addWidget(mkTrLabel("LỖI GẦN NHẤT", "LAST FAULT", uiFont(8, true, 1.2), RDim), 5, 0, 1, 2);
    mLastFaultL = mkLabel(trT("Chưa có lỗi", "No faults"), uiFont(8, true), RDim);
    mLastFaultL->setWordWrap(true);
    pg->addWidget(mLastFaultL, 6, 0, 1, 2);
    pg->setRowStretch(7, 1);
    top->addWidget(pp, 2);
    v->addLayout(top, 1);

    // ----- Hàng dưới: đồ thị 30 s gần nhất -----
    QHBoxLayout *plots = new QHBoxLayout;
    plots->setSpacing(10);
    mPlotRpm = new ScopePlot("TỐC ĐỘ ROTOR (ƯỚC LƯỢNG KHÔNG CẢM BIẾN)", "vòng/phút");
    mPlotRpm->addSeries("n", RGreen);
    mPlotRpm->setLegendDecimals(0);
    mPlotI = new ScopePlot("DÒNG PHA", "A");
    mPlotI->addSeries("I", ROrange);
    plots->addWidget(mPlotRpm, 1);
    plots->addWidget(mPlotI, 1);
    v->addLayout(plots, 1);
    return w;
}

// ---------------------------------------------------------------------------
// Thanh dưới cùng: trạng thái lỗi + ghi log
// ---------------------------------------------------------------------------
QHBoxLayout *DashPage::buildFooter()
{
    QHBoxLayout *foot = new QHBoxLayout;
    foot->setSpacing(8);

    mFault = new QLabel;
    mFault->setFont(uiFont(9, true, 1));
    mFault->setMinimumWidth(320);
    foot->addWidget(mFault, 0);

    mLogInfo = mkLabel(folderText(), uiFont(8), RDim);
    mLogInfo->setWordWrap(true);
    mLogInfo->setToolTip(QDir::toNativeSeparators(logDir()));
    mLogInfo->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    mLogInfo->setMinimumHeight(30);
    foot->addWidget(mLogInfo, 1);

    mRecBtn = mkButton(trT("●  GHI LOG", "●  RECORD LOG"), BtnRec, true);
    foot->addWidget(mRecBtn, 0);
    return foot;
}

// ---------------------------------------------------------------------------
// Trang 2: BẢO TRÌ - thông số trong ESC, nhận dạng tham số, cài đặt, file log, DEMO
// ---------------------------------------------------------------------------
QWidget *DashPage::buildMaintPage()
{
    QWidget *w = new QWidget;
    QHBoxLayout *h = new QHBoxLayout(w);
    h->setContentsMargins(0, 10, 0, 0);
    h->setSpacing(10);

    // ----- Cột 1: thông số đang lưu trong ESC -----
    QFrame *pc = mkPanel();
    QVBoxLayout *cv = new QVBoxLayout(pc);
    cv->setContentsMargins(16, 10, 16, 10);
    cv->setSpacing(4);
    cv->addWidget(mkTrLabel("THÔNG SỐ ĐANG LƯU TRONG ESC", "STORED ESC PARAMETERS", uiFont(8, true, 1.5), RDim));
    mCfgSrc = mkLabel(trT("Chưa đọc cấu hình", "Config not read"), uiFont(8), RDim);
    cv->addWidget(mCfgSrc);

    QGridLayout *g = new QGridLayout;
    g->setVerticalSpacing(2);
    g->setColumnStretch(0, 1);
    int r = 0;
    auto sec = [&](const char *vi, const char *en) {
        g->addWidget(mkTrLabel(vi, en, uiFont(7, true, 1.5), RCyan), r, 0, 1, 2);
        ++r;
    };
    auto row = [&](const char *vi, const char *en, QLabel **out) {
        g->addWidget(mkTrLabel(vi, en, uiFont(8, true), RDim), r, 0);
        *out = mkLabel("--", monoFont(8), RText);
        (*out)->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        g->addWidget(*out, r, 1);
        ++r;
    };
    sec("ĐỘNG CƠ", "MOTOR");
    row("Số cực (cặp cực)", "Poles (pole pairs)", &mCfgPoles);
    row("Điện trở pha R", "Phase resistance R", &mCfgR);
    row("Điện cảm L", "Inductance L", &mCfgL);
    row("Từ thông λ (ψm)", "Flux linkage λ (ψm)", &mCfgLambda);
    row("Chế độ cảm biến", "Sensor mode", &mCfgSensor);
    sec("KHỞI ĐỘNG KHÔNG CẢM BIẾN", "SENSORLESS STARTUP");
    row("Định vị rotor", "Rotor align", &mCfgLock);
    row("Kéo vòng hở (ramp)", "Open-loop ramp", &mCfgRamp);
    row("Giữ vòng hở", "Open-loop hold", &mCfgOl);
    row("Tốc độ vòng hở", "Open-loop speed", &mCfgOlRpm);
    sec("GIỚI HẠN & BẢO VỆ", "LIMITS & PROTECTION");
    row("Dòng motor tối đa", "Max motor current", &mCfgImax);
    row("Dòng pin max / min", "Battery current max / min", &mCfgIin);
    row("Nhiệt FET giảm / ngắt", "FET temp start / end", &mCfgTemp);
    row("Điện áp min / max", "Voltage min / max", &mCfgVolt);
    row("Pin yếu giảm / cắt", "Battery cut start / end", &mCfgCut);
    g->setRowStretch(r, 1);
    cv->addLayout(g, 1);

    mBtnRead = mkButton("", BtnBase);
    bindBtnTr(mBtnRead, "ĐỌC LẠI CẤU HÌNH TỪ ESC", "READ CONFIG FROM ESC");
    cv->addWidget(mBtnRead);
    h->addWidget(pc, 4);

    // ----- Cột 2: nhận dạng tham số (detect) -----
    QFrame *pd = mkPanel();
    QVBoxLayout *dv = new QVBoxLayout(pd);
    dv->setContentsMargins(16, 10, 16, 10);
    dv->setSpacing(5);
    dv->addWidget(mkTrLabel("NHẬN DẠNG THAM SỐ MOTOR", "MOTOR PARAMETER DETECTION", uiFont(8, true, 1.5), RDim));

    QLabel *warn = mkTrLabel("AN TOÀN: nhấc bánh xe khỏi mặt đất hoặc tháo xích, motor không tải "
                             "và được cố định chắc. Motor sẽ quay và phát tiếng ồn khi đo. "
                             "Cách ngắt chắc chắn nhất là ngắt nguồn.",
                             "SAFETY: lift the wheel off the ground or remove the chain, keep the motor "
                             "unloaded and firmly mounted. The motor will spin and emit noise during detection. "
                             "Disconnecting power is the safest shutoff.",
                             uiFont(8, true), ROrange);
    warn->setWordWrap(true);
    dv->addWidget(warn);

    mBtnRL = mkButton("", BtnBase);
    bindBtnTr(mBtnRL, "1.  ĐO R && L  (chỉ đo, không ghi ESC)", "1.  MEASURE R && L  (measure only, no write)");
    dv->addWidget(mBtnRL);
    mRLres = mkLabel(trT("Chưa đo", "Not measured"), monoFont(9, false), RText);
    mRLres->setWordWrap(true);
    dv->addWidget(mRLres);

    auto spin = [&](double lo, double hi, double val, int dec, const QString &suffix,
                    const char *tipVi, const char *tipEn) {
        QDoubleSpinBox *s = new QDoubleSpinBox;
        s->setRange(lo, hi);
        s->setDecimals(dec);
        s->setValue(val);
        s->setSuffix(suffix);
        bindTipTr(s, tipVi, tipEn);
        s->setFont(uiFont(9));
        s->setStyleSheet(fieldCss());
        return s;
    };
    mSpLoss = spin(1, 1000, 30, 0, " W",
                   "Tổn hao công suất tối đa cho phép khi đo. Bắt đầu nhỏ, tăng dần nếu detect báo lỗi.",
                   "Maximum allowed power loss during detection. Start low and increase if detection fails.");
    mSpIinMin = spin(-200, 0, -5, 1, " A",
                     "Dòng pin tối thiểu (âm = cho phép hãm tái sinh).",
                     "Minimum battery current (negative = allow regenerative braking).");
    mSpIinMax = spin(0, 200, 10, 1, " A",
                     "Dòng pin tối đa.",
                     "Maximum battery current.");
    mSpOpenRpm = spin(50, 5000, 400, 0, "",
                      "ERPM khi chạy vòng hở lúc khởi động.",
                      "Open-loop ERPM during startup.");
    mSpSlErpm = spin(200, 20000, 2000, 0, "",
                     "ERPM từ đó chuyển sang điều khiển không cảm biến.",
                     "ERPM threshold to transition to sensorless control.");

    QGridLayout *pg = new QGridLayout;
    pg->setHorizontalSpacing(8);
    pg->setVerticalSpacing(4);
    pg->setColumnStretch(1, 1);
    pg->setColumnStretch(3, 1);
    pg->addWidget(mkTrLabel("Tổn hao tối đa", "Max power loss", uiFont(8), RDim), 0, 0);
    pg->addWidget(mSpLoss, 0, 1);
    pg->addWidget(mkTrLabel("I pin min", "I batt min", uiFont(8), RDim), 1, 0);
    pg->addWidget(mSpIinMin, 1, 1);
    pg->addWidget(mkTrLabel("I pin max", "I batt max", uiFont(8), RDim), 1, 2);
    pg->addWidget(mSpIinMax, 1, 3);
    pg->addWidget(mkTrLabel("ERPM hở", "Open ERPM", uiFont(8), RDim), 2, 0);
    pg->addWidget(mSpOpenRpm, 2, 1);
    pg->addWidget(mkTrLabel("ERPM SL", "SL ERPM", uiFont(8), RDim), 2, 2);
    pg->addWidget(mSpSlErpm, 2, 3);
    dv->addLayout(pg);

    mBtnAll = mkButton("", BtnAccent);
    bindBtnTr(mBtnAll, "2.  DETECT FOC && GHI VÀO ESC", "2.  DETECT FOC && WRITE TO ESC");
    dv->addWidget(mBtnAll);
    mBtnRestore = mkButton("", BtnBase);
    bindBtnTr(mBtnRestore, "KHÔI PHỤC CẤU HÌNH CŨ", "RESTORE PREVIOUS CONFIG");
    dv->addWidget(mBtnRestore);

    mDetStatus = new QLabel;
    mDetStatus->setWordWrap(true);
    mDetStatus->setFont(uiFont(9, true, 1));
    setDetMsg(DetMsgReady, RDim);
    dv->addWidget(mDetStatus);

    // Vị trí rotor: góc điện ước lượng θ̂ của bộ quan sát
    dv->addSpacing(8);
    dv->addWidget(mkTrLabel("VỊ TRÍ ROTOR  (GÓC ĐIỆN ƯỚC LƯỢNG)",
                            "ROTOR POSITION  (EST. ELECTRICAL ANGLE)",
                            uiFont(8, true, 1.5), RDim));
    QHBoxLayout *ph = new QHBoxLayout;
    ph->setSpacing(12);
    mDial = new RotorDial;
    ph->addWidget(mDial, 0);
    QVBoxLayout *pv = new QVBoxLayout;
    pv->setSpacing(6);
    mBtnPos = mkButton(trT("BẬT HIỂN THỊ", "SHOW ANGLE"), BtnToggle, true);
    pv->addWidget(mBtnPos);
    QLabel *posHint = mkTrLabel("ESC gửi góc 100 lần/giây. Kim theo kịp khi quay chậm (quay tay bánh xe); "
                                "khi đứng yên góc không phản ánh vị trí thật; khi quay nhanh kim nhảy cóc "
                                "vì lấy mẫu không kịp.",
                                "ESC streams angle at 100 Hz. The pointer tracks smoothly at low speed (turning the "
                                "wheel by hand); at standstill the angle is not true position; at high speed it skips "
                                "due to sampling rate.",
                                uiFont(8), RDim);
    posHint->setWordWrap(true);
    pv->addWidget(posHint);
    pv->addStretch(1);
    ph->addLayout(pv, 1);
    dv->addLayout(ph);
    dv->addStretch(1);
    h->addWidget(pd, 4);
    connect(mBtnPos, &QPushButton::toggled, this, &DashPage::setRotorPos);

    // ----- Cột 3: cài đặt lưu trên máy, file log, DEMO -----
    QFrame *ps = mkPanel();
    QVBoxLayout *sv = new QVBoxLayout(ps);
    sv->setContentsMargins(16, 10, 16, 10);
    sv->setSpacing(5);
    sv->addWidget(mkTrLabel("CÀI ĐẶT", "SETTINGS", uiFont(8, true, 1.5), RDim));

    sv->addSpacing(4);
    mSetInfo = mkLabel("", uiFont(8), RText);
    mSetInfo->setWordWrap(true);
    sv->addWidget(mSetInfo);

    sv->addSpacing(8);
    sv->addWidget(mkTrLabel("FILE LOG", "LOG FILES", uiFont(8, true, 1.5), RDim));
    QLabel *logHint = mkTrLabel("App tự ghi log CSV khi có kết nối ESC (nút GHI LOG ở cuối màn hình). "
                                "Mỗi lần dừng ghi có thêm một file tổng kết.",
                                "Automatically logs CSV data when connected to ESC (RECORD LOG button at the bottom). "
                                "Stopping creates an additional summary file.",
                                uiFont(8), RDim);
    logHint->setWordWrap(true);
    sv->addWidget(logHint);
    QHBoxLayout *lr = new QHBoxLayout;
    lr->setSpacing(8);
    mOpenBtn = mkButton("", BtnBase);
    bindBtnTr(mOpenBtn, "MỞ THƯ MỤC LOG", "OPEN LOG FOLDER");
    mFolderBtn = mkButton("", BtnBase);
    bindBtnTr(mFolderBtn, "ĐỔI NƠI LƯU", "CHANGE FOLDER");
    lr->addWidget(mOpenBtn, 1);
    lr->addWidget(mFolderBtn, 1);
    sv->addLayout(lr);

    sv->addSpacing(8);
    sv->addWidget(mkTrLabel("CHẾ ĐỘ DEMO", "DEMO MODE", uiFont(8, true, 1.5), RDim));
    QLabel *demoHint = mkTrLabel("Chạy số liệu giả lập để trình bày khi chưa cắm ESC. "
                                 "Tự tắt khi có dữ liệu thật.",
                                 "Generates sample telemetry for demonstration without an ESC connected. "
                                 "Turns off automatically when live data arrives.",
                                 uiFont(8), RDim);
    demoHint->setWordWrap(true);
    sv->addWidget(demoHint);
    mDemoBtn = mkButton("", BtnToggle, true);
    bindBtnTr(mDemoBtn, "CHẠY DEMO", "RUN DEMO");
    sv->addWidget(mDemoBtn);
    sv->addStretch(1);
    h->addWidget(ps, 3);

    mDetTimer = new QTimer(this);
    mDetTimer->setSingleShot(true);
    connect(mDetTimer, &QTimer::timeout, this, &DashPage::onDetTimeout);
    connect(mBtnRead, &QPushButton::clicked, this, &DashPage::onReadConf);
    connect(mBtnRL, &QPushButton::clicked, this, &DashPage::onDetectRL);
    connect(mBtnAll, &QPushButton::clicked, this, &DashPage::onDetectAll);
    connect(mBtnRestore, &QPushButton::clicked, this, &DashPage::onRestoreConf);

    return w;
}

// ===========================================================================
// DashPage: cấu hình ESC và các đại lượng suy ra
// ===========================================================================
namespace {

// Thang đo gọn: làm tròn lên theo bước 1-2-2,5-5 của x/8
double niceScale(double x)
{
    if (x <= 0.0) {
        return 1.0;
    }
    const double st = niceCeil(x / 8.0);
    return std::ceil(x / st) * st;
}

} // namespace

void DashPage::loadCfgFromEsc()
{
    ConfigParams *c = mVesc->mcConfig();
    auto d = [c](const char *n, double def) { return c->hasParam(n) ? c->getParamDouble(n) : def; };
    auto i = [c](const char *n, int def) { return c->hasParam(n) ? c->getParamInt(n) : def; };
    auto e = [c](const char *n, int def) { return c->hasParam(n) ? c->getParamEnum(n) : def; };

    Cfg g;
    g.valid = true;
    g.readAt = QDateTime::currentDateTime().toString("HH:mm:ss");
    g.poles = i("si_motor_poles", 14);
    g.lambda = d("foc_motor_flux_linkage", 0.0);
    g.r = d("foc_motor_r", 0.0);
    g.l = d("foc_motor_l", 0.0);
    g.sensorMode = e("foc_sensor_mode", 0);
    g.iMax = d("l_current_max", 20.0);
    g.iMin = d("l_current_min", -20.0);
    g.inMax = d("l_in_current_max", 10.0);
    g.inMin = d("l_in_current_min", -5.0);
    g.tFetStart = d("l_temp_fet_start", 70.0);
    g.tFetEnd = d("l_temp_fet_end", 90.0);
    g.vMin = d("l_min_vin", 28.0);
    g.vMax = d("l_max_vin", 45.0);
    g.cutStart = d("l_battery_cut_start", 33.0);
    g.cutEnd = d("l_battery_cut_end", 30.0);
    g.tLock = d("foc_sl_openloop_time_lock", 0.0);
    g.tRamp = d("foc_sl_openloop_time_ramp", 0.1);
    g.tConst = d("foc_sl_openloop_time", 0.05);
    g.hyst = d("foc_sl_openloop_hyst", 0.1);
    g.olRpm = d("foc_openloop_rpm", 1500.0);
    g.olRpmLow = d("foc_openloop_rpm_low", 0.0);
    g.slErpm = d("foc_sl_erpm", 2500.0);

    mCfgEsc = g;
    if (mLink != LinkDemo) {
        mCfg = g;
    }
}

// Cấu hình giả lập cho chế độ DEMO: motor 250 W, pin 36 V (10S Li-ion)
void DashPage::setDemoCfg()
{
    Cfg g;
    g.valid = true;
    g.readAt = "DEMO";
    g.poles = 16;
    g.lambda = 0.036;
    g.r = 0.12;
    g.l = 250e-6;
    g.sensorMode = 0;
    g.iMax = 20.0;
    g.iMin = -20.0;
    g.inMax = 10.0;
    g.inMin = -5.0;
    g.tFetStart = 70.0;
    g.tFetEnd = 90.0;
    g.vMin = 28.0;
    g.vMax = 45.0;
    g.cutStart = 33.0;
    g.cutEnd = 30.0;
    g.tLock = 0.3;
    g.tRamp = 0.5;
    g.tConst = 0.3;
    g.hyst = 0.1;
    g.olRpm = 1200.0;
    g.olRpmLow = 0.0;
    g.slErpm = 2500.0;
    mCfg = g;
}

double DashPage::polePairs() const
{
    return qMax(1.0, std::floor(mCfg.poles / 2.0));
}

double DashPage::rpmFromErpm(double erpm) const
{
    return erpm / polePairs();
}

int DashPage::battNominal() const
{
    return kBattNominalV;
}

double DashPage::ratedCurrent() const
{
    return kRatedI;
}

// Hệ số giảm dòng do nhiệt (giống firmware): 1 dưới mức 1, giảm tuyến tính tới 0 ở mức 2
double DashPage::thermalFactor(double tFet) const
{
    if (tFet < mCfg.tFetStart) {
        return 1.0;
    }
    if (tFet >= mCfg.tFetEnd || mCfg.tFetEnd <= mCfg.tFetStart) {
        return 0.0;
    }
    return (mCfg.tFetEnd - tFet) / (mCfg.tFetEnd - mCfg.tFetStart);
}

void DashPage::applyCfgToUi()
{
    const Cfg &c = mCfg;
    const double pp = polePairs();
    const int vNom = battNominal();

    // ----- Trang GIÁM SÁT: thang đo theo cấu hình -----
    double nMax = 1000.0;
    if (c.lambda > 0.0) {
        // Tốc độ không tải lý thuyết ở điện áp danh định: ωe = (Vdc / √3) / λ
        nMax = (vNom / std::sqrt(3.0)) / c.lambda / pp * 60.0 / (2.0 * kPI) * 1.1;
    }
    mGRpm->setBaseMax(niceScale(nMax));
    mGRpm->setMarks(QVector<QPair<double, int> >());

    QVector<QPair<double, int> > im;
    im << qMakePair(c.iMax, int(RYellow));
    mGIph->setBaseMax(niceScale(c.iMax * 1.15));
    mGIph->setMarks(im);

    mGP->setBaseMax(400.0);
    QVector<QPair<double, int> > pm;
    pm << qMakePair(kRatedPowerW, int(RYellow));
    mGP->setMarks(pm);
    mPlotRpm->clearHLines();

    // ----- Bảo vệ: vùng màu theo ngưỡng trong ESC -----
    mTFet->setLimits(0.0, 120.0);
    mTFet->clearZones();
    mTFet->addZone(-1e9, c.tFetStart, RGreen);
    mTFet->addZone(c.tFetStart, c.tFetEnd, ROrange);
    mTFet->addZone(c.tFetEnd, 1e9, RRed);
    mTFet->addMark(c.tFetStart, vn(c.tFetStart, 0) + "°");
    mTFet->addMark(c.tFetEnd, vn(c.tFetEnd, 0) + "°");

    const double vLo = qMax(0.0, std::floor(qMin(c.vMin, vNom * 0.7)) - 2.0);
    const double vHi = std::ceil(qMax(c.vMax, vNom * 1.25)) + 2.0;
    mVBar->setLimits(vLo, vHi);
    mVBar->clearZones();
    mVBar->addZone(-1e9, c.vMin, RRed);
    mVBar->addZone(c.vMin, c.cutStart, ROrange);
    mVBar->addZone(c.cutStart, c.vMax, RGreen);
    mVBar->addZone(c.vMax, 1e9, RRed);
    mVBar->addMark(c.vMin, vn(c.vMin, 0) + " V");
    mVBar->addMark(c.cutStart, vn(c.cutStart, 0) + " V");
    mVBar->addMark(c.vMax, vn(c.vMax, 0) + " V");
    mVoltInfo->setText(trT("Thấp áp < %1 V  •  pin yếu %2–%3 V  •  quá áp > %4 V",
                           "Under-volt < %1 V  •  low batt %2–%3 V  •  over-volt > %4 V")
                       .arg(vn(c.vMin, 1), vn(c.cutStart, 1), vn(c.cutEnd, 1), vn(c.vMax, 1)));

    // ----- Trang BẢO TRÌ + đầu trang -----
    mSetInfo->setText(trT("Đang dùng: hệ pin %1 V  •  dòng định mức %2 A.",
                          "Active: %1 V battery  •  rated current %2 A.")
                      .arg(vNom).arg(vn(ratedCurrent(), 0)));
    fillConfig();
    setStageUi();
    updateHeaderInfo();
}

void DashPage::updateHeaderInfo()
{
    const Cfg &c = mCfg;
    QStringList parts;
    if (mLink == LinkDemo) {
        parts << "DEMO";
    }
    parts << trT("Pin %1 V", "Battery %1 V").arg(battNominal());
    if (!c.readAt.isEmpty()) {
        parts << trT("%1 cặp cực", "%1 pole pairs").arg(vn(polePairs(), 0));
        parts << (c.lambda > 0.0 ? QString("λ %1 mWb").arg(vn(c.lambda * 1e3, 1))
                                 : trT("chưa có λ", "no λ"));
        parts << QString("Imax %1 A").arg(vn(c.iMax, 0));
        parts << sensorModeVi(c.sensorMode);
        if (mLink != LinkDemo && !mCfgEsc.valid) {
            parts << trT("cấu hình cũ", "cached config");
        }
    } else {
        parts << (mLink == LinkConnected ? trT("đang đọc cấu hình ESC...", "reading ESC config...")
                                         : trT("chưa đọc cấu hình ESC", "ESC config not read"));
    }
    mInfo->setText(parts.join(" · "));
}

// ===========================================================================
// DashPage: trạng thái kết nối
// ===========================================================================
void DashPage::updateLinkUi()
{
    QString st, sub;
    int role = ROrange;
    UsbIndicator::State us = UsbIndicator::Scanning;

    switch (mLink) {
    case LinkScanning:
        st = trT("ĐANG TÌM ESC...", "SCANNING FOR ESC...");
        sub = mScanNote.isEmpty()
                ? trT("Cắm cáp USB vào ESC (tự động dò cổng)", "Plug USB cable into ESC (auto-scan)")
                : mScanNote;
        role = ROrange;
        us = UsbIndicator::Scanning;
        break;
    case LinkWaiting:
        st = trT("ĐANG ĐỢI DỮ LIỆU", "WAITING FOR DATA");
        sub = trT("Đã mở cổng, chờ ESC phản hồi", "Port opened, waiting for ESC response");
        role = ROrange;
        us = UsbIndicator::Scanning;
        break;
    case LinkConnected:
        st = trT("ĐÃ KẾT NỐI", "CONNECTED");
        sub = mRateHz > 0.1
                ? trT("Dữ liệu realtime  •  %1 Hz", "Live telemetry  •  %1 Hz").arg(mRateHz, 0, 'f', 0)
                : trT("Dữ liệu realtime", "Live telemetry");
        role = RGreen;
        us = UsbIndicator::Connected;
        break;
    case LinkLost:
        st = trT("MẤT KẾT NỐI", "CONNECTION LOST");
        sub = trT("Đang thử kết nối lại...", "Trying to reconnect...");
        role = RRed;
        us = UsbIndicator::Lost;
        break;
    case LinkDemo:
        st = trT("CHẾ ĐỘ DEMO", "DEMO MODE");
        sub = trT("Dữ liệu giả lập, chưa có ESC", "Sample data, no ESC connected");
        role = RCyan;
        us = UsbIndicator::Demo;
        break;
    }

    mStatus->setText(st);
    styleLabel(mStatus, role);
    mSub->setText(sub);
    mUsb->setState(us);
}

void DashPage::setLink(Link l)
{
    if (l == mLink) {
        return;
    }

    const Link prev = mLink;
    mLink = l;
    updateLinkUi();

    // Log tự động (bắt đầu khi có kết nối thật) thì dừng khi mất kết nối
    if (mRecAuto && mRecBtn->isChecked() && (l == LinkLost || l == LinkScanning)) {
        mRecBtn->setChecked(false);
    }

    // Mất kết nối khi đang thao tác thiết lập motor: hủy thao tác
    if ((l == LinkLost || l == LinkScanning) && mDetStage != DetIdle) {
        mDetTimer->stop();
        mDetStage = DetIdle;
        setDetBusy(false);
        setDetMsg(DetMsgLost, RRed);
    }

    if (l != LinkConnected) {
        mCfgRequested = false;
        mCfgTries = 0;
    }
    if (l == LinkLost || l == LinkScanning) {
        mCfgEsc.valid = false;
    }

    // Vào/ra DEMO: không trộn số liệu giả lập với số liệu thật
    if ((l == LinkDemo) != (prev == LinkDemo)) {
        if (l == LinkDemo) {
            setDemoCfg();
            mDemoErpm = 0.0;
        } else {
            mCfg = mCfgEsc.readAt.isEmpty() ? Cfg() : mCfgEsc;
        }
        resetSession();
        applyCfgToUi();
    }

    if (l == LinkScanning || l == LinkLost || (l == LinkWaiting && prev == LinkDemo)) {
        resetDisplay();
    }

    // Có dữ liệu thật: tự bắt đầu ghi log
    if (l == LinkConnected && kAutoLog && !mRecBtn->isChecked()) {
        mRecAuto = true;
        mRecBtn->setChecked(true);
    }

    if (l != LinkConnected && l != LinkDemo) {
        mStage = StIdle;
        mStageFault = false;
    }

    // Vị trí rotor: bật lại sau khi kết nối lại, xóa kim khi không có dữ liệu
    if (mPosOn && l == LinkConnected) {
        mVesc->commands()->setDetect(DISP_POS_MODE_OBSERVER);
    }
    if (l != LinkConnected && l != LinkDemo) {
        mDial->clear();
    }
    updateHeaderInfo();
    setStageUi();
    fillConfig();
}

void DashPage::resetStats()
{
    mMaxTempFet = 0.0;
    mMinVin = 0.0;
    mMaxVin = 0.0;
    mFaultCount = 0;
    mOtCount = 0;
    mVoltCount = 0;
    mLastFault = 0;
    mThermLevel = -1;
    mVoltLevel = -1;
    mMaxRpmSeen = 0.0;

    mThermState->setText("--");
    styleLabel(mThermState, RDim);
    mVoltState->setText("--");
    styleLabel(mVoltState, RDim);
}

void DashPage::resetSession()
{
    resetStats();
    mEvents.clear();
    mHasLastFaultEvt = false;
    mCurFaultRaw.clear();
    mLastFaultL->setText(trT("Chưa có lỗi", "No faults"));
    styleLabel(mLastFaultL, RDim);
}

void DashPage::resetDisplay()
{
    mHasLive = false;
    mGIph->resetScale();
    mGRpm->resetScale();
    mGP->resetScale();
    mGRpm->setSubText("");
    mGIph->setSubText("");
    mGP->setSubText("");
    mPlotRpm->clear();
    mPlotI->clear();
    mTFet->setValue(0);
    mVBar->setValue(0);
    mThermInfo->setText("");
    mStage = StIdle;
    mStageFault = false;
    setStageUi();
    setFault(0, trT("●  CHƯA CÓ DỮ LIỆU", "●  NO DATA"));
}

void DashPage::setFault(int level, const QString &text)
{
    if (level == mFaultLevel && text == mFaultText) {
        return;
    }
    mFaultLevel = level;
    mFaultText = text;
    setBadge(mFault, text, level == 2 ? RRed : (level == 1 ? RGreen : RDim));
}

void DashPage::addEvent(const QString &text, int level)
{
    const QString line = QString("%1  %2").arg(QDateTime::currentDateTime().toString("HH:mm:ss"), text);
    mEvents.append(line);
    if (mEvents.size() > 500) {
        mEvents.removeFirst();
    }

    // Lỗi (mức 2) hiện ở ô "LỖI GẦN NHẤT" của trang GIÁM SÁT
    if (level == 2) {
        mLastFaultL->setText(line);
        styleLabel(mLastFaultL, RRed);
    }
}

// ===========================================================================
// DashPage: vòng lặp chính
// ===========================================================================
void DashPage::onTick()
{
    const qint64 now = mClock.elapsed();
    const bool connected = mVesc->isPortConnected();   // chỉ là "cổng ESC đang mở"
    if (connected) {
        mVesc->commands()->getValues();
    } else if (!mScanBusy && now >= mScanNextMs) {
        startPortScan();
    }

    const bool fresh = (now - mLastDataMs) < 1500;

    if (connected && fresh) {
        setLink(LinkConnected);
    } else if (mDemoBtn->isChecked()) {
        // DEMO ưu tiên hơn "đang đợi dữ liệu": không nhấp nháy khi cổng COM mở/đóng liên tục
        setLink(LinkDemo);
        demoTick();
    } else if (connected) {
        setLink(LinkWaiting);
    } else {
        setLink(mWasConnected ? LinkLost : LinkScanning);
    }

    // Đọc cấu hình motor ngay khi có kết nối (thử lại tối đa 3 lần)
    if (mLink == LinkConnected && mDetStage == DetIdle) {
        if (!mCfgRequested) {
            mCfgRequested = true;
            mCfgReqMs = now;
            mCfgTries = 1;
            mVesc->commands()->getMcconf();
            updateHeaderInfo();
        } else if (!mCfgEsc.valid && now - mCfgReqMs > 3000 && mCfgTries < 3) {
            ++mCfgTries;
            mCfgReqMs = now;
            mVesc->commands()->getMcconf();
        }
    }

    if (mLink == LinkConnected) {
        const QString s = trT("Dữ liệu realtime  •  %1 Hz", "Live telemetry  •  %1 Hz").arg(mRateHz, 0, 'f', 0);
        if (s != mSub->text()) {
            mSub->setText(s);
        }
    }

    // Trục thời gian của các đồ thị realtime
    const double dtPlot = (mLink == LinkConnected && mRateHz > 1.0) ? 1.0 / mRateHz
                                                                    : double(kPollMs) / 1000.0;
    mPlotRpm->setSampleDt(dtPlot);
    mPlotI->setSampleDt(dtPlot);
    updateLogInfo();
}

// Liệt kê cổng ở luồng nền để giao diện không bị chặn; kết quả trả về luồng giao diện
void DashPage::startPortScan()
{
    mScanBusy = true;
    auto found = std::make_shared<PortScan>();
    QThread *t = QThread::create([found]() { *found = findEscPorts(); });
    connect(t, &QThread::finished, this, [this, found]() { onPortScanDone(found->esc, found->others); });
    connect(t, &QThread::finished, t, &QObject::deleteLater);
    mScanThread = t;
    t->start();
}

void DashPage::onPortScanDone(const QStringList &escPorts, const QStringList &otherPorts)
{
    mScanBusy = false;
    mScanNextMs = mClock.elapsed() + kScanMs;

    // Không thấy ESC nhưng có cổng khác: báo tên để người dùng biết app đã bỏ qua chúng
    mOtherPorts = (escPorts.isEmpty() && !otherPorts.isEmpty()) ? otherPorts : QStringList();
    mScanNote = !mOtherPorts.isEmpty()
            ? trT("Chưa thấy cổng USB của ESC (bỏ qua %1)",
                  "No ESC USB port found (skipped %1)").arg(mOtherPorts.join(", "))
            : QString();
    if (mLink == LinkScanning) {
        mSub->setText(mScanNote.isEmpty()
                      ? trT("Cắm cáp USB vào ESC (tự động dò cổng)", "Plug USB cable into ESC (auto-scan)")
                      : mScanNote);
    }

    if (escPorts.isEmpty() || mVesc->isPortConnected()) {
        return;
    }
    // Có cổng của ESC: mở trực tiếp. VescInterface tự hỏi phiên bản firmware
    // và tự đóng cổng nếu ESC không trả lời.
    const QString port = escPorts.at(mScanTry++ % escPorts.size());
    if (mVesc->openSerialPort(port)) {
        addEvent(trT("Đã mở cổng USB của ESC: ", "Opened ESC USB port: ") + port.section('\\', -1), 0);
    }
}

void DashPage::onValues(MC_VALUES v, unsigned int)
{
    const qint64 now = mClock.elapsed();
    const qint64 dtMs = now - mLastDataMs;
    if (dtMs > 0 && dtMs < 1000) {
        const double inst = 1000.0 / double(dtMs);
        mRateHz = (mRateHz < 0.1) ? inst : (mRateHz * 0.9 + inst * 0.1);
    }
    mLastDataMs = now;
    mWasConnected = true;   // chỉ coi là đã kết nối khi ESC thật sự trả số liệu

    // Đã có dữ liệu thật thì bỏ chế độ demo
    if (mDemoBtn->isChecked()) {
        mDemoBtn->setChecked(false);
    }
    if (mLink != LinkConnected && mVesc->isPortConnected()) {
        setLink(LinkConnected);
    }

    applyValues(v);
}

void DashPage::refreshLiveSubText()
{
    if (!mHasLive) {
        return;
    }
    const MC_VALUES &v = mLastVal;
    const double rpm = rpmFromErpm(v.rpm);
    const double pin = v.v_in * v.current_in;
    const double f = thermalFactor(v.temp_mos);
    mGRpm->setSubText(QString("%1 ERPM").arg(vn(v.rpm, 0)));
    mGIph->setSubText(trT("giới hạn %1 A", "limit %1 A").arg(vn(mCfg.iMax * f, 1)));
    mGP->setSubText(trT("%1 % của %2 W", "%1 % of %2 W")
                    .arg(vn(pin / kRatedPowerW * 100.0, 0), vn(kRatedPowerW, 0)));
}

void DashPage::applyValues(const MC_VALUES &v)
{
    mHasLive = true;
    mLastVal = v;
    const double rpm = rpmFromErpm(v.rpm);
    const double iabs = std::fabs(v.current_motor);
    const double pin = v.v_in * v.current_in;
    mMaxRpmSeen = qMax(mMaxRpmSeen, std::fabs(rpm));

    // ----- Đồng hồ và đồ thị -----
    mGRpm->setValue(rpm);
    mGIph->setValue(v.current_motor);
    mGP->setValue(pin);
    refreshLiveSubText();
    mPlotRpm->push(0, rpm);
    mPlotI->push(0, v.current_motor);

    // ----- Bảo vệ và giai đoạn điều khiển -----
    updateProtection(v);
    updateStage(v);

    if (mLogFile.isOpen()) {
        logSample(v, rpm, iabs);
    }
}

// ---------------------------------------------------------------------------
// Giai đoạn điều khiển, suy ra từ dòng, tốc độ và thời gian khởi động trong cấu hình
// (firmware VESC không gửi trạng thái này qua COMM_GET_VALUES)
// ---------------------------------------------------------------------------
void DashPage::updateStage(const MC_VALUES &v)
{
    const qint64 now = mClock.elapsed();
    const Cfg &c = mCfg;
    const double erpmAbs = std::fabs(v.rpm);
    const double drive = qMax(std::fabs(v.iq), std::fabs(v.current_motor));
    mStageFault = (int(v.fault_code) != 0);

    // Tốc độ dưới mức này thì firmware chạy trình tự vòng hở (phụ thuộc dòng)
    const double frac = c.iMax > 0.0 ? qMin(1.0, std::fabs(v.iq) / c.iMax) : 1.0;
    const double olMax = c.olRpm * (c.olRpmLow + (1.0 - c.olRpmLow) * frac);
    const Stage firstOl = (c.tLock > 0.001) ? StAlign : StOpenLoop;

    // Chỉ coi là NGHỈ khi cả dòng nhỏ (< kKeepA) VÀ rotor đã dừng (< kIdleErpm) trong 300 ms.
    // Khi chạy không tải ở tốc độ cao (vd. 1300 rpm), dòng pha có thể chỉ ~0,1 A nhưng vẫn đang chạy VÒNG KÍN.
    if (drive < kKeepA && erpmAbs < kIdleErpm) {
        if (mQuietSinceMs < 0) {
            mQuietSinceMs = now;
        }
    } else {
        mQuietSinceMs = -1;
    }
    const bool quiet = mQuietSinceMs >= 0 && now - mQuietSinceMs >= 300;

    if (mStageFault || quiet) {
        mStage = StIdle;
        mSlowSinceMs = -1;
    } else if (c.sensorMode == 2) {
        mStage = (erpmAbs < c.slErpm) ? StHall : StObserver;
    } else if (c.sensorMode != 0) {
        mStage = StRunning;
    } else if (mStage == StIdle || mStage == StHall || mStage == StObserver || mStage == StRunning) {
        if (erpmAbs >= qMax(olMax, kIdleErpm)) {
            mStage = StClosed;
        } else if (drive > kStartTrigA) {
            mStageT0 = now;
            mStage = firstOl;
        }
    } else if (mStage == StAlign || mStage == StOpenLoop) {
        const double el = (now - mStageT0) / 1000.0;
        if (c.tLock > 0.001 && el < c.hyst + c.tLock) {
            mStage = StAlign;
        } else if (el < c.hyst + c.tLock + c.tRamp + c.tConst) {
            mStage = StOpenLoop;
        } else {
            mStage = StClosed;
            mSlowSinceMs = -1;
        }
    } else if (mStage == StClosed) {
        // Tốc độ tụt dưới ngưỡng vòng hở đủ lâu: firmware chạy lại trình tự vòng hở
        if (erpmAbs < olMax && drive > kStartTrigA) {
            if (mSlowSinceMs < 0) {
                mSlowSinceMs = now;
            }
            if (now - mSlowSinceMs >= qint64(c.hyst * 1000.0) + 50) {
                mStageT0 = now;
                mStage = firstOl;
                mSlowSinceMs = -1;
            }
        } else {
            mSlowSinceMs = -1;
        }
    }

    setStageUi();
}

void DashPage::setStageUi()
{
    QStringList names;
    QVector<int> roles;
    int idx = 0;
    if (mCfg.sensorMode == 0) {
        names << trT("NGHỈ", "IDLE")
              << trT("ĐỊNH VỊ", "ALIGN")
              << trT("VÒNG HỞ I-f", "OPEN-LOOP I-f")
              << trT("VÒNG KÍN", "CLOSED-LOOP");
        roles << RDim << ROrange << RYellow << RGreen;
        switch (mStage) {
        case StAlign: idx = 1; break;
        case StOpenLoop: idx = 2; break;
        case StIdle: idx = 0; break;
        default: idx = 3; break;
        }
    } else if (mCfg.sensorMode == 2) {
        names << trT("NGHỈ", "IDLE")
              << trT("GÓC HALL", "HALL")
              << trT("BỘ QUAN SÁT", "OBSERVER");
        roles << RDim << ROrange << RGreen;
        idx = (mStage == StIdle) ? 0 : (mStage == StHall ? 1 : 2);
    } else {
        names << trT("NGHỈ", "IDLE") << trT("ĐANG CHẠY", "RUNNING");
        roles << RDim << RGreen;
        idx = (mStage == StIdle) ? 0 : 1;
    }
    if (mLink != LinkConnected && mLink != LinkDemo) {
        idx = -1;
    }
    mStageBar->setStages(names, roles);
    mStageBar->setCurrent(idx);
    mStageBar->setFault(mStageFault && (mLink == LinkConnected || mLink == LinkDemo));
}

// ---------------------------------------------------------------------------
// Bảo vệ: quá nhiệt (2 mức), quá áp / thấp áp, mã lỗi
// ---------------------------------------------------------------------------
void DashPage::updateProtection(const MC_VALUES &v)
{
    const Cfg &c = mCfg;
    const double tFet = v.temp_mos;
    const int fc = int(v.fault_code);

    mTFet->setValue(tFet);
    mVBar->setValue(v.v_in);

    // Thống kê cho file tổng kết
    mMaxTempFet = qMax(mMaxTempFet, tFet);
    if (v.v_in > 1.0) {
        mMinVin = (mMinVin <= 0.0) ? v.v_in : qMin(mMinVin, v.v_in);
        mMaxVin = qMax(mMaxVin, v.v_in);
    }

    // ----- Quá nhiệt: 2 mức, trễ 2 °C, phát hiện NTC hở / chập -----
    const bool ntcOk = tFet > kNtcMin && tFet < kNtcMax;
    int lvl = 3;
    if (ntcOk) {
        const int raw = (tFet >= c.tFetEnd || fc == 5) ? 2 : (tFet >= c.tFetStart ? 1 : 0);
        lvl = (mThermLevel < 0 || mThermLevel == 3) ? raw : mThermLevel;
        if (raw > lvl) {
            lvl = raw;
        } else if (raw < lvl) {
            const double thr = (lvl == 2) ? c.tFetEnd : c.tFetStart;
            if (tFet < thr - 2.0 && fc != 5) {
                lvl = raw;
            }
        }
    }
    if (lvl != mThermLevel) {
        int role = RDim;
        const QString txt = thermStateStr(lvl, &role);
        mThermState->setText(txt);
        styleLabel(mThermState, role);
        if (mThermLevel >= 0) {
            addEvent(trT("Nhiệt độ MOSFET %1 °C: %2", "MOSFET temp %1 °C: %2").arg(vn(tFet, 1), txt),
                     lvl == 0 ? 0 : (lvl == 1 ? 1 : 2));
        }
        mThermLevel = lvl;
    }
    const double f = ntcOk ? thermalFactor(tFet) : 1.0;
    mThermInfo->setText(trT("Dòng cho phép %1 % (%2 A)  •  giảm dòng từ %3 °C, ngắt ở %4 °C",
                            "Allowed current %1 % (%2 A)  •  derate %3 °C, cutoff %4 °C")
                        .arg(vn(f * 100.0, 0), vn(c.iMax * f, 1), vn(c.tFetStart, 0),
                             vn(c.tFetEnd, 0)));

    // ----- Điện áp bus: thấp áp, pin yếu (giảm dòng), quá áp -----
    if (v.v_in > 1.0) {
        int raw = 0;
        if (fc == 1 || v.v_in > c.vMax) {
            raw = 3;
        } else if (fc == 2 || v.v_in < c.vMin) {
            raw = 2;
        } else if (v.v_in < c.cutStart) {
            raw = 1;
        }
        int vl = raw;
        if (mVoltLevel >= 0 && raw != mVoltLevel && fc != 1 && fc != 2) {
            // Trễ 0,3 V để không nhảy trạng thái khi điện áp dao động quanh ngưỡng
            if (mVoltLevel == 1 && raw == 0 && v.v_in < c.cutStart + 0.3) {
                vl = 1;
            } else if (mVoltLevel == 2 && raw < 2 && v.v_in < c.vMin + 0.3) {
                vl = 2;
            } else if (mVoltLevel == 3 && raw < 3 && v.v_in > c.vMax - 0.3) {
                vl = 3;
            }
        }
        if (vl != mVoltLevel) {
            int role = RGreen;
            const QString txt = voltStateStr(vl, &role);
            mVoltState->setText(txt);
            styleLabel(mVoltState, role);
            if (mVoltLevel >= 0) {
                addEvent(trT("Điện áp bus %1 V: %2", "Bus voltage %1 V: %2").arg(vn(v.v_in, 1), txt),
                         vl == 0 ? 0 : (vl == 1 ? 1 : 2));
            }
            mVoltLevel = vl;
        }
    }

    // ----- Mã lỗi từ ESC -----
    const QString rawName = v.fault_str.isEmpty() ? Commands::faultToStr(v.fault_code) : v.fault_str;
    mCurFaultRaw = rawName;
    if (fc != mLastFault) {
        if (fc != 0) {
            ++mFaultCount;
            if (isOtFault(fc)) {
                ++mOtCount;
            }
            if (isVoltFault(fc)) {
                ++mVoltCount;
            }
            mHasLastFaultEvt = true;
            mLastFaultEvtTime = QDateTime::currentDateTime().toString("HH:mm:ss");
            mLastFaultEvtCode = fc;
            mLastFaultEvtRaw = rawName;
            mLastFaultEvtV = v.v_in;
            mLastFaultEvtI = v.current_motor;
            mLastFaultEvtT = tFet;
            addEvent(trT("LỖI %1: %2  (V %3 V, I %4 A, T_FET %5 °C)",
                         "FAULT %1: %2  (V %3 V, I %4 A, T_FET %5 °C)")
                     .arg(fc).arg(faultVi(fc, rawName), vn(v.v_in, 1), vn(v.current_motor, 1),
                                  vn(tFet, 1)), 2);
        } else {
            addEvent(trT("Hết lỗi, ESC trở về hoạt động bình thường",
                         "Fault cleared, ESC returned to normal operation"), 0);
        }
        mLastFault = fc;
    }

    if (fc == 0) {
        setFault(1, trT("●  HOẠT ĐỘNG BÌNH THƯỜNG", "●  NORMAL OPERATION"));
    } else {
        setFault(2, trT("●  LỖI: ", "●  FAULT: ") + faultVi(fc, rawName));
    }
}

void DashPage::refreshThermVoltUi()
{
    if (mThermLevel >= 0) {
        int role = RDim;
        mThermState->setText(thermStateStr(mThermLevel, &role));
        styleLabel(mThermState, role);
    }
    if (mVoltLevel >= 0) {
        int role = RGreen;
        mVoltState->setText(voltStateStr(mVoltLevel, &role));
        styleLabel(mVoltState, role);
    }
    if (mHasLive) {
        const Cfg &c = mCfg;
        const double tFet = mLastVal.temp_mos;
        const bool ntcOk = tFet > kNtcMin && tFet < kNtcMax;
        const double f = ntcOk ? thermalFactor(tFet) : 1.0;
        mThermInfo->setText(trT("Dòng cho phép %1 % (%2 A)  •  giảm dòng từ %3 °C, ngắt ở %4 °C",
                                "Allowed current %1 % (%2 A)  •  derate %3 °C, cutoff %4 °C")
                            .arg(vn(f * 100.0, 0), vn(c.iMax * f, 1), vn(c.tFetStart, 0),
                                 vn(c.tFetEnd, 0)));
    }
}

void DashPage::refreshFaultUi()
{
    if (!mHasLive) {
        setFault(0, trT("●  CHƯA CÓ DỮ LIỆU", "●  NO DATA"));
    } else if (mLastFault == 0) {
        setFault(1, trT("●  HOẠT ĐỘNG BÌNH THƯỜNG", "●  NORMAL OPERATION"));
    } else {
        setFault(2, trT("●  LỖI: ", "●  FAULT: ") + faultVi(mLastFault, mCurFaultRaw));
    }
    if (mHasLastFaultEvt) {
        mLastFaultL->setText(QString("%1  ").arg(mLastFaultEvtTime)
                             + trT("LỖI %1: %2  (V %3 V, I %4 A, T_FET %5 °C)",
                                   "FAULT %1: %2  (V %3 V, I %4 A, T_FET %5 °C)")
                               .arg(mLastFaultEvtCode)
                               .arg(faultVi(mLastFaultEvtCode, mLastFaultEvtRaw),
                                    vn(mLastFaultEvtV, 1), vn(mLastFaultEvtI, 1),
                                    vn(mLastFaultEvtT, 1)));
        styleLabel(mLastFaultL, RRed);
    } else if (mEvents.isEmpty() || mLastFaultL->text() == "Chưa có lỗi" || mLastFaultL->text() == "No faults") {
        mLastFaultL->setText(trT("Chưa có lỗi", "No faults"));
        styleLabel(mLastFaultL, RDim);
    }
}

// ===========================================================================
// DashPage: dữ liệu giả lập (DEMO)
// Chu kỳ 20 s: đứng yên, định vị, kéo vòng hở, vòng kín, thêm tải, nhả ga.
// Nhiệt độ tăng từ ~24 °C lên ~91 °C rồi giảm (chu kỳ 180 s) để thấy cả 2 mức bảo vệ nhiệt.
// ===========================================================================
void DashPage::demoTick()
{
    const double dt = double(kPollMs) / 1000.0;
    mDemoT += dt;
    const double t = mDemoT;
    const Cfg &c = mCfg;
    const double pp = polePairs();
    const double cyc = std::fmod(t, 20.0);
    const double tStart = 3.0;
    const double tl = c.hyst + c.tLock;
    const double tOl = tl + c.tRamp + c.tConst;
    const double runErpm = 640.0 * pp;

    const double tFet = 57.5 - 34.0 * std::cos(2.0 * kPI * t / 180.0);
    const bool otCut = tFet >= c.tFetEnd;

    double erpm = mDemoErpm;
    double iq = 0.0;
    const bool driving = (cyc >= tStart && cyc < 15.0 && !otCut);
    if (driving) {
        const double x = cyc - tStart;
        if (x < tl) {
            erpm = 0.0;
            iq = 6.0;
        } else if (x < tl + c.tRamp) {
            erpm = c.olRpm * (x - tl) / qMax(1e-3, c.tRamp);
            iq = 6.0;
        } else if (x < tOl) {
            erpm = c.olRpm;
            iq = 6.0;
        } else {
            const double y = x - tOl;
            erpm = runErpm - (runErpm - c.olRpm) * std::exp(-y / 0.8)
                    - 0.05 * c.olRpm * std::exp(-y / 0.12);
            iq = 4.2 + 5.0 * std::exp(-y / 0.6);
            if (cyc >= 10.0 && cyc < 12.5) {
                const double z = cyc - 10.0;
                erpm *= 1.0 - 0.03 * (1.0 - std::exp(-z / 0.25));
                iq += 3.5 * (1.0 - std::exp(-z / 0.15));
            }
        }
        iq = qMin(iq, c.iMax * thermalFactor(tFet));
        iq += 0.15 * std::sin(t * 9.0);
    } else {
        erpm = mDemoErpm * std::exp(-dt / 0.7);
        if (std::fabs(erpm) < 5.0) {
            erpm = 0.0;
        }
    }
    mDemoErpm = erpm;

    MC_VALUES v;
    v.rpm = erpm;
    v.iq = iq;
    v.id = driving ? 0.12 * std::sin(t * 3.1) : 0.0;
    v.current_motor = (iq >= 0.0 ? 1.0 : -1.0) * std::sqrt(v.id * v.id + iq * iq);
    const double we = erpm * 2.0 * kPI / 60.0;
    const double vbatt = 37.4 - 0.004 * std::fmod(t, 600.0);
    v.vq = driving ? c.r * iq + we * c.lambda : 0.0;
    v.vd = driving ? -we * c.l * iq + c.r * v.id : 0.0;
    const double pel = 1.5 * (v.vd * v.id + v.vq * iq);
    v.current_in = pel / vbatt / 0.94;
    v.v_in = vbatt - 0.05 * v.current_in + 0.03 * std::sin(t * 5.0);
    v.duty_now = driving ? std::sqrt(v.vd * v.vd + v.vq * v.vq) / (v.v_in / std::sqrt(3.0)) : 0.0;
    v.temp_mos = tFet;
    v.temp_motor = 34.0 + 12.0 * (0.5 + 0.5 * std::sin(t / 90.0));
    if (otCut) {
        v.fault_code = static_cast<mc_fault_code>(5);
        v.fault_str = "FAULT_CODE_OVER_TEMP_FET";
    }

    // Góc điện giả lập cho mặt đồng hồ vị trí rotor (lấy mẫu theo nhịp DEMO 20 lần/giây)
    if (mPosOn) {
        mDemoTheta = std::fmod(mDemoTheta + erpm / 60.0 * 360.0 * dt, 360.0);
        if (mDemoTheta < 0.0) {
            mDemoTheta += 360.0;
        }
        mDial->setAngle(mDemoTheta);
    }

    applyValues(v);
}

// ===========================================================================
// DashPage: ghi log CSV + file tổng kết
// ===========================================================================
void DashPage::onRecToggled(bool on)
{
    if (on) {
        startLog();
    } else {
        stopLog();
    }
    mRecBtn->setText(on && mLogFile.isOpen()
                     ? trT("■  DỪNG GHI", "■  STOP LOG")
                     : trT("●  GHI LOG", "●  RECORD LOG"));
}

void DashPage::onOpenFolder()
{
    QDesktopServices::openUrl(QUrl::fromLocalFile(logDir()));
}

void DashPage::onChooseFolder()
{
    const QString d = QFileDialog::getExistingDirectory(nullptr,
        trT("Chọn thư mục lưu file log", "Select log output folder"), logDir());
    if (d.isEmpty()) {
        return;
    }

    setSettingValue("logDir", d);
    mLogInfo->setToolTip(QDir::toNativeSeparators(d));
    if (!mLogFile.isOpen()) {
        mLogInfoState = 0;
        mLogInfo->setText(folderText());
    }
}

void DashPage::startLog()
{
    stopLog();

    const QString prefix = (mLink == LinkDemo) ? QString("demo_") : kLogPrefix;
    mLogIsDemo = (mLink == LinkDemo);
    mLogPath = logDir() + "/" + prefix
            + QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss") + ".csv";
    mLogFile.setFileName(mLogPath);

    if (!mLogFile.open(QIODevice::WriteOnly | QIODevice::Text)) {
        mLogInfoState = 3;
        mLogInfoName = mLogPath;
        mLogInfo->setText(trT("Không tạo được file log: ", "Cannot create log file: ") + mLogPath);
        QSignalBlocker b(mRecBtn);
        mRecBtn->setChecked(false);
        return;
    }

    mLogInfoState = 1;

    mLogStream.setDevice(&mLogFile);
    mLogStream << "time_s,timestamp,stage,v_in_V,i_in_A,p_in_W,i_phase_A,id_A,iq_A,vd_V,vq_V,"
                  "erpm,rpm_mech,speed_pct_rated,duty_pct,torque_Nm,temp_fet_C,temp_motor_C,"
                  "therm_level,current_limit_pct,fault_code\n";

    mLogClock.start();
    mLogRows = 0;
    resetStats(); // thống kê bảo vệ của phiên log tính từ lúc bắt đầu ghi
}

void DashPage::stopLog()
{
    if (!mLogFile.isOpen()) {
        return;
    }

    mLogStream.flush();
    mLogFile.close();

    const double dur = double(mLogClock.elapsed()) / 1000.0;
    const QFileInfo fi(mLogPath);
    const Cfg &c = mCfg;

    QFile sf(fi.path() + "/" + fi.completeBaseName() + "_summary.txt");
    if (sf.open(QIODevice::WriteOnly | QIODevice::Text)) {
        QTextStream s(&sf);
        s.setCodec("UTF-8");
        s.setGenerateByteOrderMark(true);

        if (gLangEn) {
            s << "SESSION SUMMARY - ESC MONITOR (BLDC 250 W, SENSORLESS FOC)\n";
            s << "==========================================================\n";
            s << "Data file                 : " << fi.fileName() << (mLogIsDemo ? "  (DEMO)" : "") << "\n";
            s << "Started at                : "
              << QDateTime::currentDateTime().addSecs(-qint64(dur)).toString("yyyy-MM-dd HH:mm:ss") << "\n";
            s << "Duration                  : " << vn(dur, 1) << " s (" << fmtDuration(qint64(dur)) << ")\n";
            s << "Samples                   : " << mLogRows << "\n";
            s << "Avg sample rate           : " << vn(dur > 0 ? double(mLogRows) / dur : 0.0, 1) << " Hz\n\n";

            s << "ACTIVE PARAMETERS\n-----------------\n";
            s << "Config source             : " << (mLogIsDemo ? QString("DEMO")
                                                              : (c.readAt.isEmpty() ? QString("default (ESC not read)")
                                                                                    : "ESC, read at " + c.readAt)) << "\n";
            s << "Battery system            : " << battNominal() << " V (rated current " << vn(ratedCurrent(), 0) << " A)\n";
            s << "Pole pairs / λ            : " << vn(polePairs(), 0) << " / " << vn(c.lambda * 1e3, 3) << " mWb\n";
            s << "Sensor mode               : " << sensorModeVi(c.sensorMode) << "\n";
            s << "Max motor current         : " << vn(c.iMax, 1) << " A\n";
            s << "MOSFET temp thresholds    : tier 1 " << vn(c.tFetStart, 0) << " °C, tier 2 " << vn(c.tFetEnd, 0) << " °C\n";
            s << "Voltage thresholds        : under " << vn(c.vMin, 1) << " V, low " << vn(c.cutStart, 1)
              << "–" << vn(c.cutEnd, 1) << " V, over " << vn(c.vMax, 1) << " V\n\n";

            s << "PROTECTION\n----------\n";
            s << "Peak MOSFET temperature   : " << vn(mMaxTempFet, 1) << " °C (target <= " << vn(kFetTempTarget, 0) << " °C)\n";
            s << "Bus voltage min / max     : " << vn(mMinVin, 1) << " / " << vn(mMaxVin, 1) << " V\n";
            s << "Fault count               : " << mFaultCount << " (over-temp " << mOtCount
              << ", voltage " << mVoltCount << ")\n\n";
        } else {
            s << "TỔNG KẾT PHIÊN ĐO - ESC MONITOR (BLDC 250 W, FOC KHÔNG CẢM BIẾN)\n";
            s << "==============================================================\n";
            s << "File dữ liệu              : " << fi.fileName() << (mLogIsDemo ? "  (DEMO)" : "") << "\n";
            s << "Bắt đầu ghi               : "
              << QDateTime::currentDateTime().addSecs(-qint64(dur)).toString("yyyy-MM-dd HH:mm:ss") << "\n";
            s << "Thời gian ghi             : " << vn(dur, 1) << " s (" << fmtDuration(qint64(dur)) << ")\n";
            s << "Số mẫu                    : " << mLogRows << "\n";
            s << "Tần số lấy mẫu TB         : " << vn(dur > 0 ? double(mLogRows) / dur : 0.0, 1) << " Hz\n\n";

            s << "THÔNG SỐ ĐANG DÙNG\n------------------\n";
            s << "Nguồn cấu hình            : " << (mLogIsDemo ? QString("DEMO")
                                                              : (c.readAt.isEmpty() ? QString("mặc định (chưa đọc ESC)")
                                                                                    : "ESC, đọc lúc " + c.readAt)) << "\n";
            s << "Hệ pin                    : " << battNominal() << " V (dòng định mức " << vn(ratedCurrent(), 0) << " A)\n";
            s << "Số cặp cực / λ            : " << vn(polePairs(), 0) << " / " << vn(c.lambda * 1e3, 3) << " mWb\n";
            s << "Chế độ cảm biến           : " << sensorModeVi(c.sensorMode) << "\n";
            s << "Dòng motor tối đa         : " << vn(c.iMax, 1) << " A\n";
            s << "Ngưỡng nhiệt MOSFET       : mức 1 " << vn(c.tFetStart, 0) << " °C, mức 2 " << vn(c.tFetEnd, 0) << " °C\n";
            s << "Ngưỡng điện áp            : thấp áp " << vn(c.vMin, 1) << " V, pin yếu " << vn(c.cutStart, 1)
              << "–" << vn(c.cutEnd, 1) << " V, quá áp " << vn(c.vMax, 1) << " V\n\n";

            s << "BẢO VỆ\n------\n";
            s << "Nhiệt độ MOSFET cao nhất  : " << vn(mMaxTempFet, 1) << " °C (mục tiêu ≤ " << vn(kFetTempTarget, 0) << " °C)\n";
            s << "Điện áp bus thấp / cao    : " << vn(mMinVin, 1) << " / " << vn(mMaxVin, 1) << " V\n";
            s << "Số lần báo lỗi            : " << mFaultCount << " (quá nhiệt " << mOtCount
              << ", điện áp " << mVoltCount << ")\n\n";
        }

        if (!mEvents.isEmpty()) {
            s << (gLangEn ? "EVENTS\n------\n" : "SỰ KIỆN\n-------\n");
            for (int i = 0; i < mEvents.size(); ++i) {
                s << mEvents.at(i) << "\n";
            }
        }
    }

    mLogInfoState = 2;
    mLogInfoName = fi.fileName();
    mLogInfoRows = mLogRows;
    mLogInfo->setText(trT("Đã lưu: %1\n%2 mẫu", "Saved: %1\n%2 samples").arg(fi.fileName()).arg(mLogRows));
}

void DashPage::logSample(const MC_VALUES &v, double rpm, double iabs)
{
    static const char *const kStageCsv[] = {
        "nghi", "dinh_vi", "vong_ho", "vong_kin", "hall", "quan_sat", "chay"
    };
    auto n = [](double x, int d) { return QString::number(x, 'f', d); };
    const int st = qBound(0, int(mStage), 6);

    QStringList f;
    f << n(double(mLogClock.elapsed()) / 1000.0, 3)
      << QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss.zzz")
      << QString(kStageCsv[st])
      << n(v.v_in, 2) << n(v.current_in, 2) << n(v.v_in * v.current_in, 1) << n(iabs, 2)
      << n(v.id, 2) << n(v.iq, 2) << n(v.vd, 3) << n(v.vq, 3)
      << n(v.rpm, 0) << n(rpm, 1)
      << QString()
      << n(v.duty_now * 100.0, 1)
      << (mCfg.lambda > 0.0 ? n(1.5 * polePairs() * mCfg.lambda * v.iq, 3) : QString())
      << n(v.temp_mos, 1) << n(v.temp_motor, 1) << QString::number(mThermLevel)
      << n(thermalFactor(v.temp_mos) * 100.0, 0) << QString::number(int(v.fault_code));

    mLogStream << f.join(QLatin1Char(',')) << '\n';
    if ((++mLogRows % 20) == 0) {
        mLogStream.flush();
    }
}

void DashPage::updateLogInfo()
{
    if (!mLogFile.isOpen()) {
        return;
    }

    mLogInfoState = 1;
    const QString s = trT("● ĐANG GHI  %1\n%2 mẫu  •  %3", "● RECORDING  %1\n%2 samples  •  %3")
            .arg(QFileInfo(mLogPath).fileName())
            .arg(mLogRows)
            .arg(fmtDuration(mLogClock.elapsed() / 1000));
    if (s != mLogInfo->text()) {
        mLogInfo->setText(s);
    }
}

// ===========================================================================
// DashPage: thiết lập motor (thông số trong ESC, detect giống VESC Tool)
// ===========================================================================
void DashPage::setDetStatus(const QString &text, int role)
{
    setBadge(mDetStatus, text, role);
}

void DashPage::setDetMsg(DetMsg msg, int role, int arg)
{
    mDetMsg = msg;
    mDetMsgRole = role;
    mDetMsgArg = arg;
    QString txt;
    switch (msg) {
    case DetMsgReady:
        txt = trT("SẴN SÀNG", "READY"); break;
    case DetMsgLost:
        txt = trT("Mất kết nối khi đang thao tác - thao tác bị hủy",
                  "Connection lost during operation - canceled"); break;
    case DetMsgNoConn:
        txt = trT("Chưa kết nối ESC", "ESC not connected"); break;
    case DetMsgBackupFail:
        txt = trT("Không sao lưu được cấu hình, đã HỦY detect",
                  "Failed to back up config - detection CANCELED"); break;
    case DetMsgRunning:
        txt = trT("ĐANG DETECT - motor đang quay, KHÔNG rút cáp, KHÔNG tắt app...",
                  "DETECTING - motor is spinning, DO NOT unplug cable or close app..."); break;
    case DetMsgDone:
        txt = trT("HOÀN TẤT - đối chiếu các giá trị ở bảng bên trái",
                  "DONE - verify the values in the left panel"); break;
    case DetMsgReading:
        txt = trT("Đang đọc cấu hình từ ESC...", "Reading config from ESC..."); break;
    case DetMsgMeasRL:
        txt = trT("ĐANG ĐO R & L...", "MEASURING R & L..."); break;
    case DetMsgRLFail:
        txt = trT("ĐO R & L THẤT BẠI - kiểm tra dây motor và nguồn",
                  "R & L MEASUREMENT FAILED - check motor wires and power"); break;
    case DetMsgRLOk:
        txt = trT("Đo xong (kết quả CHƯA ghi vào ESC)",
                  "Done (result NOT written to ESC)"); break;
    case DetMsgBackingUp:
        txt = trT("Đang sao lưu cấu hình hiện tại...", "Backing up current config..."); break;
    case DetMsgDetectDone:
        txt = trT("Detect xong (mã trả về %1). Đang đọc lại cấu hình...",
                  "Detection finished (code %1). Reloading config...").arg(arg); break;
    case DetMsgReadXmlFail:
        txt = trT("Không đọc được file cấu hình", "Cannot read config file"); break;
    case DetMsgRestoring:
        txt = trT("Đang ghi lại cấu hình cũ vào ESC...", "Writing previous config to ESC..."); break;
    case DetMsgRestored:
        txt = trT("Đã khôi phục. Đang đọc lại cấu hình...", "Restored. Reloading config..."); break;
    case DetMsgEstop:
        txt = trT("ĐÃ GỬI LỆNH DỪNG. Nếu motor vẫn quay, hãy NGẮT NGUỒN",
                  "STOP SENT. If motor keeps spinning, DISCONNECT POWER"); break;
    case DetMsgTimeout:
        txt = trT("Hết thời gian chờ ESC phản hồi. Kiểm tra kết nối/nguồn rồi thử lại",
                  "Timed out waiting for ESC response. Check connection/power and retry"); break;
    }
    setDetStatus(txt, role);
}

void DashPage::refreshRLUi()
{
    if (!mRLres) {
        return;
    }
    switch (mRLState) {
    case 1: mRLres->setText(trT("Đang đo...", "Measuring...")); break;
    case 2: mRLres->setText(trT("Đo thất bại (R ≤ 0)", "Measurement failed (R <= 0)")); break;
    case 3: mRLres->setText(QString("R = %1 mΩ     L = %2 µH")
                            .arg(vn(mLastR * 1e3, 2), vn(mLastL * 1e6, 1))); break;
    default: mRLres->setText(trT("Chưa đo", "Not measured")); break;
    }
}

void DashPage::setDetBusy(bool busy)
{
    mBtnRead->setEnabled(!busy);
    mBtnRL->setEnabled(!busy);
    mBtnAll->setEnabled(!busy);
    mBtnRestore->setEnabled(!busy);
    mSpLoss->setEnabled(!busy);
    mSpIinMin->setEnabled(!busy);
    mSpIinMax->setEnabled(!busy);
    mSpOpenRpm->setEnabled(!busy);
    mSpSlErpm->setEnabled(!busy);
}

void DashPage::fillConfig()
{
    const Cfg &c = mCfg;
    const bool have = (mLink == LinkDemo) || !c.readAt.isEmpty();
    if (mLink == LinkDemo) {
        mCfgSrc->setText(trT("Nguồn: cấu hình giả lập (DEMO)", "Source: sample config (DEMO)"));
    } else if (mCfgEsc.valid) {
        mCfgSrc->setText(trT("Nguồn: ESC, đọc lúc %1", "Source: ESC, read at %1").arg(c.readAt));
    } else if (!c.readAt.isEmpty()) {
        mCfgSrc->setText(trT("Nguồn: ESC, đọc lúc %1 (hiện chưa kết nối lại)",
                             "Source: ESC, read at %1 (currently disconnected)").arg(c.readAt));
    } else {
        mCfgSrc->setText(trT("Chưa đọc được cấu hình từ ESC", "ESC config not read yet"));
    }

    auto put = [have](QLabel *l, const QString &s) { l->setText(have ? s : QString("--")); };
    const double pp = polePairs();
    put(mCfgPoles, QString("%1 (%2)").arg(c.poles).arg(vn(pp, 0)));
    put(mCfgR, vn(c.r * 1e3, 2) + " mΩ");
    put(mCfgL, vn(c.l * 1e6, 1) + " µH");
    put(mCfgLambda, vn(c.lambda * 1e3, 3) + " mWb");
    put(mCfgSensor, sensorModeVi(c.sensorMode));
    put(mCfgLock, vn(c.tLock, 2) + " s");
    put(mCfgRamp, vn(c.tRamp, 2) + " s");
    put(mCfgOl, vn(c.tConst, 2) + " s");
    put(mCfgOlRpm, vn(c.olRpm, 0) + " ERPM");
    put(mCfgImax, vn(c.iMax, 1) + " A");
    put(mCfgIin, QString("%1 / %2 A").arg(vn(c.inMax, 1), vn(c.inMin, 1)));
    put(mCfgTemp, QString("%1 / %2 °C").arg(vn(c.tFetStart, 0), vn(c.tFetEnd, 0)));
    put(mCfgVolt, QString("%1 / %2 V").arg(vn(c.vMin, 1), vn(c.vMax, 1)));
    put(mCfgCut, QString("%1 / %2 V").arg(vn(c.cutStart, 1), vn(c.cutEnd, 1)));
}

void DashPage::onConfUpdated()
{
    if (mVesc->isPortConnected()) {
        const bool first = !mCfgEsc.valid;
        loadCfgFromEsc();
        if (mLink != LinkDemo) {
            applyCfgToUi();
        }
        if (first && mDetStage == DetIdle) {
            addEvent(trT("Đã đọc cấu hình ESC: %1 cặp cực, λ %2 mWb, I max %3 A, %4",
                         "Read ESC config: %1 pole pairs, λ %2 mWb, I max %3 A, %4")
                     .arg(vn(std::floor(mCfgEsc.poles / 2.0), 0), vn(mCfgEsc.lambda * 1e3, 2),
                          vn(mCfgEsc.iMax, 0), sensorModeVi(mCfgEsc.sensorMode)), 0);
        }
    }

    if (mDetStage == DetBackup) {
        // Sao lưu cấu hình hiện tại rồi mới chạy detect
        mBackupPath = logDir() + "/mcconf_backup_"
                + QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss") + ".xml";
        if (!mVesc->mcConfig()->saveXml(mBackupPath, "MCConfiguration")) {
            mDetTimer->stop();
            mDetStage = DetIdle;
            setDetBusy(false);
            mBackupPath.clear();
            setDetMsg(DetMsgBackupFail, RRed);
            addEvent(trT("Detect: không sao lưu được cấu hình, đã hủy",
                         "Detect: failed to back up config, canceled"), 2);
            return;
        }

        addEvent(trT("Đã sao lưu cấu hình ESC: ", "Backed up ESC config: ") + QFileInfo(mBackupPath).fileName(), 0);
        mDetStage = DetRunning;
        setDetMsg(DetMsgRunning, ROrange);
        mVesc->commands()->detectAllFoc(false, mSpLoss->value(), mSpIinMin->value(),
                                        mSpIinMax->value(), mSpOpenRpm->value(),
                                        mSpSlErpm->value());
        mDetTimer->start(240000);
    } else if (mDetStage == DetReading) {
        mDetTimer->stop();
        mDetStage = DetIdle;
        setDetBusy(false);
        setDetMsg(DetMsgDone, RGreen);
    }
}

void DashPage::onReadConf()
{
    if (!mVesc->isPortConnected() || mLink != LinkConnected) {
        setDetMsg(DetMsgNoConn, RRed);
        return;
    }
    if (mDetStage != DetIdle) {
        return;
    }

    mDetStage = DetReading;
    setDetBusy(true);
    setDetMsg(DetMsgReading, RCyan);
    mVesc->commands()->getMcconf();
    mDetTimer->start(8000);
}

void DashPage::onDetectRL()
{
    if (!mVesc->isPortConnected() || mLink != LinkConnected) {
        setDetMsg(DetMsgNoConn, RRed);
        return;
    }
    if (mDetStage != DetIdle) {
        return;
    }

    const QMessageBox::StandardButton r = QMessageBox::warning(nullptr,
        trT("Đo R & L", "Measure R & L"),
        trT("Motor sẽ phát tiếng ồn và rung nhẹ trong vài giây.\n"
            "Phép đo này KHÔNG ghi gì vào ESC.\n\nTiếp tục?",
            "The motor will emit noise and vibrate slightly for a few seconds.\n"
            "This measurement does NOT write anything to the ESC.\n\nContinue?"),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (r != QMessageBox::Yes) {
        return;
    }

    mDetStage = DetRL;
    setDetBusy(true);
    mRLState = 1;
    refreshRLUi();
    setDetMsg(DetMsgMeasRL, ROrange);
    mVesc->commands()->measureRL();
    mDetTimer->start(30000);
}

void DashPage::onRLReceived(double r, double l, double)
{
    if (mDetStage != DetRL) {
        return;
    }

    mDetTimer->stop();
    mDetStage = DetIdle;
    setDetBusy(false);

    if (r <= 0.0) {
        mRLState = 2;
        refreshRLUi();
        setDetMsg(DetMsgRLFail, RRed);
        addEvent(trT("Đo R & L thất bại", "R & L measurement failed"), 2);
        return;
    }

    mRLState = 3;
    mLastR = r;
    mLastL = l;
    refreshRLUi();
    setDetMsg(DetMsgRLOk, RGreen);
    addEvent(trT("Đo R & L: R %1 mΩ, L %2 µH", "Measured R & L: R %1 mΩ, L %2 µH")
             .arg(vn(r * 1e3, 2), vn(l * 1e6, 1)), 0);
}

void DashPage::onDetectAll()
{
    if (!mVesc->isPortConnected() || mLink != LinkConnected) {
        setDetMsg(DetMsgNoConn, RRed);
        return;
    }
    if (mDetStage != DetIdle) {
        return;
    }

    const QMessageBox::StandardButton r = QMessageBox::warning(nullptr,
        trT("Detect FOC và áp dụng", "Detect FOC & Apply"),
        trT("Motor sẽ QUAY và cấu hình FOC trong ESC SẼ BỊ GHI ĐÈ.\n\n"
            "• Nhấc bánh xe khỏi mặt đất / tháo xích, motor không tải, cố định chắc\n"
            "• Nguồn đủ dòng, dây và đầu nối chắc chắn\n"
            "• App sẽ tự sao lưu cấu hình hiện tại trước khi chạy\n\nTiếp tục?",
            "The motor WILL SPIN and the FOC config in the ESC WILL BE OVERWRITTEN.\n\n"
            "• Lift the wheel / remove the chain, keep the motor unloaded and firmly mounted\n"
            "• Ensure adequate power supply and secure wires/connectors\n"
            "• The app will automatically back up the current config first\n\nContinue?"),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (r != QMessageBox::Yes) {
        return;
    }

    mDetStage = DetBackup;
    setDetBusy(true);
    setDetMsg(DetMsgBackingUp, RCyan);
    mVesc->commands()->getMcconf();
    mDetTimer->start(8000);
}

void DashPage::onDetectAllDone(int res)
{
    if (mDetStage != DetRunning) {
        return;
    }

    mDetTimer->stop();
    addEvent(trT("Detect FOC kết thúc, mã trả về = %1", "Detect FOC finished, return code = %1").arg(res),
             res >= 0 ? 0 : 2);
    mDetStage = DetReading;
    setDetMsg(DetMsgDetectDone, RCyan, res);
    mVesc->commands()->getMcconf();
    mDetTimer->start(8000);
}

void DashPage::onRestoreConf()
{
    if (!mVesc->isPortConnected() || mLink != LinkConnected) {
        setDetMsg(DetMsgNoConn, RRed);
        return;
    }
    if (mDetStage != DetIdle) {
        return;
    }

    QString path = mBackupPath;
    if (path.isEmpty() || !QFile::exists(path)) {
        path = QFileDialog::getOpenFileName(nullptr,
            trT("Chọn file sao lưu cấu hình (.xml)", "Select config backup file (.xml)"),
            logDir(),
            trT("Cấu hình ESC (*.xml)", "ESC Config (*.xml)"));
        if (path.isEmpty()) {
            return;
        }
    }

    const QMessageBox::StandardButton r = QMessageBox::warning(nullptr,
        trT("Khôi phục cấu hình", "Restore Config"),
        trT("Ghi lại cấu hình motor từ file:\n%1\n\nTiếp tục?",
            "Write motor config back from file:\n%1\n\nContinue?")
        .arg(QDir::toNativeSeparators(path)),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (r != QMessageBox::Yes) {
        return;
    }

    if (!mVesc->mcConfig()->loadXml(path, "MCConfiguration")) {
        setDetMsg(DetMsgReadXmlFail, RRed);
        return;
    }

    mDetStage = DetRestoring;
    setDetBusy(true);
    setDetMsg(DetMsgRestoring, ROrange);
    mVesc->commands()->setMcconf(false);
    mDetTimer->start(10000);
}

void DashPage::onAck(QString)
{
    if (mDetStage != DetRestoring) {
        return;
    }

    mDetTimer->stop();
    addEvent(trT("Đã khôi phục cấu hình ESC từ bản sao lưu", "Restored ESC config from backup"), 1);
    mDetStage = DetReading;
    setDetMsg(DetMsgRestored, RCyan);
    mVesc->commands()->getMcconf();
    mDetTimer->start(8000);
}

// ===========================================================================
// DashPage: vị trí rotor (góc điện θ̂ của bộ quan sát, ESC gửi 100 lần/giây)
// ===========================================================================
void DashPage::setRotorPos(bool on)
{
    mPosOn = on;
    mBtnPos->setText(on ? trT("TẮT HIỂN THỊ", "HIDE ANGLE") : trT("BẬT HIỂN THỊ", "SHOW ANGLE"));
    if (mLink == LinkConnected) {
        mVesc->commands()->setDetect(on ? DISP_POS_MODE_OBSERVER : DISP_POS_MODE_NONE);
    }
    if (!on) {
        mDial->clear();
    }
}

void DashPage::onRotorPos(double pos)
{
    if (mPosOn && mLink == LinkConnected) {
        mDial->setAngle(pos);
    }
}

void DashPage::onEstop()
{
    mVesc->commands()->setCurrent(0.0);
    mVesc->commands()->motorEstop(1500);
    mDetTimer->stop();
    mDetStage = DetIdle;
    setDetBusy(false);
    setDetMsg(DetMsgEstop, RRed);
    addEvent(trT("Đã bấm DỪNG KHẨN CẤP", "Pressed EMERGENCY STOP"), 2);
}

void DashPage::onDetTimeout()
{
    if (mDetStage == DetIdle) {
        return;
    }

    mDetStage = DetIdle;
    setDetBusy(false);
    setDetMsg(DetMsgTimeout, RRed);
    addEvent(trT("Thiết lập motor: hết thời gian chờ phản hồi",
                 "Motor setup: response timed out"), 2);
}

// ===========================================================================
// MiniDash: cửa sổ chính. Nội dung (DashPage) được dựng ở kích thước thiết kế
// rồi tự phóng/thu cho vừa khít cửa sổ nên không bao giờ cần thanh cuộn.
// ===========================================================================
namespace {
const double kDesignW = 1200.0;
const double kDesignH = 720.0;
}

MiniDash::MiniDash(VescInterface *vesc, QWidget *parent)
    : QWidget(parent), mView(nullptr), mScene(nullptr), mPage(nullptr), mProxy(nullptr)
{
    setWindowTitle("ESC Monitor - BLDC 250 W, FOC không cảm biến");
    setWindowIcon(QIcon(loadLogo(64)));
    setMinimumSize(480, 300);

    mScene = new QGraphicsScene(this);
    mView = new QGraphicsView(mScene, this);
    mView->setFrameShape(QFrame::NoFrame);
    mView->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    mView->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    mView->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    mView->setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing
                          | QPainter::SmoothPixmapTransform);
    // Chỉ vẽ lại vùng có thay đổi (đồng hồ, đồ thị...), không dựng lại cả màn hình mỗi khung hình
    mView->setViewportUpdateMode(QGraphicsView::MinimalViewportUpdate);

    mPage = new DashPage(vesc);
    setWindowTitle(trT("ESC Monitor - BLDC 250 W, FOC không cảm biến",
                       "ESC Monitor - BLDC 250 W, Sensorless FOC"));
    mProxy = mScene->addWidget(mPage);
    mView->setBackgroundBrush(th().bgTop);
    connect(mPage, &DashPage::themeChanged, this, [this]() {
        mView->setBackgroundBrush(th().bgTop);
    });
    connect(mPage, &DashPage::languageChanged, this, [this]() {
        setWindowTitle(trT("ESC Monitor - BLDC 250 W, FOC không cảm biến",
                           "ESC Monitor - BLDC 250 W, Sensorless FOC"));
        relayout();
    });
    // Bố cục đổi kích thước tối thiểu (ví dụ lần đầu hiện một tab): tính lại tỉ lệ phóng
    mPage->installEventFilter(this);

    resize(1200, 720);
    relayout();
}

MiniDash::~MiniDash()
{
    if (mPage) {
        mPage->finish();
    }
}

void MiniDash::resizeEvent(QResizeEvent *e)
{
    QWidget::resizeEvent(e);
    relayout();
}

bool MiniDash::eventFilter(QObject *o, QEvent *e)
{
    if (o == mPage && e->type() == QEvent::LayoutRequest) {
        QTimer::singleShot(0, this, [this]() {
            if (mPage && mPage->minimumSizeHint() != mLastNeed) {
                relayout();
            }
        });
    }
    return QWidget::eventFilter(o, e);
}

void MiniDash::closeEvent(QCloseEvent *e)
{
    if (mPage) {
        mPage->finish();
    }
    QWidget::closeEvent(e);
}

void MiniDash::relayout()
{
    if (!mView || !mProxy) {
        return;
    }

    const double W = width();
    const double H = height();
    if (W < 50 || H < 50) {
        return;
    }

    mView->setGeometry(0, 0, width(), height());

    // Hệ số phóng/thu sao cho vùng nội dung luôn >= kích thước thiết kế
    // (và không nhỏ hơn kích thước tối thiểu của bố cục để không bị cắt mép)
    const QSize need = mPage->minimumSizeHint();
    mLastNeed = need;
    const double dw = qMax(kDesignW, double(need.width()));
    const double dh = qMax(kDesignH, double(need.height()));
    const double sc = qBound(0.3, qMin(W / dw, H / dh), 4.0);
    const double lw = W / sc;
    const double lh = H / sc;

    mView->setTransform(QTransform::fromScale(sc, sc));
    mScene->setSceneRect(0, 0, lw, lh);
    mProxy->setGeometry(QRectF(0, 0, lw, lh));
}
