#ifndef CSOS_INPUT_H
#define CSOS_INPUT_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>


typedef struct input_event
{
    uint64_t time_ms; /* 事件入队时的 uptime_ms */
    uint16_t type;    /* EV_SYN / EV_KEY / EV_REL */
    uint16_t code;    /* SYN_REPORT / KEY_* / BTN_* / REL_* */
    int32_t value;    /* SYN 恒 0；REL 为位移；KEY 为 1 按下 / 0 抬起 */
} input_event_t;

#define INPUT_EV_SYN 0x00
#define INPUT_EV_KEY 0x01
#define INPUT_EV_REL 0x02
#define INPUT_EV_TEXT 0x03 /* 合成文本输入：value 为 Unicode 码点，code 为 0 */

/* UTF-8 单字编码：返回字节数（1..4），写入 out（至少 4 字节） */
static inline unsigned long input_utf8_encode(uint32_t cp, char out[4])
{
    if (cp < 0x80u)
    {
        out[0] = (char)cp;
        return 1;
    }
    if (cp < 0x800u)
    {
        out[0] = (char)(0xC0u | (cp >> 6));
        out[1] = (char)(0x80u | (cp & 0x3Fu));
        return 2;
    }
    if (cp < 0x10000u)
    {
        out[0] = (char)(0xE0u | (cp >> 12));
        out[1] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
        out[2] = (char)(0x80u | (cp & 0x3Fu));
        return 3;
    }
    out[0] = (char)(0xF0u | (cp >> 18));
    out[1] = (char)(0x80u | ((cp >> 12) & 0x3Fu));
    out[2] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
    out[3] = (char)(0x80u | (cp & 0x3Fu));
    return 4;
}

/* UTF-8 单字解码：返回字节数（失败按 1 字节处理），cp_out 写入码点 */
static inline unsigned long input_utf8_decode(const char *s, unsigned long left,
                                              uint32_t *cp_out)
{
    unsigned char b0;
    uint32_t cp;
    unsigned long need;
    unsigned long k;

    if (s == NULL || left == 0 || cp_out == NULL)
        return 1;
    b0 = (unsigned char)s[0];
    if (b0 < 0x80u)
    {
        *cp_out = b0;
        return 1;
    }
    if ((b0 & 0xE0u) == 0xC0u)
    {
        cp = b0 & 0x1Fu;
        need = 2;
    }
    else if ((b0 & 0xF0u) == 0xE0u)
    {
        cp = b0 & 0x0Fu;
        need = 3;
    }
    else if ((b0 & 0xF8u) == 0xF0u)
    {
        cp = b0 & 0x07u;
        need = 4;
    }
    else
    {
        *cp_out = '?';
        return 1;
    }
    if (need > left)
    {
        *cp_out = '?';
        return 1;
    }
    for (k = 1; k < need; k++)
    {
        if (((unsigned char)s[k] & 0xC0u) != 0x80u)
        {
            *cp_out = '?';
            return 1;
        }
        cp = (cp << 6) | ((unsigned char)s[k] & 0x3Fu);
    }
    *cp_out = cp;
    return need;
}

#define INPUT_SYN_REPORT 0

#define INPUT_REL_X 0x00
#define INPUT_REL_Y 0x01
#define INPUT_REL_WHEEL 0x08

#define INPUT_BTN_MOUSE 0x110
#define INPUT_BTN_LEFT 0x110
#define INPUT_BTN_RIGHT 0x111
#define INPUT_BTN_MIDDLE 0x112

#define INPUT_KEY_ESC 1
#define INPUT_KEY_1 2
#define INPUT_KEY_2 3
#define INPUT_KEY_3 4
#define INPUT_KEY_4 5
#define INPUT_KEY_5 6
#define INPUT_KEY_6 7
#define INPUT_KEY_7 8
#define INPUT_KEY_8 9
#define INPUT_KEY_9 10
#define INPUT_KEY_0 11
#define INPUT_KEY_BACKSPACE 14
#define INPUT_KEY_TAB 15
#define INPUT_KEY_Q 16
#define INPUT_KEY_W 17
#define INPUT_KEY_E 18
#define INPUT_KEY_R 19
#define INPUT_KEY_T 20
#define INPUT_KEY_Y 21
#define INPUT_KEY_U 22
#define INPUT_KEY_I 23
#define INPUT_KEY_O 24
#define INPUT_KEY_P 25
#define INPUT_KEY_ENTER 28
#define INPUT_KEY_LEFTCTRL 29
#define INPUT_KEY_LEFTALT 56
#define INPUT_KEY_CAPSLOCK 58
#define INPUT_KEY_F1 59
#define INPUT_KEY_F2 60
#define INPUT_KEY_F3 61
#define INPUT_KEY_F4 62
#define INPUT_KEY_F5 63
#define INPUT_KEY_F6 64
#define INPUT_KEY_F7 65
#define INPUT_KEY_F8 66
#define INPUT_KEY_F9 67
#define INPUT_KEY_F10 68
#define INPUT_KEY_F11 87
#define INPUT_KEY_F12 88
#define INPUT_KEY_RIGHTCTRL 97
#define INPUT_KEY_RIGHTALT 100
#define INPUT_KEY_LEFTMETA 125
#define INPUT_KEY_RIGHTMETA 126
#define INPUT_KEY_A 30
#define INPUT_KEY_S 31
#define INPUT_KEY_D 32
#define INPUT_KEY_F 33
#define INPUT_KEY_G 34
#define INPUT_KEY_H 35
#define INPUT_KEY_J 36
#define INPUT_KEY_K 37
#define INPUT_KEY_L 38
#define INPUT_KEY_LEFTSHIFT 42
#define INPUT_KEY_RIGHTSHIFT 54
#define INPUT_KEY_MINUS 12
#define INPUT_KEY_EQUAL 13
#define INPUT_KEY_LEFTBRACE 26
#define INPUT_KEY_RIGHTBRACE 27
#define INPUT_KEY_SEMICOLON 39
#define INPUT_KEY_APOSTROPHE 40
#define INPUT_KEY_GRAVE 41
#define INPUT_KEY_BACKSLASH 43
#define INPUT_KEY_COMMA 51
#define INPUT_KEY_DOT 52
#define INPUT_KEY_SLASH 53
#define INPUT_KEY_Z 44
#define INPUT_KEY_X 45
#define INPUT_KEY_C 46
#define INPUT_KEY_V 47
#define INPUT_KEY_B 48
#define INPUT_KEY_N 49
#define INPUT_KEY_M 50
#define INPUT_KEY_SPACE 57
#define INPUT_KEY_LEFT 105
#define INPUT_KEY_RIGHT 106
#define INPUT_KEY_UP 103
#define INPUT_KEY_DOWN 108
#define INPUT_KEY_DELETE 111
/* 小键盘（数字键盘）。除数字/点/减/斜杠复用主键区键码外，
 * 乘号和加号需要独立键码，否则会被当成数字或等号。 */
#define INPUT_KEY_KPASTERISK 55
#define INPUT_KEY_KPPLUS 78

#define INPUT_KEY_PRESS 1
#define INPUT_KEY_RELEASE 0

/* keycode → ASCII（shift 非零即按住 Shift，大写 + 上档符号） */
static inline char input_key_to_ascii_shift(uint16_t code, int shift)
{
    switch (code)
    {
    case INPUT_KEY_Q:
        return shift ? 'Q' : 'q';
    case INPUT_KEY_W:
        return shift ? 'W' : 'w';
    case INPUT_KEY_E:
        return shift ? 'E' : 'e';
    case INPUT_KEY_R:
        return shift ? 'R' : 'r';
    case INPUT_KEY_T:
        return shift ? 'T' : 't';
    case INPUT_KEY_Y:
        return shift ? 'Y' : 'y';
    case INPUT_KEY_U:
        return shift ? 'U' : 'u';
    case INPUT_KEY_I:
        return shift ? 'I' : 'i';
    case INPUT_KEY_O:
        return shift ? 'O' : 'o';
    case INPUT_KEY_P:
        return shift ? 'P' : 'p';
    case INPUT_KEY_A:
        return shift ? 'A' : 'a';
    case INPUT_KEY_S:
        return shift ? 'S' : 's';
    case INPUT_KEY_D:
        return shift ? 'D' : 'd';
    case INPUT_KEY_F:
        return shift ? 'F' : 'f';
    case INPUT_KEY_G:
        return shift ? 'G' : 'g';
    case INPUT_KEY_H:
        return shift ? 'H' : 'h';
    case INPUT_KEY_J:
        return shift ? 'J' : 'j';
    case INPUT_KEY_K:
        return shift ? 'K' : 'k';
    case INPUT_KEY_L:
        return shift ? 'L' : 'l';
    case INPUT_KEY_Z:
        return shift ? 'Z' : 'z';
    case INPUT_KEY_X:
        return shift ? 'X' : 'x';
    case INPUT_KEY_C:
        return shift ? 'C' : 'c';
    case INPUT_KEY_V:
        return shift ? 'V' : 'v';
    case INPUT_KEY_B:
        return shift ? 'B' : 'b';
    case INPUT_KEY_N:
        return shift ? 'N' : 'n';
    case INPUT_KEY_M:
        return shift ? 'M' : 'm';
    case INPUT_KEY_1:
        return shift ? '!' : '1';
    case INPUT_KEY_2:
        return shift ? '@' : '2';
    case INPUT_KEY_3:
        return shift ? '#' : '3';
    case INPUT_KEY_4:
        return shift ? '$' : '4';
    case INPUT_KEY_5:
        return shift ? '%' : '5';
    case INPUT_KEY_6:
        return shift ? '^' : '6';
    case INPUT_KEY_7:
        return shift ? '&' : '7';
    case INPUT_KEY_8:
        return shift ? '*' : '8';
    case INPUT_KEY_9:
        return shift ? '(' : '9';
    case INPUT_KEY_0:
        return shift ? ')' : '0';
    case INPUT_KEY_MINUS:
        return shift ? '_' : '-';
    case INPUT_KEY_EQUAL:
        return shift ? '+' : '=';
    case INPUT_KEY_LEFTBRACE:
        return shift ? '{' : '[';
    case INPUT_KEY_RIGHTBRACE:
        return shift ? '}' : ']';
    case INPUT_KEY_SEMICOLON:
        return shift ? ':' : ';';
    case INPUT_KEY_APOSTROPHE:
        return shift ? '"' : '\'';
    case INPUT_KEY_GRAVE:
        return shift ? '~' : '`';
    case INPUT_KEY_BACKSLASH:
        return shift ? '|' : '\\';
    case INPUT_KEY_COMMA:
        return shift ? '<' : ',';
    case INPUT_KEY_DOT:
        return shift ? '>' : '.';
    case INPUT_KEY_KPASTERISK:
        return '*';
    case INPUT_KEY_KPPLUS:
        return '+';
    case INPUT_KEY_SLASH:
        return shift ? '?' : '/';
    case INPUT_KEY_SPACE:
        return ' ';
    case INPUT_KEY_ENTER:
        return '\n';
    case INPUT_KEY_BACKSPACE:
        return '\b';
    case INPUT_KEY_TAB:
        return '\t';
    case INPUT_KEY_ESC:
        return 0x1B;
    default:
        return 0;
    }
}

static inline char input_key_to_ascii(uint16_t code)
{
    switch (code)
    {
    case INPUT_KEY_1:
        return '1';
    case INPUT_KEY_2:
        return '2';
    case INPUT_KEY_3:
        return '3';
    case INPUT_KEY_4:
        return '4';
    case INPUT_KEY_5:
        return '5';
    case INPUT_KEY_6:
        return '6';
    case INPUT_KEY_7:
        return '7';
    case INPUT_KEY_8:
        return '8';
    case INPUT_KEY_9:
        return '9';
    case INPUT_KEY_0:
        return '0';
    case INPUT_KEY_Q:
        return 'q';
    case INPUT_KEY_W:
        return 'w';
    case INPUT_KEY_E:
        return 'e';
    case INPUT_KEY_R:
        return 'r';
    case INPUT_KEY_T:
        return 't';
    case INPUT_KEY_Y:
        return 'y';
    case INPUT_KEY_U:
        return 'u';
    case INPUT_KEY_I:
        return 'i';
    case INPUT_KEY_O:
        return 'o';
    case INPUT_KEY_P:
        return 'p';
    case INPUT_KEY_A:
        return 'a';
    case INPUT_KEY_S:
        return 's';
    case INPUT_KEY_D:
        return 'd';
    case INPUT_KEY_F:
        return 'f';
    case INPUT_KEY_G:
        return 'g';
    case INPUT_KEY_H:
        return 'h';
    case INPUT_KEY_J:
        return 'j';
    case INPUT_KEY_K:
        return 'k';
    case INPUT_KEY_L:
        return 'l';
    case INPUT_KEY_Z:
        return 'z';
    case INPUT_KEY_X:
        return 'x';
    case INPUT_KEY_C:
        return 'c';
    case INPUT_KEY_V:
        return 'v';
    case INPUT_KEY_B:
        return 'b';
    case INPUT_KEY_N:
        return 'n';
    case INPUT_KEY_M:
        return 'm';
    case INPUT_KEY_MINUS:
        return '-';
    case INPUT_KEY_EQUAL:
        return '=';
    case INPUT_KEY_LEFTBRACE:
        return '[';
    case INPUT_KEY_RIGHTBRACE:
        return ']';
    case INPUT_KEY_SEMICOLON:
        return ';';
    case INPUT_KEY_APOSTROPHE:
        return '\'';
    case INPUT_KEY_GRAVE:
        return '`';
    case INPUT_KEY_BACKSLASH:
        return '\\';
    case INPUT_KEY_COMMA:
        return ',';
    case INPUT_KEY_DOT:
        return '.';
    case INPUT_KEY_KPASTERISK:
        return '*';
    case INPUT_KEY_KPPLUS:
        return '+';
    case INPUT_KEY_SLASH:
        return '/';
    case INPUT_KEY_SPACE:
        return ' ';
    case INPUT_KEY_ENTER:
        return '\n';
    case INPUT_KEY_BACKSPACE:
        return '\b';
    case INPUT_KEY_TAB:
        return '\t';
    case INPUT_KEY_ESC:
        return 0x1B;
    default:
        return 0;
    }
}

#ifdef __cplusplus
}
#endif

#endif
