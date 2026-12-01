#include <kernel/usb/hid_kbd.h>
#include <kernel/kbd.h>
#include <kernel/serial.h>
#include <input.h>

/* HID keyboard page usage → INPUT_KEY_*（仅 boot 协议用到的子集） */
static const uint16_t g_hid_to_key[256] = {
    [0x04] = INPUT_KEY_A,
    [0x05] = INPUT_KEY_B,
    [0x06] = INPUT_KEY_C,
    [0x07] = INPUT_KEY_D,
    [0x08] = INPUT_KEY_E,
    [0x09] = INPUT_KEY_F,
    [0x0A] = INPUT_KEY_G,
    [0x0B] = INPUT_KEY_H,
    [0x0C] = INPUT_KEY_I,
    [0x0D] = INPUT_KEY_J,
    [0x0E] = INPUT_KEY_K,
    [0x0F] = INPUT_KEY_L,
    [0x10] = INPUT_KEY_M,
    [0x11] = INPUT_KEY_N,
    [0x12] = INPUT_KEY_O,
    [0x13] = INPUT_KEY_P,
    [0x14] = INPUT_KEY_Q,
    [0x15] = INPUT_KEY_R,
    [0x16] = INPUT_KEY_S,
    [0x17] = INPUT_KEY_T,
    [0x18] = INPUT_KEY_U,
    [0x19] = INPUT_KEY_V,
    [0x1A] = INPUT_KEY_W,
    [0x1B] = INPUT_KEY_X,
    [0x1C] = INPUT_KEY_Y,
    [0x1D] = INPUT_KEY_Z,
    [0x1E] = INPUT_KEY_1,
    [0x1F] = INPUT_KEY_2,
    [0x20] = INPUT_KEY_3,
    [0x21] = INPUT_KEY_4,
    [0x22] = INPUT_KEY_5,
    [0x23] = INPUT_KEY_6,
    [0x24] = INPUT_KEY_7,
    [0x25] = INPUT_KEY_8,
    [0x26] = INPUT_KEY_9,
    [0x27] = INPUT_KEY_0,
    [0x28] = INPUT_KEY_ENTER,
    [0x29] = INPUT_KEY_ESC,
    [0x2A] = INPUT_KEY_BACKSPACE,
    [0x2B] = INPUT_KEY_TAB,
    [0x2C] = INPUT_KEY_SPACE,
    [0x2D] = INPUT_KEY_MINUS,
    [0x2E] = INPUT_KEY_EQUAL,
    [0x2F] = INPUT_KEY_LEFTBRACE,
    [0x30] = INPUT_KEY_RIGHTBRACE,
    [0x31] = INPUT_KEY_BACKSLASH,
    [0x33] = INPUT_KEY_SEMICOLON,
    [0x34] = INPUT_KEY_APOSTROPHE,
    [0x35] = INPUT_KEY_GRAVE,
    [0x36] = INPUT_KEY_COMMA,
    [0x37] = INPUT_KEY_DOT,
    [0x38] = INPUT_KEY_SLASH,
    [0x39] = INPUT_KEY_CAPSLOCK,
    [0x3A] = INPUT_KEY_F1,
    [0x3B] = INPUT_KEY_F2,
    [0x3C] = INPUT_KEY_F3,
    [0x3D] = INPUT_KEY_F4,
    [0x3E] = INPUT_KEY_F5,
    [0x3F] = INPUT_KEY_F6,
    [0x40] = INPUT_KEY_F7,
    [0x41] = INPUT_KEY_F8,
    [0x42] = INPUT_KEY_F9,
    [0x43] = INPUT_KEY_F10,
    [0x44] = INPUT_KEY_F11,
    [0x45] = INPUT_KEY_F12,
    [0x4F] = INPUT_KEY_RIGHT,
    [0x50] = INPUT_KEY_LEFT,
    [0x51] = INPUT_KEY_DOWN,
    [0x52] = INPUT_KEY_UP,
};

/* 修饰键位 → INPUT_KEY_*（bit0=LCtrl … bit7=RGui） */
static const uint16_t g_hid_mod_key[8] = {
    INPUT_KEY_LEFTCTRL,
    INPUT_KEY_LEFTSHIFT,
    INPUT_KEY_LEFTALT,
    INPUT_KEY_LEFTMETA,
    INPUT_KEY_RIGHTCTRL,
    INPUT_KEY_RIGHTSHIFT,
    INPUT_KEY_RIGHTALT,
    INPUT_KEY_RIGHTMETA,
};

static uint8_t g_prev_mod;
static uint8_t g_prev_keys[6];

void hid_kbd_report(const uint8_t rep[8])
{
    uint8_t mod = rep[0];
    uint8_t chg;
    int i;
    int j;

    /* 幽灵键（ErrorRollOver）：整包丢弃，避免幻影释放 */
    for (i = 0; i < 6; i++)
    {
        if (rep[2 + i] == 0x01)
            return;
    }

    /* 修饰键：按位对比产生 press/release */
    chg = (uint8_t)(mod ^ g_prev_mod);
    for (i = 0; i < 8; i++)
    {
        if (chg & (uint8_t)(1u << i))
            kbd_inject_key(g_hid_mod_key[i], (mod & (1u << i)) != 0);
    }

    /* 普通键：新出现 → press；消失 → release */
    for (i = 0; i < 6; i++)
    {
        uint8_t u = rep[2 + i];
        int found = 0;

        if (u == 0)
            continue;
        for (j = 0; j < 6; j++)
        {
            if (g_prev_keys[j] == u)
            {
                found = 1;
                break;
            }
        }
        if (!found)
            kbd_inject_key(g_hid_to_key[u], 1);
    }
    for (i = 0; i < 6; i++)
    {
        uint8_t u = g_prev_keys[i];
        int found = 0;

        if (u == 0)
            continue;
        for (j = 0; j < 6; j++)
        {
            if (rep[2 + j] == u)
            {
                found = 1;
                break;
            }
        }
        if (!found)
            kbd_inject_key(g_hid_to_key[u], 0);
    }
    g_prev_mod = mod;
    for (i = 0; i < 6; i++)
        g_prev_keys[i] = rep[2 + i];
}
