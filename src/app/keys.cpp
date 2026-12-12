#include "keys.h"
#include <Qt>

namespace keys {

bool isModifierOnly(int k) {
    return k == Qt::Key_Control || k == Qt::Key_Shift || k == Qt::Key_Alt || k == Qt::Key_Meta
        || k == Qt::Key_Super_L || k == Qt::Key_Super_R || k == Qt::Key_AltGr || k == Qt::Key_CapsLock;
}

static int vkFromQt(int k) {
    if (k >= Qt::Key_A && k <= Qt::Key_Z) return 'A' + (k - Qt::Key_A);
    if (k >= Qt::Key_0 && k <= Qt::Key_9) return '0' + (k - Qt::Key_0);
    if (k >= Qt::Key_F1 && k <= Qt::Key_F24) return 0x70 + (k - Qt::Key_F1);
    switch (k) {
    case Qt::Key_Backspace: return 0x08;  case Qt::Key_Tab: case Qt::Key_Backtab: return 0x09;
    case Qt::Key_Return: case Qt::Key_Enter: return 0x0D;
    case Qt::Key_Escape: return 0x1B;     case Qt::Key_Space: return 0x20;
    case Qt::Key_PageUp: return 0x21;     case Qt::Key_PageDown: return 0x22;
    case Qt::Key_End: return 0x23;        case Qt::Key_Home: return 0x24;
    case Qt::Key_Left: return 0x25;       case Qt::Key_Up: return 0x26;
    case Qt::Key_Right: return 0x27;      case Qt::Key_Down: return 0x28;
    case Qt::Key_Print: return 0x2C;      case Qt::Key_Insert: return 0x2D;  case Qt::Key_Delete: return 0x2E;
    case Qt::Key_Semicolon: case Qt::Key_Colon: return 0xBA;
    case Qt::Key_Equal: case Qt::Key_Plus: return 0xBB;
    case Qt::Key_Comma: case Qt::Key_Less: return 0xBC;
    case Qt::Key_Minus: case Qt::Key_Underscore: return 0xBD;
    case Qt::Key_Period: case Qt::Key_Greater: return 0xBE;
    case Qt::Key_Slash: case Qt::Key_Question: return 0xBF;
    case Qt::Key_QuoteLeft: case Qt::Key_AsciiTilde: return 0xC0;
    case Qt::Key_BracketLeft: case Qt::Key_BraceLeft: return 0xDB;
    case Qt::Key_Backslash: case Qt::Key_Bar: return 0xDC;
    case Qt::Key_BracketRight: case Qt::Key_BraceRight: return 0xDD;
    case Qt::Key_Apostrophe: case Qt::Key_QuoteDbl: return 0xDE;
    case Qt::Key_VolumeMute: return 0xAD; case Qt::Key_VolumeDown: return 0xAE; case Qt::Key_VolumeUp: return 0xAF;
    case Qt::Key_MediaNext: return 0xB0;  case Qt::Key_MediaPrevious: return 0xB1;
    case Qt::Key_MediaStop: return 0xB2;  case Qt::Key_MediaPlay: case Qt::Key_MediaTogglePlayPause: return 0xB3;
    // Shifted digits arrive as their symbol on some layouts: map back to the digit key.
    case Qt::Key_Exclam: return '1';      case Qt::Key_At: return '2';       case Qt::Key_NumberSign: return '3';
    case Qt::Key_Dollar: return '4';      case Qt::Key_Percent: return '5';  case Qt::Key_AsciiCircum: return '6';
    case Qt::Key_Ampersand: return '7';   case Qt::Key_Asterisk: return '8'; case Qt::Key_ParenLeft: return '9';
    case Qt::Key_ParenRight: return '0';
    }
    return 0;
}

int packFromQt(int qtKey, int qtMods, quint32 nativeVk) {
    if (isModifierOnly(qtKey)) return 0;
    int vk = 0;
#ifdef Q_OS_WIN
    if (nativeVk > 0 && nativeVk < 0xFF) vk = (int)nativeVk;    // exact, layout independent
#else
    (void)nativeVk;
#endif
    if (!vk) vk = vkFromQt(qtKey);
    if (!vk) return 0;
    int m = 0;
#ifdef Q_OS_MACOS
    // On macOS Qt swaps the names: ControlModifier is Command, MetaModifier is Control.
    if (qtMods & Qt::MetaModifier)    m |= 1;
    if (qtMods & Qt::ControlModifier) m |= 8;
#else
    if (qtMods & Qt::ControlModifier) m |= 1;
    if (qtMods & Qt::MetaModifier)    m |= 8;
#endif
    if (qtMods & Qt::ShiftModifier)   m |= 2;
    if (qtMods & Qt::AltModifier)     m |= 4;
    return (m << 8) | (vk & 0xFF);
}

static QString vkName(int vk) {
    if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) return QString(QChar(vk));
    if (vk >= 0x70 && vk <= 0x87) return QStringLiteral("F%1").arg(vk - 0x6F);
    switch (vk) {
    case 0x08: return QStringLiteral("Backspace"); case 0x09: return QStringLiteral("Tab");
    case 0x0D: return QStringLiteral("Enter");     case 0x1B: return QStringLiteral("Esc");
    case 0x20: return QStringLiteral("Space");     case 0x21: return QStringLiteral("PgUp");
    case 0x22: return QStringLiteral("PgDn");      case 0x23: return QStringLiteral("End");
    case 0x24: return QStringLiteral("Home");      case 0x25: return QStringLiteral("Left");
    case 0x26: return QStringLiteral("Up");        case 0x27: return QStringLiteral("Right");
    case 0x28: return QStringLiteral("Down");      case 0x2C: return QStringLiteral("PrtSc");
    case 0x2D: return QStringLiteral("Ins");       case 0x2E: return QStringLiteral("Del");
    case 0xBA: return QStringLiteral(";");  case 0xBB: return QStringLiteral("=");  case 0xBC: return QStringLiteral(",");
    case 0xBD: return QStringLiteral("-");  case 0xBE: return QStringLiteral(".");  case 0xBF: return QStringLiteral("/");
    case 0xC0: return QStringLiteral("`");  case 0xDB: return QStringLiteral("[");  case 0xDC: return QStringLiteral("\\");
    case 0xDD: return QStringLiteral("]");  case 0xDE: return QStringLiteral("'");
    case 0xAD: return QStringLiteral("Mute");      case 0xAE: return QStringLiteral("Vol-");
    case 0xAF: return QStringLiteral("Vol+");      case 0xB0: return QStringLiteral("Next");
    case 0xB1: return QStringLiteral("Prev");      case 0xB3: return QStringLiteral("Play");
    }
    return QStringLiteral("0x%1").arg(vk, 2, 16, QLatin1Char('0')).toUpper();
}

QString label(int packed, bool mac) {
    if (!packed) return QString();
    int vk = packed & 0xFF, m = packed >> 8;
    QString s;
    if (mac) {
        if (m & 1) s += QChar(0x2303);   // ⌃
        if (m & 4) s += QChar(0x2325);   // ⌥
        if (m & 2) s += QChar(0x21E7);   // ⇧
        if (m & 8) s += QChar(0x2318);   // ⌘
        return s + vkName(vk);
    }
    if (m & 1) s += QStringLiteral("Ctrl+");
    if (m & 4) s += QStringLiteral("Alt+");
    if (m & 2) s += QStringLiteral("Shift+");
#ifdef Q_OS_WIN
    if (m & 8) s += QStringLiteral("Win+");
#else
    if (m & 8) s += QStringLiteral("Super+");
#endif
    return s + vkName(vk);
}

} // namespace keys
