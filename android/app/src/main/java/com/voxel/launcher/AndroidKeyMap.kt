package com.voxel.launcher

import android.view.KeyEvent

/** Android KeyEvent → GLFW key code mapping（覆盖 Minecraft 常用按键）。 */
object AndroidKeyMap {
    fun glfwKey(keyCode: Int): Int = when (keyCode) {
        KeyEvent.KEYCODE_A -> 65; KeyEvent.KEYCODE_B -> 66; KeyEvent.KEYCODE_C -> 67
        KeyEvent.KEYCODE_D -> 68; KeyEvent.KEYCODE_E -> 69; KeyEvent.KEYCODE_F -> 70
        KeyEvent.KEYCODE_G -> 71; KeyEvent.KEYCODE_H -> 72; KeyEvent.KEYCODE_I -> 73
        KeyEvent.KEYCODE_J -> 74; KeyEvent.KEYCODE_K -> 75; KeyEvent.KEYCODE_L -> 76
        KeyEvent.KEYCODE_M -> 77; KeyEvent.KEYCODE_N -> 78; KeyEvent.KEYCODE_O -> 79
        KeyEvent.KEYCODE_P -> 80; KeyEvent.KEYCODE_Q -> 81; KeyEvent.KEYCODE_R -> 82
        KeyEvent.KEYCODE_S -> 83; KeyEvent.KEYCODE_T -> 84; KeyEvent.KEYCODE_U -> 85
        KeyEvent.KEYCODE_V -> 86; KeyEvent.KEYCODE_W -> 87; KeyEvent.KEYCODE_X -> 88
        KeyEvent.KEYCODE_Y -> 89; KeyEvent.KEYCODE_Z -> 90
        KeyEvent.KEYCODE_0 -> 48; KeyEvent.KEYCODE_1 -> 49; KeyEvent.KEYCODE_2 -> 50
        KeyEvent.KEYCODE_3 -> 51; KeyEvent.KEYCODE_4 -> 52; KeyEvent.KEYCODE_5 -> 53
        KeyEvent.KEYCODE_6 -> 54; KeyEvent.KEYCODE_7 -> 55; KeyEvent.KEYCODE_8 -> 56
        KeyEvent.KEYCODE_9 -> 57
        KeyEvent.KEYCODE_SPACE -> 32
        KeyEvent.KEYCODE_APOSTROPHE -> 39
        KeyEvent.KEYCODE_COMMA -> 44
        KeyEvent.KEYCODE_MINUS -> 45
        KeyEvent.KEYCODE_PERIOD -> 46
        KeyEvent.KEYCODE_SLASH -> 47
        KeyEvent.KEYCODE_SEMICOLON -> 59
        KeyEvent.KEYCODE_EQUALS -> 61
        KeyEvent.KEYCODE_LEFT_BRACKET -> 91
        KeyEvent.KEYCODE_BACKSLASH -> 92
        KeyEvent.KEYCODE_RIGHT_BRACKET -> 93
        KeyEvent.KEYCODE_GRAVE -> 96
        KeyEvent.KEYCODE_ESCAPE -> 256
        KeyEvent.KEYCODE_ENTER -> 257
        KeyEvent.KEYCODE_NUMPAD_ENTER -> 335
        KeyEvent.KEYCODE_TAB -> 258
        KeyEvent.KEYCODE_DEL -> 259
        KeyEvent.KEYCODE_FORWARD_DEL -> 261
        KeyEvent.KEYCODE_DPAD_RIGHT -> 262; KeyEvent.KEYCODE_DPAD_LEFT -> 263
        KeyEvent.KEYCODE_DPAD_DOWN -> 264; KeyEvent.KEYCODE_DPAD_UP -> 265
        KeyEvent.KEYCODE_PAGE_UP -> 266; KeyEvent.KEYCODE_PAGE_DOWN -> 267
        KeyEvent.KEYCODE_MOVE_HOME -> 268; KeyEvent.KEYCODE_MOVE_END -> 269
        KeyEvent.KEYCODE_CAPS_LOCK -> 280; KeyEvent.KEYCODE_SCROLL_LOCK -> 281
        KeyEvent.KEYCODE_NUM_LOCK -> 282; KeyEvent.KEYCODE_SYSRQ -> 283
        KeyEvent.KEYCODE_BREAK -> 284
        KeyEvent.KEYCODE_F1 -> 290; KeyEvent.KEYCODE_F2 -> 291; KeyEvent.KEYCODE_F3 -> 292
        KeyEvent.KEYCODE_F4 -> 293; KeyEvent.KEYCODE_F5 -> 294; KeyEvent.KEYCODE_F6 -> 295
        KeyEvent.KEYCODE_F7 -> 296; KeyEvent.KEYCODE_F8 -> 297; KeyEvent.KEYCODE_F9 -> 298
        KeyEvent.KEYCODE_F10 -> 299; KeyEvent.KEYCODE_F11 -> 300; KeyEvent.KEYCODE_F12 -> 301
        KeyEvent.KEYCODE_SHIFT_LEFT -> 340; KeyEvent.KEYCODE_SHIFT_RIGHT -> 344
        KeyEvent.KEYCODE_CTRL_LEFT -> 341; KeyEvent.KEYCODE_CTRL_RIGHT -> 345
        KeyEvent.KEYCODE_ALT_LEFT -> 342; KeyEvent.KEYCODE_ALT_RIGHT -> 346
        KeyEvent.KEYCODE_META_LEFT -> 343; KeyEvent.KEYCODE_META_RIGHT -> 347
        KeyEvent.KEYCODE_INSERT -> 260
        KeyEvent.KEYCODE_NUMPAD_0 -> 320; KeyEvent.KEYCODE_NUMPAD_1 -> 321
        KeyEvent.KEYCODE_NUMPAD_2 -> 322; KeyEvent.KEYCODE_NUMPAD_3 -> 323
        KeyEvent.KEYCODE_NUMPAD_4 -> 324; KeyEvent.KEYCODE_NUMPAD_5 -> 325
        KeyEvent.KEYCODE_NUMPAD_6 -> 326; KeyEvent.KEYCODE_NUMPAD_7 -> 327
        KeyEvent.KEYCODE_NUMPAD_8 -> 328; KeyEvent.KEYCODE_NUMPAD_9 -> 329
        KeyEvent.KEYCODE_NUMPAD_ADD -> 334; KeyEvent.KEYCODE_NUMPAD_SUBTRACT -> 333
        KeyEvent.KEYCODE_NUMPAD_MULTIPLY -> 332; KeyEvent.KEYCODE_NUMPAD_DIVIDE -> 331
        KeyEvent.KEYCODE_NUMPAD_DOT -> 330
        else -> 0
    }

    fun charFor(event: KeyEvent): Char {
        val unicode = event.unicodeChar
        return if (unicode > 0 && unicode < 0x10000) unicode.toChar() else '\u0000'
    }
}
